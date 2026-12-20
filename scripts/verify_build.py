"""Offline packaging checks. Only inspect the device files in the local profile."""
import hashlib
import json
import struct
import subprocess
import tempfile
from pathlib import Path

from identity import ROOT, openssl, profile, release_header


def require(result, message):
    if not result:
        raise SystemExit(message)


def verify_package(p, signed):
    original = signed[16:-260]
    require(4096 < len(original) and len(signed) <= 1048576 and
            original[:1] == b"\xe9" and original[2:4] == b"\x02\x40" and
            signed[:16] == release_header(original) and signed[-4:] == struct.pack("<I", 256),
            "Invalid OTA package or stale release")
    public = openssl("pkey", "-in", p/"update.key", "-pubout")
    with tempfile.TemporaryDirectory() as tmp:
        pem, signature = Path(tmp)/"signer.pem", Path(tmp)/"signature"
        pem.write_bytes(public)
        signature.write_bytes(signed[-260:-4])
        try:
            openssl("dgst", "-sha256", "-verify", pem, "-signature", signature, data=signed[:-260])
        except subprocess.CalledProcessError as error:
            raise SystemExit("Update signature verification failed") from error
    return original


def verify():
    p = profile()
    build = p / "build"
    original = (build / "serial-only.bin").read_bytes()
    installer = (build / "wireless-installer.bin").read_bytes()
    signed = (build / "update.signed.bin").read_bytes()
    require(original == (ROOT / ".pio/build/esp12e/firmware.bin").read_bytes(), "Stale build output")
    require(installer == (ROOT / ".pio/build/installer/firmware.bin").read_bytes(), "Stale installer")
    require(verify_package(p, signed) == original, "OTA image differs")
    cert = openssl("x509", "-in", p/"cube.crt", "-outform", "DER")
    signer = openssl("pkey", "-in", p/"update.key", "-pubout", "-outform", "DER")
    require(cert in original and signer in original and signer in installer, "Device or signing identity mismatch")
    private = [(p/"storage.key").read_bytes(), (p/"recovery.txt").read_bytes().strip(),
               openssl("ec", "-in", p/"tls.key", "-outform", "DER")]
    require(all(secret in original and secret not in installer for secret in private),
            "Device key mismatch or private material in wireless installer")
    require(cert not in installer, "Unexpected device certificate in installer")
    for role in ("display", "admin"):
        credential = json.loads((p/(role+".json")).read_text())
        token = credential["token"].encode()
        digest = hashlib.sha256(token).digest()
        require(token not in original and token not in installer and digest in original and digest not in installer,
                "Token mismatch")
        require(credential["cert_sha256"] == hashlib.sha256(cert).hexdigest(), "Certificate mismatch")
    for key in [(p/"update.key").read_bytes(), openssl("pkey", "-in", p/"update.key", "-outform", "DER")]:
        require(key not in original and key not in installer, "Unexpected signing key")
    for marker in [b"pool.ntp.org", b"/legacyupdate", b"/api/v1/rescue/", b"/api/v1/ota/fs"]:
        require(marker not in original, "Unexpected upstream network feature")
    checks = (build/"SHA256SUMS").read_text() + (build/"INSTALLER.sha256").read_text()
    require({line.split("  ")[1] for line in checks.splitlines()} ==
            {"serial-only.bin", "update.signed.bin", "wireless-installer.bin"}, "Incomplete checksums")
    for line in checks.splitlines():
        checksum, name = line.split("  ")
        require(hashlib.sha256((build/name).read_bytes()).hexdigest() == checksum, "Checksum mismatch")
    print("Installer isolation, firmware, profile, checksums and signed release verified")
    print(f"Serial {len(original)} bytes, installer {len(installer)} bytes, signed {len(signed)} bytes")


if __name__ == "__main__":
    verify()
