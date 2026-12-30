"""Tries .forgejo/release.sh against a stand-in for Forgejo and GitHub on this PC. Needs git, jq, curl and dash.

    python tests/release_script_test.py
"""
import hashlib, json, os, re, shutil, subprocess, sys, tempfile, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SCRIPT = next(p for p in (REPO / 'public/.forgejo/release.sh', REPO / '.forgejo/release.sh') if p.exists())
DASH = shutil.which('dash') or str(Path(shutil.which('git')).parent.parent / 'usr' / 'bin' / 'dash.exe')
SETUP = b'MZ' + bytes(range(256)) * 40


class Site:
    """What both sides have, and what is to go wrong."""
    def __init__(self):
        self.releases = {'here': [], 'there': []}
        self.next_id, self.asked = 1, []
        self.tag_late, self.damage, self.tag_id = 0, False, ''


class Handler(BaseHTTPRequestHandler):
    site = None

    def log_message(self, *_): pass

    def answer(self, code, value=None, raw=None):
        body = raw if raw is not None else json.dumps(value if value is not None else {}).encode()
        self.send_response(code); self.send_header('Content-Length', str(0 if code == 204 else len(body))); self.end_headers()
        if code != 204: self.wfile.write(body)

    def handle_any(self):
        site, path = self.site, self.path.split('?')[0]
        body = self.rfile.read(int(self.headers.get('Content-Length') or 0))
        where = 'here' if path.startswith('/api/v1/repos/bmr/unpauz0r') else 'there'
        site.asked.append((where, self.command, self.path, self.headers.get('Authorization')))
        base = f'http://127.0.0.1:{self.server.server_port}'
        if path.startswith('/files/'):
            _, _, side, number, name = path.split('/')
            return self.answer(200, raw=next(r for r in site.releases[side] if r['id'] == int(number))['bytes'][name])
        good = 'Bearer server' if where == 'here' else 'Bearer public'
        if self.headers.get('Authorization') != good and (where == 'there' or self.command != 'GET'):
            return self.answer(401, {'message': 'Bad credentials'})
        rest = path.split('/unpauz0r', 1)[1]; releases = site.releases[where]
        if rest.startswith('/tags/'): return self.answer(200 if rest == '/tags/v1.2.3' else 404)
        if rest.startswith('/git/ref/tags/'):
            site.tag_late -= 1
            return self.answer(404) if site.tag_late >= 0 else self.answer(200, {'object': {'sha': site.tag_id}})
        if rest.startswith('/releases/tags/'):
            found = [r for r in releases if r['tag_name'] == rest.rsplit('/', 1)[1] and not r['draft']]
            return self.answer(200, self.shown(found[0])) if found else self.answer(404)
        if rest == '/releases' and self.command == 'GET': return self.answer(200, [self.shown(r) for r in releases])
        if rest == '/releases':
            release = json.loads(body) | {'id': site.next_id, 'bytes': {}, 'where': where, 'base': base}; site.next_id += 1
            releases.append(release); return self.answer(201, self.shown(release))
        number = int(re.match(r'/releases/(\d+)', rest)[1]); release = next(r for r in releases if r['id'] == number)
        if rest.endswith('/assets'):
            name = self.path.split('name=')[1]
            if where == 'here': body = body.split(b'\r\n\r\n', 1)[1].rsplit(b'\r\n--', 1)[0]
            release['bytes'][name] = body[:-1] if site.damage and where == 'there' else body
            return self.answer(201, {'name': name, 'size': len(release['bytes'][name])})
        if self.command == 'DELETE': releases.remove(release); return self.answer(204)
        if self.command == 'PATCH': release.update(json.loads(body))
        self.answer(200, self.shown(release))

    def shown(self, r):
        assets = [{'name': n, 'size': len(b), 'digest': 'sha256:' + hashlib.sha256(b).hexdigest(),
                   'browser_download_url': f"{r['base']}/files/{r['where']}/{r['id']}/{n}"} for n, b in r['bytes'].items()]
        return {k: v for k, v in r.items() if k not in ('bytes', 'base', 'where')} | {
            'assets': assets, 'html_url': r['base'] + '/page', 'prerelease': False,
            'upload_url': f"{r['base']}/repos/grajsor/unpauz0r/releases/{r['id']}/assets{{?name,label}}"}

    do_GET = do_POST = do_PATCH = do_DELETE = handle_any


def git(at, *arguments):
    return subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'core.autocrlf=false',
                           *arguments], cwd=at, check=True, capture_output=True, text=True).stdout.strip()


def main():
    root = Path(tempfile.mkdtemp()); failed = 0
    tools = root / 'bin'; tools.mkdir()
    # jq for Windows ends its lines in another way than on the runner.
    (tools / 'jq').write_text(f'#!/bin/sh\nexec "{Path(shutil.which("jq")).as_posix()}" -b "$@"\n', newline='\n')
    server = ThreadingHTTPServer(('127.0.0.1', 0), Handler); threading.Thread(target=server.serve_forever, daemon=True).start()
    base = f'http://127.0.0.1:{server.server_port}'

    def repository(name, setup=True, sum_of=SETUP):
        at = root / name; at.mkdir(); git(at, 'init', '-q', '-b', 'main')
        (at / 'CMakeLists.txt').write_text('x\nproject(unpauz0r VERSION 1.2.3 LANGUAGES CXX)\n', newline='\n')
        git(at, 'add', '-A'); git(at, 'commit', '-q', '-m', 'x'); git(at, 'tag', '-a', 'v1.2.3', '-m', 'x')
        if setup:
            git(at, 'switch', '-q', '--orphan', 'send')
            (at / 'unpauz0r-setup.exe').write_bytes(SETUP); (at / 'text.md').write_text('The text\n\n- "one" \\ `two` ä\n', encoding='utf-8', newline='\n')
            (at / 'unpauz0r-setup.exe.sha256').write_text(hashlib.sha256(sum_of).hexdigest() + '  unpauz0r-setup.exe\n', newline='\n')
            git(at, 'add', '-A'); git(at, 'commit', '-q', '-m', 's'); git(at, 'update-ref', 'refs/setups/v1.2.3', 'HEAD'); git(at, 'switch', '-q', 'main')
        return at

    def run(site, at, *arguments, public='public'):
        Handler.site = site; site.tag_id = git(at, 'rev-parse', 'refs/tags/v1.2.3')
        env = os.environ | {'SERVER': base, 'REPO': 'bmr/unpauz0r', 'GIT_URL': at.as_posix(), 'PUBLIC_API': base, 'PAUSE': '0',
                            'GIT_CONFIG_COUNT': '1', 'GIT_CONFIG_KEY_0': 'core.autocrlf', 'GIT_CONFIG_VALUE_0': 'false',  # As on the runner.
                            'SERVER_TOKEN': 'server', 'PUBLIC_RELEASE_TOKEN': public, 'PATH': str(tools) + os.pathsep + os.environ['PATH']}
        done = subprocess.run([DASH, str(SCRIPT), *arguments], cwd=at, env=env, capture_output=True, text=True, encoding='utf-8')
        return done.returncode, done.stdout + done.stderr

    def check(what, good, detail=''):
        nonlocal failed; failed += not good; print('ok  ' if good else 'FAIL', what, '' if good else detail)

    out = lambda site, side: [r for r in site.releases[side] if not r['draft']]
    good = repository('good')
    site = Site(); site.tag_late = 2; code, text = run(site, good)
    check('makes both', code == 0 and len(out(site, 'here')) == len(out(site, 'there')) == 1, text)
    check('with the same files', all(out(site, s) and out(site, s)[0]['bytes'].get('unpauz0r-setup.exe') == SETUP and len(out(site, s)[0]['bytes']) == 2 for s in ('here', 'there')))
    check('name and text', all(out(site, s) and out(site, s)[0]['name'] == 'unpauz0r 1.2.3' and out(site, s)[0]['body'] == 'The text\n\n- "one" \\ `two` ä\n' for s in ('here', 'there')), str(out(site, 'there'))[:300])
    check('it is the latest', bool(out(site, 'there')) and out(site, 'there')[0].get('make_latest') == 'true')
    check('no token gets to the other side', all(a in (None, 'Bearer server' if w == 'here' or '/files/' in p else 'Bearer public') for w, _, p, a in site.asked), str(site.asked)[:300])
    check('no token in the output', 'Bearer' not in text and 'server\n' not in text)
    before = json.dumps(site.releases, default=str); code, text = run(site, good, 'v1.2.3')
    check('a second time changes nothing', code == 0 and json.dumps(site.releases, default=str) == before, text)
    site = Site(); site.damage = True; code, text = run(site, good)
    check('damaged on GitHub: stays a draft', code == 1 and not out(site, 'there') and len(site.releases['there']) == 1, text)
    site.damage = False; code, text = run(site, good)
    check('and the next run makes it anew', code == 0 and len(site.releases['there']) == 1 and len(out(site, 'there')) == 1, text)
    site = Site(); code, text = run(site, good, public='wrong')
    check('a token that has run out is told', code == 1 and len(out(site, 'here')) == 1 and 'run out' in text, text)
    site = Site(); code, text = run(site, good, public='')
    check('no token is told', code == 1 and 'PUBLIC_RELEASE_TOKEN' in text, text)
    site = Site(); site.tag_late = 99; code, text = run(site, good)
    check('a mirror that is stuck is told', code == 1 and 'mirror' in text and not site.releases['there'], text)
    site = Site(); code, text = run(site, repository('bad', sum_of=b'other'))
    check('a wrong setup is not taken', code == 1 and not site.releases['here'], text)
    site = Site(); code, text = run(site, repository('none', setup=False))
    check('no setup: nothing to do', code == 0 and not site.releases['here'] and 'nothing to do' in text, text)
    for odd in ('v1.2', '1.2.3', 'v1.2.3;x', 'v1.2.3 v9', '../v1.2.3'):
        site = Site(); code, text = run(site, good, odd); check(f'refuses {odd!r}', code == 1 and not site.asked, text)
    server.shutdown(); shutil.rmtree(root, onerror=lambda f, p, _: (os.chmod(p, 0o700), f(p)))
    print('failed:', failed); return failed != 0


sys.exit(main())
