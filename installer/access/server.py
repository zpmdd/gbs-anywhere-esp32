#!/usr/bin/env python3
"""Private installer gateway. Admin operations are available only over local stdin."""
import argparse
from collections import deque
from contextlib import contextmanager
import hashlib
from http import cookies
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import mimetypes
import os
from pathlib import Path
import re
import secrets
import shutil
import sqlite3
import threading
import time
from urllib.parse import parse_qs, unquote, urlsplit

COOKIE = '__Secure-lamabuddy'
PREFIX = '/lamabuddy'
SESSION_SECONDS = 8 * 3600


def digest(value):
    return hashlib.sha256(value.encode()).hexdigest()


class Store:
    def __init__(self, path):
        self.path = str(path)
        with self.connect() as db:
            db.executescript('''
                CREATE TABLE IF NOT EXISTS keys (
                    id TEXT PRIMARY KEY, hash TEXT UNIQUE NOT NULL, label TEXT NOT NULL,
                    created INTEGER NOT NULL, expires INTEGER NOT NULL, revoked INTEGER NOT NULL DEFAULT 0);
                CREATE TABLE IF NOT EXISTS sessions (
                    hash TEXT PRIMARY KEY, key_id TEXT NOT NULL, expires INTEGER NOT NULL);
            ''')

    @contextmanager
    def connect(self):
        db = sqlite3.connect(self.path, timeout=10)
        db.row_factory = sqlite3.Row
        try:
            with db:
                yield db
        finally:
            db.close()

    def admin(self, request):
        now = int(time.time())
        with self.connect() as db:
            action = request.get('action')
            if action == 'issue':
                days, label, code_hash = request.get('days', 7), request.get('label', ''), request.get('hash', '')
                if type(days) is not int or not 1 <= days <= 365 or not isinstance(label, str) or len(label) > 80:
                    raise ValueError('Invalid expiry or label')
                if not re.fullmatch(r'[0-9a-f]{64}', code_hash):
                    raise ValueError('Invalid code hash')
                key_id = secrets.token_hex(6)
                db.execute('INSERT INTO keys (id,hash,label,created,expires) VALUES (?,?,?,?,?)',
                           (key_id, code_hash, label, now, now + days * 86400))
                return dict(id=key_id, label=label, expires=now + days * 86400)
            if action == 'list':
                return [dict(row) for row in db.execute('SELECT id,label,created,expires,revoked FROM keys ORDER BY created DESC')]
            if action == 'revoke':
                key_id = request.get('id', '')
                if not re.fullmatch(r'[0-9a-f]{12}', key_id):
                    raise ValueError('Invalid key ID')
                if db.execute('UPDATE keys SET revoked=1 WHERE id=?', (key_id,)).rowcount != 1:
                    raise ValueError('Key ID not found')
                db.execute('DELETE FROM sessions WHERE key_id=?', (key_id,))
                return dict(id=key_id, revoked=True)
            raise ValueError('Unknown admin action')

    def login(self, code):
        now = int(time.time())
        with self.connect() as db:
            db.execute('DELETE FROM sessions WHERE expires<=?', (now,))
            key = db.execute('SELECT id,expires FROM keys WHERE hash=? AND revoked=0 AND expires>?', (digest(code), now)).fetchone()
            if not key:
                return None
            token = secrets.token_urlsafe(32)
            expires = min(now + SESSION_SECONDS, key['expires'])
            db.execute('INSERT INTO sessions VALUES (?,?,?)', (digest(token), key['id'], expires))
            return token, expires

    def session(self, token):
        now = int(time.time())
        with self.connect() as db:
            row = db.execute('''SELECT sessions.expires FROM sessions JOIN keys ON keys.id=sessions.key_id
                WHERE sessions.hash=? AND sessions.expires>? AND keys.expires>? AND keys.revoked=0''',
                             (digest(token), now, now)).fetchone()
            return row['expires'] if row else None

    def logout(self, token):
        with self.connect() as db:
            db.execute('DELETE FROM sessions WHERE hash=?', (digest(token),))


class Attempts:
    def __init__(self):
        self.entries = deque()
        self.lock = threading.Lock()

    def allow(self, address):
        now = time.monotonic()
        with self.lock:
            while self.entries and self.entries[0][0] < now - 300:
                self.entries.popleft()
            if len(self.entries) >= 200 or sum(ip == address for _, ip in self.entries) >= 10:
                return False
            self.entries.append((now, address))
            return True


class Gateway(ThreadingHTTPServer):
    daemon_threads = True
    def __init__(self, address, root, store, origin):
        self.root, self.store, self.origin = Path(root), store, origin
        self.attempts = Attempts()
        self.slots = threading.BoundedSemaphore(48)
        super().__init__(address, Handler)

    def process_request(self, request, client_address):
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request)
            return
        try:
            request.settimeout(20)
            super().process_request(request, client_address)
        except Exception:
            self.slots.release()
            raise

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self.slots.release()


class Handler(BaseHTTPRequestHandler):
    server_version = 'LamaBuddy'

    def log_message(self, *_):
        pass  # Access codes, cookies, query strings and private file names are not logged.

    def send_headers(self, status, content_type, length=0, extra=()):
        self.send_response(status)
        for name, value in [('Content-Type', content_type), ('Content-Length', str(length)),
                            ('Cache-Control', 'no-store, private'), ('Pragma', 'no-cache'),
                            ('X-Content-Type-Options', 'nosniff'), ('X-Frame-Options', 'DENY'),
                            ('Referrer-Policy', 'same-origin'), ('X-Robots-Tag', 'noindex, nofollow'),
                            ('Permissions-Policy', 'serial=(self)'),
                            ('Content-Security-Policy', "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'self'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'")]:
            self.send_header(name, value)
        for name, value in extra:
            self.send_header(name, value)
        self.end_headers()

    def reply(self, status, data, content_type='text/plain; charset=utf-8', extra=()):
        body = data.encode() if isinstance(data, str) else data
        self.send_headers(status, content_type, len(body), extra)
        if self.command != 'HEAD':
            self.wfile.write(body)

    def login_page(self, status=200, message='请输入管理员提供的访问码。验证成功后进入安装与配置向导。'):
        page = (Path(__file__).parent / 'login.html').read_text().replace('{{message}}', message).replace('{{state}}', 'error' if status >= 400 else 'ready')
        self.reply(status, page, 'text/html; charset=utf-8')

    def token(self):
        try:
            jar = cookies.SimpleCookie(self.headers.get('Cookie', ''))
            return jar[COOKIE].value if COOKIE in jar else ''
        except cookies.CookieError:
            return ''

    def cookie(self, token='', seconds=0):
        return ('Set-Cookie', f'{COOKIE}={token}; Path={PREFIX}; Max-Age={seconds}; Secure; HttpOnly; SameSite=Strict')

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        path = urlsplit(self.path).path
        if path == '/login':
            return self.login_page()
        expires = self.server.store.session(self.token())
        if path == '/_session':
            return self.reply(200 if expires else 401, json.dumps({'authorized': bool(expires), 'expires': expires}), 'application/json')
        if not expires:
            if path in ('/', '/index.html'):
                return self.login_page()
            return self.reply(401, '请先输入有效访问码。')
        try:
            decoded = unquote(path, errors='strict')
            parts = decoded.split('/')[1:]
            if '\\' in decoded or '\0' in decoded or any(p.startswith('.') for p in parts):
                raise ValueError()
            root = self.server.root.resolve(strict=True)
            file = (root / (decoded.lstrip('/') or 'index.html')).resolve(strict=True)
            file.relative_to(root)
            if not file.is_file():
                raise ValueError()
        except (ValueError, OSError, UnicodeError):
            return self.reply(404, '文件不存在。')
        with file.open('rb') as stream:
            self.send_headers(200, mimetypes.guess_type(file.name)[0] or 'application/octet-stream', file.stat().st_size)
            if self.command != 'HEAD':
                shutil.copyfileobj(stream, self.wfile)

    def do_POST(self):
        path = urlsplit(self.path).path
        if path not in ('/login', '/logout'):
            return self.reply(404, '不存在此操作。')
        # The reverse proxy preserves the browser Origin and strips /lamabuddy.
        if self.headers.get('Origin') != self.server.origin:
            return self.reply(403, '请从安装站提交。')
        if self.headers.get('Transfer-Encoding') or self.headers.get('Content-Type', '').split(';')[0] != 'application/x-www-form-urlencoded':
            return self.reply(400, '提交格式不正确。')
        try:
            length = int(self.headers.get('Content-Length', '0'))
            if not 0 <= length <= 1024:
                raise ValueError()
            data = parse_qs(self.rfile.read(length).decode('utf-8'), max_num_fields=3)
        except (ValueError, UnicodeError):
            return self.reply(400, '提交内容不正确。')
        if path == '/logout':
            self.server.store.logout(self.token())
            return self.reply(303, '', extra=[self.cookie(), ('Location', PREFIX + '/')])
        address = self.headers.get('X-Forwarded-For', self.client_address[0]).split(',')[-1].strip()
        if not self.server.attempts.allow(address):
            return self.login_page(429, '尝试次数较多，请等待 5 分钟再试。')
        codes = data.get('code', [])
        result = self.server.store.login(codes[0].strip()) if len(codes) == 1 and len(codes[0]) <= 128 else None
        if not result:
            return self.login_page(401, '访问码无效、已到期或已被撤销。请核对后重试，或向管理员申请新码。')
        self.server.store.logout(self.token())
        token, expires = result
        self.reply(303, '', extra=[self.cookie(token, expires - int(time.time())), ('Location', PREFIX + '/')])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=['serve', 'admin'])
    parser.add_argument('--db', default='/data/access.sqlite3')
    parser.add_argument('--root', default='/srv/current')
    parser.add_argument('--origin', default=os.environ.get('SITE_ORIGIN'))
    parser.add_argument('--port', type=int, default=8080)
    args = parser.parse_args()
    os.umask(0o077)
    store = Store(args.db)
    if args.command == 'admin':
        import sys
        try:
            print(json.dumps(store.admin(json.loads(sys.stdin.read(4096))), ensure_ascii=False))
        except (ValueError, sqlite3.Error) as error:
            sys.exit(str(error))
    else:
        if not args.origin or not args.origin.startswith('https://'):
            parser.error('A canonical HTTPS origin is required')
        Gateway(('0.0.0.0', args.port), args.root, store, args.origin).serve_forever()


if __name__ == '__main__':
    main()
