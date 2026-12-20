"""Peanuts Local without choosing first (a ready start): a game that gets Play together, started with Play, runs with the host's lines (DM_COOP=auto), so its
own local play makes and finds rooms. Checks the start (LocalStart.hold: ready unless a start is armed or Link Play is set; whether the game gets Play
together and its mods are read off the UI thread), the game's process (LocalGame: the rooms go to the node only while the game looks, the beacon only
while this device hosts an open room), the Players tab from the start with Host a room and Join a room, the host's entry point for the rooms
(Bridge.localHosts, a weak symbol), and on the JVM (LocalGameJvmTest, against android.jar) which rooms the node gets and in which lines. The JVM test is
skipped without a JDK or android.jar."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_local_players import body, jar

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
LOCAL = APP / 'main/java/dev/peanuts/local'
TAB = APP / 'main/java/dev/peanuts/ingame/PlayersTab.java'
TEST = APP / 'jvmtest/java/dev/peanuts/local/LocalGameJvmTest.java'


def src(p):
    return p.read_text(encoding='utf-8')


class Wiring(unittest.TestCase):
    def test_ready_unless_armed_or_link_play(self):
        hold = body(src(LOCAL / 'LocalStart.java'), '    public static boolean hold(Activity a, String titleId, TextView note, Runnable again) {')
        self.assertIn('ready = run == null && !linkPlaySet(a, titleId);', hold)
        self.assertIn('if (ready) run = ArmedStart.host(titleId, SystemClock.elapsedRealtime());', hold)
        thread = hold[hold.index('new Thread(() -> {'):]
        self.assertLess(thread.index('offered(titleId, pack)'), thread.index('modLines(a, titleId, game, pack)'), 'Play together is decided off the UI thread, before the mods')
        self.assertIn('if (read == null) { run = null; ready = false; }', hold, 'a game without local play starts plainly')

    def test_the_launcher_makes_the_player_id_before_every_start(self):
        launch = body(src(APP / 'main/java/dev/nxnative/android/MainActivity.java'), '    void launch(Game card) {')
        self.assertLess(launch.index('dev.peanuts.play.PlayMode.launching(this, card.titleId);'), launch.index('if (needAccess('), 'first thing')
        self.assertIn('        LocalStart.launching(a);\n', body(src(APP / 'main/java/dev/peanuts/play/PlayMode.java'), '    public static void launching(Activity a, String titleId) {'))
        self.assertIn('public static void launching(Context c) { playerId(c, PlayerId.FIRST); }', src(LOCAL / 'LocalStart.java'))

    def test_complete_hands_a_ready_start_to_local_game(self):
        complete = body(src(LOCAL / 'LocalStart.java'), '    public static void complete(Activity a, List<String> env, List<String> user) {')
        self.assertLess(complete.index('ArmedStart.settle('), complete.index('LocalGame.start('))
        self.assertLess(complete.index('ArmedStart.settle('), complete.index('String coop = ArmedStart.last("DM_COOP", all);'), 'the mods value is set either way')
        self.assertLess(complete.index('!coop.startsWith("auto")'), complete.index('LocalGame.start('), "a typed DM_COOP line (off) wins over a ready start")
        self.assertLess(complete.index('LocalGame.start('), complete.index('wifiLock(a);'), 'a ready start takes the lock only in a room')

    def test_local_game_pushes_only_while_the_game_looks(self):
        s = src(LOCAL / 'LocalGame.java')
        tick = body(s, '    private static void tick() {')
        self.assertIn('looking = r.looking();', tick)
        self.assertIn('if (looking) push();', tick)
        self.assertIn('boolean open = r.hosting();', tick)
        self.assertIn('RoomBeacon.stop();', tick)
        self.assertIn('if (r.inRoom()) LocalStart.wifiLock(app);\n        else LocalStart.wifiRelease();', tick)
        self.assertNotIn('new Handler(', s[:s.index('static void start(')], 'no Android object while the class loads (LocalGameJvmTest)')

    def test_players_tab_from_the_start(self):
        mp = src(APP / 'main/java/dev/nxnative/android/ModsPanel.java')
        self.assertIn('if (dev.peanuts.local.LocalStart.on() || dev.peanuts.Bridge.localRoomSafe().present || dev.peanuts.play.PlayMode.online().offered()) names.add(PLAYERS);', mp)   # and for online play's card
        self.assertIn('PlayersTab.fill(a, box, v -> style(a, v), device -> InGamePanel.keys(a, device), ', mp, "the code dialog takes each controller's own keys")
        tab = src(TAB)
        nearby = body(tab, '    private void nearby(Context c, RoomState r, boolean wifi) {')
        self.assertLess(nearby.index('add(card('), nearby.index('LocalText.ROOMS_NEARBY'), 'the card on top, then the rooms')
        self.assertLess(nearby.index('LocalText.ROOMS_NEARBY'), nearby.index('LocalText.CODE_BUTTON'), 'then the room code')
        self.assertIn('LocalStart.NO_WIFI', nearby)
        self.assertNotIn('LdnGames', tab, "the tab speaks of every game the same way, never in one game's own words")
        self.assertIn('LocalText.mark(k)', body(tab, '    private View nearbyRow(Context c, RoomBrowser.Found f) {'))
        self.assertIn('if (LocalStart.ready()) LocalGame.tab(isVisible);', tab, 'the rooms are browsed while the tab shows')
        ask = body(tab, '    private void askCode(Context c) {')
        self.assertIn('if (k == back) x.cancel();', ask)
        self.assertIn('EditorInfo.IME_ACTION_GO', ask)

    def test_the_hosts_entry_point(self):
        jni = src(REPO / 'dm/peanuts/peanuts_jni.c')
        self.assertIn('#pragma weak nxhost_peanuts_local_hosts', jni)
        self.assertIn('Java_dev_peanuts_Bridge_localHosts', jni)
        self.assertIn('public static int localHostsSafe(String spec) { try { return localHosts(spec); } catch (UnsatisfiedLinkError e) { return -1; } }',
                      src(APP / 'main/java/dev/peanuts/Bridge.java'))
        h = src(REPO / 'dm/peanuts/coop/coop.h')
        self.assertIn('int coop_disc_set(coop_node *n, const char *const *names, const uint32_t *ips, const uint16_t *ports, int count);', h)


@unittest.skipUnless(shutil.which('javac') and shutil.which('java') and jar(), 'no JDK or android.jar')
class Jvm(unittest.TestCase):
    def test_local_game(self):
        srcs = [TEST] + [LOCAL / f for f in ('LocalGame.java', 'RoomBrowser.java', 'RoomTxt.java', 'RoomCode.java', 'RoomState.java', 'RoomCompat.java')]
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-encoding', 'UTF-8', '-Xlint:all', '-Werror', '-implicit:none', '-sourcepath', str(APP / 'main/java'), '-cp', str(jar()),
                                '-d', d] + [str(s) for s in srcs], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d + os.pathsep + str(jar()), 'dev.peanuts.local.LocalGameJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


if __name__ == '__main__':
    unittest.main()
