import contextlib
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import subprocess
import unittest
from unittest.mock import patch
spec=importlib.util.spec_from_file_location('site_access',Path(__file__).resolve().parents[2]/'tools/site-access.py')
cli=importlib.util.module_from_spec(spec);spec.loader.exec_module(cli)
class CLITests(unittest.TestCase):
    def test_local_generation_default_seven_days_sends_only_digest_over_verified_ssh(self):
        reply=subprocess.CompletedProcess([],0,json.dumps({'id':'a'*12,'label':'','expires':2000000000}), '')
        output=io.StringIO()
        with patch('sys.argv',['site-access','--server','owner@example.test']), patch.object(cli.secrets,'token_urlsafe',return_value='synthetic-private-code') as random, patch.object(cli.subprocess,'run',return_value=reply) as run, contextlib.redirect_stdout(output):
            cli.main()
        random.assert_called_once_with(24)
        argv=run.call_args.args[0];payload=json.loads(run.call_args.kwargs['input'])
        self.assertIn('StrictHostKeyChecking=yes',argv)
        self.assertIn('BatchMode=yes',argv)
        self.assertEqual(payload['days'],7)
        self.assertEqual(payload['hash'],hashlib.sha256(b'LB-synthetic-private-code').hexdigest())
        self.assertNotIn('synthetic-private-code',str(run.call_args))
        self.assertIn('LB-synthetic-private-code',output.getvalue())
