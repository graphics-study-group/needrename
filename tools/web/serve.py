#!/usr/bin/env python3
"""Serve a browser build bundle over HTTP.

A page loads its ``.wasm`` and ``.data`` siblings with ``fetch()``, so a bundle has
to be served from an HTTP origin; opening the ``.html`` as a ``file://`` URL does
not work. This server has no dependencies outside the Python 3 standard library
and serves the directory it lives in, which keeps the installed bundle relocatable.

Examples:
    serve.py                                   serve on http://127.0.0.1:8098/
    serve.py --port 9000
    serve.py physics_rigid_body_example.html   open that page once the port is up
    serve.py --no-open                         start the server only
"""

from __future__ import annotations

import argparse
import functools
import http.server
import sys
import webbrowser
from pathlib import Path

BUNDLE_ROOT = Path(__file__).resolve().parent

# The browser orders these by extension; the standard library's table is missing
# or wrong for the wasm/data pair a WebGPU page streams.
MIME_TYPES = {
    ".css": "text/css; charset=utf-8",
    ".data": "application/octet-stream",
    ".html": "text/html; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".json": "application/json",
    ".mjs": "text/javascript; charset=utf-8",
    ".mem": "application/octet-stream",
    ".png": "image/png",
    ".svg": "image/svg+xml",
    ".wasm": "application/wasm",
}


class BundleHandler(http.server.SimpleHTTPRequestHandler):
    """Static file handler with the headers and types a WebGPU page needs."""

    def guess_type(self, path: str) -> str:
        suffix = Path(path).suffix.lower()
        if suffix in MIME_TYPES:
            return MIME_TYPES[suffix]
        return super().guess_type(path)

    def end_headers(self) -> None:
        # A development server: never cache a page whose wasm changed underneath it.
        self.send_header("Cache-Control", "no-store")
        # Emscripten's pthread builds need a cross-origin isolated context.
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        super().end_headers()

    def log_message(self, format: str, *args: object) -> None:
        sys.stderr.write("%s %s\n" % (self.address_string(), format % args))


def _url(host: str, port: int, path: str = "") -> str:
    if ":" in host:
        host = f"[{host}]"
    return f"http://{host}:{port}/{path}"


def _pages(root: Path) -> list[str]:
    return sorted(path.name for path in root.glob("*.html") if path.is_file())


def _parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Serve the browser build bundle in this directory.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="The pages accept ?frames=N, ?warmup=N, ?cam=N and ?joints=1; see README.txt.",
    )
    parser.add_argument(
        "page",
        nargs="?",
        help="page to open after the server starts (default: the directory listing)",
    )
    parser.add_argument("-p", "--port", type=int, default=8098, help="TCP port (default: 8098)")
    parser.add_argument(
        "--host", default="127.0.0.1", help="bind address (default: 127.0.0.1)"
    )
    parser.add_argument(
        "-d",
        "--directory",
        type=Path,
        default=BUNDLE_ROOT,
        help="directory to serve (default: the directory containing this script)",
    )
    parser.add_argument(
        "--no-open", action="store_true", help="do not launch the default browser"
    )
    return parser.parse_args(argv)


def main(argv: list[str]) -> int:
    args = _parse_args(argv)
    root = args.directory.resolve()
    if not root.is_dir():
        print(f"serve: '{root}' is not a directory.", file=sys.stderr)
        return 1

    pages = _pages(root)
    if not pages:
        print(
            f"serve: no pages in '{root}'. Build and install the browser bundle first.",
            file=sys.stderr,
        )
        return 1

    requested = args.page
    if requested:
        candidate = root / requested
        if candidate.is_dir():
            candidate = candidate / "index.html"
        elif not candidate.exists() and (root / f"{requested}.html").exists():
            candidate = root / f"{requested}.html"
        if not candidate.exists():
            print(f"serve: '{requested}' is not in this bundle. Pages:", file=sys.stderr)
            for page in pages:
                print(f"  {page}", file=sys.stderr)
            return 1
        requested = candidate.name

    handler = functools.partial(BundleHandler, directory=str(root))
    try:
        httpd = http.server.ThreadingHTTPServer((args.host, args.port), handler)
    except OSError as error:
        print(
            f"serve: cannot listen on {args.host}:{args.port} ({error}). "
            "Another server may already own the port; pass --port N.",
            file=sys.stderr,
        )
        return 1

    port = httpd.server_address[1]
    opened = _url(args.host, port, requested or "")
    print(f"Serving {root}", flush=True)
    print(f"  {_url(args.host, port)}", flush=True)
    for page in pages:
        print(f"  {_url(args.host, port, page)}", flush=True)
    print("Press Ctrl+C to stop.", flush=True)

    if not args.no_open:
        try:
            webbrowser.open(opened)
        except Exception as error:  # a headless session has no browser; keep serving
            print(f"serve: could not open a browser ({error}).", file=sys.stderr)

    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print("\nStopped.")
    finally:
        httpd.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
