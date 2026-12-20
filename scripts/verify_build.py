"""Offline packaging checks. Only inspect the device files in the local profile."""
import gzip
import hashlib
import json
import struct
import tempfile
from pathlib import Path

from identity import ROOT, openssl, profile


def require(result, message):
    if not result:
        raise SystemExit(message)


def verify():
    p = profile()
    build = p / "build"
    original = (build / "first-install.bin").read_bytes()
    zipped = (build / "first-install.bin.gz").read_bytes()
    signed = (build / "update.signed.bin").read_bytes()
    require(original == (ROOT / ".pio/build/esp12e/firmware.bin").read_bytes(), "Stale build output")
    require(gzip.decompress(zipped) == original, "Compressed copy differs")
    require(signed[:-260] == original and signed[-4:] == struct.pack("<I", 256), "Invalid OTA package")
    public = openssl("pkey", "-in", p/"update.key", "-pubout")
    with tempfile.TemporaryDirectory() as tmp:
        pem, signature = Path(tmp)/"signer.pem", Path(tmp)/"signature"
        pem.write_bytes(public)
        signature.write_bytes(signed[-260:-4])
        openssl("dgst", "-sha256", "-verify", pem, "-signature", signature, data=original)
    cert = openssl("x509", "-in", p/"cube.crt", "-outform", "DER")
    signer = openssl("pkey", "-in", p/"update.key", "-pubout", "-outform", "DER")
    require(cert in original and signer in original, "Device or signing identity mismatch")
    require((p/"storage.key").read_bytes() in original, "Settings key mismatch")
    for role in ("display", "admin"):
        credential = json.loads((p/(role+".json")).read_text())
        token = credential["token"].encode()
        require(token not in original and hashlib.sha256(token).digest() in original, "Token mismatch")
        require(credential["cert_sha256"] == hashlib.sha256(cert).hexdigest(), "Certificate mismatch")
    require((p/"update.key").read_bytes() not in original, "Unexpected signing key")
    for marker in [b"pool.ntp.org", b"/legacyupdate", b"/api/v1/rescue/", b"/api/v1/ota/fs"]:
        require(marker not in original, "Unexpected upstream network feature")
    for line in (build/"SHA256SUMS").read_text().splitlines():
        checksum, name = line.split("  ")
        require(hashlib.sha256((build/name).read_bytes()).hexdigest() == checksum, "Checksum mismatch")
    print("Firmware, gzip, profile, checksums and OTA signature verified")
    print(f"Plain {len(original)} bytes, compressed {len(zipped)} bytes, signed {len(signed)} bytes")


if __name__ == "__main__":
    verify()
