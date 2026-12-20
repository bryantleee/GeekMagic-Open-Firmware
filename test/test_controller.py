"""Loopback tests with a throwaway profile. No cube or real device keys."""
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from unittest import TestCase, main
from unittest.mock import patch
import subprocess
import json
import os
import ssl
import struct
import sys
import tempfile
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import cube
import identity
import verify_build


class Sink(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        self.server.seen.append((self.path, self.headers["Authorization"],
                                 self.rfile.read(int(self.headers["Content-Length"]))))
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(b'{"status":"ok"}')


class ControllerTests(TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.p = Path(tmp.name) / "ci-cube"
        change = patch.dict(os.environ, CUBE_PROFILE=str(self.p), RUNNER_TEMP=tmp.name)
        change.start()
        self.addCleanup(change.stop)
        identity.init(self.p)

    def server(self):
        srv = HTTPServer(("127.0.0.1", 0), Sink)
        srv.seen = []
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(self.p/"cube.crt", self.p/"tls.key")
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
        self.addCleanup(srv.server_close)
        thread = threading.Thread(target=srv.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(thread.join)
        self.addCleanup(srv.shutdown)
        return srv

    def test_ci_requires_disposable_identity(self):
        with patch.dict(os.environ, CI="true", CUBE_PROFILE=str(self.p.parent/"other")):
            with self.assertRaises(SystemExit):
                identity.profile()

    def test_https(self):
        srv = self.server()
        data = {"text": "READY"}
        reply = cube.send("127.0.0.1", "display", "POST", "display/text", data,
                          port=srv.server_port)
        self.assertEqual(reply["status"], "ok")
        path, auth, body = srv.seen[0]
        self.assertEqual(path, "/api/v1/display/text")
        self.assertEqual(json.loads(body), data)
        display = json.loads((self.p / "display.json").read_text())
        self.assertTrue(auth == "Bearer " + display["token"])
        self.assertTrue(display["token"] != json.loads((self.p/"admin.json").read_text())["token"])
        display["cert_sha256"] = "0" * 64
        (self.p / "display.json").write_text(json.dumps(display))
        with self.assertRaises(ssl.SSLError):
            cube.send("127.0.0.1", "display", "POST", "display/text", data,
                      port=srv.server_port)
        self.assertEqual(len(srv.seen), 1)

    def test_identity_and_package(self):
        identity.header(self.p, self.p/"test.h")
        header = (self.p/"test.h").read_text()
        for role in ("admin", "display"):
            self.assertNotIn(json.loads((self.p/(role+".json")).read_text())["token"], header)
        identity.header(self.p, self.p/"installer.h", "installer")
        self.assertIn("SIGNER", (self.p/"installer.h").read_text())
        for name in ("TLS_", "SETTINGS_KEY", "RECOVERY", "ADMIN_HASH", "DISPLAY_HASH"):
            self.assertNotIn(name, (self.p/"installer.h").read_text())
        payload = b"\xe9\x03\x02\x40" + os.urandom(8192)
        (self.p / "image.bin").write_bytes(payload)
        with self.assertRaises(SystemExit):
            identity.package(self.p, self.p / "image.bin")
        payload += f"2.0.0-local.{identity.release_number()}\0".encode()
        (self.p / "image.bin").write_bytes(payload)
        identity.package(self.p, self.p / "image.bin")
        build = self.p / "build"
        self.assertEqual(payload, (build / "serial-only.bin").read_bytes())
        signed = (build / "update.signed.bin").read_bytes()
        self.assertEqual(struct.unpack("<I", signed[-4:])[0], 256)
        self.assertEqual(verify_build.verify_package(self.p, signed), payload)
        with self.assertRaises(SystemExit):
            verify_build.verify_package(self.p, signed[16:])
        with self.assertRaises(SystemExit):
            verify_build.verify_package(self.p, signed[:-1])
        with self.assertRaisesRegex(SystemExit, "signature"):
            verify_build.verify_package(self.p, signed[:30]+bytes([signed[30]^1])+signed[31:])
        (self.p / "sig").write_bytes(signed[-260:-4])
        (self.p / "pub").write_bytes(identity.openssl("pkey", "-in", self.p / "update.key", "-pubout"))
        identity.openssl("dgst", "-sha256", "-verify", self.p/"pub", "-signature", self.p/"sig", data=signed[:-260])
        altered = bytearray(signed[:-260])
        altered[8] ^= 1
        with self.assertRaises(subprocess.CalledProcessError):
            identity.openssl("dgst", "-sha256", "-verify", self.p/"pub", "-signature", self.p/"sig", data=altered)

    def test_encrypted_installer(self):
        from cryptography.hazmat.primitives.ciphers.aead import AESGCM
        from cryptography.exceptions import InvalidTag
        payload, key = os.urandom(6207), os.urandom(16)
        header, *blocks = cube.encrypted_records(payload, key)
        magic, length, transfer = struct.unpack("<8sI8s", header)
        self.assertEqual((magic, length), (b"CUBEGCM2", len(payload)))
        self.assertNotEqual(header, next(cube.encrypted_records(payload, key)))
        cipher = AESGCM(key)
        self.assertEqual(b"".join(cipher.decrypt(transfer+struct.pack("<I", i), b, header)
                                  for i, b in enumerate(blocks)), payload)
        with self.assertRaises(InvalidTag):
            cipher.decrypt(transfer + bytes(4), blocks[1], header)
        with self.assertRaises(InvalidTag):
            cipher.decrypt(transfer + bytes(4), blocks[0], header + b"x")
        if os.environ.get("CUBE_TEST_READER"):
            wire = key + header + b"".join(blocks)
            for input_data in (wire, wire[:-1], wire[:-1] + bytes([wire[-1]^1]),
                               bytes(16)+wire[16:], wire[:36]+wire[1076:2116]+wire[36:1076]+wire[2116:]):
                result = subprocess.run([os.environ["CUBE_TEST_READER"]], input=input_data, capture_output=True)
                self.assertEqual(result.returncode == 0, input_data == wire)
                if input_data == wire:
                    self.assertEqual(result.stdout, payload)


if __name__ == "__main__":
    main()
