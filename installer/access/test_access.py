"""Synthetic HTTP and database checks; never contacts the deployment or devices."""
import http.client
import json
from pathlib import Path
import tempfile
import threading
import time
import unittest
from urllib.parse import urlencode

from server import COOKIE, Gateway, Store, digest


class AccessTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / 'release'
        self.root.mkdir()
        for name in ['index.html', 'app.js', 'release.json', 'source.zip', 'firmware.bin']:
            (self.root / name).write_text('PROTECTED-' + name)
        (self.root / '.secret').write_text('private')
        outside = Path(self.tmp.name) / 'outside'
        outside.write_text('outside')
        (self.root / 'escape').symlink_to(outside)
        self.store = Store(Path(self.tmp.name) / 'access.db')
        self.key = self.store.admin(dict(action='issue', hash=digest('synthetic-code'), label='test'))
        self.server = Gateway(('127.0.0.1', 0), self.root, self.store, 'https://test.example')
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()
        self.tmp.cleanup()

    def request(self, path, method='GET', data=None, cookie='', origin='https://test.example', headers=None):
        client = http.client.HTTPConnection(*self.server.server_address)
        extra = {'Cookie': cookie}
        body = None
        if data is not None:
            body = urlencode(data)
            extra.update({'Origin': origin, 'Content-Type': 'application/x-www-form-urlencoded'})
        extra.update(headers or {})
        client.request(method, path, body, extra)
        response = client.getresponse()
        result = response.status, dict(response.getheaders()), response.read()
        client.close()
        return result

    def login(self):
        status, headers, _ = self.request('/login', 'POST', {'code': 'synthetic-code'})
        self.assertEqual(status, 303)
        self.assertEqual(headers['Location'], '/lamabuddy/')
        for flag in ['Secure', 'HttpOnly', 'SameSite=Strict', 'Path=/lamabuddy']:
            self.assertIn(flag, headers['Set-Cookie'])
        return headers['Set-Cookie'].split(';')[0]

    def test_default_seven_days_and_no_plaintext(self):
        self.assertAlmostEqual(self.key['expires'] - time.time(), 7 * 86400, delta=2)
        self.assertNotIn(b'synthetic-code', Path(self.store.path).read_bytes())
        self.assertNotIn('hash', self.store.admin({'action':'list'})[0])
        for request in [dict(action='issue', days=0, hash=digest('a')), dict(action='issue', hash='bad'), dict(action='revoke', id='no')]:
            with self.assertRaises(ValueError):
                self.store.admin(request)

    def test_entire_release_is_private_including_head_and_encoded_paths(self):
        self.assertIn('访问码'.encode(), self.request('/')[2])
        for method in ['GET', 'HEAD']:
            for path in ['/app.js', '/release.json', '/source.zip', '/firmware.bin', '/%61pp.js', '/old/release.json']:
                status, headers, body = self.request(path, method)
                self.assertEqual(status, 401, (method, path))
                self.assertNotIn(b'PROTECTED', body)
                self.assertIn('no-store', headers['Cache-Control'])
        cookie = self.login()
        for path in ['/', '/app.js', '/source.zip', '/firmware.bin']:
            self.assertEqual(self.request(path, cookie=cookie)[0], 200)
        for path in ['/../outside', '/%2e%2e/outside', '/escape', '/.secret', '/%00', '/sub/', '//../outside']:
            self.assertEqual(self.request(path, cookie=cookie)[0], 404, path)

    def test_expiry_revocation_logout_and_forged_session(self):
        cookie = self.login()
        self.assertTrue(json.loads(self.request('/_session', cookie=cookie)[2])['authorized'])
        self.assertEqual(self.request('/app.js', cookie=f'{COOKIE}=forged')[0], 401)
        self.assertEqual(self.request('/logout', 'POST', {}, cookie)[0], 303)
        self.assertEqual(self.request('/app.js', cookie=cookie)[0], 401)
        cookie = self.login()
        with self.store.connect() as db:
            db.execute('UPDATE sessions SET expires=0')
        self.assertEqual(self.request('/app.js', cookie=cookie)[0], 401)
        cookie = self.login()
        with self.store.connect() as db:
            db.execute('UPDATE keys SET expires=0')
        self.assertEqual(self.request('/app.js', cookie=cookie)[0], 401)
        self.assertEqual(self.request('/login', 'POST', {'code':'synthetic-code'})[0], 401)
        with self.store.connect() as db:
            db.execute('UPDATE keys SET expires=?', (int(time.time()) + 60,))
        cookie = self.login()
        self.store.admin({'action':'revoke', 'id':self.key['id']})
        self.assertEqual(self.request('/app.js', cookie=cookie)[0], 401)
        self.assertEqual(self.request('/login', 'POST', {'code':'synthetic-code'})[0], 401)

    def test_origin_body_and_rate_limits(self):
        self.assertEqual(self.request('/login', 'POST', {'code':'synthetic-code'}, origin='https://evil.example')[0], 403)
        self.assertEqual(self.request('/login', 'POST', {'code':'x'*1100})[0], 400)
        self.assertEqual(self.request('/admin', 'POST', {})[0], 404)
        for _ in range(10):
            self.assertEqual(self.request('/login', 'POST', {'code':'wrong'})[0], 401)
        self.assertEqual(self.request('/login', 'POST', {'code':'synthetic-code'})[0], 429)


if __name__ == '__main__':
    unittest.main()
