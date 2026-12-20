#!/usr/bin/env python3
# A boot smoke check of two builds of the app on one Android device over adb, game by game, along each game's route (dm/games/<id>/smoke.tsv): the multi-game check a
# change to shared runtime code asks for before it lands (peanuts-docs/project/ARCHITECTURE.md, the regress guardrail of pr_ready.py). regress.py does the same on a Mac with
# the Mac host; this runs the APKs a pull request ships, on a phone.
#
# Usage: python3 peanuts/scripts/device_smoke.py run --package <app id> --baseline <apk> --candidate <apk> --games <id>[,<id>...] --build-dir <folder on the device>
#                [--saves <folder>] [--route <id>=<smoke.tsv>] [--order ABBA] [--serial <adb serial>] [--out <folder>]
#        python3 peanuts/scripts/device_smoke.py routes [--games <id>,...] [--route <id>=<smoke.tsv>]   (each route as a phone plays it, or what is wrong with it)
#        python3 peanuts/scripts/device_smoke.py rejudge <out folder>   (a stored run read and judged again from its saved logs)
#
# The device: a test build of the app (not the Play build: only another build takes a save folder from env-<id>.txt) is installed under --package, with its keys and
# firmware set up, and debuggable (run-as). --build-dir is a folder on the device that holds <id>/<the game's .nup> for each game; the runner points the app's library at
# it alone, so a folder other apps or people play from is never prepared over. The runs use a copy of the route's save from --saves (<saves>/<id>/<save>/, the save's
# files; `new` is an empty save), never the app's own saves.
#
# Per game, after --warmup runs of the baseline that are reported but not judged (default 1: the first start after an install builds caches and loads
# shaders the later ones find), for each letter of --order (A the baseline APK, B the candidate): install that APK when another is installed, Prepare the game when the app has no pack
# to play for it (or Play says so), put the save copy and env-<id>.txt (DM_SAVE, the route's DM_KEYS) in place and check both on the device, Play through the app's
# control door (peanuts-docs/development/CONTROL.md), then follow the route by the clock of the host's start (the log's "DM_CTL: reading" line): a "stats" control line every few
# seconds and at the route's reach, window and shot seconds, a "screenshot" at each shot second, the game process checked at each, and Stop at `secs`. Code mods of the
# game are off for the runs (each mod.json's "enabled", put back after). The device is put back as found afterwards: the APK, shared_prefs, env-<id>.txt, ctl.txt, the
# app files a start changes and the mods' mod.json, each pushed with `adb push` and compared on the device; what differs is listed in the report and exits 2.
#
# A run: whether the game reached the route's frame by its second (reach), crashed (the game process gone before Stop, or a crash line), hung (no new frame for `hang`
# seconds once frames came, or a GPU fence not reached), its frame rate over the window (the replay's "pace up to frame N" lines inside it, else frames from two "stats" answers over the seconds
# between them) and frame
# times (the replay's "timing up to frame N" lines inside the window: the median p50 and p95), [RED] lines (normalized as regress.py does), [gate] lines and the
# shaders not in the shader library. A game is NEW-FAIL (a crash, hang or missed reach only the candidate has), REGRESSION ([RED] kinds every candidate run prints and no baseline run does, fps lower or p95 frame
# time higher beyond the tolerance or twice the baseline's own spread, twice the missing shaders), CHANGED (other [gate] lines or other numbers within the
# tolerances), PASS, or ERROR (the runner could not check it). With the same APK as baseline and candidate the report gives the device's own spread.
#
# Output in --out (default ./device-smoke/<date-time>): report.json, report.md (its "Tested on:" block goes into a pull request body as the regress guardrail's
# list of games), and per run its log, screenshots, last-exit.txt and the save as the run left it (save/, a later route can start from it),
# all of which stay on this machine (the save is game data). Exit status: 0 no regression, 1 a regression, 2 a harness error.
import argparse, datetime, hashlib, json, re, shlex, statistics, subprocess, sys, tempfile, time
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(HERE))
import pr_ready   # the route rules a pull request is checked with (ROUTE_KEYS, route_problems)

CTL = 'dev.peanuts.ctl.Command'
TMP = '/data/local/tmp/device-smoke'
STATE = ('peanuts-recent.json', 'peanuts-playtime.tsv', 'last-exit.txt', 'build-queue.tsv', 'library-cache.json')   # app files a start or a build changes
TICK = 5.0   # seconds between two "stats" lines
TOL = {'fps_pct': 5.0, 'p95_pct': 15.0, 'p95_ms': 2.0, 'spread_x': 2.0, 'missing_x': 2.0}   # beyond these and twice the baseline's own spread: REGRESSION


class Stop(Exception):
    """The runner cannot go on with this game (or at all): the text says why"""


# ---------------------------------------------------------------- routes

def read_route(text, where='route'):
    """A route as a phone plays it: each android_<key> row in place of <key>, the values in the shapes regress.py read_route gives them"""
    bad = pr_ready.route_problems(text)
    if bad: raise Stop(f'{where}: ' + '; '.join(bad))
    rows, own = {}, {}
    for ln in text.splitlines():
        if not ln.strip() or ln.startswith('#'): continue
        c = ln.split('\t'); k = c[0].strip(); v = [x.strip() for x in c[1:]]
        (own if k.startswith('android_') else rows)[k.removeprefix('android_')] = v
    rows.update(own)
    r = {'save': 'new', 'keys': '', 'secs': 90.0, 'reach': None, 'window': None, 'shots': [], 'hang': 20.0}
    for k, v in rows.items():
        if k in ('secs', 'hang'): r[k] = float(v[0])
        elif k == 'reach': n, _, t = v[0].partition('@'); r[k] = (int(n), float(t))
        elif k == 'window': r[k] = (float(v[0]), float(v[1]))
        elif k == 'shots': r[k] = sorted(float(x) for x in v[0].split(',') if x)
        elif k in ('save', 'keys'): r[k] = v[0]
    if r['save'] == 'run': raise Stop(f'{where}: save is `run`, a Mac build\'s save: an android_save row names the phone\'s')
    late = [t for t in [r['reach'][1] if r['reach'] else 0, r['window'][0] if r['window'] else 0, *r['shots']] if t > r['secs']]
    if late: raise Stop(f'{where}: {late[0]:g} s is after the run ends (secs {r["secs"]:g})')
    if r['window'] and sum(r['window']) > r['secs']: r['window'] = (r['window'][0], r['secs'] - r['window'][0])   # as the Mac harness: measured to the end
    return r


def load_routes(games, extra):
    out = {}
    for g in games:
        f = Path(extra[g]) if g in extra else REPO / 'dm/games' / g / 'smoke.tsv'
        if not f.is_file(): raise Stop(f'{g}: no route ({f.relative_to(REPO) if f.is_relative_to(REPO) else f}); --route {g}=<file> names one')
        out[g] = read_route(f.read_text(encoding='utf-8'), g)
    return out


# ---------------------------------------------------------------- the device

class Device:
    def __init__(self, serial, pkg, diag=None):
        self.serial, self.pkg, self.diag = serial, pkg, diag   # diag: a folder for what the device showed when a command got no answer
        self.files = f'/sdcard/Android/data/{pkg}/files'

    def adb(self, *a, timeout=180, data=False):
        cmd = ['adb'] + (['-s', self.serial] if self.serial else []) + [str(x) for x in a]
        try: r = subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True, timeout=timeout)
        except subprocess.TimeoutExpired: raise Stop(f'adb {a[0]} did not answer in {timeout} s')
        if data: return r.returncode, r.stdout
        return r.returncode, r.stdout.decode('utf-8', 'replace').replace('\r\n', '\n')

    def sh(self, cmd, timeout=180):
        """One shell command on the device: its output (the exit status is not passed through every adb, so a check reads output)"""
        return self.adb('shell', cmd, timeout=timeout)[1].strip()

    def app(self, cmd, timeout=180):   # a command as the app (run-as: a debuggable build)
        return self.sh(f'run-as {self.pkg} sh -c {shlex.quote(cmd)}', timeout)

    def read(self, path, as_app=False):
        """A file's bytes, None when it is not there (exec-out keeps the bytes as they are)"""
        cmd = (['run-as', self.pkg] if as_app else []) + ['sh', '-c', f'test -f {shlex.quote(path)} && cat {shlex.quote(path)} || echo -n @@absent']
        rc, b = self.adb('exec-out', ' '.join(shlex.quote(x) for x in cmd), data=True)
        return None if b.endswith(b'@@absent') else b

    def md5(self, path, as_app=False):
        out = (self.app if as_app else self.sh)(f'md5sum {shlex.quote(path)} 2>/dev/null')
        return out.split()[0] if out and re.fullmatch(r'[0-9a-f]{32}', out.split()[0]) else None

    def put(self, data, path, as_app=False):
        """Bytes into a file on the device: pushed (never through adb's stdin, which loses bytes on Windows), compared there, then copied into place and compared again"""
        want = hashlib.md5(data).hexdigest()
        with tempfile.TemporaryDirectory() as td:
            f = Path(td) / 'x'; f.write_bytes(data)
            self.sh(f'mkdir -p -m 755 {TMP}'); rc, out = self.adb('push', f, f'{TMP}/put')
            if rc or self.md5(f'{TMP}/put') != want: raise Stop(f'push of {Path(path).name} did not arrive whole ({out.strip()[-120:]})')
        self.sh(f'chmod 644 {TMP}/put')   # the app reads it through run-as
        q = shlex.quote(path)
        if as_app: self.app(f'cat {TMP}/put > {q}')
        else: self.sh(f'umask 022; cat {TMP}/put > {q}')
        if self.md5(path, as_app) != want: raise Stop(f'{path} is not what was written')
        self.sh(f'rm -f {TMP}/put')

    def ctl(self, cmd, wait=90, **args):
        """One command through the app's control door; its answer from ctl/status.json (CONTROL.md, "Answers")"""
        token = f'ds{time.time_ns() // 1000000 % 10 ** 10}'
        extra = ' '.join(f'-e {k} {shlex.quote(str(v))}' for k, v in args.items())
        self.sh('input keyevent KEYCODE_WAKEUP')   # a command that needs the launcher waits for it to come to the front, which a sleeping screen never lets it
        self.sh(f'am start -n {self.pkg}/{CTL} -e cmd {cmd} {extra} -e id {token}')
        end, last = time.time() + wait, {}
        while time.time() < end:
            last = (self.status() or {}).get('last_result') or {}
            if last.get('id') == token and not last.get('pending'): return last
            time.sleep(1.5)
        seen = 'pending' if last.get('id') == token else f'last answer {last.get("cmd")} {last.get("id")}'
        if self.diag:
            self.diag.mkdir(parents=True, exist_ok=True)
            (self.diag / f'no-answer-{cmd}-status.json').write_bytes(self.read(f'{self.files}/ctl/status.json', True) or b'')
            (self.diag / f'no-answer-{cmd}-window.txt').write_text(self.sh('dumpsys window | grep -E "mCurrentFocus|mFocusedApp"') + '\n'
                                                                    + self.sh('dumpsys power | grep -E "mWakefulness=|mHoldingDisplaySuspendBlocker"'), encoding='utf-8')
            (self.diag / f'no-answer-{cmd}.png').write_bytes(self.adb('exec-out', 'screencap -p', data=True)[1])
        raise Stop(f'the app did not answer `{cmd}` in {wait} s ({seen})')

    def status(self):
        b = self.read(f'{self.files}/ctl/status.json', True)   # the app's own file: the shell may not read it
        try: return json.loads(b) if b else None
        except ValueError: return None   # written while read: the next read has it whole

    def launcher(self):   # the app's launcher in front (the commands that need its screen wait for it otherwise)
        act = self.sh(f'cmd package resolve-activity --brief -c android.intent.category.LAUNCHER {self.pkg}').splitlines()[-1:]
        if act and '/' in act[0]: self.sh(f'input keyevent KEYCODE_WAKEUP; am start -n {act[0].strip()}'); time.sleep(5)

    def install(self, apk, sha):
        if self.apk_sha() == sha: return
        rc, o = self.adb('install', '-r', '-d', apk, timeout=600)
        if rc or self.apk_sha() != sha: raise Stop(f'install of {Path(apk).name} failed: {o.strip()[-200:]}')
        self.sh(f'am force-stop {self.pkg}')

    def game_alive(self):
        return bool(self.sh(f'pidof {self.pkg}:game'))

    def battery_c(self):
        m = re.search(r'temperature: (\d+)', self.sh('dumpsys battery'))
        return int(m.group(1)) / 10 if m else None

    def installed_apk(self):
        paths = [l.removeprefix('package:') for l in self.sh(f'pm path {self.pkg}').splitlines() if l.startswith('package:')]
        if len(paths) > 1: raise Stop(f'{self.pkg} is installed as {len(paths)} split APKs: this runner installs one')
        return paths[0] if paths else None

    def apk_sha(self):
        p = self.installed_apk()
        return self.sh(f'sha256sum {shlex.quote(p)}').split()[0] if p else None


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
    return h.hexdigest()


# ---------------------------------------------------------------- the device as found, and back

class Kept:
    """What the runs change in the app, as found, put back by restore() and compared there"""
    def __init__(self, dev, folder):
        self.dev, self.folder = dev, folder
        p = dev.installed_apk()
        if not p: raise Stop(f'{dev.pkg} is not installed: install a test build of the app once, with its keys and firmware set up')
        self.apk = folder / 'found.apk'
        rc, out = dev.adb('pull', p, self.apk, timeout=600)
        if rc or sha256(self.apk) != dev.apk_sha(): raise Stop(f'the installed APK could not be read whole ({out.strip()[-120:]})')
        self.apk_sha = sha256(self.apk)
        self.prefs = {n: dev.read(f'shared_prefs/{n}', True) for n in dev.app('ls shared_prefs').split() if n.endswith('.xml')}
        if not self.prefs: raise Stop(f'no shared_prefs read from {dev.pkg}: is it debuggable (run-as)?')
        self.state = {f: dev.read(f'files/{f}', True) for f in STATE}
        self.shared = {f'{dev.files}/ctl.txt': dev.read(f'{dev.files}/ctl.txt')}   # files the shell writes: env-<id>.txt and mods' mod.json join as they are touched

    def keep(self, path):
        if path not in self.shared: self.shared[path] = self.dev.read(path)

    def restore(self):
        """Put everything back; the differences that are left, as text ([] when the app is as found)"""
        d, left = self.dev, []
        def step(what, fn):   # each part on its own: one that fails leaves the others to be put back
            try: fn()
            except Stop as e: left.append(f'{what}: {e}')
        def apk():
            if d.apk_sha() != self.apk_sha:
                rc, out = d.adb('install', '-r', '-d', self.apk, timeout=600)
                if rc or d.apk_sha() != self.apk_sha: raise Stop(f'not put back ({out.strip()[-160:]})')
        def gone(n): d.app(f'rm -f shared_prefs/{shlex.quote(n)}')
        if d.game_alive(): step('the running game', lambda: (d.ctl('game', wait=30, do='stop', confirm='true'), time.sleep(5)))
        d.sh(f'am force-stop {d.pkg}')
        step('APK', apk)
        d.sh(f'am force-stop {d.pkg}')
        for n in sorted(set(d.app('ls shared_prefs').split()) - set(self.prefs)):
            if n.endswith('.xml'): gone(n)
        for n, b in self.prefs.items(): step(f'shared_prefs/{n}', lambda n=n, b=b: d.put(b, f'shared_prefs/{n}', as_app=True))
        for f, b in self.state.items(): step(f'files/{f}', lambda f=f, b=b: d.app(f'rm -f files/{f}') if b is None else d.put(b, f'files/{f}', as_app=True))
        for p, b in self.shared.items(): step(p, lambda p=p, b=b: d.sh(f'rm -f {shlex.quote(p)}') if b is None else d.put(b, p))
        d.app(f'rm -rf {d.files}/saves-smoke {d.files}/smoke-shots'); d.sh(f'rm -rf {d.files}/saves-smoke {d.files}/smoke-shots {TMP}')
        for n, b in self.prefs.items():
            if d.read(f'shared_prefs/{n}', True) != b: left.append(f'shared_prefs/{n} differs after restore')
        for f, b in self.state.items():
            if d.read(f'files/{f}', True) != b: left.append(f'files/{f} differs after restore')
        for p, b in self.shared.items():
            if d.read(p) != b: left.append(f'{p} differs after restore')
        return left


# ---------------------------------------------------------------- one game's setup

def set_library(dev, kept, build_dir):
    """The app's library on --build-dir alone (Settings › Library › Build folder), then a scan"""
    name = 'peanuts.xml'
    x = kept.prefs.get(name, b'<?xml version=\'1.0\' encoding=\'utf-8\' standalone=\'yes\' ?>\n<map>\n</map>\n').decode('utf-8')
    esc = build_dir.replace('&', '&amp;').replace('<', '&lt;')
    for k, v in (('build_dir', esc), ('build_dirs_extra', '[]')):
        row = f'<string name="{k}">{v}</string>'
        x, n = re.subn(rf'<string name="{k}">[^<]*</string>', lambda _: row, x)
        if not n: x = x.replace('</map>', f'    {row}\n</map>')
    dev.sh(f'am force-stop {dev.pkg}')
    dev.put(x.encode('utf-8'), f'shared_prefs/{name}', as_app=True)
    dev.launcher()
    r = dev.ctl('scan')
    if not r.get('ok'): raise Stop(f'scan: {r.get("error")} {r.get("message") or ""}')
    for _ in range(120):
        st = dev.status() or {}
        if not ((st.get('screen') or {}).get('home') or {}).get('scanning'): break
        time.sleep(2)


def library_row(dev, gid):
    dev.ctl('status')
    for row in (dev.status() or {}).get('library') or []:
        if (row.get('title_id') or '').upper() == gid: return row
    return None


def mods_off(dev, kept, row):
    """Each enabled mod of the game off for the runs (its mod.json beside the game, ModStore), kept to be put back"""
    home = str(Path(row.get('game') or '').parent).replace('\\', '/')
    off = []
    for p in dev.sh(f'ls {shlex.quote(home)}/mods/*/mod.json 2>/dev/null').splitlines():
        b = dev.read(p)
        if not b or not re.search(rb'"enabled"\s*:\s*true', b): continue
        kept.keep(p)
        dev.put(re.sub(rb'"enabled"\s*:\s*true', b'"enabled": false', b), p)
        off.append(p.split('/')[-2])
    return off


def prepare(dev, gid, minutes, min_free_gb, build_dir):
    m = re.findall(r'\s(\d+)\s+\d+%', dev.sh(f'df -k {shlex.quote(build_dir)} | tail -1'))
    if m and int(m[-1]) < min_free_gb * 1024 * 1024: raise Stop(f'{build_dir}: less than {min_free_gb} GB free for Prepare')
    r = dev.ctl('prepare', title_id=gid)
    if not r.get('ok'): raise Stop(f'Prepare refused: {r.get("error")} {r.get("message") or ""}')
    t0, moved = time.time(), False
    while time.time() - t0 < minutes * 60:
        time.sleep(10)
        j = (dev.status() or {}).get('job') or {}
        if (j.get('title_id') or '').upper() != gid: continue
        moved |= j.get('state') in ('pending', 'running', 'paused')   # job.json of an earlier Prepare says done until this one starts
        if j.get('state') in ('done', 'failed') and (moved or time.time() - t0 > 120):
            if j['state'] == 'failed': raise Stop(f'Prepare failed: {j.get("error")} {j.get("error_detail") or ""}')
            return round(time.time() - t0)
    raise Stop(f'Prepare did not end in {minutes} min')


def put_save(dev, kept, gid, route, saves):
    """The route's save, copied for this run, and env-<id>.txt naming it, both checked on the device (a failed env write would leave the app's own save in use)"""
    copy = f'{dev.files}/saves-smoke/{gid}'
    dev.app(f'rm -rf {dev.files}/saves-smoke'); dev.sh(f'rm -rf {dev.files}/saves-smoke {TMP}/save')
    seed = None if route['save'] == 'new' else Path(saves or '') / gid / route['save']
    if seed is not None and not seed.is_dir(): raise Stop(f'no save {route["save"]} for {gid}: {seed} (--saves)')
    files = sorted(p for p in seed.rglob('*') if p.is_file()) if seed else []
    dev.app(f'mkdir -p {copy} {dev.files}/smoke-shots')
    for f in files:
        rel, data = f.relative_to(seed).as_posix(), f.read_bytes()
        dst = f'{copy}/{rel}'
        dev.put(data, f'{TMP}/s')
        dev.app(f'mkdir -p {shlex.quote(dst.rsplit("/", 1)[0])} && cat {TMP}/s > {shlex.quote(dst)}')
        if dev.md5(dst, True) != hashlib.md5(data).hexdigest(): raise Stop(f'save file {rel} differs on the device')
    env = f'{dev.files}/env-{gid}.txt'
    kept.keep(env)
    lines = [f'DM_SAVE={copy}'] + ([f'DM_KEYS={route["keys"]}'] if route['keys'] else [])
    dev.put(('\n'.join(lines) + '\n').encode(), env)
    return copy, len(files)


# ---------------------------------------------------------------- one run

def log_lines(dev, log, start):
    b = dev.read(log, True) or b''
    lines = b.decode('utf-8', 'replace').splitlines()
    return lines, lines[start:]


def ask(dev, log, n0, line, want, wait=4.0):
    """A control line into the running game (ctl.txt, read by the host every 100 ms) and the first log line after line n0 that answers it"""
    dev.sh(f'echo {shlex.quote(line)} >> {dev.files}/ctl.txt')
    end = time.time() + wait
    while time.time() < end:
        time.sleep(0.5)
        lines, new = log_lines(dev, log, n0)
        for l in new:
            m = re.search(want, l)
            if m: return m, len(lines)
    return None, n0


def one_run(dev, gid, route, rd, keep_minutes):
    run = {'exit': None, 'ticks': [], 'error': None}
    r = dev.ctl('play', title_id=gid)
    if not r.get('ok'): return dict(run, error=f'play refused: {r.get("error")} {r.get("message") or ""}'.strip())
    log, t0, n0 = None, None, 0
    started = time.time()
    while time.time() - started < keep_minutes * 60:   # the game process, its log, and the host's start (DM_KEYS count their seconds from it)
        g = (dev.status() or {}).get('game') or {}
        if g.get('running') and g.get('log'): log = f'{dev.files}/logs/{g["log"]}'
        if log:
            lines, _ = log_lines(dev, log, 0)
            save = [l for l in lines if l.startswith('[nxlaunch] env DM_SAVE=')]
            if save and not re.search(r'/saves-smoke/' + gid + r'/?$', save[0]):   # the launcher's env lines come before the game: never let a run write a real save
                dev.ctl('game', do='stop', confirm='true')
                return dict(run, error='the app did not take the save copy from env-<id>.txt (a Play build?): stopped before the game started', exit='stopped')
            if any('DM_CTL: reading' in l for l in lines): t0, n0 = time.time(), len(lines); break
        if log and not dev.game_alive(): return dict(run, error='the game ended before its host started', exit='died')
        time.sleep(1)
    if t0 is None: return dict(run, error=f'no game start in {keep_minutes} min', exit='nostart')
    run['log'] = log.split('/')[-1]
    at = {round(t, 1) for t in [*range(0, int(route['secs']) + 1, int(TICK)), *route['shots']]}
    if route['reach']: at.add(route['reach'][1])
    if route['window']: at |= {route['window'][0], sum(route['window'])}
    shots = set(route['shots'])
    for t in sorted(x for x in at if x <= route['secs']):
        time.sleep(max(0.0, t0 + t - time.time()))
        if not dev.game_alive(): run['exit'] = 'died'; run['died_at_s'] = round(time.time() - t0, 1); break
        tick = {'at': t, 's': None, 'frame': None}
        m, n0 = ask(dev, log, n0, 'stats', r'ctl: stats at frame (\d+)')
        if m: tick['s'], tick['frame'] = round(time.time() - t0, 2), int(m.group(1))
        if t in shots:
            m, n0 = ask(dev, log, n0, f'screenshot {dev.files}/smoke-shots/{rd.name}-{t:g}.png', r'screenshot of frame (\d+).*→ (\S+)')
            if m:
                b = dev.read(m.group(2)) or dev.read(m.group(2), True)
                if b: (rd / f'shot-{t:g}.png').write_bytes(b)
        run['ticks'].append(tick)
    else:
        time.sleep(max(0.0, t0 + route['secs'] - time.time()))
        if dev.game_alive():
            dev.ctl('game', do='stop', confirm='true')
            for _ in range(20):
                if not dev.game_alive(): break
                time.sleep(1)
            run['exit'] = 'stopped'
        else: run['exit'], run['died_at_s'] = 'died', route['secs']
    b = dev.read(log, True) or b''
    (rd / 'game.log').write_bytes(b)
    le = dev.read('files/last-exit.txt', True)
    if le: (rd / 'last-exit.txt').write_bytes(le)
    run.update(read_log(b.decode('utf-8', 'replace')))
    run.update(judge_run(run, route))
    return run


# ---------------------------------------------------------------- a run's numbers

def normalize_red(msg):   # as regress.py normalize_red: paths, hex, keys and numbers made alike, so two runs' lines compare
    s = msg.split('[RED]', 1)[1].strip()
    s = re.sub(r'(/[^\s:;,()\'"]+)(\s+\S*/[^\s:;,()\'"]+)*', '<path>', s)
    s = re.sub(r'\b0x[0-9a-fA-F]+\b', '#', s)
    s = re.sub(r'(?<![0-9a-fA-F])[0-9a-f]{16}(?![0-9a-fA-F])', '<key>', s)
    return re.sub(r'\d+(\.\d+)?', '#', s)[:200]


def read_log(text):
    lines = text.splitlines()
    first = lambda pat: next((m for l in lines for m in [re.search(pat, l)] if m), None)
    m = first(r'\[readiness\] \w+: [^;]*; (.*?), Vulkan ([\d.]+); driver (.*?), driver ID')
    drv = first(r'env DM_VK_DRIVER=.*/([^/]+?)/?$')
    return {
        'build': (first(r'\[nxlaunch\] build (\S+)') or [None, None])[1],
        'commit': (first(r'env DM_BUILD_COMMIT=(\w+)') or [None, None])[1],
        'gpu': m.group(1) if m else None, 'vulkan': m.group(2) if m else None,
        'driver': drv.group(1) if drv else ('system' if m else None), 'driver_name': m.group(3) if m else None,
        'red': dict(Counter(normalize_red('[RED]' + p) for l in lines if '[RED]' in l for p in l.split('[RED]')[1:])),
        'gates': sorted({re.sub(r'^.*?\[gate\]', '[gate]', l).strip() for l in lines if '[gate]' in l}),
        'missing_shaders': sum('not in the shader library' in l for l in lines),
        'fence_hangs': sum(bool(re.search(r'fence .* not reached', l)) for l in lines),
        'crash': next((l.strip()[:200] for l in lines if re.search(r'CRASH sig=|Fatal signal|\babort\(\)|\bSIGSEGV\b', l)), None),
        'timing': [(int(a), float(b), float(c)) for a, b, c in re.findall(r'timing up to frame (\d+): frame time p50 ([\d.]+) / p95 ([\d.]+)', text)],
        'pace': [(int(a), float(b), float(c)) for a, b, c in re.findall(r'pace up to frame (\d+) \(([\d.]+) s\):[^\n]*?; ([\d.]+) fps', text)],
    }


def judge_run(run, route):
    """reach, hang and the window's numbers from the ticks: (second, frame) pairs the "stats" answers gave"""
    tk = [t for t in run['ticks'] if t['frame'] is not None]
    out = {'max_frame': max((t['frame'] for t in tk), default=0), 'reached': None, 'hang_at_s': None, 'fps': None, 'frame_p50': None, 'frame_p95': None}
    if route['reach']:
        n, s = route['reach']
        out['reached'] = any(t['frame'] >= n and t['at'] <= s for t in tk)
    for i, t in enumerate(tk):   # no new frame for `hang` seconds once frames came
        same = [u for u in tk[:i] if u['frame'] == t['frame'] and u['frame'] > 0 and t['s'] - u['s'] >= route['hang']]
        if same: out['hang_at_s'] = same[0]['s']; break
    if run.get('fence_hangs'): out['hang_at_s'] = out['hang_at_s'] or 'fence'
    if route['window'] and run.get('exit') == 'stopped':
        a, b = route['window'][0], sum(route['window'])
        ta, tb = [next((t for t in tk if t['at'] == x), None) for x in (a, b)]
        if ta and tb and tb['s'] > ta['s']:
            # the game's own pace lines (frame-indexed, timed in its process) where it prints them; the ticks' clock is when the runner read an
            # answer, which a slow log read can put seconds late
            pace = [(s, fps) for f, s, fps in run.get('pace', []) if ta['frame'] < f <= tb['frame']]
            out['fps'] = round(sum(s * fps for s, fps in pace) / sum(s for s, _ in pace), 2) if pace else round((tb['frame'] - ta['frame']) / (tb['s'] - ta['s']), 1)
            inside = [(p50, p95) for f, p50, p95 in run['timing'] if ta['frame'] < f <= tb['frame']]
            if inside: out['frame_p50'], out['frame_p95'] = round(statistics.median(x for x, _ in inside), 2), round(statistics.median(y for _, y in inside), 2)
    return out


def failures(run, route):
    f = []
    if run.get('error'): f.append(f'error: {run["error"]}')
    if run.get('exit') == 'died': f.append('the game ended before the route did' + (f' ({run["crash"]})' if run.get('crash') else ''))
    if run.get('hang_at_s') is not None: f.append('hang')
    if route['reach'] and run.get('reached') is False: f.append(f'frame {route["reach"][0]} not reached by {route["reach"][1]:g} s')
    return f


def judge(base, cand, route):
    lv = {'NEW-FAIL': [], 'REGRESSION': [], 'CHANGED': []}
    kinds = lambda runs: {re.sub(r' \(.*\)$', '', x) for r in runs for x in failures(r, route)}
    bf, known = kinds(base), []
    for k in sorted(kinds(cand)): (known if k in bf else lv['NEW-FAIL']).append(k)
    def compare(key, worse_up, pct, floor=0.0):
        b = [r[key] for r in base if r.get(key) is not None]; c = [r[key] for r in cand if r.get(key) is not None]
        if not b or not c: return None
        bm, cm = statistics.median(b), statistics.median(c)
        spread = round(max(b) - min(b), 3)
        tol = max(abs(bm) * pct / 100, floor, TOL['spread_x'] * spread)
        worse = (cm - bm) if worse_up else (bm - cm)
        if worse > tol: lv['REGRESSION'].append(f'{key} {bm:g} → {cm:g} (tolerance {tol:.2g})')
        elif abs(cm - bm) > max(spread, abs(bm) / 100): lv['CHANGED'].append(f'{key} {bm:g} → {cm:g}')   # beyond the baseline's own spread
        return {'baseline': bm, 'candidate': cm, 'spread': spread, 'tolerance': round(tol, 2)}
    d = {'fps': compare('fps', False, TOL['fps_pct']), 'frame_p95': compare('frame_p95', True, TOL['p95_pct'], TOL['p95_ms'])}
    red_b = set().union(*[r.get('red', {}) for r in base]) if base else set()
    d['new_red'] = sorted(set.intersection(*[set(r.get('red', {})) for r in cand]) - red_b) if cand else []   # in every candidate run: a periodic line one run happens to print is noise
    if d['new_red']: lv['REGRESSION'].append(f'{len(d["new_red"])} new [RED] kind(s): {d["new_red"][0][:120]}')
    gb, gc = (set().union(*[set(r.get('gates', [])) for r in x]) if x else set() for x in (base, cand))
    d['gates'] = {'added': sorted(gc - gb), 'gone': sorted(gb - gc)}
    if gc != gb: lv['CHANGED'].append(f'[gate] lines: {len(gc - gb)} added, {len(gb - gc)} gone')
    mb = max((r.get('missing_shaders', 0) for r in base), default=0); mc = max((r.get('missing_shaders', 0) for r in cand), default=0)
    d['missing_shaders'] = {'baseline': mb, 'candidate': mc}
    if mc > max(mb * TOL['missing_x'], mb + 5): lv['REGRESSION'].append(f'shaders not in the library {mb} → {mc}')
    status = next((k for k in ('NEW-FAIL', 'REGRESSION', 'CHANGED') if lv[k]), 'PASS')
    return status, [x for k in ('NEW-FAIL', 'REGRESSION', 'CHANGED') for x in lv[k]], known, d


# ---------------------------------------------------------------- the report

def tested_on(rep):
    dv, rows = rep['device'], []
    for gid, g in rep['games'].items():
        runs = g.get('runs', [])
        side = lambda s: [r for r in runs if r['side'] == s]
        reach = lambda rs: f'{sum(bool(r.get("reached")) for r in rs)}/{len(rs)}' if g.get('route', {}).get('reach') else '-'
        d = g.get('diff') or {}
        num = lambda k: f'{d[k]["baseline"]:g} → {d[k]["candidate"]:g}' if d.get(k) else '-'
        rows.append(f'| {g["name"]} ({gid}) | {g["status"]} | {reach(side("baseline"))} → {reach(side("candidate"))} | {num("fps")} | {num("frame_p95")} | '
                    f'{len(d.get("new_red", [])) or "none"} | {"same" if not (d.get("gates") or {}).get("added") and not (d.get("gates") or {}).get("gone") else "changed"} | '
                    f'{(d.get("missing_shaders") or {}).get("baseline", "-")} → {(d.get("missing_shaders") or {}).get("candidate", "-")} |')
    b, c = rep['baseline'], rep['candidate']
    hw = ', '.join(x for x in (dv.get('chip'), dv.get('ram_gib') and f'{dv["ram_gib"]} GiB RAM', dv.get('gpu'), f'driver {dv.get("driver")}', f'Android {dv.get("android")}') if x)
    head = (f'Tested on: {dv.get("model")} ({hw}) with peanuts/scripts/device_smoke.py: '
            f'baseline {b.get("commit") or b["apk"]} against candidate {c.get("commit") or c["apk"]}, runs {rep["order"]}, {rep["secs"]} s per run')
    return '\n'.join([head, '', '| Game | Result | Reached (baseline → candidate) | fps in the window | p95 frame time (ms) | New [RED] kinds | [gate] lines | Shaders not in the library |',
                      '|---|---|---|---|---|---|---|---|', *rows])


def write_report(rep, out):
    (out / 'report.json').write_text(json.dumps(rep, indent=1, ensure_ascii=False) + '\n', encoding='utf-8', newline='\n')
    md = [tested_on(rep), '']
    for gid, g in rep['games'].items():
        md.append(f'- {g["name"]}: {g["status"]}' + ''.join(f'\n  - {x}' for x in g.get('reasons', [])) + ''.join(f'\n  - known (the baseline too): {x}' for x in g.get('known', [])))
        for r in g.get('runs', []):
            md.append(f'  - run {r["n"]} {r["side"]}: {r.get("exit")}, frame {r.get("max_frame")}, fps {r.get("fps")}, p50/p95 {r.get("frame_p50")}/{r.get("frame_p95")} ms'
                      + (f', {r["error"]}' if r.get('error') else '') + (f', prepared in {r["prepared_s"]} s' if r.get('prepared_s') else ''))
    if rep.get('restore'): md += ['', 'Not put back: ' + '; '.join(rep['restore'])]
    (out / 'report.md').write_text('\n'.join(md) + '\n', encoding='utf-8', newline='\n')


# ---------------------------------------------------------------- run

def run_game(dev, kept, gid, route, a, apks, out, rep):
    g = rep['games'][gid] = {'name': gid, 'route': route, 'runs': [], 'status': 'ERROR'}
    dev.install(apks['baseline']['path'], apks['baseline']['sha256'])   # the library is scanned by a build under test, not the one found
    set_library(dev, kept, a.build_dir)
    row = library_row(dev, gid)
    if not row: raise Stop(f'{gid} is not in the library after a scan of {a.build_dir}')
    g['name'] = row.get('name') or gid
    g['mods_off'] = mods_off(dev, kept, row)
    for n, letter in enumerate('W' * a.warmup + a.order, 1):   # W: a baseline run that is not judged (the first start after an install builds caches)
        side = {'A': 'baseline', 'B': 'candidate', 'W': 'warmup'}[letter]
        apk = apks['candidate' if side == 'candidate' else 'baseline']
        dev.install(apk['path'], apk['sha256'])
        rd = out / gid / f'{n:02d}-{side}'; rd.mkdir(parents=True, exist_ok=True)
        for _ in range(a.cool_minutes * 2):   # the device's heat moves frame rates: each run starts below the same battery temperature
            c = dev.battery_c()
            if c is None or c <= a.max_battery_c: break
            time.sleep(30)
        prepared = None
        if (library_row(dev, gid) or {}).get('state') != 'ready': prepared = prepare(dev, gid, a.prepare_minutes, a.min_free_gb, a.build_dir)
        copy, nfiles = put_save(dev, kept, gid, route, a.saves)
        dev.launcher()
        r = one_run(dev, gid, route, rd, a.start_minutes)
        if (r.get('error') or '').startswith('play refused') and 'repare' in r['error'] and prepared is None:   # Play asks for Prepare (the pack is another build's): once more after it
            prepared = prepare(dev, gid, a.prepare_minutes, a.min_free_gb, a.build_dir)
            put_save(dev, kept, gid, route, a.saves)
            r = one_run(dev, gid, route, rd, a.start_minutes)
        for f in dev.app(f'cd {copy} && find . -type f').splitlines():   # the save as the run left it, beside its log (a later route's save can start from it)
            b = dev.read(f'{copy}/{f[2:]}', True)
            if b is not None and f.startswith('./'): (rd / 'save' / f[2:]).parent.mkdir(parents=True, exist_ok=True); (rd / 'save' / f[2:]).write_bytes(b)
        r.update(n=n, side=side, prepared_s=prepared, save_files=nfiles, battery_c=dev.battery_c())
        r.pop('timing', None); r.pop('pace', None)
        g['runs'].append(r)
        print(f'  run {n} {side}: {r.get("exit")} frame {r.get("max_frame")} fps {r.get("fps")}' + (f' ({r["error"]})' if r.get('error') else ''), flush=True)
        dev.app(f'rm -rf {dev.files}/saves-smoke')
    base = [r for r in g['runs'] if r['side'] == 'baseline']; cand = [r for r in g['runs'] if r['side'] == 'candidate']
    g['status'], g['reasons'], g['known'], g['diff'] = judge(base, cand, route)


def cmd_run(a):
    games = [x.strip().upper() for x in a.games.split(',') if x.strip()]
    extra = dict(x.split('=', 1) for x in a.route)
    routes = load_routes(games, {k.upper(): v for k, v in extra.items()})
    a.order = a.order.upper()
    if not re.fullmatch(r'[AB]+', a.order) or 'A' not in a.order or 'B' not in a.order: raise Stop('--order: A (baseline) and B (candidate) runs, such as ABBA')
    apks = {s: {'apk': Path(p).name, 'path': str(Path(p).resolve()), 'sha256': sha256(p)} for s, p in (('baseline', a.baseline), ('candidate', a.candidate))}
    out = Path(a.out or f'device-smoke/{datetime.datetime.now():%Y%m%d-%H%M%S}'); out.mkdir(parents=True, exist_ok=True)
    dev = Device(a.serial, a.package, out / 'device')
    if dev.adb('get-state')[1].strip() != 'device': raise Stop(f'no device {a.serial or ""} on adb')
    if dev.app('echo ok') != 'ok': raise Stop(f'run-as {a.package} does not work: the runner needs a debuggable test build')
    if ((dev.status() or {}).get('game') or {}).get('running') and dev.game_alive(): raise Stop(f'a game runs in {a.package} now: the runner waits for no one')
    maker, name = (dev.sh(f'getprop {p}') for p in ('ro.product.manufacturer', 'ro.product.model'))
    mem = re.search(r'MemTotal:\s+(\d+)', dev.sh('cat /proc/meminfo'))
    rep = {'schema': 'peanuts-device-smoke/1', 'started': datetime.datetime.now().isoformat(timespec='seconds'), 'order': a.order, 'package': a.package,
           'device': {'model': name if name.lower().startswith(maker.lower()) else f'{maker} {name}'.strip(), 'chip': dev.sh('getprop ro.soc.model'),
                      'ram_gib': round(int(mem[1]) / 2 ** 20) if mem else None, 'android': dev.sh('getprop ro.build.version.release')},
           'baseline': {k: v for k, v in apks['baseline'].items() if k != 'path'}, 'candidate': {k: v for k, v in apks['candidate'].items() if k != 'path'},
           'secs': max(r['secs'] for r in routes.values()), 'games': {}, 'restore': []}
    kept, status = Kept(dev, out), 0
    try:
        for gid in games:
            print(f'{gid}:', flush=True)
            try: run_game(dev, kept, gid, routes[gid], a, apks, out, rep)
            except Stop as e:
                rep['games'][gid].update(status='ERROR', reasons=[str(e)]); print(f'  ERROR: {e}', flush=True)
            write_report(rep, out)
    finally:
        rep['restore'] = kept.restore()
        runs = [r for g in rep['games'].values() for r in g.get('runs', [])]
        for side in ('baseline', 'candidate'):
            rep[side]['commit'] = next((r['commit'] for r in runs if r['side'] == side and r.get('commit')), None)
        r0 = next((r for r in runs if r.get('gpu')), {})
        rep['device'].update(gpu=r0.get('gpu'), vulkan=r0.get('vulkan'), driver=r0.get('driver'), driver_name=r0.get('driver_name'))
        write_report(rep, out)
    worst = {g['status'] for g in rep['games'].values()}
    status = 1 if worst & {'NEW-FAIL', 'REGRESSION'} else 2 if 'ERROR' in worst or rep['restore'] else 0
    print((out / 'report.md').read_text(encoding='utf-8'))
    return status


def cmd_rejudge(a):
    """A stored run judged again from its saved logs (after a change to how a run is read or judged): report.json and report.md rewritten"""
    out = Path(a.folder)
    rep = json.loads((out / 'report.json').read_text(encoding='utf-8'))
    for gid, g in rep['games'].items():
        route = g['route']
        for r in g.get('runs', []):
            log = out / gid / f'{r["n"]:02d}-{r["side"]}' / 'game.log'
            if not log.is_file(): continue
            r.update(read_log(log.read_text(encoding='utf-8', errors='replace'))); r.update(judge_run(r, route))
            r.pop('timing', None); r.pop('pace', None)
        base = [r for r in g.get('runs', []) if r['side'] == 'baseline']; cand = [r for r in g.get('runs', []) if r['side'] == 'candidate']
        if base and cand: g['status'], g['reasons'], g['known'], g['diff'] = judge(base, cand, route)
    write_report(rep, out)
    print((out / 'report.md').read_text(encoding='utf-8'))
    return 1 if {g['status'] for g in rep['games'].values()} & {'NEW-FAIL', 'REGRESSION'} else 0


def cmd_routes(a):
    games = [x.strip().upper() for x in a.games.split(',')] if a.games else sorted(p.parent.name for p in (REPO / 'dm/games').glob('*/smoke.tsv'))
    extra = {k.upper(): v for k, v in (x.split('=', 1) for x in a.route)}
    bad = 0
    for g in games:
        try: print(g, json.dumps(load_routes([g], extra)[g]))
        except Stop as e: print(f'{g} ERROR {e}'); bad = 1
    return bad


def main(argv):
    p = argparse.ArgumentParser(description=__doc__ or 'device smoke')
    sub = p.add_subparsers(dest='cmd', required=True)
    r = sub.add_parser('run'); s = sub.add_parser('routes')
    sub.add_parser('rejudge').add_argument('folder')
    for x in (r, s):
        x.add_argument('--games', required=x is r); x.add_argument('--route', action='append', default=[], metavar='ID=FILE')
    r.add_argument('--package', required=True); r.add_argument('--baseline', required=True); r.add_argument('--candidate', required=True)
    r.add_argument('--build-dir', required=True); r.add_argument('--saves'); r.add_argument('--serial'); r.add_argument('--out')
    r.add_argument('--order', default='ABBA'); r.add_argument('--warmup', type=int, default=1); r.add_argument('--prepare-minutes', type=int, default=40); r.add_argument('--start-minutes', type=int, default=10)
    r.add_argument('--min-free-gb', type=float, default=5); r.add_argument('--max-battery-c', type=float, default=38); r.add_argument('--cool-minutes', type=int, default=15)
    a = p.parse_args(argv)
    sys.stdout.reconfigure(errors='replace')   # a console in a code page without the report's arrows
    try: return {'run': cmd_run, 'routes': cmd_routes, 'rejudge': cmd_rejudge}[a.cmd](a)
    except Stop as e:
        print(f'device_smoke: {e}', file=sys.stderr); return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
