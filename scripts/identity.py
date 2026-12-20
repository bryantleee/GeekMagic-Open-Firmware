"""Generate a local per-device profile. Never upload the profile or any builds."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import secrets
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DEFAULT = Path.home() / ".config" / "geekmagic-cube" / "hello-01"


def profile():
    p = Path(os.environ.get("CUBE_PROFILE", DEFAULT)).expanduser().resolve()
    if os.environ.get("CI") or os.environ.get("GITHUB_ACTIONS"):
        runner = os.environ.get("RUNNER_TEMP")
        if not runner or p != (Path(runner).resolve() / "ci-cube"):
            raise SystemExit("CI requires a disposable CUBE_PROFILE at RUNNER_TEMP/ci-cube")
    if p.is_relative_to(ROOT):
        raise SystemExit("CUBE_PROFILE must be outside the source checkout")
    return p


def openssl(*args, data=None):
    return subprocess.run(["openssl", *args], input=data, capture_output=True, check=True).stdout


def init(p):
    p.mkdir(mode=0o700, exist_ok=False, parents=True)
    name = "cube-" + secrets.token_hex(5) + ".local"
    (p / "storage.key").write_bytes(secrets.token_bytes(32))
    tls = p / "tls.key"
    openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", tls)
    openssl("req", "-new", "-x509", "-sha256", "-key", tls, "-days", "3650",
            "-subj", "/CN=" + name, "-addext", "subjectAltName=DNS:" + name,
            "-addext", "basicConstraints=critical,CA:FALSE",
            "-addext", "extendedKeyUsage=serverAuth", "-out", p / "cube.crt")
    openssl("genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048",
            "-out", p / "update.key")
    for role in ["admin", "display"]:
        (p / (role + ".json")).write_text(json.dumps({
            "name": name, "token": secrets.token_hex(32),
            "cert_sha256": hashlib.sha256(openssl("x509", "-in", p / "cube.crt", "-outform", "DER")).hexdigest()
        }, indent=2) + "\n")
    print("Created private profile at", p)


def header(p, out):
    if p.stat().st_mode & 0o077:
        raise SystemExit("Make the profile directory owner-only")
    data = {k: json.loads((p / (k + ".json")).read_text()) for k in ("admin", "display")}
    cert = openssl("x509", "-in", p / "cube.crt", "-outform", "DER")
    if any(a["cert_sha256"] != hashlib.sha256(cert).hexdigest() or len(a["token"]) != 64
           for a in data.values()) or data["admin"]["token"] == data["display"]["token"]:
        raise SystemExit("Inconsistent device credentials")
    pub = openssl("x509", "-in", p / "cube.crt", "-pubkey", "-noout")
    if pub != openssl("pkey", "-in", p / "tls.key", "-pubout"):
        raise SystemExit("Certificate and key differ")
    arrays = {
        "SETTINGS_KEY": (p / "storage.key").read_bytes(),
        "TLS_CERT": cert,
        "TLS_KEY": openssl("ec", "-in", p / "tls.key", "-outform", "DER"),
        "SIGNER": openssl("pkey", "-in", p / "update.key", "-pubout", "-outform", "DER"),
    }
    if len(arrays["SETTINGS_KEY"]) != 32:
        raise SystemExit("Invalid settings key")
    for role, item in data.items():
        arrays[role.upper() + "_HASH"] = hashlib.sha256(item["token"].encode("ascii")).digest()
    body = "#pragma once\n#include <Arduino.h>\nnamespace identity {\n"
    for name, blob in arrays.items():
        body += "static const uint8_t " + name + "[] PROGMEM = {" + ",".join(map(str, blob)) + "};\n"
    body += "}\n"
    out.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    if not out.exists() or out.read_text() != body:
        out.write_text(body)
        out.chmod(0o600)


def package(p, image):
    import struct
    import gzip
    payload = image.read_bytes()
    if not 4096 < len(payload) < 0x100000 or payload[0] != 0xe9:
        raise SystemExit("Unexpected ESP8266 image")
    sig = openssl("dgst", "-sha256", "-sign", p / "update.key", data=payload)
    if len(sig) != 256:
        raise SystemExit("Wrong signing key type")
    with tempfile.TemporaryDirectory() as tmp:
        pub, signature = Path(tmp) / "pub.pem", Path(tmp) / "sig"
        pub.write_bytes(openssl("pkey", "-in", p / "update.key", "-pubout"))
        signature.write_bytes(sig)
        openssl("dgst", "-sha256", "-verify", pub, "-signature", signature, data=payload)
    # ESP8266 Arduino Core's standard OTA signature trailer.
    outputs = {"first-install.bin": payload,
               "first-install.bin.gz": gzip.compress(payload, compresslevel=9, mtime=0),
               "update.signed.bin": payload + sig + struct.pack("<I", len(sig))}
    target = p / "build"
    target.mkdir(mode=0o700, exist_ok=True)
    hashes = []
    for name, content in outputs.items():
        (target / name).write_bytes(content)
        hashes.append(hashlib.sha256(content).hexdigest() + "  " + name)
    (target / "SHA256SUMS").write_text("\n".join(hashes) + "\n")
    print("Private images and checksums in", target)


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["init", "header", "package"])
    parser.add_argument("path", nargs="?", type=Path)
    args = parser.parse_args()
    if args.action == "init":
        init(profile())
    elif args.path is None:
        parser.error("Missing output header or input image")
    elif args.action == "header":
        header(profile(), args.path)
    else:
        package(profile(), args.path)
