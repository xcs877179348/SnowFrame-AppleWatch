#!/usr/bin/env python3
"""Local HTTP server for the SnowFrame Apple Watch & iPhone WASM preview."""

import http.server
import mimetypes
import os
import socket
import webbrowser
from pathlib import Path

PORT = 8088
ROOT = Path(__file__).resolve().parent


class WasmHandler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=str(ROOT), **kwargs)

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


def get_lan_ip() -> str:
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("8.8.8.8", 80))
            return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"


def main():
    mimetypes.add_type("application/wasm", ".wasm")
    mimetypes.add_type("application/octet-stream", ".bin")
    lan_ip = get_lan_ip()
    url_local = f"http://127.0.0.1:{PORT}/"
    url_lan = f"http://{lan_ip}:{PORT}/"

    print("=" * 60)
    print("SnowFrame · Apple Watch & iPhone 本地预览已启动")
    print(f"  本机浏览器打开: {url_local}")
    print(f"  手机局域网访问: {url_lan}  (同一 Wi-Fi 下可用 Safari 体验)")
    print("  按 Ctrl+C 停止服务")
    print("=" * 60)

    webbrowser.open(url_local)
    server = http.server.ThreadingHTTPServer(("0.0.0.0", PORT), WasmHandler)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n预览服务已停止。")
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
