#!/usr/bin/env python3
"""A fictitious GitHub release served on 127.0.0.1 for the manual updater test. It publishes nothing."""
import argparse
import hashlib
import json
import os
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

# Seconds the package download takes, so the progress bar and Cancel can be used.
SCENARIOS = {
    "success": 15,
    "no-release": 0,
    "up-to-date": 0,
    "server-error": 0,
    "bad-checksum": 8,
    "interrupted": 8,
    "cancel": 60,
    "rollback": 8,
}
CHUNKS = 100


def make_server(package, version, scenario, seconds=None):
    package = Path(package)
    data = package.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if scenario == "bad-checksum":
        digest = "0" * 64
    checksum = f"{digest}  {package.name}\n".encode()
    pace = SCENARIOS[scenario] if seconds is None else seconds

    class Handler(BaseHTTPRequestHandler):
        timeout = 30

        def reply(self, status, body=b"", content_type="application/octet-stream"):
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)

        def release(self):
            base = f"http://127.0.0.1:{self.server.server_address[1]}"
            assets = [{"name": name, "browser_download_url": f"{base}/download/{name}", "size": size}
                      for name, size in ((package.name, len(data)), (package.name + ".sha256", len(checksum)))]
            return json.dumps({"tag_name": "v" + version, "draft": False, "prerelease": False,
                               "html_url": base + "/notes", "assets": assets}).encode()

        def send_package(self):
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Connection", "close")
            self.end_headers()
            end = len(data) // 2 if scenario == "interrupted" else len(data)
            step = max(1, len(data) // CHUNKS)
            for start in range(0, end, step):
                self.wfile.write(data[start:min(start + step, end)])
                time.sleep(pace / CHUNKS)

        def do_GET(self):
            try:
                if self.path == "/releases/latest":
                    if scenario == "no-release":
                        self.reply(404)
                    elif scenario == "server-error":
                        self.reply(500)
                    else:
                        self.reply(200, self.release(), "application/json")
                elif self.path == f"/download/{package.name}":
                    self.send_package()
                elif self.path == f"/download/{package.name}.sha256":
                    self.reply(200, checksum, "text/plain")
                elif self.path == "/notes":
                    page = ("<!doctype html><meta charset=utf-8><title>Fictitious release notes</title>"
                            f"<h1>Stonekeep Recompiled {version} (test)</h1>"
                            "<p>Fictitious release notes for the manual updater test. Nothing was published.</p>")
                    self.reply(200, page.encode(), "text/html; charset=utf-8")
                else:
                    self.reply(404)
            except OSError:
                self.log_message("connection closed before the answer was complete")

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.daemon_threads = True
    return server


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--scenario", choices=sorted(SCENARIOS), required=True)
    parser.add_argument("--port-file", required=True)
    parser.add_argument("--minutes", type=float, default=45)
    parser.add_argument("--seconds", type=float)
    args = parser.parse_args()
    server = make_server(args.package, args.version, args.scenario, args.seconds)
    watchdog = threading.Timer(args.minutes * 60, os._exit, (1,))
    watchdog.daemon = True
    watchdog.start()
    partial = Path(args.port_file + ".partial")
    partial.write_text(str(server.server_address[1]), encoding="ascii")
    os.replace(partial, args.port_file)
    server.serve_forever()


if __name__ == "__main__":
    main()
