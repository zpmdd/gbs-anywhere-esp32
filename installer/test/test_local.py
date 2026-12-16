import json
from http.client import HTTPConnection
from pathlib import Path
import runpy
import threading
import unittest

SITE = Path(__file__).resolve().parents[1]


class LocalInstaller(unittest.TestCase):
    def test_loopback(self):
        with runpy.run_path(str(SITE / 'serve.py'))['server'](0) as httpd:
            thread = threading.Thread(target=httpd.serve_forever, daemon=True)
            thread.start()
            def request(path, method='GET', **headers):
                client = HTTPConnection('127.0.0.1', httpd.server_port, timeout=5)
                client.request(method, path, headers=headers)
                res = client.getresponse()
                data = res.read()
                client.close()
                return res.status, data, res.headers.get_content_type()
            try:
                self.assertEqual(httpd.server_address[0], '127.0.0.1')
                self.assertEqual(json.loads(request('/_session')[1]), dict(authorized=True, local=True))
                self.assertEqual(request('/'), (200, (SITE/'index.html').read_bytes(), 'text/html'))
                self.assertEqual(request('/vendor/esptool.js')[2], 'text/javascript')
                self.assertEqual(request('/release.json','HEAD')[:2], (200,b''))
                self.assertEqual(request('/', Host='example.org')[0],403)
                self.assertEqual(request('/','POST')[0],501)
                for path in ['/access/server.py', '/.git', '/../LICENSE', '/test/', '/serve.py', '/node_modules/']:
                    self.assertEqual(request(path)[0],404)
                for route, path in httpd.assets.items():
                    self.assertEqual(request(route)[:2], (200,path.read_bytes()))
            finally:
                httpd.shutdown()
                thread.join()
