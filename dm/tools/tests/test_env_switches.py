"""peanuts-docs/reference/env_switches.tsv lists every DM_* switch the code reads, each with a class and a meaning (dm/tools/env_switches.py writes it; class and meaning are kept by hand).
A switch the code reads that the table does not list, a row for a switch nothing reads any more, or a row without a meaning fails here; a profile option
that only dm/tools/docs_patches.py OPTION_LEDGER names is no switch the code reads and needs no row. So does a default gate
(peanuts-docs/development/development.md "Default gates") that cannot hold, or a dm/gfx/vk_android/vka_dgates.h that is not the table's default gates."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/tools'))
import env_switches  # noqa: E402


class EnvSwitches(unittest.TestCase):
    def test_table_is_current_and_complete(self):
        r = subprocess.run([sys.executable, str(REPO / 'dm/tools/env_switches.py'), '--check'], cwd=REPO, capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


class LedgerOptions(unittest.TestCase):
    """A profile option row (game.tsv `option DM_...`) is named in docs_patches.py OPTION_LEDGER; that naming is not a read, so an option the host does not read gets no row"""
    def test_ledger_names_are_no_reads(self):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            (d / 'dm/tools').mkdir(parents=True)
            (d / 'dm/tools/docs_patches.py').write_text("OPTION_LEDGER = [('0100000000010000', 'DM_ONLY_OPT', {}), ('0100000000020000', 'DM_BOTH_OPT', {})]\nX = 'DM_NOT_OPT'\n", encoding='utf-8')
            (d / 'dm/host.c').write_text('read("DM_BOTH_OPT");\n', encoding='utf-8')
            (d / 'docs').mkdir()
            (d / 'docs/note.md').write_text('`DM_ONLY_OPT` and `DM_GONE`\n', encoding='utf-8')
            with mock.patch.object(env_switches, 'REPO', d), \
                    mock.patch.object(env_switches, 'tracked', lambda: ['dm/tools/docs_patches.py', 'dm/host.c', 'docs/note.md']):
                self.assertEqual(env_switches.ledger_options(), {'DM_ONLY_OPT', 'DM_BOTH_OPT'}, 'read from the source, not imported')
                reads, docs = env_switches.scan()
        self.assertEqual(reads, {'DM_BOTH_OPT': {'dm/host.c'}, 'DM_NOT_OPT': {'dm/tools/docs_patches.py'}}, 'only the option ledger\'s names lose docs_patches.py as a reader')
        self.assertEqual(set(docs), {'DM_GONE'}, 'a doc naming a profile option is not quoting a removed switch')

    def test_profile_options_of_the_repository(self):
        names = env_switches.ledger_options()
        self.assertIn('DM_LM3_FIXED_RES', names)
        reads, _ = env_switches.scan()
        self.assertNotIn('DM_LM3_FIXED_RES', reads, "Luigi's Mansion 3's option is applied by its option_patch rows, not read by the host")
        self.assertEqual(reads.get('DM_VK_TU_FLUSHALL'), {'dm/gfx/vk_android/vka_dev.c'}, 'an option the replay reads keeps its row, read where the code reads it')


class Gates(unittest.TestCase):
    def test_columns(self):
        self.assertEqual(env_switches.gate_problems({'DM_VK_FSR': ('3', '0.5', '2027-01-04')}), [])
        bad = env_switches.gate_problems({'DM_VK_FSR': ('0', 'on', '2027-02-30')})
        self.assertEqual([x.split(': ')[1].split(' ')[0] for x in bad], ['epoch', 'old_default', 'retire_by'], bad)

    def test_readers(self):
        self.assertIn('DM_VK_MESH: its default depends on the driver (vka_auto.h), so one old default cannot stand for it',
                      env_switches.gate_problems({'DM_VK_MESH': ('3', '1', '2027-01-04')}))
        audio = env_switches.gate_problems({'DM_AUDIO': ('3', '1', '2027-01-04')})
        self.assertIn('DM_AUDIO: nothing reads it through VKA_ENV, the only reader that applies default gates', audio)
        self.assertTrue(any(x.startswith('DM_AUDIO: read besides VKA_ENV') and 'dm/host/hle_audio.c' in x and '/tests/' not in x for x in audio), audio)
        self.assertIn('DM_VK_GPU_FLOOR_HI: its VKA_ENV reads do not share one number as their default, so one old default cannot stand for them',
                      env_switches.gate_problems({'DM_VK_GPU_FLOOR_HI': ('3', '2', '2027-01-04')}), 'a default that depends on the device')
        self.assertEqual(env_switches.gate_problems({'DM_VK_UBWC_RAWVIEW': ('3', '0', '2027-01-04')}), [], 'vka_dev.c and vka_tex.c read it through VKA_ENV, one default')

    def test_header(self):
        self.assertTrue(env_switches.gates_h({}).endswith('\n#define VKA_DGATES(X)\n'))
        self.assertTrue(env_switches.gates_h({'DM_VK_B': ('5', '0.5', '2027-01-04'), 'DM_VK_A': ('2', '1', '2027-01-04')})
                        .endswith('\n#define VKA_DGATES(X) \\\n    X("DM_VK_A", 2u, 1) \\\n    X("DM_VK_B", 5u, 0.5)\n'), 'by epoch')

    def test_window(self):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            self.assertEqual(env_switches.window(d), (0, 0), 'no table')
            (d / 'peanuts-docs/reference').mkdir(parents=True)
            table = d / 'peanuts-docs/reference/env_switches.tsv'
            table.write_text('name\tclass\tmeaning\nDM_VK_A\tswitch\tA.\n', encoding='utf-8')
            self.assertEqual(env_switches.window(d), (0, 0), 'a table without the gate columns')
            table.write_text(env_switches.HEAD + 'DM_VK_A\tswitch\tA.\t4\t1\t2027-01-04\nDM_VK_B\tswitch\tB.\nDM_VK_C\tswitch\tC.\t9\t\t2027-01-04\n', encoding='utf-8')
            self.assertEqual(env_switches.window(d), (0, 4), 'a gate needs its old default')
            (d / env_switches.RETIRED).write_text('name\tepoch\nDM_VK_OLD\t2\n', encoding='utf-8')
            self.assertEqual(env_switches.window(d), (2, 4))
            (d / env_switches.RETIRED).write_text('name\tepoch\nDM_VK_OLD\t2\nDM_VK_NEWER\t6\n', encoding='utf-8')
            self.assertEqual(env_switches.window(d), (6, 6), 'the newest epoch never falls when a gate retires')

    def test_gate_lag(self):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            for g, rows in (('A', 'name\tA\n'), ('B', 'name\tB\nbaseline\t2\n'), ('C', 'baseline\t5\nname\tC\n')):
                (d / g).mkdir()
                (d / g / 'game.tsv').write_text(rows, encoding='utf-8')
            (d / 'notes').mkdir()   # a folder without a game.tsv is no profile
            self.assertEqual(env_switches.gate_lag(0, d), ([], 3), 'no default gates')
            self.assertEqual(env_switches.gate_lag(2, d), (['A'], 3), 'a game without the row is at 0')
            self.assertEqual(env_switches.gate_lag(6, d), (['A', 'B', 'C'], 3))
        lag, n = env_switches.gate_lag(env_switches.window()[1])
        self.assertGreater(n, 0)
        r = subprocess.run([sys.executable, str(REPO / 'dm/tools/env_switches.py'), '--check'], capture_output=True, text=True, encoding='utf-8')
        self.assertIn(f'gate lag: {len(lag)} of {n} games have a baseline below the newest epoch', r.stdout)


if __name__ == '__main__':
    unittest.main()
