#!/usr/bin/env python3
"""Serve only the validated installer distribution on this computer."""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import runpy
import webbrowser

SITE = Path(__file__).resolve().parent
TYPES = {'.html': 'text/html; charset=utf-8', '.json': 'application/json',
         '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8'}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        if self.headers.get('Host') != f'127.0.0.1:{self.server.server_port}':
            return self.send_error(403)
        route = self.path.partition('?')[0]
        if route == '/_session':
            data, mime = b'{"authorized":true,"local":true}', 'application/json'
        elif route in self.server.assets:
            path = self.server.assets[route]
            if path.is_symlink() or path.parent.is_symlink() or not path.is_file():
                return self.send_error(404)
            data = path.read_bytes()
            mime = TYPES.get(path.suffix, 'application/octet-stream')
        else:
            return self.send_error(404)
        self.send_response(200)
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(data)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('Permissions-Policy', 'serial=(self)')
        self.send_header('Content-Security-Policy', "default-src 'self'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(data)


def server(port):
    package = runpy.run_path(str(SITE.parent / 'tools' / 'package-installer.py'))
    assets = {'/' + name: SITE / name for name in package['checked_files']()}
    assets['/'] = assets['/index.html']
    httpd = ThreadingHTTPServer(('127.0.0.1', port), Handler)
    httpd.assets = assets
    return httpd


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=8765)
    parser.add_argument('--open', action='store_true', help='Open your default browser')
    args = parser.parse_args()
    with server(args.port) as httpd:
        url = f'http://127.0.0.1:{httpd.server_port}/'
        print('Open in desktop Chrome or Edge:', url, flush=True)
        print('Press Ctrl+C to stop the installer.')
        if args.open:
            webbrowser.open(url)
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            pass
