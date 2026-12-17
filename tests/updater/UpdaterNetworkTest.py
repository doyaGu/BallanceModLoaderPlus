"""Exercise WinHTTP against a local server without changing system TLS trust."""
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest


PROBE = sys.argv.pop(1)
PAYLOAD = b"0123456789abcdef" * 9000


class UpdaterNetworkTest(unittest.TestCase):
    def request(self, mode, destination=None):
        stop = threading.Event()
        accepted = threading.Event()
        chunks = []
        with socket.create_server(("127.0.0.1", 0)) as server:
            server.settimeout(5)

            def serve():
                try:
                    with server.accept()[0] as client:
                        client.settimeout(4)
                        if not client.recv(4096):
                            return
                        accepted.set()
                        if mode == "tls":
                            stop.wait(6)
                            return
                        code = b"404 Not Found" if mode == "missing" else b"200 OK"
                        client.sendall(b"HTTP/1.1 " + code + b"\r\nConnection: close\r\nContent-Length: "
                                       + str(len(PAYLOAD)).encode() + b"\r\n\r\n")
                        if mode == "slow":
                            while not stop.wait(0.08):
                                client.sendall(b"x" * 8192)
                                chunks.append(1)
                        else:
                            client.sendall(PAYLOAD)
                except (ConnectionError, TimeoutError):
                    pass

            thread = threading.Thread(target=serve, daemon=True)
            thread.start()
            try:
                scheme = "https" if mode == "tls" else "http"
                command = [PROBE, f"{scheme}://127.0.0.1:{server.getsockname()[1]}/update"]
                if destination:
                    command.append(destination)
                start = time.monotonic()
                result = subprocess.run(command, capture_output=True, timeout=5)
                elapsed = time.monotonic() - start
                self.assertTrue(accepted.is_set(), result.stderr)
                if mode in ("tls", "slow"):
                    self.assertEqual(result.returncode, 1, result.stderr)
                    self.assertIn(b"total deadline", result.stderr)
                    self.assertLess(elapsed, 5)
                    if mode == "slow":
                        self.assertGreater(len(chunks), 1)
                return result
            finally:
                stop.set()
                thread.join(6)

    def test_metadata(self):
        self.request("slow")
        result = self.request("ok")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, PAYLOAD)

    def test_file(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "update.zip"
            path.write_bytes(b"existing")
            for mode in ("tls", "slow", "missing"):
                with self.subTest(mode=mode):
                    result = self.request(mode, path)
                    self.assertEqual(result.returncode, 1)
                    if mode == "missing":
                        self.assertIn(b"status 404", result.stderr)
                    self.assertEqual(path.read_bytes(), b"existing")
                    self.assertEqual(list(path.parent.iterdir()), [path])
            result = self.request("ok", path)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(path.read_bytes(), PAYLOAD)
            self.assertEqual(list(path.parent.iterdir()), [path])


if __name__ == "__main__":
    unittest.main()
