# The shader split's file readers: shader_split.py scan_file_in tries them in ORDER on every file job before it reads the file whole (scan_whole: BNSH, BAHS,
# MSHD, Unity, MGFX ... found inside any file). Each is a module ssr_<name>.py beside this one, so a new container format is a file of its own and one line
# here, not an edit of shader_split.py. Not a shader-chain file: no library's version depends on it; the split's reuse digest (shader_split.py
# digest_sources) follows these imports, so a change to a reader starts the kept scan results over, as a change to shader_split.py does.
#
# A reader module holds:
#   MAGICS   ((offset, bytes), ...): the magics it claims. An offset >= 0 is in the file's first 16 bytes (scan_file_in's head), and any one of them takes the
#            file; a negative offset is from the end of the file, which the reader checks itself (its takes and scan). () for a reader of archive jobs only
#   JOB      None: a file job or an archive job alike; '*': an archive job only (the job's third item, made by the reader's *_jobs in shader_split.py
#            scan_jobs); any other value: an archive job whose third item starts with that tag
#   takes    (optional) takes(ss, path, rel, head, args) → bool, in place of the MAGICS test when the claim is more than a magic in the head (a second
#            condition, a file name); JOB is still checked
#   scan     scan(ss, path, rel, head, args, found, trees) → scan_file's result (rel, uniq_keys(found), var_pairs(found), trees, or another extra), or None
#            when the file is not one after all: the next reader then tries it, with what found holds
#   SINGLE_STAGE (optional) the label tags of its shaders whose every shader is a program of one stage, as a main reader's
# ss is shader_split itself (its helpers, constants and the pool's state, looked up when called): a reader imports no shader_split. No two readers claim the
# same magic or tag (peanuts/tests/test_shader_readers.py, which also tries each reader's claim on a sample of its own).
# The order is the order the readers had in scan_file_in: a reader of '*' jobs comes before linkdata, the catch-all of archive jobs, and a reader of
# plain files that may give the file back (bnd2_v2, heaps, ycd, hvp, eabig, rdhs) before the ones a file of its kind could also look like.
#
# Readers of main's own data (MAIN, below): split_once calls scan_main on each main (one per build tag) after its built-in readers (BNSH, GLSLC,
# YEBIS, Retro) and before raw_shaders. A main reader module holds:
#   scan_main  scan_main(ss, img, label) → [(label, stage, control section, code area), ...]; [] at once for a main that is not one (a cheap test first:
#              it runs on every game's main)
#   TAG        the label tag of its shaders ('#<NAME>@'); SINGLE_STAGE (optional) the tags whose every shader is a program of one stage
#   KIND       (optional) its name in shader_map.tsv's kind line, shown only when one of its shaders is in the map
import ssr_vfs3, ssr_arh, ssr_nlg, ssr_idrk, ssr_trinity, ssr_pdat, ssr_zip, ssr_ue_legacy, ssr_ue_io, ssr_frostbite, ssr_pkz, ssr_cra, ssr_d3cpk
import ssr_ttdat, ssr_idcl, ssr_cpk, ssr_mvgl, ssr_kpka, ssr_smash_arc, ssr_drp, ssr_bdt, ssr_bl, ssr_tiger, ssr_vc2k, ssr_linkdata, ssr_bnd2_v2, ssr_bnd2, ssr_p3a, ssr_iga, ssr_rpf6, ssr_pkd, ssr_heaps, ssr_kt, ssr_ue3, ssr_telltale
import ssr_vc2k_main
import ssr_rfx
import ssr_rfrm, ssr_snowdrop, ssr_mtarc, ssr_bea, ssr_gfpak, ssr_vbf, ssr_ycd, ssr_hvp, ssr_eabig, ssr_fzlc, ssr_rdhs, ssr_nmpl

ANY_JOB = '*'
ORDER = (ssr_rfx, ssr_vfs3, ssr_arh, ssr_nlg, ssr_idrk, ssr_trinity, ssr_pdat, ssr_zip, ssr_ue_legacy, ssr_ue_io, ssr_frostbite, ssr_pkz, ssr_cra, ssr_d3cpk,
         ssr_ttdat, ssr_idcl, ssr_cpk, ssr_mvgl, ssr_kpka, ssr_smash_arc, ssr_drp, ssr_bdt, ssr_bl, ssr_tiger, ssr_vc2k, ssr_linkdata, ssr_bnd2_v2, ssr_bnd2, ssr_p3a, ssr_iga, ssr_rpf6, ssr_pkd, ssr_heaps, ssr_kt, ssr_ue3, ssr_telltale,
         ssr_rfrm, ssr_snowdrop, ssr_mtarc, ssr_bea, ssr_gfpak, ssr_vbf, ssr_ycd, ssr_hvp, ssr_eabig, ssr_fzlc, ssr_rdhs, ssr_nmpl)
MAIN = (ssr_vc2k_main,)
SINGLE_STAGE = tuple(t for m in MAIN + ORDER for t in getattr(m, 'SINGLE_STAGE', ()))
KINDS = tuple((m.KIND, m.TAG) for m in MAIN if getattr(m, 'KIND', None))
HEAD = 16   # the bytes of a file's start scan_file_in reads


class Reader:
    """One reader module, as scan_file_in tries it"""
    __slots__ = ('name', 'module', 'magics', 'job', 'head', 'own_takes', 'scan')

    def __init__(self, m):
        self.name, self.module = m.__name__.removeprefix('ssr_'), m
        self.magics, self.job, self.own_takes, self.scan = tuple(m.MAGICS), m.JOB, getattr(m, 'takes', None), m.scan
        self.head = tuple((o, b) for o, b in self.magics if o >= 0)

    def takes(self, ss, path, rel, head, args):
        if self.job is not None and not (len(args) > 2 and (self.job == ANY_JOB or args[2][0] == self.job)): return False
        if self.own_takes is not None: return self.own_takes(ss, path, rel, head, args)
        return not self.head or any(head[o:o + len(b)] == b for o, b in self.head)

    def __repr__(self): return f'Reader({self.name})'


READERS = tuple(Reader(m) for m in ORDER)


def scan(ss, path, rel, head, args, found, trees):
    """The result of the first reader that takes the file and does not give it back, or None (scan_file_in then reads the file whole)"""
    for r in READERS:
        if r.takes(ss, path, rel, head, args) and (res := r.scan(ss, path, rel, head, args, found, trees)) is not None: return res
    return None


def scan_main(ss, img, label):
    """The shaders the main readers (MAIN) find in one main's data, in MAIN's order"""
    out = []
    for m in MAIN: out += m.scan_main(ss, img, label)
    return out
