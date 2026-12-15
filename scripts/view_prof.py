#!/usr/bin/env python3
"""
Serve the local Spall web viewer and automatically open the last captured
ManagerC profile (~/.local/state/managerc/last_run.spall) in the browser.

Set SPALL_WEB_DIST to override the sibling spall-web/build/dist checkout.

Usage:
    ./scripts/view_prof.py [path/to/trace.spall] [--port 8742] [--no-browser]
"""
import http.server
import os
import shutil
import socketserver
import subprocess
import sys
import urllib.parse

DEFAULT_DIST = os.path.join(os.path.dirname(os.path.realpath(__file__)),
                            "..", "..", "spall-web", "build", "dist")
SPALL_DIST = os.path.abspath(os.path.expanduser(os.environ.get("SPALL_WEB_DIST") or DEFAULT_DIST))
DEFAULT_TRACE = os.path.expanduser("~/.local/state/managerc/last_run.spall")


def main():
    trace_path = DEFAULT_TRACE
    port = 8742
    open_browser = True

    args = sys.argv[1:]
    i = 0
    while i < len(args):
        if args[i] == "--port" and i + 1 < len(args):
            port = int(args[i + 1])
            i += 2
        elif args[i] == "--no-browser":
            open_browser = False
            i += 1
        elif not args[i].startswith("-"):
            trace_path = os.path.abspath(args[i])
            i += 1
        else:
            i += 1

    if not all(os.path.isfile(os.path.join(SPALL_DIST, name)) for name in ("spall.html", "spall.wasm")):
        sys.stderr.write(f"error: spall-web dist not found at {SPALL_DIST}; set SPALL_WEB_DIST\n")
        sys.exit(1)

    if not os.path.isfile(trace_path):
        sys.stderr.write(f"error: trace file not found: {trace_path}\n")
        sys.exit(1)

    trace_name = os.path.basename(trace_path)

    class Handler(http.server.SimpleHTTPRequestHandler):
        def __init__(self, *a, **kw):
            super().__init__(*a, directory=SPALL_DIST, **kw)

        def end_headers(self):
            self.send_header("Cache-Control", "no-store")
            super().end_headers()

        def do_GET(self):
            parsed = urllib.parse.urlparse(self.path)
            if parsed.path == "/trace.spall":
                try:
                    st = os.stat(trace_path)
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header("Content-Length", str(st.st_size))
                    self.end_headers()
                    with open(trace_path, "rb") as f:
                        shutil.copyfileobj(f, self.wfile)
                except OSError as e:
                    self.send_error(404, str(e))
                return
            if parsed.path in ("/", ""):
                self.send_response(302)
                self.send_header(
                    "Location",
                    f"/spall.html?trace=/trace.spall&name={urllib.parse.quote(trace_name)}",
                )
                self.end_headers()
                return
            super().do_GET()

        def log_message(self, fmt, *a):
            pass  # keep terminal clean

    class ReuseTCPServer(socketserver.ThreadingTCPServer):
        allow_reuse_address = True

    # Pick requested port, or fall back to an ephemeral port if busy.
    try:
        httpd = ReuseTCPServer(("127.0.0.1", port), Handler)
    except OSError:
        httpd = ReuseTCPServer(("127.0.0.1", 0), Handler)
    port = httpd.server_address[1]

    url = f"http://127.0.0.1:{port}/spall.html?trace=/trace.spall&name={urllib.parse.quote(trace_name)}"
    print(f"Serving {trace_path} in local Spall viewer:\n  {url}")
    print("Press Ctrl-C to stop. (Refresh the tab after a new ManagerC run to reload.)")
    sys.stdout.flush()

    if open_browser:
        browser = shutil.which("firefox") or shutil.which("xdg-open")
        if browser:
            subprocess.Popen(
                [browser, url],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )

    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()


if __name__ == "__main__":
    main()
