"""Generate a local per-device profile. Never upload the profile or any builds."""
import argparse
import hashlib
import json
import os
import re
import struct
from pathlib import Path
import secrets
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DEFAULT = Path.home() / ".config" / "geekmagic-cube" / "hello-01"
PREFIX = struct.Struct("<8sII")


def release_number():
    return int(re.search(r"^#define CUBE_RELEASE (\d+)$",
                         (ROOT/"include/cube/Safety.h").read_text(), re.M)[1])


def release_header(payload):
    return PREFIX.pack(b"CUBE4M02", release_number(), len(payload))


def recovery(p, create=False):
    path = p / "recovery.txt"
    if create:
        with path.open("x") as out:
            out.write(secrets.token_hex(16) + "\n")
        path.chmod(0o600)
    if not path.exists():
        raise SystemExit("Restore recovery.txt or use identity.py add-recovery for a local.1 profile")
    password = path.read_text().strip()
    if path.stat().st_mode & 0o077 or not re.fullmatch("[0-9a-f]{32}", password):
        raise SystemExit("Invalid or shared recovery.txt")
    return password.encode()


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
    recovery(p, create=True)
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


def header(p, out, target="esp12e"):
    if p.stat().st_mode & 0o077:
        raise SystemExit("Make the profile directory owner-only")
    signer = openssl("pkey", "-in", p / "update.key", "-pubout", "-outform", "DER")
    if target == "installer":
        write_header(out, {"SIGNER": signer})
        return
    data = {k: json.loads((p / (k + ".json")).read_text()) for k in ("admin", "display")}
    cert = openssl("x509", "-in", p / "cube.crt", "-outform", "DER")
    if any(a["cert_sha256"] != hashlib.sha256(cert).hexdigest() or len(a["token"]) != 64
           for a in data.values()) or data["admin"]["token"] == data["display"]["token"]:
        raise SystemExit("Inconsistent device credentials")
    pub = openssl("x509", "-in", p / "cube.crt", "-pubkey", "-noout")
    if pub != openssl("pkey", "-in", p / "tls.key", "-pubout"):
        raise SystemExit("Certificate and key differ")
    hostname = data["display"]["name"]
    if not re.fullmatch(r"cube-[0-9a-f]{10}\.local", hostname) or hostname != data["admin"]["name"]:
        raise SystemExit("Inconsistent local name")
    arrays = {
        "LOCAL_NAME": hostname.removesuffix(".local").encode("ascii") + b"\0",
        "SETTINGS_KEY": (p / "storage.key").read_bytes(),
        "TLS_CERT": cert,
        "TLS_KEY": openssl("ec", "-in", p / "tls.key", "-outform", "DER"),
        "SIGNER": signer,
        "RECOVERY": recovery(p) + b"\0",
    }
    if len(arrays["SETTINGS_KEY"]) != 32:
        raise SystemExit("Invalid settings key")
    for role, item in data.items():
        arrays[role.upper() + "_HASH"] = hashlib.sha256(item["token"].encode("ascii")).digest()
    write_header(out, arrays)


def write_header(out, arrays):
    body = "#pragma once\n#include <Arduino.h>\nnamespace identity {\n"
    for name, blob in arrays.items():
        body += "static const uint8_t " + name + "[] PROGMEM = {" + ",".join(map(str, blob)) + "};\n"
    body += "}\n"
    out.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    if not out.exists() or out.read_text() != body:
        out.write_text(body)
        out.chmod(0o600)


def package(p, image, target="esp12e"):
    payload = image.read_bytes()
    if not 4096 < len(payload) <= 0x100000 - 276 or payload[0] != 0xe9 or payload[2:4] != b"\x02\x40":
        raise SystemExit("Unexpected ESP8266 image")
    if target == "installer":
        publish(p, {"wireless-installer.bin": payload}, "INSTALLER.sha256")
        return
    if f"2.0.0-local.{release_number()}\0".encode() not in payload:
        raise SystemExit("Application version differs from the release being signed")
    signed_payload = release_header(payload) + payload
    sig = openssl("dgst", "-sha256", "-sign", p / "update.key", data=signed_payload)
    if len(sig) != 256:
        raise SystemExit("Wrong signing key type")
    with tempfile.TemporaryDirectory() as tmp:
        pub, signature = Path(tmp) / "pub.pem", Path(tmp) / "sig"
        pub.write_bytes(openssl("pkey", "-in", p / "update.key", "-pubout"))
        signature.write_bytes(sig)
        openssl("dgst", "-sha256", "-verify", pub, "-signature", signature, data=signed_payload)
    publish(p, {"serial-only.bin": payload,
                "update.signed.bin": signed_payload + sig + struct.pack("<I", len(sig))}, "SHA256SUMS")


def publish(p, outputs, manifest):
    target = p / "build"
    target.mkdir(mode=0o700, exist_ok=True)
    hashes = []
    for name, content in outputs.items():
        (target / name).write_bytes(content)
        hashes.append(hashlib.sha256(content).hexdigest() + "  " + name)
    (target / manifest).write_text("\n".join(hashes) + "\n")
    print("Private images and checksums in", target)


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=["esp12e", "installer"], default="esp12e")
    parser.add_argument("action", choices=["init", "add-recovery", "header", "package"])
    parser.add_argument("path", nargs="?", type=Path)
    args = parser.parse_args()
    if args.action == "init":
        init(profile())
    elif args.action == "add-recovery":
        recovery(profile(), create=True)
    elif args.path is None:
        parser.error("Missing output header or input image")
    elif args.action == "header":
        header(profile(), args.path, args.target)
    else:
        package(profile(), args.path, args.target)
