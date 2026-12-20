"""Peanuts Local's "Rooms nearby" (CONTRACT C3, C7): the room beacon's DNS-SD record (dev.peanuts.local.RoomTxt) and whether this device can join a room
it found (RoomCompat). RoomTxtJvmTest checks what the beacon writes (C3's keys and order, main's build as the module compares it, the nickname's 32 bytes)
and that the browser reads back only records that fit; RoomCompatJvmTest checks each compatibility state, their order and main's build from a pack's rows.
The JVM part is skipped without a JDK."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
LOCAL = APP / 'main/java/dev/peanuts/local'
TESTS = APP / 'jvmtest/java/dev/peanuts/local'
SOURCES = [LOCAL / n for n in ('RoomState.java', 'RoomTxt.java', 'RoomCompat.java')]


def src(name):
    return (LOCAL / name).read_text(encoding='utf-8')


class Library(unittest.TestCase):
    """The rooms' game names and built games come from the app's own list and from Home's scan of the game folder: a game Home shows from the folder
    is in no other list, and a room for it read as "None in the library" / the bare title ID. Library hands each scan to dev.peanuts.local.ScannedGames,
    so the rooms never reach into the UI (RoomBrowser compiles alone in test_local_ready.py)"""

    def test_rooms_read_homes_scan(self):
        r = src('RoomBrowser.java')
        self.assertNotIn('dev.peanuts.ui', r)   # the local package stays below the UI
        lib = r[r.index('static Map<String, String> library(Context c) {'):]
        lib = lib[:lib.index('\n    }\n')]
        self.assertIn('ScannedGames.names()', lib)
        self.assertIn('putIfAbsent', lib)   # the app's own name wins where both know a game
        built = r[r.index('static Set<String> built(Context c) {'):]
        built = built[:built.index('\n    }\n')]
        self.assertIn('ScannedGames.built()', built)

    def test_library_hands_over_each_scan(self):
        t = (APP / 'main/java/dev/peanuts/ui/Library.java').read_text(encoding='utf-8')
        self.assertIn('lastTitles = t; everScanned = true;\n                handToRooms(t);', t)   # in the same post that makes the scan Home's
        self.assertIn('dev.peanuts.local.ScannedGames.set(names, packs);', t)

    def test_scan_is_one_snapshot_at_a_time(self):
        s = src('ScannedGames.java')
        self.assertIn('private static volatile Scan now', s)   # written on the main thread, read by the rooms' thread
        self.assertIn('Collections.unmodifiableMap(new LinkedHashMap<>(names))', s)   # copies nobody changes after the swap
        self.assertIn('Collections.unmodifiableMap(new LinkedHashMap<>(packs))', s)


class Wiring(unittest.TestCase):
    """What the JVM cannot run (NsdManager): the version paths, the multicast lock, every exit unregistering"""

    def test_browser_resolves_by_api_level(self):
        b = src('RoomBrowser.java')
        self.assertIn('if (Build.VERSION.SDK_INT >= 34) follow(e);', b)   # API 34+: registerServiceInfoCallback, else resolveService one at a time
        self.assertIn('private void follow(Entry e) {\n        if (Build.VERSION.SDK_INT < 34) return;', b)
        self.assertEqual(b.count('nsd.registerServiceInfoCallback('), 1)
        self.assertEqual(b.count('nsd.resolveService('), 1)
        self.assertLess(b.index('private void follow('), b.index('s.getHostAddresses()'))   # getHostAddresses is API 34: only in follow
        self.assertLess(b.index('private void next()'), b.index('s.getHost()'))
        self.assertIn('if (resolving || !running) return;', b)

    def test_browser_stop_releases_everything(self):
        b = src('RoomBrowser.java')
        stop = b[b.index('public void stop()'):b.index('public List<Found> rooms()')]
        for call in ('nsd.stopServiceDiscovery(discovery)', 'forget(e)', 'rooms.clear()', 'lock.release()'):
            self.assertIn(call, stop)
        self.assertIn('nsd.unregisterServiceInfoCallback(', b[b.index('private void forget('):])

    def test_a_lost_room_waits_for_a_re_registration(self):
        # the beacon re-registers under the same name when its player count changes: the row must not blink
        b = src('RoomBrowser.java')
        lost = b[b.index('private void lost('):b.index('private static void cancelLoss(')]
        self.assertIn('MAIN.postDelayed(e.loss, LOST_GRACE_MS)', lost)
        self.assertNotIn('rooms.remove', lost.split('e.loss = () ->')[0], 'removed before the grace')
        found = b[b.index('private void found('):b.index('private void lost(')]
        self.assertIn('cancelLoss(was)', found)
        self.assertIn('follow(was)', found)
        self.assertIn('queue.add(name); next();', found)
        stop = b[b.index('public void stop()'):b.index('public List<Found> rooms()')]
        self.assertIn('cancelLoss(e)', stop)
        self.assertRegex(b, r'LOST_GRACE_MS = 2000;')

    def test_beacon_unregisters_on_every_exit(self):
        b = src('RoomBeacon.java')
        start = b[b.index('public static synchronized void start('):b.index('public static synchronized void stop()')]
        self.assertIn('{\n        stop();', start, 'start stops a running beacon first')
        stop = b[b.index('public static synchronized void stop()'):b.index('private static synchronized void poll()')]
        for call in ('handler.removeCallbacksAndMessages(null)', 'thread.quitSafely()', 'unregister()', 'lock.release()'):
            self.assertIn(call, stop)
        self.assertIn('unregister();\n        NsdServiceInfo si', b)   # a new record replaces the old registration
        self.assertIn('POLL_MS = 1000', b)
        self.assertIn('dev.peanuts.Bridge.localRoomSafe()', b)
        self.assertIn('RoomTxt.encode(titleId, build, display, mods, nickname, dev.peanuts.Bridge.localRoomSafe())', b)   # C3's d in every record

    def test_display_version_from_the_pack(self):
        b = src('RoomBrowser.java')
        local = b[b.index('public static RoomCompat.Local local('):b.index('public static void snapshotForCtl(')]
        self.assertIn('new File(hit.packDir, "game.tsv")', local)   # the pack's own copy of the profile
        self.assertIn('display = RoomCompat.Local.display(pack, ', local)
        self.assertIn('new RoomCompat.Local(titleId, build, display, ', local)
        self.assertIn('m.put("display", ', b)

    def test_multicast_lock(self):
        b = src('RoomBrowser.java')
        self.assertIn('RoomTxt.needsMulticastLock(Build.VERSION.SDK_INT, ext)', b)
        self.assertIn('Build.VERSION.SDK_INT >= 33 ? SdkExtensions.getExtensionVersion(Build.VERSION_CODES.TIRAMISU) : 0', b)
        self.assertIn('lock = multicastLock(app, TAG);', b)
        self.assertIn('lock = RoomBrowser.multicastLock(app, TAG);', src('RoomBeacon.java'))
        m = (APP / 'main/AndroidManifest.xml').read_text(encoding='utf-8')
        line = next(l for l in m.splitlines() if 'CHANGE_WIFI_MULTICAST_STATE' in l)
        self.assertIn('<!-- PEANUTS:', line)

    def test_ctl_entry_and_log_tag(self):
        b = src('RoomBrowser.java')
        self.assertIn('public static void snapshotForCtl(Context c, String titleId, int seconds, Consumer<List<Map<String, Object>>> done)', b)
        for key in ('name', 'host', 'port', 'count', 'max', 'compat', 'display', 'found_ms', 'resolve_ms'):
            self.assertIn(f'm.put("{key}", ', b)
        self.assertIn('static final String TAG = "pn-local-rooms";', b)
        self.assertIn('public static boolean reachable(String host, int port)', b)
        self.assertIn('PROBE_MS = 1500', b)


class View(unittest.TestCase):
    """RoomsView: C7's entry point, the texts of DESIGN 6, C8 and the boards P3, P4 and P6 (UI-RULES: no separator glyphs or dashes, no exclamation
    marks), a probe before onPick, an explanation for a room that cannot be joined"""

    def test_entry_point(self):
        v = src('RoomsView.java')
        self.assertIn('public static View create(Activity a, String titleId, Consumer<Room> onPick)', v)
        self.assertIn('public final String name;', v)
        self.assertIn('public final String host;', v)
        self.assertIn('public final int port, count, max;', v)
        self.assertIn('public final RoomCompat compat;', v)
        self.assertIn('public boolean joinable() { return compat == RoomCompat.OK && !(max > 0 && count >= max); }', v)
        self.assertIn('public final String display;', v)   # C3's d, carried to the room's page

    def test_probe_before_pick(self):
        v = src('RoomsView.java')
        self.assertEqual(v.count('onPick.accept('), 2)   # an open room that answered, and one not open yet
        self.assertIn('boolean ok = RoomBrowser.reachable(room.host, room.port);', v)
        self.assertIn('if (ok) onPick.accept(room);', v)
        self.assertIn('if (!room.open()) { onPick.accept(room); return; }', v)   # nothing answers before the host's game opens the room: no probe
        self.assertIn('public boolean open() { return max > 0; }', v)
        self.assertIn('if (room.joinable()) pick(room, mark, wait);', v)
        self.assertIn('else if (onFocus == null) LocalPage.explain(a, why(room), null);', v)   # P6: a room that cannot be joined says why

    def test_browses_only_while_shown(self):
        v = src('RoomsView.java')
        self.assertIn('@Override public void onViewAttachedToWindow(View v) { open(); }', v)
        self.assertIn('@Override public void onViewDetachedFromWindow(View v) { close(); }', v)
        self.assertIn('browser.stop();', v[v.index('void close()'):])

    def test_texts(self):
        v = src('RoomsView.java')
        for t in ('LocalText.NO_ROOMS', 'LocalText.empty(', 'LocalText.unreached(room.name)', 'LocalText.players(f.txt.count, f.txt.max)',
                  'LocalText.otherVersion(room.display, here.display)', 'LocalText.OTHER_GAMES', 'LocalText.LOOKING', '"Different mods"', '"Build first"',
                  '"Not in your games"', '"Other game"', '"Full"', '"Needs a newer Peanuts"', '"Host needs to update Peanuts"'):
            self.assertIn(t, v)
        for s in re.findall(r'"((?:[^"\\]|\\.)*)"', v):
            for bad in ('\u00b7', '\u2022', ' - ', '\u2013', '\u2014', '!', '\u2026'):
                self.assertNotIn(bad, s, f'UI-RULES: {s!r}')


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def run_test(self, name):
        with tempfile.TemporaryDirectory() as t:
            r = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', t, *map(str, SOURCES), str(TESTS / f'{name}.java')],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            r = subprocess.run(['java', '-cp', t, f'dev.peanuts.local.{name}'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')

    def test_room_txt(self):
        self.run_test('RoomTxtJvmTest')

    def test_room_compat(self):
        self.run_test('RoomCompatJvmTest')


if __name__ == '__main__':
    unittest.main()
