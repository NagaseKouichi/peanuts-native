"""A game's page: Peanuts Online's tile and area for a game whose profile has online play (dev.peanuts.online.OnlineArea, SPEC 3.4).

- The area is registered with the page's others (GameAreas, its own icon), shown only for a game whose profile has an online_play row, with its tile line and its
  page from OnlineArea; its tile sits right after Peanuts Local's; online play with Nextendo is its section; its way out opens the page's own Build and Mods &
  Cheats areas. Peanuts Local and Peanuts Online each have their own icon (peanuts/scripts/icons.py).
- The state's words (NextendoText.say, checked on the JVM by NextendoTextJvmTest via test_users_online.py) follow OnlineRun's order: turned off for the
  game, Nextendo's reason, the mods.
- The game's files (its version, its mods) are read off the UI thread (the version is kept for Nextendo.status, which checks it against the
  signed catalog), and the page is laid again only when they changed, so the page never loops.
- The game's switch is read by the game's process (MODE_MULTI_PROCESS, written with commit) and PlayMode keeps a start offline when it is off."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
JAVA = ROOT / 'android/app/src/main/java/dev/peanuts'


def src(p):
    return (JAVA / p).read_text(encoding='utf-8')


class Wiring(unittest.TestCase):
    def test_area_registered(self):
        g = src('ui/GameAreas.java')
        self.assertIn('ONLINE = "online"', g)
        self.assertIn('new Area(ONLINE, "Peanuts Online", "peanuts_online", "', g)   # literals, as every area's: GameAreasJvmTest compiles it alone
        p = src('ui/GamePage.java')
        hub = p[p.index('    private static void hub('):]
        self.assertIn('!key.equals(GameAreas.ONLINE)', hub[:hub.index('View local = localTile(')], "Peanuts Online is not among the other areas' tiles")
        self.assertLess(hub.index('if (local != null) tiles.add(local);'), hub.index('tiles.add(tile(a, GameAreas.area(GameAreas.ONLINE)'), 'Peanuts Online right after Peanuts Local')
        self.assertIn('new GameAreas.Area("local", dev.peanuts.local.LocalText.TILE, "peanuts_local", dev.peanuts.local.LocalText.TILE_TEXT)', p)
        self.assertIn('case GameAreas.ONLINE: return dev.peanuts.online.OnlineArea.offered(f.titleId);', p)
        self.assertIn('return dev.peanuts.online.OnlineArea.tileLine(a, f.titleId, f.again);', p)
        self.assertIn('return again != null && read.get(titleId) == null && say.way == NextendoText.Way.BUILD ? NextendoText.READING_VERSION : say.tile;',
                      src('online/OnlineArea.java'), 'before the first read the tile waits for the version instead of asking for a build')
        self.assertIn('dev.peanuts.online.OnlineArea.area(a, body, f.titleId, f.name, wide, f.again, GamePage::open);', p)
        for icon in ('pi_globe.xml', 'pi_peanuts_local.xml', 'pi_peanuts_online.xml'):
            self.assertTrue((ROOT / 'android/app/src/peanuts/res/drawable' / icon).is_file(), icon)

    def test_friends_playing_now(self):
        a = src('online/OnlineArea.java')
        self.assertIn('friendsNow(a, body, uid, titleId, again);', a)
        self.assertIn('if (!Nextendo.granted(a, uid, NextendoFriends.SCOPE)) return;', a, 'only with the friends scope')
        self.assertIn('if (x.presence != null && x.presence.status == 2 && titleId.equalsIgnoreCase(x.presence.titleId))', a, 'only friends playing this title')
        self.assertIn('if (f == null || System.currentTimeMillis() - f.at > FRIENDS_MS) readFriends(a, uid, key, again);', a, 'a lay reads again at most once a minute')
        self.assertIn('if (!readingFriends.add(key)) return;', a, 'one read at a time')
        self.assertIn('static final long FRIENDS_MS = 60_000;', a)

    def test_area(self):
        a = src('online/OnlineArea.java')
        self.assertIn('PUi.add(body, PUi.section(a, NextendoText.SECTION), 18);', a, 'Nextendo is a section of Peanuts Online')
        self.assertIn('public static boolean offered(String titleId) { return anyProvider() && Nextendo.offered(titleId); }', a)   # the game's profile (online_play)
        self.assertIn('Nextendo.installed(app, titleId, l.display);', a, 'the version read here is the one status compares with the catalog')
        read = a[a.index('    private static void readFiles('):]
        read = read[:read.index('\n    }\n')]
        self.assertLess(read.index('new Thread('), read.index('RoomBrowser.local('), 'the files are read off the UI thread')
        self.assertIn('if (old == null || old.mods != got.mods || !java.util.Objects.equals(old.installed, got.installed)) done.run();', read, 'laid again only on a change')
        self.assertIn('case BUILD: openArea.accept(dev.peanuts.ui.GameAreas.BUILD); break;', a)
        self.assertIn('case MODS: openArea.accept(dev.peanuts.ui.GameAreas.MODS); break;', a)
        way = a[a.index('    private static void wayOut('):]
        way = way[:way.index('\n    }\n')]
        self.assertIn('case CONNECT: case SIGN_IN_AGAIN: connect(a, uid, again); break;', way, 'Connect signs in the user the page was laid out for')
        self.assertNotIn('defaultUid', way, 'not whoever is the default when the button is pressed')
        self.assertIn('getSharedPreferences(PREFS, Context.MODE_MULTI_PROCESS)', a)
        self.assertIn('.commit();', a[a.index('static void on(Context c, String titleId, boolean on)'):][:200])

    def test_play_mode_honours_the_switch(self):
        p = src('play/PlayMode.java')
        self.assertIn('boolean off = !dev.peanuts.online.OnlineArea.on(a, titleId);', p)
        self.assertIn('online = Nextendo.on() ? OnlineRun.decide(Nextendo.status(a, uid, titleId), false, off) : OnlineRun.NONE;', p)
        r = src('play/OnlineRun.java')
        d = r[r.index('public static OnlineRun decide(OnlineStatus status, boolean modsOn, boolean turnedOff) {'):]
        self.assertLess(d.index('if (turnedOff)'), d.index('if (!status.available())'))
        self.assertLess(d.index('if (!status.available())'), d.index('if (modsOn)'))

    def test_say_order_matches_online_run(self):
        t = src('online/NextendoText.java')
        say = t[t.index('    public static Say say('):]
        self.assertLess(say.index('if (turnedOff)'), say.index('if (reason != null'))
        self.assertLess(say.index('if (reason != null'), say.index('if (mods > 0)'))


if __name__ == '__main__':
    unittest.main()
