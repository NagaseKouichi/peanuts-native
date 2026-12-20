"""Peanuts Local: the quick menu's Players tab (dev.peanuts.ingame.PlayersTab, its rows and texts in PlayersList) and the game's notification while this
device hosts (dev.peanuts.GameHold, P8). Checks how the tab is added (ModsPanel while the run has Peanuts Local, its solid icon on the rail), that it reads
the room twice a second at most and only while it is in sight, the join times on the host's rows (T1), the notification's once-a-second read, the texts of
CONTRACT C8, and on the JVM (PlayersListJvmTest) the row order, the marks, Remove, the text for each disconnect reason, the join times and the
notification's line. With android.jar the tab's Android classes compile. The JVM parts are skipped without a JDK, the compile check without android.jar."""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
PEA = APP / 'main/java/dev/peanuts'
INGAME = PEA / 'ingame'
TAB = INGAME / 'PlayersTab.java'
LIST = INGAME / 'PlayersList.java'
STATE = PEA / 'local/RoomState.java'
TEST = APP / 'jvmtest/java/dev/peanuts/ingame/PlayersListJvmTest.java'
MODS_PANEL = APP / 'main/java/dev/nxnative/android/ModsPanel.java'
HOLD = PEA / 'GameHold.java'


def jar():
    j = os.environ.get('ANDROID_JAR')
    if j and Path(j).exists():
        return Path(j)
    for sdk in (os.environ.get('ANDROID_HOME'), os.environ.get('ANDROID_SDK_ROOT')):
        jars = sorted(Path(sdk).glob('platforms/android-*/android.jar')) if sdk else []
        if jars:
            return jars[-1]
    return None


def body(src, sig):
    i = src.index(sig)
    return src[i:src.index('\n    }\n', i)]


class Wiring(unittest.TestCase):
    def test_the_tab_while_there_is_a_co_op_node(self):
        mp = MODS_PANEL.read_text(encoding='utf-8')
        opening = body(mp, 'static int opening(')
        self.assertIn('if (dev.peanuts.local.LocalStart.on() || dev.peanuts.Bridge.localRoomSafe().present || dev.peanuts.play.PlayMode.online().offered()) names.add(PLAYERS);',
                      opening, 'only while the run has Peanuts Local, or its game has an Online card')
        self.assertLess(opening.index('names.add(MODS)'), opening.index('names.add(PLAYERS)'), 'after Mods')
        self.assertLess(opening.index('names.add(PLAYERS)'), opening.index('names.add("Controls")'), 'before Controls')
        build = body(mp, 'static boolean build(')
        self.assertIn('if (PLAYERS.equals(name)) { ModsTab.left(); dev.peanuts.ingame.PlayersTab.fill(a, box, v -> style(a, v), device -> InGamePanel.keys(a, device), dev.peanuts.ingame.OnlineCard.CARD); return true; }', build)
        self.assertLess(build.index('PLAYERS.equals(name)'), build.index('if (!MODS.equals(name)'), 'built before the Mods tab test sends it to upstream')

    def test_its_icon(self):
        rail = (INGAME / 'Rail.java').read_text(encoding='utf-8')
        self.assertIn('case "Players": return "players";', rail)
        icon = (APP / 'peanuts/res/drawable/pis_players.xml').read_text(encoding='utf-8')
        self.assertIn('generated from icons.py', icon)

    def test_reads_the_room_twice_a_second_at_most_while_in_sight(self):
        t = TAB.read_text(encoding='utf-8')
        self.assertIn('static final long POLL_MS = 500;', t)
        self.assertIn('public void onVisibilityAggregated(boolean isVisible)', t, 'starts and stops with what the player sees (the panel, Game on the one menu)')
        tick = body(t, 'private void tick()')
        self.assertIn('if (!visible) return;', tick)
        self.assertIn('readAt + POLL_MS', tick, 'never sooner than half a second after the last read')
        self.assertEqual(len(re.findall(r'^(?!\s*\*).*Bridge\.localRoomSafe\(\)', t, re.M)), 2, 'one read in the loop, one fresh before Remove')
        self.assertIn('if (key.equals(shownKey)) return;', t, 'built again only when what it shows changed')

    def test_remove_asks_and_checks_the_player_first(self):
        t = TAB.read_text(encoding='utf-8')
        rm = body(t, 'private void remove(')
        self.assertLess(rm.index('PlayersList.same(now.node(w.node.index), w.node)'), rm.index('Bridge.localKick('), 'a node index another player took is not kicked')
        self.assertIn('catch (UnsatisfiedLinkError e)', rm)
        self.assertIn('"Cancel"', t)
        self.assertLess(t.index('button(c, "Cancel"'), t.index('button(c, "Remove"'), 'the safe choice first')
        self.assertIn('findViewWithTag("cancel")', body(t, 'private void ask(PlayersList.Row w)'), "the controller's focus on Cancel")

    def test_the_room_code_on_the_hosts_card(self):
        t = TAB.read_text(encoding='utf-8')
        code = t[t.index('static String roomCode(Context c, RoomState r) {'):t.index('// ---- Reading the room')]
        self.assertIn('if (!r.host || r.port < 1) return null;', code)   # only the host has a code, and only with the room's port
        self.assertIn('dev.peanuts.local.LanAddress.of(c)', code)
        self.assertIn('dev.peanuts.local.RoomCode.encode(at.ip, r.port)', code)

    def test_joined_times_on_the_hosts_rows(self):
        t = TAB.read_text(encoding='utf-8')
        show = body(t, 'private void show(RoomState r)')
        self.assertLess(show.index('PlayersList.seen(r, now)'), show.index('PlayersList.rows(r)'), 'the room noted before its rows are made')
        self.assertIn('+ joined;', show, 'the tab is built again when a join time changes (once a minute)')
        self.assertIn('LinearLayout r = entry(c, initial(name), w.name(), name.isEmpty(), w.self ? "This device" : joined);', t, 'under the name, never on this device\'s own row')

    def test_the_hosts_notification(self):
        g = HOLD.read_text(encoding='utf-8')
        self.assertIn('private static final long ROOM_MS = 1000;', g, 'P8: at most once a second')
        room = body(g, 'private void room()')
        self.assertIn('Bridge.localRoomSafe()', room)
        self.assertIn('PlayersList.seen(r, SystemClock.elapsedRealtime());', room, 'join times known before the tab opens')
        self.assertIn('PlayersList.hosting(r, r.host && r.inRoom() ? PlayersTab.roomCode(this, r) : null)', room)
        self.assertIn('if (!Objects.equals(line, hosting))', room, 'the notification is posted again only when its text changed')
        self.assertIn('ui.removeCallbacks(room);', body(g, 'public void onDestroy()'), 'no reads after the hold ends')
        self.assertIn('"Hosting " + name', g)
        self.assertIn('"Keep this screen on, or everyone leaves the room."', LIST.read_text(encoding='utf-8'), 'P8')

    def test_texts(self):
        lst = LIST.read_text(encoding='utf-8')
        self.assertIn('"Removed by the host."', lst, 'CONTRACT C8')
        for f in (TAB, LIST, HOLD):
            src = f.read_text(encoding='utf-8')
            for s in re.findall(r'"((?:[^"\\]|\\.)*)"', src):
                for bad in ('—', '–', '·', ' • ', '...', '…', '!'):
                    self.assertNotIn(bad, s, f'{f.name}: "{s}" (UI-RULES.md)')
                if ' ' in s and not s.startswith('local: '):   # a sentence the player reads (the log line is not one)
                    self.assertIsNone(re.search(r'\b(ldn|node|DM_\w*|JNI|kick)\b', s), f'{f.name}: a developer word in "{s}"')


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_players_list(self):
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(STATE), str(LIST), str(TEST)], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-cp', d, 'dev.peanuts.ingame.PlayersListJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


@unittest.skipUnless(shutil.which('javac') and jar(), 'no JDK or android.jar')
class Compiles(unittest.TestCase):
    def test_android_classes(self):
        srcs = [TAB, LIST, INGAME / 'Look.java', PEA / 'Bridge.java', STATE, PEA / 'local/RoomCode.java', PEA / 'local/LanAddress.java', PEA / 'local/LocalGame.java']
        with tempfile.TemporaryDirectory() as d:
            c = subprocess.run(['javac', '-encoding', 'UTF-8', '-Xlint:all', '-Werror', '-implicit:none', '-sourcepath', str(APP / 'main/java'), '-cp', str(jar()), '-d', d] + [str(s) for s in srcs], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)


if __name__ == '__main__':
    unittest.main()
