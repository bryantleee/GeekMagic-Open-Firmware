#!/usr/bin/env python3
"""Local HTTPS controller for one cube. No cloud account or discovery."""
import argparse
from getpass import getpass
import hashlib
import hmac
import http.client
import ipaddress
import json
import os
from pathlib import Path
import re
import socket
import ssl
import struct

from identity import profile


def encrypted_records(package, key):
    """Use fresh transfer IDs even when retrying from the same workstation."""
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    cipher = AESGCM(key)
    transfer = os.urandom(8)
    header = struct.pack("<8sI8s", b"CUBEGCM2", len(package), transfer)
    yield header
    for index, start in enumerate(range(0, len(package), 1024)):
        nonce = transfer + struct.pack("<I", index)
        yield cipher.encrypt(nonce, package[start:start+1024], header)


def install():
    from verify_build import verify_package
    p = profile()
    package = (p/"build/update.signed.bin").read_bytes()
    verify_package(p, package)
    code = "".join(getpass("Both rows of the install key on the cube (32 hex digits): ").split())
    if not re.fullmatch("[a-fA-F0-9]{32}", code):
        raise ValueError("Invalid install key")
    try:
        wire = b"".join(encrypted_records(package, bytes.fromhex(code)))
    except ImportError as exc:
        raise ValueError("Wireless installation requires the Python cryptography package") from exc
    with socket.create_connection(("192.168.4.1", 8080), timeout=12) as stream:
        stream.settimeout(180)
        stream.sendall(wire)
        with stream.makefile("rb") as reply:
            if reply.readline(16) != b"OK\n":
                raise ValueError("No install acknowledgment. Check the cube before retrying.")
    print("Transfer acknowledged. Keep power on and wait for the Cube setup screen.")


def send(host, role, method, path, body=None, filename=None, port=443):
    p = profile()
    credentials = json.loads((p / (role + ".json")).read_text())
    if not re.fullmatch("[0-9a-f]{64}", credentials["token"]):
        raise ValueError("Invalid credential")
    address = str(ipaddress.IPv4Address(host))
    if isinstance(body, bytes):
        content_type = "application/octet-stream"
    else:
        body = b"" if body is None else json.dumps(body, separators=(",", ":")).encode()
        if len(body) > 768:
            raise ValueError("JSON exceeds 768 bytes")
        content_type = "application/json"
    headers = [f"{method} /api/v1/{path} HTTP/1.1", f"Host: {address}", "Connection: close",
               f"Authorization: Bearer {credentials['token']}", f"Content-Length: {len(body)}",
               f"Content-Type: {content_type}"]
    if filename:
        if not re.fullmatch(r"[a-zA-Z0-9_-]{1,24}\.gif", filename):
            raise ValueError("Use a short alphanumeric GIF name ending in .gif")
        headers.append("X-Filename: " + filename)

    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.minimum_version = ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_verify_locations(cafile=str(p / "cube.crt"))
    with socket.create_connection((address, port), timeout=12) as raw:
        with ctx.wrap_socket(raw, server_hostname=credentials["name"]) as tls:
            actual = hashlib.sha256(tls.getpeercert(binary_form=True)).hexdigest()
            if not hmac.compare_digest(actual, credentials["cert_sha256"]):
                raise ssl.SSLError("Unexpected device certificate")
            tls.settimeout(60)
            tls.sendall(("\r\n".join(headers) + "\r\n\r\n").encode("ascii"))
            # Bound individual TLS records to fit the microcontroller's buffers.
            for i in range(0, len(body), 1024):
                tls.sendall(body[i:i+1024])
            response = http.client.HTTPResponse(tls)
            response.begin()
            if response.status not in (200, 202):
                raise ValueError(f"Cube returned HTTP {response.status}")
            result = json.loads(response.read(4096))
            if result.get("status") not in ("ok", "playing", "queued", "stopped"):
                raise ValueError("Cube reported an error")
            return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default=os.environ.get("CUBE_HOST"))
    commands = parser.add_subparsers(required=True, dest="action")
    for action in ("state", "list", "stop", "clock", "setup", "reboot", "update", "health", "install"):
        commands.add_parser(action)
    commands.add_parser("initialize-media").add_argument("--erase-media", action="store_true", required=True)
    wifi = commands.add_parser("pair")
    wifi.add_argument("--ntp", help="Optional private IPv4 address for a local time server")
    wifi.add_argument("--offset", type=int, default=0, help="UTC offset in minutes")
    text = commands.add_parser("text")
    text.add_argument("text")
    text.add_argument("--color", default="#ffffff")
    text.add_argument("--size", type=int, default=2)
    for action in ["play", "delete"]:
        media = commands.add_parser(action)
        media.add_argument("name")
        if action == "play":
            media.add_argument("--resume", action="store_true", help="Remember this file across power cycles on local.4+")
    for action in ["upload", "screen"]:
        commands.add_parser(action).add_argument("file", type=Path)
    for action in ["brightness", "rotation"]:
        commands.add_parser(action).add_argument("value", type=int)
    args = parser.parse_args()
    if args.action == "install":
        return install()
    if args.action == "pair":
        args.host = args.host or "192.168.4.1"
    if not args.host:
        parser.error("Set --host or CUBE_HOST to the cube's displayed IPv4 address")
    plan = {"state": ("GET", "display/state"), "list": ("GET", "gif"),
            "health": ("GET", "health"),
            "stop": ("POST", "gif/stop"), "play": ("POST", "gif/play"),
            "upload": ("PUT", "gif"), "delete": ("DELETE", "gif"),
            "setup": ("POST", "setup"), "reboot": ("POST", "reboot"),
            "update": ("POST", "ota/fw"), "pair": ("POST", "wifi/connect"),
            "initialize-media": ("POST", "storage/initialize")}
    method, path = plan.get(args.action, ("POST", "display/" + args.action))
    admin = args.action in {"setup", "pair", "update", "upload", "delete", "initialize-media", "reboot", "health"}
    body = None
    filename = None
    if args.action == "pair":
        body = {"ssid": input("IoT Wi-Fi name: "), "password": getpass("IoT Wi-Fi password: "),
                "offset": args.offset}
        if args.ntp:
            body["ntp"] = str(ipaddress.IPv4Address(args.ntp))
    elif args.action == "text":
        body = {"text": args.text, "size": args.size, "color": args.color}
    elif args.action == "screen":
        body = json.loads(args.file.read_text())
    elif args.action in ("play", "delete"):
        body = {"name": args.name}
        if args.action == "play" and args.resume:
            body["resume"] = True
    elif args.action in ("brightness", "rotation"):
        body = {"percent" if args.action == "brightness" else "rotation": args.value}
    elif args.action == "upload":
        filename = args.file.name
        if not 14 <= args.file.stat().st_size <= 512*1024:
            parser.error("GIF must be 14 bytes to 512 KiB")
        body = args.file.read_bytes()
    elif args.action == "update":
        from verify_build import verify_package
        body = (profile() / "build" / "update.signed.bin").read_bytes()
        verify_package(profile(), body)
    elif args.action == "initialize-media":
        body = {"confirm": "ERASE MEDIA"}
    print(json.dumps(send(args.host, "admin" if admin else "display", method, path, body, filename), indent=2))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, http.client.HTTPException) as error:
        raise SystemExit(str(error)) from None
