import json
import os
import re
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from shutil import copyfileobj
from subprocess import check_output
from urllib.parse import parse_qs, urlsplit


WEB = Path(__file__).resolve().parent
TH18 = WEB.parent.parent
BUILD = (TH18 / "build/web").resolve()
COMMON_GIT = Path(check_output([
    "git", "-C", str(TH18), "rev-parse", "--path-format=absolute", "--git-common-dir"
], encoding="utf-8").strip())
GAME = (COMMON_GIT.parent / "toolchains/game18").resolve()
HOST = "127.0.0.1"
PORT = 8180

GAME_FILES = ("th18.dat",)
GDI_FONT = "fonts/th18-gdi.bin"
FREETYPE_FILES = ("fonts/msgothic.ttc", "fonts/gdi-settings.dat")
OGG_FILES = tuple(f"bgm-ogg/th18_{n:02}.ogg" for n in (1, *range(3, 19))) + ("bgm-ogg/th128_08.ogg",)
MUSIC_FILES = {"ogg": OGG_FILES, "none": (), "dat": ("thbgm.dat",)}
OPTIONAL_FONTS = ("fonts/msmincho.ttc", "fonts/meiryo.ttc")
ROUTES = {
    "/": (WEB, "index.html"),
    "/game.css": (WEB, "game.css"),
    "/game.mjs": (WEB, "game.mjs"),
    "/practice.mjs": (WEB, "practice.mjs"),
    "/practice-catalog.json": (WEB, "practice-catalog.json"),
    "/launcher.mjs": (WEB, "launcher.mjs"),
    "/local-replay.mjs": (WEB, "local-replay.mjs"),
    "/directory-keyboard.mjs": (WEB, "directory-keyboard.mjs"),
    "/direct-input-bridge.mjs": (WEB, "direct-input-bridge.mjs"),
    "/runtime/th18.mjs": (BUILD, "th18.mjs"),
    "/runtime/th18.wasm": (BUILD, "th18.wasm"),
    **{f"/game/{name}": (GAME, name) for name in GAME_FILES + (GDI_FONT,) + FREETYPE_FILES + OPTIONAL_FONTS + OGG_FILES + MUSIC_FILES["dat"]},
}
MIME = {
    ".html": "text/html; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8",
    ".json": "application/json; charset=utf-8",
    ".wasm": "application/wasm",
    ".ogg": "audio/ogg",
    ".ttc": "font/collection",
}


class GameHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.serve()

    def do_HEAD(self):
        self.serve()

    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def send_content(self, content_type, length, content_range=None):
        self.send_response(206 if content_range else 200)
        if content_range:
            self.send_header("Content-Range", content_range)
            self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(length))
        self.end_headers()

    def serve(self):
        if self.headers.get("Host") != f"{HOST}:{PORT}":
            self.send_error(403)
            return

        url = urlsplit(self.path)
        route = url.path
        if route == "/game-files.json":
            fonts = ([GDI_FONT] if (GAME / GDI_FONT).is_file() else
                     [*FREETYPE_FILES, *(name for name in OPTIONAL_FONTS if (GAME / name).is_file())])
            mode = parse_qs(url.query).get("music", ["dat"])[0]
            if mode not in MUSIC_FILES:
                self.send_error(400, "Unknown music mode")
                return
            body = json.dumps([*GAME_FILES, *fonts, *MUSIC_FILES[mode]]).encode("utf-8")
            self.send_content("application/json", len(body))
            if self.command == "GET":
                self.wfile.write(body)
            return

        if route not in ROUTES:
            self.send_error(404)
            return
        root, name = ROUTES[route]
        path = (root / name).resolve()
        if not path.is_relative_to(root) or not path.is_file():
            self.send_error(404)
            return
        with path.open("rb") as source:
            total = os.fstat(source.fileno()).st_size
            if name == "thbgm.dat" and "Range" in self.headers:
                match = re.fullmatch(r"bytes=(\d+)-(\d*)", self.headers["Range"])
                if match:
                    start = int(match[1])
                    end = min(int(match[2]) if match[2] else total - 1, total - 1)
                    if start > end:
                        self.send_response(416)
                        self.send_header("Content-Range", f"bytes */{total}")
                        self.end_headers()
                        return
                    remaining = end - start + 1
                    self.send_content("application/octet-stream", remaining, f"bytes {start}-{end}/{total}")
                    if self.command == "GET":
                        source.seek(start)
                        while remaining:
                            chunk = source.read(min(1024 * 1024, remaining))
                            self.wfile.write(chunk)
                            remaining -= len(chunk)
                    return
            self.send_content(MIME.get(path.suffix, "application/octet-stream"), total)
            if self.command == "GET":
                try:
                    copyfileobj(source, self.wfile, length=1024 * 1024)
                except (BrokenPipeError, ConnectionResetError):
                    pass  # The browser closed the page while an archive was transferring.


if __name__ == "__main__":
    with ThreadingHTTPServer((HOST, PORT), GameHandler) as server:
        print(f"http://{HOST}:{PORT}/", flush=True)
        server.serve_forever()
