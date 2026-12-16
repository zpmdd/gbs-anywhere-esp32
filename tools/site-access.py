#!/usr/bin/env python3
"""Issue or revoke website access from the owner's local terminal over verified SSH."""
import argparse
from datetime import datetime
import hashlib
import json
import os
import secrets
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description='LamaBuddy 网站访问码：默认签发 7 天有效，不限制设备。')
    parser.add_argument('action', nargs='?', choices=['issue', 'list', 'revoke'], default='issue')
    parser.add_argument('id', nargs='?', help='撤销时填写访问码编号')
    parser.add_argument('--label', default='', help='备注，如朋友姓名')
    parser.add_argument('--days', type=int, default=7, help='有效天数，默认 7')
    parser.add_argument('--server', default=os.environ.get('LAMABUDDY_SITE_SSH'), help='SSH 主机；也可设置 LAMABUDDY_SITE_SSH')
    args = parser.parse_args()
    if not args.server or args.server.startswith('-') or any(c.isspace() for c in args.server):
        parser.error('请使用已配置的 lamabuddy-key 命令，或指定 --server user@host')
    if not 1 <= args.days <= 365 or len(args.label) > 80:
        parser.error('有效天数应为 1–365，备注最多 80 字')
    if (args.action == 'revoke') != bool(args.id):
        parser.error('仅撤销需要编号：lamabuddy-key revoke 编号')
    request = dict(action=args.action)
    code = None
    if args.action == 'issue':
        code = 'LB-' + secrets.token_urlsafe(24)
        request.update(days=args.days, label=args.label, hash=hashlib.sha256(code.encode()).hexdigest())
    if args.action == 'revoke':
        request['id'] = args.id
    # Only the random code's digest crosses SSH; no admin HTTP endpoint or password file.
    result = subprocess.run(['ssh', '-o', 'BatchMode=yes', '-o', 'StrictHostKeyChecking=yes', '-o', 'ConnectTimeout=10',
                             args.server, 'docker exec -i lamabuddy-installer python /app/server.py admin'],
                            input=json.dumps(request), text=True, capture_output=True, timeout=40)
    if result.returncode:
        sys.exit('操作失败：请检查 SSH 连接及安装站服务。\n' + result.stderr.strip())
    reply = json.loads(result.stdout)
    local_time = lambda value: datetime.fromtimestamp(value).astimezone().strftime('%Y-%m-%d %H:%M %Z')
    if args.action == 'issue':
        print(f"编号：{reply['id']}\n备注：{reply['label'] or '无'}\n到期：{local_time(reply['expires'])}\n访问码：{code}\n请复制保存并私下发送；服务器不保存明文，遗失后请重新签发。")
    elif args.action == 'list':
        for key in reply:
            state = '已撤销' if key['revoked'] else '已到期' if key['expires'] <= datetime.now().timestamp() else '有效'
            print(f"{key['id']}  {state}  {local_time(key['expires'])}  {key['label'] or '无备注'}")
        if not reply:
            print('尚未签发访问码。')
    else:
        print(f"已撤销 {reply['id']}，该码已有登录状态同时失效。")


if __name__ == '__main__':
    try:
        main()
    except (OSError, subprocess.TimeoutExpired, json.JSONDecodeError) as error:
        sys.exit(f'操作未完成：{error}')
