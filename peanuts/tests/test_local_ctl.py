"""Peanuts Local through the test control (dev.peanuts.ctl, peanuts-docs/development/CONTROL.md): `play -e local host|join -e room ...` starts the way Play together
does (LocalStart.startForCtl arms the start, then Home's Play), a play without `local` clears an armed start, and `rooms` lists what Rooms nearby would
(RoomBrowser.snapshotForCtl). Device runs drive Peanuts Local with these."""
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CTL = REPO / 'android/app/src/main/java/dev/peanuts/ctl'
DOC = REPO / 'peanuts-docs/development/CONTROL.md'


def read(p): return p.read_text(encoding='utf-8')


class Wiring(unittest.TestCase):
    def test_request_checks(self):
        r = read(CTL / 'Request.java')
        self.assertIn('"rooms");', r[r.index('COMMANDS = Arrays.asList('):])
        play = r[r.index('case "play": {'):r.index('case "rooms": {')]
        self.assertIn('word("local", Arrays.asList("host", "join"))', play)
        self.assertIn('if ("join".equals(local)) need("room");', play)
        self.assertIn('room is for -e local join only', play)
        rooms = r[r.index('case "rooms": {'):]
        self.assertIn('titleId(true);', rooms[:400])

    def test_play_arms_or_clears(self):
        c = read(CTL / 'Ctl.java')
        play = c[c.index('private static void play(Activity a, Request r, Result res)'):]
        play = play[:play.index('Up.launch(a, g.raw)')]
        self.assertIn('dev.peanuts.local.LocalStart.startForCtl(a, id, local, r.str("room"))', play)
        self.assertIn('throw new Request.Bad("local_refused", why);', play)
        self.assertIn('dev.peanuts.local.LocalStart.clear(a);', play)

    def test_rooms_command(self):
        c = read(CTL / 'Ctl.java')
        rooms = c[c.index('case "rooms": {'):]
        rooms = rooms[:rooms.index('default:')]
        self.assertIn('dev.peanuts.local.RoomBrowser.snapshotForCtl(app, id', rooms)
        self.assertIn('done(res);', rooms)

    def test_documented(self):
        d = read(DOC)
        for line in ('-e local host', '-e local join -e room', '`rooms`'):
            self.assertIn(line, d)


if __name__ == '__main__':
    unittest.main()
