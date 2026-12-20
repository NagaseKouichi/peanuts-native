#!/usr/bin/env python3
# All of Mario's shaders → the "package directory" dmsh_build.py understands + the shader map + the translation query answer table (thread group / shared memory of compute shaders).
# Sources (a full scan, not relying on file names): every file under RomFS (a zstd file is decompressed first, whatever its name: Mario's .zs, Paper Mario: The Thousand-Year Door's .zst; Yaz0 is decompressed, SARC is expanded member by member) and ExeFS main (NSO, lz4-decompressed), looking for
#   · BNSH ('BNSH\0\0\0\0', carried by bfsha / particle effect esetb / UI layout blarc / embedded in main):
#       +0x60 grsc block; +0x7c variation count u32; +0x80 variation table pointer (pointers are relative to the BNSH start). A variation is 0x40 bytes; the binary program is at +0x10;
#       the binary program has 6 stage pointers from +0x08: vertex, hull, domain, geometry, pixel, compute; the stage code descriptor has +0x08 control pointer, +0x10 code area pointer, +0x18 code area length, +0x1c control length.
#   · BAHS (agl's sharcb: the agl / gsys resource packs, GameAglShader in the Secred pack): file header +0x1c code region start, +0x18 code region length;
#       each binary entry in the table area is 16 bytes {code offset (relative to the code region, 0x100-aligned), 0, control length 0x880 / 0x88c (3D World 0x848), signed offset of the control relative to this entry's address}.
#       Control sections are shared between programs, so pairing goes by entry, never by finding code from a control; entries are recognized by a triple check of "control magic + code magic + consistent lengths".
#   · Unity (UnityFS bundles and the serialized files under Data, read by unityfs.py): the Switch subprograms of each Shader object; the program code = a 0x60 header + one block per stage.
#       The header is 4 i32 ×6 arrays indexed by NVN stage (0 vertex 1 pixel 2 geometry 3 hull 4 domain 5 compute): [0] unused (0 or a scratch size), [1] block offset (from +0x60, -1 = no such stage), [2] control length, [3] code length;
#       block = control section + code area. A program's vertex / pixel stages form a pair. The game's own serialized files (data.unity3d, unity default resources) carry no type trees and borrow the bundles' Shader type tree of the same hash (second pass),
#       or take the layout unityfs.py has for that hash (KNOWN_TREES) when no bundle has one (Brain Memory Training Academy, Unity 2022.3: no bundles at all)
#       Before 2019.3 (Cuphead, Unity 2017.4; found by armyja, GitHub pull request #2) a subprogram holds one stage: program code = a 0x10 header {?, ?, control length, code length} + control section
#       + code area, and the stage is not in the code but in the Shader's m_ParsedForm (unity_stages). Its pass's pixel-input cover supplies the vertex padding pairs (unity_pass_pairs)
#       Unity 2022 (Ace Attorney Investigations Collection, 2022.3) keeps the 0x60 header in the program code, but the blob also holds parameter entries, which unity_code_blobs leaves out
#       A game's own GLSLC outputs in a TextAsset are read too (FINAL FANTASY CRYSTAL CHRONICLES Remastered Edition, Unity 2018.4: shader.switch.vfxsb, unity_text_glslc)
#   · MSHD (MercurySteam, Metroid Dread system/shd/*.bshdat): each stage = a control section (+0x20 = control length; sometimes a small compiler option table follows) + the code area starting at the next code header;
#       NV assembly text follows the first 0x880 bytes of the control section, and SASS disassembly text follows the code area. All 478 files hold "vertex, pixel" in pairs (1, 2 or 4 pairs), paired two by two in order
#   · G2S (Koei Tecmo's KTGL, Hyrule Warriors: Age of Calamity): GLSLC compiler outputs inside the IDRK entries of the RDB data files (zlib in chunks), see idrk_shaders;
#       ROMANCE OF THE THREE KINGDOMS 8 REMAKE's newer RDB keeps them in .fdata files (a PDRK header, then IDRK entries of zlib or LZ4 chunks)
#   · SPKG (the older KTGL of Fire Emblem: Three Houses): shader packages of G2S containers, loose and inside the LINKDATA archive DATA0.bin / DATA1.bin, see kt_shaders and linkdata_jobs
#       DEAD OR ALIVE Xtreme 3 Scarlet's data_NN.lnk carry their index inside, with entries of 0x10-aligned zlib chunks, see linkdata_entries and kt_lnk   # PEANUTS(upstream-candidate)
#   · SDF (Capcom's RE Engine, Monster Hunter Rise): shader definitions inside the PAK archives (KPKA, entries zstd / deflate compressed), only the newest copy of each path, see kpka_jobs and sdf_shaders
#   · Trinity packs (Game Freak, Pokémon Legends: Z-A): BNSH inside the files of arc/data.trpfs (Oodle Mermaid, decoded by the game's own decoder in the Mac host), see trpfs_jobs and trinity_shaders
#   · SPK (Capcom's MT Framework, The Great Ace Attorney Chronicles): the shader package inside an ARC archive (zlib entries), code area + control section per shader, see mtarc_members and mtspk_shaders
#   · BEA (NintendoWare Bezel Engine archives, Big Brain Academy: Brain vs. Brain): BNSH in the .bfsha entries of the archives (zstd entries), see bea_members
#   · MGFX (MonoGame effects, Celeste, Bastion): the effects in its XNB files and SpriteBatch's in main, each shader a control section and a code area (version 5: a whole GLSLC output), see mgfx_effect
#   · dvdbnd (FromSoftware, Dark Souls Remastered): GLSLC outputs in the BND3 archives (DCX zlib entries) of the .bdt files, indexed by the .bhd5 beside each, see bhd5_entries and bdt_shaders
#   · data.arc (Super Smash Bros. Ultimate, smash_arc.py): GLSLC outputs in its SSBH shader databases and BNSH in its effects and UI layouts, each of its current files (zstd) scanned, see smash_arc_jobs
#   · PKZ (PlatinumGames, Bayonetta 3): shader objects (VSO / PSO / CSO / HSO / DSO, a control section and a code area each) in the DAT archives of the PKZ entries (Oodle Kraken, decoded by the
#       game's own decoder in the Mac host), see pkz_entries, pgdat_members and pg_shader
#   · CRA (Camelot, Mario Tennis Fever): BNSH in the FSHA, VFXB and SARC members of the NARC containers in rom:/42, its files scrambled and listed only in the NRO the game decodes at run time, see cra.py and cra_jobs
#   · CPK (CRI's file system, Bayonetta 2): BNSH files ('.vso' / '.pso') in the PlatinumGames DAT archives of the CPK entries (CRILAYLA entries, cpk.py), see cpk_jobs
#       NieR:Automata's DAT members instead prefix length-delimited NVN code and control sections with a binding table (pg_sized_shader)
#   · HNSHV002 (Needle, Persona 5 Royal): NVN section descriptors in the shader containers embedded in main and the GSC files of its CPK archives, see needle_shaders
#   · GFPAK (Game Freak, Pokémon Sword, Pokémon Legends: Arceus): BNSH entries of the archives under bin/archive (Sword's LZ4; Arceus's Oodle Kraken, decoded by the game's own decoder in the Mac host), see gfpak_members
#   · DRPF (New Pokémon Snap): the entries of its 1,034 .drp files, each decrypted in one XorShift stream under a seed the entry carries (drp.py), its Oodle payload decoded by the game's own
#       decoder in the Mac host (or the ooz worker, DM_OODLE_OOZ) and checked against its seed, then scanned like a loose file (the shaders are GLSLC outputs in the SSBH shader databases of
#       its .nushdb entries), see the DRPF branch of scan_file_in and drp.py   PEANUTS(upstream-candidate)
#   · .tfxo (Silicon Studio's YEBIS post effects, Pokémon Sword): control sections each followed by its code area, in a zlib stream in main, see tfxo_streams and tfxo_shaders
#   · control sections loose in main, in no GLSLC output or BNSH file (Advance Wars 1+2: Re-Boot Camp's Bink 2 shaders): paired with their code areas by data records or adjacency, see raw_shaders
#   · SNVN (Retro Studios, Donkey Kong Country: Tropical Freeze, Metroid Prime Remastered): zlib program records in the SNVN chunks of MaterialArchive.arc, of the MTRL resources in its
#       .pak archives and of the startup material archive LZSS-compressed in main, see rfrm_shaders and retro_main_forms
#   · REDengine 3 (The Witcher 3): GLSLC outputs in RDHS material caches and FZLC static caches, see rdhs_shaders and fzlc_shaders   PEANUTS(upstream-candidate): nxnative a4c82979
#   · BERG (Snowdrop, Mario + Rabbids Sparks of Hope): shader objects in the individually zstd-compressed records of its SDF data slices, see snowdrop_shaders; older slices (South Park: The Fractured But Whole) store each shader cache file as a bare zlib stream, see snowdrop_zlib   PEANUTS(upstream-candidate)
#   · bnd2 (Criterion's Bundle 2, Need for Speed: Hot Pursuit Remastered): whole GLSLC outputs in the zlib resources of SHADERS.BNDL, see bnd2_resources and bnd2_shaders
#   · Heaps (Dead Cells): whole GLSLC outputs in base64 after the GLSL of the engine's shader cache (shaders.cache.nx), inside its PAK archive, see heaps_pak_files and heaps_shaders
#   · igArchive (Vicarious Visions' Alchemy, Crash Team Racing Nitro-Fueled): whole GLSLC outputs in the shader .igz files of its .pak archives (LZMA in 0x8000-byte blocks), see iga_entries and iga_shaders   PEANUTS(upstream-candidate)
#   · Frostbite (EA SPORTS FC 27): the CompiledBytecode resources of the bundles its superbundle tables (.toc) list, in its cas files (Oodle Leviathan, decoded by the game's own decoder in the
#       Mac host), each a VNVN record with one code area and control section (frostbite.py), see frostbite_jobs and frostbite_shaders
#   · PDAT (the engine with the namespace phx, Kirby Air Riders): flatbuffer records tagged PMAP, zstd frames in the .dat archives, each holding a program's control sections and code areas, see pdat_jobs and pdat_shaders
#   · Unreal Engine 3 (Batman: Arkham Knight): shader records in its global shader cache (BMSG) and in the packages (the combined shader cache), whose compressed chunks are Oodle blocks decoded by the game's own decoder in the Mac host, see ue3_body and ue3_shaders
#   - HVP (Blobfish's Godot 3.6 builds, Brotato): {code length, control length, code area, control section} records in the SERZ shader packages (.zfx) of boot.hvp (LZO1X entries),
#       vertex i paired with pixel i, see hvp.py and hvp_shaders   PEANUTS
#   - YCD (Yacht Club Games, Mina the Hollower): {control length, code length, control section, code area} members of the .pak.yc member tables, paired by the shader.db member, see ycd.py and ycd_shaders   PEANUTS
#   - TAFS (Crystal Dynamics, Tomb Raider: Definitive Edition): BAAD entries, each a code area and its control section, in the CDRM-compressed type 9 sections of the DRM records
#       its .tiger sets index (TAFS version 3, DRM version 22), see ssr_tiger.py
# The readers of a whole file by its magic (archives and containers, most of the list above) are shader_readers.py's, one ssr_<name>.py each: a new one is a file of its own
# Code area: 0x30 header + (graphics) 0x50 SPH + instructions; header magic 0x12345678 for graphics, 0x12345679 for compute. The control section starts with 0x98761234, +0x704 = code area length,
#   +0x700 = start of the c1 constant segment within the code area; for compute +0x748 thread group xyz (u32 ×3), +0x754 shared memory bytes (checked one by one against PC reflection on D2R's 22 compute shaders).
# Stage: BNSH uses the stage slot; BAHS uses bits 10..13 of SPH word 0 (1 vertex 2 hull 3 domain 4 geometry 5 pixel), and a compute header means compute.
# Key = sha256(first 0x880 bytes of the control section (its own length when control +0x20 says it is shorter, see ctl_len) + code area)[:16], the same as the host's prog_get: in this game many shaders share a control section but differ in code
#   (SecredUber's 16600 stage shaders have only 3079 distinct control sections, with 6367 cases of same control, different code), so hashing the control alone picks the wrong library.
# Output: <package dir>/<stage>_<source group>.bin, each record = 'BTCDBTCD' + header (+0x28 control length, +0x2c code length) padded to 0x38 + code area + control section, one copy per key;
#   map rows have the same columns as D2R's shader_map.tsv (column 5 records where the key first appeared); the answer table has one row per compute shader {"local", "shared"} (shared memory rounded up to 16 bytes, as D2R did).
# Usage: shader_split.py <RomFS dir> <ExeFS main> <output package dir> <output map> <output answer table> [<output pair table> [<output pipeline pair table (pso_pairs.tsv)> [<DLC RomFS dirs, comma-separated; or <index>=<dir> each, LIST_SEP-separated (dlc_roots)>]]]   Environment J=concurrency (default 8)
#   With an update: give RomFS and main as comma-separated lists (base game first, e.g. data/v0/RomFS,data/v327680/RomFS); the output is the union of both versions (see main())
#   Unity type trees need Unity's common string table, which is taken from the first main
#   A RomFS or main may be in a NUP file (peanuts-docs/development/android/NUP.md): `game.nup:update/458752/romfs` and `game.nup:update/458752/exefs/main`, read in place through romfs.py; a RomFS given
#   as `game.nup` or `game.nup:<selector>` is that package's romfs (the highest update's, else the base's, for a bare file)
#   Environment DM_SPLIT_RESUME=<dir>: the scan resumes by file (ScanCache): a split stopped part way (the phone's thermal or battery pauses, a kill, a reboot) scans again only the files it had not finished
#   Environment DM_SPLIT_TARGETED=1 (the phone's split, PackService; pack_android.py's): when each main's build is one of the profile's build rows, only the RomFS files its
#   shader_map.tsv names (a member's source: the RomFS file it is in) and its shader_files.tsv lists are scanned, and that result is kept only when its tables are the profile's
#   byte for byte; otherwise, or when the profile has no map, every file is scanned, with a 'targeted split: not taken, <why>' line (profile_files, profile_differs). The
#   outputs are the full scan's either way. With DM_SPLIT_RESUME the two scans keep their results apart (<dir>/targeted, <dir>/full), and a targeted scan that differed is
#   not tried again on the same inputs (<dir>/targeted.failed)
#   Environment DM_SPLIT_FILES=<file>: also write the RomFS files any shader was found in, first appearances or not (a profile's shader_files.tsv, from a full split)
#   Environment DM_SPLIT_SELECTED=1 (the phone's split of a profile with a selected set, PackService): the package keeps the code of only the profile's shader_seen.tsv keys and the pixel
#   shaders paired with them (what vk_android_build.py builds from a key list); every other shader's record is empty (KEEP, Shaders). The tables (shader_map.tsv ...) are those of a full split
#   PEANUTS: DM_SPLIT_DIRECT (with DM_SPLIT_TARGETED=1; see map_sources/direct_targets/direct_file below) and DM_SPLIT_WORKER/DM_UE_DECODE (see pool/_pool_init and
#   main's ue_ondevice.decode below) are the on-device split's own environment, needed because the phone's split runs through PackService rather than the Mac tooling.
#   Environment DM_SPLIT_DIRECT=1 (with DM_SPLIT_TARGETED=1; the phone's split): a file whose map sources all name a container with its offset (#BNSH@, #BAHS@, #IDRK@) is read at those
#   containers only, not whole (direct_targets, direct_file); its tables must still be the profile's, else the targeted scan of the whole files follows (log: 'direct split: ...')
# Memory: the shaders are deduplicated by key as they are found (Shaders), and a large compressed container is inflated into a temporary file rather than memory (idrk_shaders); a file of
#   RomFS over LARGE bytes prints 'progress: <done>/<total> <n>%' as it is read, when the scan runs in this process (J=1)
#   Environment DM_SPLIT_WORKER=<command> (the phone's split, PackService): the pool's workers (J > 1) are processes of that command, which runs Python as `python3 -c` does, fed over pipes
#   (split_pool.py; the phone's Python has no python executable and no _multiprocessing: dm/peanuts/pack_worker's nxpack_worker through /system/bin/linker64); unset, concurrent.futures' process pool
# Pair table: (vertex key, pixel key) of every BNSH variation (every Unity program); dmsh_build uses it to give vertex shaders the outputs their pixel shaders read but they do not write (see dmsh_build.py vs_pad)
import base64, collections, concurrent.futures as cf, functools, glob, hashlib, io, json, os, pickle, posixpath, re, struct, subprocess, sys, time, zlib   # PEANUTS(upstream-candidate): posixpath for pak paths on Windows
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '../../tools'))
from typing import NoReturn, cast   # PEANUTS(upstream-candidate): profile_files validates the targeted main build IDs
from romfs import os, open, is_image
import nup
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../games')); import game as _game
from profile_guess import glsl_sources
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import uepak
import shader_readers   # the archive and container readers scan_file_in tries by magic (ssr_<name>.py beside this file)
GAME = _game.load()   # the current game profile (DM_GAME, required): source group rules and the table header note
# shader_groups is optional: without it every source is in the group "other" (group()). A profile of a game that draws through the Vulkan or OpenGL layer has none
# (Hades, Balatro, Super Mario Galaxy 1 and 2): the split stopped with a KeyError before reading a file, so those games did not build (issue #1388)
GROUPS, NOTE = GAME.pairs('shader_groups', ''), GAME.get('shader_note')
KEY_SKIP = tuple(int(x, 0) for x in GAME.get('shader_key_skip', '0+0').split('+'))   # control bytes the keys hash as zeros (key_ctl); dm/games/game.py checks the form
# The sources are what the game files hold, with no profile switch: GLSLC outputs in main (glslc_shaders), the outputs the game compiles at run time when a capture is there (DM_GLSLC_CAPTURE,
# hle_glslc.c), the shader code archives of Unreal paks once decoded on the Mac (uepak.py, DM_OODLE_JOB, hle_oodle.c), the NSP script deciding from the files which of these two to make; and shaders the
# host saved when the map did not have them (DM_NVN_SHDUMP, read from <version dir>/nvn_shdump or DM_NVN_SHDUMP_DIR: nvn_dumps)

CTL_MAGIC, GFX_MAGIC, CS_MAGIC = bytes.fromhex('34127698'), bytes.fromhex('78563412'), bytes.fromhex('79563412')
STAGES = ['vs', 'hs', 'ds', 'gs', 'ps', 'cs']
# An NVN2 BNSH program has stage slots past those six: 7 holds the task shader and 8 the mesh shader (The Legend of Zelda: Ocarina of Time's Model and Foliage .bfsha,
# 1,699 task and 1,739 mesh shaders; read from the six slots alone, every mesh-shaded draw was missing from the map and dropped). Slot 6 has not been seen used
NVN2_SLOTS = [None, None, None]
SPH_STAGE = {1: 'vs', 2: 'hs', 3: 'ds', 4: 'gs', 5: 'ps'}
def sph_stage(code):
    """A graphics code area's stage from its SPH word 0: shader type in bits 10..13. Catherine: Full Body's GLSLC (SDK 8.2.1, GPU code version 1.15) writes 0 there in every vertex shader
    (word 0 = 0x0061: SPH type 1 VTG, version 3), in its shaders_binary files and in what it compiles at run time, where every other game's vertex shaders have 1 (0x0461); Ryujinx's ShaderHeader
    reads a graphics header's 0 as a vertex shader as well, so it is one here"""
    if len(code) < 0x34: return None   # shorter than the header and SPH word 0
    w = struct.unpack_from('<I', code, 0x30)[0]
    return 'vs' if (w >> 10) & 0xf == 0 and w & 0x1f == 1 else SPH_STAGE.get((w >> 10) & 0xf)
STAGE_NAME = {'vs': 'vertex', 'hs': 'hull', 'ds': 'domain', 'gs': 'geometry', 'ps': 'pixel', 'cs': 'compute', 'ts': 'task', 'ms': 'mesh'}   # shader_map.tsv column 3 (task / mesh: NVN2 only)

def red(msg) -> NoReturn: sys.exit('[RED] ' + msg)


def stage(text):
    """'stage: <text>': the phase the split is in, which Prepare's card shows after "Finding the shaders" (PackService, Job.stepNote); its progress lines then count it"""
    print(f'stage: {text}', flush=True)

def field(d, fmt, at, where):
    """struct.unpack_from(fmt, d, at) of a field a header or table points at: red() naming where and the offset when it is not inside d (a damaged or cut file)"""
    if not 0 <= at <= len(d) - struct.calcsize(fmt): red(f'{where}: {struct.calcsize(fmt):#x} bytes at {at:#x} lie outside the {len(d):#x} bytes there are')
    return struct.unpack_from(fmt, d, at)

def span(d, at, n, where):
    """d[at:at + n], or red() naming where when the range is not inside d (a slice would silently come out short)"""
    if not (0 <= at and 0 <= n <= len(d) - at): red(f'{where}: {n:#x} bytes at {at:#x} lie outside the {len(d):#x} bytes there are')
    return d[at:at + n]

def zstd_mod():
    """The zstd module: compression.zstd from Python 3.14, its backport before (pip install backports.zstd), the same API"""
    try: from compression import zstd
    except ImportError:
        try: from backports import zstd
        except ImportError: red(f'Python {sys.version_info[0]}.{sys.version_info[1]} has no compression.zstd (3.14+): pip install backports.zstd')
    return zstd

NVN2_KEY_CTL = 0x48
def nvn2_ctl(ctl):
    """An NVN2 (Switch 2) control section: version 0xc9 at +4, the code area's length at +0x44 (dmsh_ampere.py). +0x30 holds the section's length in BNSH files (0xd8; 0xd0 in
    effects, 0x930 / 0x338 in sead's primitive drawer) and 0 in agl's BAHS files and in memory, so the key takes the first 0x48 bytes with +0x30 as zero (the host's keys_hash)"""
    return len(ctl) >= NVN2_KEY_CTL and ctl[:4] == CTL_MAGIC and ctl[4:8] == b'\xc9\0\0\0'

def ctl_len(ctl):
    """Number of control bytes in the key: an NVN2 section's own length (+0x30; the host's keys_hash takes the same); else control +0x20 holds the section's own length. Every control section of Mario, Fire Emblem Engage, Metroid Dread and 13 Sentinels is at least 0x880 bytes, so the first 0x880 are used;
    SDK 10's Super Mario 3D World + Bowser's Fury has 2,888 that are only 0x850 bytes (the bfsha in ShaderData, 6 layouts), with other data right after them, so only their own length is used (the same as the host's keys_hash)"""
    if nvn2_ctl(ctl): return NVN2_KEY_CTL
    n = struct.unpack_from('<I', ctl, 0x20)[0]
    return n if 0x760 <= n < 0x880 else 0x880

def key_ctl(ctl):
    """The control bytes in the key: ctl_len of them, with the profile's shader_key_skip range as zeros (the host's keys_hash does the same). Batman: Arkham Knight's engine shares one control section
    among shaders whose sections differ only in GLSLC's compile information (+0x778..+0x791, +0x7d0..+0x7e7; its shader_key_skip 0x770+0x78): masked, its 24,721 sections are 5,615"""
    c = ctl[:ctl_len(ctl)]
    if nvn2_ctl(ctl): return c[:0x30] + bytes(4) + c[0x34:]
    return c[:KEY_SKIP[0]] + bytes(KEY_SKIP[1]) + c[KEY_SKIP[0] + KEY_SKIP[1]:] if KEY_SKIP[1] and KEY_SKIP[0] + KEY_SKIP[1] <= len(c) else c

def skey(ctl, code):
    return hashlib.sha256(key_ctl(ctl) + code).hexdigest()[:16]

def same_shader(a, b):
    """Two copies of one key hold the same shader: the code areas are equal, and so are the control sections up to their own length (control +0x20). Pokémon Legends: Z-A's UI layout archives
    (__ArchiveShader.bnsh inside the .truiv packs) give 104 KB control sections whose stage descriptor length runs 456 bytes past their own length, and those trailing bytes differ between copies"""
    (ca, ka), (cb, kb) = a, b
    n = struct.unpack_from('<I', ca, 0x20)[0] if len(ca) >= 0x24 else len(ca)
    n = n if 0x760 <= n <= min(len(ca), len(cb)) else max(len(ca), len(cb))
    if nvn2_ctl(ca): return ka == kb and key_ctl(ca) == key_ctl(cb)
    o, ln = KEY_SKIP
    if ln and o + ln <= n: ca, cb = ca[:o] + ca[o + ln:n], cb[:o] + cb[o + ln:n]; n = n - ln   # shader_key_skip: the bytes the key leaves out may differ
    return ka == kb and ca[:n] == cb[:n]

def shader_sig(ctl, code):
    """same_shader as a digest: two copies of one key are the same shader when their digests are equal, so a copy whose bytes are no longer kept (an empty record's, KEEP)
    can still be compared. The code area, and the control section up to its own length (with shader_key_skip's bytes left out; an NVN2 one as its key takes it)"""
    if nvn2_ctl(ctl): c = b'N' + key_ctl(ctl)
    else:
        n = struct.unpack_from('<I', ctl, 0x20)[0] if len(ctl) >= 0x24 else len(ctl)
        n = n if 0x760 <= n <= len(ctl) else len(ctl)
        o, ln = KEY_SKIP
        c = b'C' + (ctl[:o] + ctl[o + ln:n] if ln and o + ln <= n else ctl[:n])
    return hashlib.sha256(struct.pack('<QQ', len(code), len(c)) + code + c).digest()

def package_record(ctl, code):
    """A shader's record in the package: 'BTCDBTCD', +0x28 control length, +0x2c code length, padded to 0x38, then the code area and the control section"""
    rec = bytearray(b'BTCDBTCD' + bytes(0x30)); struct.pack_into('<2I', rec, 0x28, len(ctl), len(code)); rec += code + ctl
    return rec

EMPTY_RECORD = b'BTCDBTCD' + bytes(0x30)   # a shader whose code the package does not keep (DM_SPLIT_SELECTED): no code area, no control section; it keeps the map's numbering

def record_problem(ctl, code):
    """Why the shader's record would not read back as one record (dmsh_build.py cuts the package at each 'BTCDBTCD' and the record at the control magic), or None"""
    rec = package_record(ctl, code)
    if rec.find(CTL_MAGIC) != 0x38 + len(code): return 'the control magic appears in the code area, dmsh_build would split the record wrongly'
    if rec.count(b'BTCDBTCD') != 1: return 'the record separator appears inside the record'
    return None

def keep_set():
    """DM_SPLIT_SELECTED=1: the keys whose code the package keeps, the profile's shader_seen.tsv (peanuts-docs/development/android/SHADERS.md, Selected shaders) and the pixel shaders its shader_pairs.tsv and
    pso_pairs.tsv pair them with (dmsh_build.py build_keys, as vk_android_build.py takes a key list); None (every shader) without it or without a selected set.
    Pokémon Pokopia's 2.38 GiB .fdata holds 203,120 GLSLC outputs (5.9 GiB of control sections and code areas, 125,950 keys); kept whole, the phone's split ran out of memory there"""
    if os.environ.get('DM_SPLIT_SELECTED') != '1' or not os.path.isfile(GAME.table('shader_seen.tsv')): return None
    keys = {m[0] for ln in open(GAME.table('shader_seen.tsv')) if (m := re.match(r'[0-9a-f]{16}\b', ln))}
    pairs = collections.defaultdict(set)
    for t in ('shader_pairs.tsv', 'pso_pairs.tsv'):
        if os.path.isfile(GAME.table(t)):
            for ln in open(GAME.table(t)):
                if ln.strip() and not ln.startswith('#'): v, ps = ln.split()[:2]; pairs[v].add(ps)
    return keys | {ps for v in keys for ps in pairs.get(v, ())}

KEEP = keep_set()

def entry(where, st, ctl, code, key):
    """One key's value in a scan's results: (where, stage, control section, code area, (shader_sig, record_problem, kept)). A shader whose code the package does not keep
    (KEEP) keeps only what the tables need of it: the first 0x80 bytes of its code area (a pixel shader's SPH input map: ps_inputs, mesh_facts) and of its control section
    (0x760 of a compute shader's: its thread group and shared memory). Task and mesh programs are kept whole (mesh_facts reads their code)"""
    meta = (shader_sig(ctl, code), record_problem(ctl, code))
    if KEEP is not None and key not in KEEP and st not in ('ts', 'ms'): return (where, st, ctl[:0x760 if st == 'cs' else 0x80], code[:0x80], meta + (False,))
    return (where, st, bytes(ctl), bytes(code), meta + (True,))

class Shaders:
    """The shaders a scan finds, one entry per key as they come (entry): the readers append (where, stage, control, code) here as to a list, and a copy of a key already
    found is compared and dropped at once instead of kept until the file ends (Pokopia's .fdata: 203,120 outputs, 125,950 keys). len() counts what was appended,
    as a list's would. A key found twice with other bytes ends the split (as uniq_keys did). .uniq: {key: entry}; .seen: (where, stage, key) of every one, for var_pairs"""
    def __init__(self): self.uniq, self.seen = {}, []
    def append(self, item):
        where, st, ctl, code = item
        key = skey(ctl, code); self.seen.append((where, st, key))
        old = self.uniq.get(key)
        if old is None: self.uniq[key] = entry(where, st, ctl, code, key)
        elif old[4][0] != shader_sig(ctl, code): red(f'key {key} is the same but the control section or code area differs ({where})')
    def extend(self, items):
        for x in items: self.append(x)
    def __iadd__(self, items): self.extend(items); return self
    def __len__(self): return len(self.seen)

def check(where, st, ctl, code):
    """control section and code area consistent; returns the reason if not"""
    if ctl[:4] != CTL_MAGIC or len(ctl) < 0x24 or len(ctl) < ctl_len(ctl): return 'bad control section'
    if nvn2_ctl(ctl):   # NVN2: Ampere code, a 0x80-byte SPH and no code header; the control section names the code area's length at +0x44 (dmsh_ampere.py)
        return None if struct.unpack_from('<I', ctl, 0x44)[0] == len(code) else 'control +0x44 does not match the code area length'
    # a compute code area may have no header (SDK 10's Super Mario 3D World + Bowser's Fury and D2R: instructions start at +0; dmsh_build strips only a 0x12345679 header)
    if st == 'cs' and code[:4] in (CS_MAGIC, GFX_MAGIC) and code[:4] != CS_MAGIC or st != 'cs' and code[:4] != GFX_MAGIC: return 'code area header magic does not match the stage'
    if struct.unpack_from('<I', ctl, 0x704)[0] != len(code): return 'control +0x704 does not match the code area length'
    return None

def bnsh_shaders(d, base, label):
    where = f'{label} BNSH @{base:#x}'
    if d[base + 0x60:base + 0x64] != b'grsc': red(f'{where} has no grsc block')
    nvar, pvar = field(d, '<IQ', base + 0x7c, f'{where} grsc')
    out = []
    for v in range(nvar):
        prog = field(d, '<Q', base + pvar + 0x40 * v + 0x10, f'{where} variation {v}')[0]
        if not prog: continue
        for si in range(len(STAGES) + len(NVN2_SLOTS)):
            st = STAGES[si] if si < len(STAGES) else NVN2_SLOTS[si - len(STAGES)]
            sc = field(d, '<Q', base + prog + 8 + 8 * si, f'{where} variation {v} program')[0]
            if not sc: continue
            if st is not None:
                pctl, pcode, ncode, nctl = field(d, '<QQII', base + sc + 8, f'{where} variation {v} {st}')
            else:   # past the six NVN stages: a slot only an NVN2 program has, taken when it holds an NVN2 control section (an NVN program's words there are not stage records)
                if base + sc + 0x20 > len(d): continue
                pctl, pcode, ncode, nctl = struct.unpack_from('<QQII', d, base + sc + 8)
                if not (0x48 <= nctl < 0x10000 and base + pctl + nctl <= len(d) and base + pcode + ncode <= len(d)) or not nvn2_ctl(d[base + pctl:base + pctl + nctl]): continue
                st = nvn2_stage(d[base + pctl:base + pctl + nctl], d[base + pcode:base + pcode + ncode])
                if st not in ('ts', 'ms'): red(f'{where} variation {v}: NVN2 stage slot {si} holds a {st} shader, not a task or mesh shader')
            ctl, code = span(d, base + pctl, nctl, f'{where} variation {v} {st} control section'), span(d, base + pcode, ncode, f'{where} variation {v} {st} code area')
            why = check(label, st, ctl, code)
            if why: red(f'{label} BNSH @{base:#x} variation {v} {st}: {why}')
            if nvn2_ctl(ctl) and len(ctl) > 0x56 and NVN2_CTL_STAGE.get(ctl[0x56]) in ('ts', 'ms'): st = NVN2_CTL_STAGE[ctl[0x56]]   # filed in a graphics slot
            out.append((f'{label}#BNSH@{base:#x}#var{v}', st, ctl, code))
    return out

NVN2_CTL_STAGE = {5: 'cs', 6: 'ts', 7: 'ms'}   # NVN2 control +0x56: 0 vertex, 1 pixel, 5 compute, 6 task, 7 mesh
def nvn2_stage(ctl, code):
    """An NVN2 shader's stage: compute, task and mesh by the control section's stage byte (+0x56), else the SPH at the code area's start (no code header). A task or mesh
    code area carries an SPH that says vertex or domain (Mario Kart World 1.8.0: 7 task programs as vertex, 19 mesh programs as vertex or domain), so the SPH alone files
    them under the wrong stage (peanuts-docs/reference/shaders.md "NVN2 task and mesh programs filed under their SPH's stage")"""
    if len(ctl) > 0x56 and ctl[0x56] in NVN2_CTL_STAGE: return NVN2_CTL_STAGE[ctl[0x56]]
    return sph_stage(bytes(0x30) + code[:4]) if len(code) >= 4 else None

def shn_shaders(d, label):
    """Shin'en's SHN! resources: three {offset, stored length, length} triples at +4, +0x18 and +0x24 name metadata, relocations and GPU data, raw or LZ4 blocks when lengths differ.
    SHDROUNC objects in the metadata (loose shaders and SCENOUNC models) have a variant count at +0xc and an absolute metadata offset at +0x30 to nine 0x50-byte stage records per
    variant: {u64 GPU offset, u64 control offset}, then code/control lengths at +0x40. Relocations are for the game's CPU pointers; these offsets are read before relocation.
    Verified against Fast Fusion's loose shaders, embedded scene programs and the control keys and GPU bytes captured at startup (see the game's note).
    Decode GPU data only after finding shader objects: texture resources use the same wrapper but their large pixel payloads hold no shaders."""
    import lz4.block
    span(d, 0, 0x44, f'{label} SHN! header')
    def block(at):
        off, stored, size = field(d, '<III', at, f'{label} SHN! block')
        if stored and off < 0x44: red(f'{label} SHN! block at {at:#x}: data overlaps the header')
        raw = span(d, off, stored, f'{label} SHN! block at {at:#x}')
        if stored == size: return raw
        # LZ4's match-length extensions add at most 255 decoded bytes per stored byte. Reject a damaged length before the decoder allocates it.
        if not stored or size > 255 * stored: red(f'{label} SHN! block at {at:#x}: impossible LZ4 length {size:#x} for {stored:#x} bytes')
        try: raw = lz4.block.decompress(raw, uncompressed_size=size)
        except lz4.block.LZ4BlockError as e: red(f'{label} SHN! block at {at:#x}: invalid LZ4 data: {e}')
        if len(raw) != size: red(f'{label} SHN! block at {at:#x}: decoded {len(raw):#x} bytes, expected {size:#x}')
        return raw
    meta = block(4)
    objects = [m.start() for m in re.finditer(b'SHDROUNC', meta)]
    if not objects: return []
    data, out = block(0x24), []
    for h in objects:
        count = field(meta, '<I', h + 0xc, f'{label} SHDROUNC header')[0]
        table = field(meta, '<Q', h + 0x30, f'{label} SHDROUNC header')[0]
        span(meta, table, count * 9 * 0x50, f'{label} SHDROUNC stage table')
        for v in range(count):
            for slot in range(9):
                r = table + (v * 9 + slot) * 0x50
                k, c = struct.unpack_from('<QQ', meta, r)
                if not c: continue
                nk, nc = struct.unpack_from('<II', meta, r + 0x40)
                ctl = span(meta, c, nc, f'{label} SHDROUNC control section')
                code = span(data, k, nk, f'{label} SHDROUNC code area')
                if not nvn2_ctl(ctl): red(f'{label} SHDROUNC: invalid NVN2 control section at {c:#x}')
                st = nvn2_stage(ctl, code)
                why = check(label, st, ctl, code) if st else 'unknown shader stage'
                if why: red(f'{label} SHDROUNC variant {v} slot {slot}: {why}')
                out.append((f'{label}#SHN@{h:#x}#var{v}', st, ctl, code))
    return out

def bahs_shaders(d, label):
    rsz, region = field(d, '<II', 0x18, f'{label} BAHS header')
    if region + rsz > len(d): red(f'{label} BAHS code region out of bounds')
    found = []
    for a in range(0, region - 16, 4):
        off, z, csz, rel = struct.unpack_from('<IIIi', d, a)
        nvn2 = 0x48 <= csz < 0x10000 and 0 <= a + rel and a + rel + csz <= region and nvn2_ctl(d[a + rel:a + rel + csz])
        # control length: Mario 0x880 / 0x88c, 3D World's BAHS version 9 0x848; NVN2 (Donkey Kong Bananza's agl resources) 0xd8
        if z or not (nvn2 or csz in (0x880, 0x88c) or 0x760 <= csz < 0x880) or off % 0x100: continue
        c = a + rel
        if c < 0 or c + csz > region or d[c:c + 4] != CTL_MAGIC: continue
        n = struct.unpack_from('<I', d, c + (0x44 if nvn2 else 0x704))[0]
        if off + n > rsz: continue
        code, ctl = d[region + off:region + off + n], d[c:c + csz]
        st = nvn2_stage(ctl, code) if nvn2 else 'cs' if code[:4] == CS_MAGIC else sph_stage(code) if code[:4] == GFX_MAGIC else None
        if not st or check(label, st, ctl, code): continue
        found.append((a, c, (f'{label}#BAHS@{a:#x}', st, ctl, code)))
    # A program entry never lies inside a control section. An NVN2 section's +0x38..+0x47 (instruction length, c1 start and end, code length: 0x1100, 0, 0x1100, 0x1100) reads as
    # an entry whose offset, control length and control distance are all that length: Ocarina of Time's agl_common.sharcb@0x357f0 paired compute shader 30's control with a vertex
    # shader's code, a shader the game never loads, and its SPH came to the translator as an instruction ("Ampere instruction 481 at 0x0"). Each section counts with its own
    # length (ctl_len), not the length an entry gives it, which for such a false entry covers real entries after it (from upstream seedds/nxnative 04df08d4)
    spans = {(c, c + ctl_len(s[2])) for _, c, s in found}
    out = [s for a, _, s in found if not any(lo <= a < hi for lo, hi in spans)]
    bahs_variations(d, label, [o[0] for o in out])
    return out

def sead_prim_shaders(d, label):
    """sead's primitive drawer for NVN2 (Lib/sead/primitive_renderer/primitive_drawer_nvn2_shader.bin, Donkey Kong Bananza): four u32 offsets (vertex control section,
    pixel control section, vertex code area, pixel code area); each control section names its own length (+0x30) and its code area's (+0x44)"""
    if len(d) < 0x10: return []
    offs = struct.unpack_from('<4I', d)
    out = []
    for st, c, k in (('vs', offs[0], offs[2]), ('ps', offs[1], offs[3])):
        if not (0x10 <= c and c + 0x48 <= len(d) and nvn2_ctl(d[c:c + 0x48])): return []
        own = struct.unpack_from('<I', d, c + 0x30)[0]
        ctl = d[c:c + max(own, 0x48)]
        n = struct.unpack_from('<I', ctl, 0x44)[0]
        code = d[k:k + n]
        if len(code) != n or nvn2_stage(ctl, code) != st or check(label, st, ctl, code): return []
        out.append((f'{label}#SEADPRIM@{c:#x}', st, ctl, code))
    return out

def ndsr_shaders(d, label):
    """agl's NDSR pack (Lib/agl/agl_resource.*.sarc.zs agl_ndsr.pck, Donkey Kong Bananza: the dynamic super-resolution upscaler that writes the frame's output): 'NDSR', then from +0x10
    8-byte entries up to a zero one: u32 offset, u32 (length << 4 | type). A shader is an entry that points at an NVN2 control section (types 0 / 3 graphics, 6 compute; a vertex
    shader is followed by its pixel shader) followed by its code area's entry (code length / 16 << 8 | type); the others (types 9-0xe) hold constant data. Data entries come
    alone as well as in pairs: Ocarina of Time's agl_ndsr_vr*.pck have one between two compute shaders, so a walk in 16-byte records lost the shader after it (d17eefaff4f0bc23).
    The control section's stage byte (+0x56) and its code length (+0x44) decide the stage and the code area, as for BNSH.
    The records start at +0x14 in Splatoon Raiders' pack, whose header has another word and other values (+4 0x40100, against 0x300 in Bananza's), so the start is the one whose first
    records point at control sections. Read from +0x10 the same pack gave no shader, the upscaler's draws were skipped and every 3D frame reached the window black"""
    if d[:4] != b'NDSR' or len(d) < 0x20: return []
    def records_from(o):   # how many of the first records point at an NVN2 control section
        count = min(16, (len(d) - o) // 16)   # complete records only: the two starts leave different remainders in a short pack (from upstream seedds/nxnative ff33639c)
        return sum(1 for c, _, _, _ in struct.iter_unpack('<4I', d[o:o + 16 * count]) if c + 0x48 <= len(d) and nvn2_ctl(d[c:c + 0x48]))
    out = []; o = max((0x10, 0x14), key=records_from); prog = None
    while o + 8 <= len(d):
        c, cl = struct.unpack_from('<2I', d, o)
        if not c and not cl: break
        o += 8
        if not (c + 0x48 <= len(d) and nvn2_ctl(d[c:c + 0x48])) or o + 8 > len(d): continue
        k = struct.unpack_from('<I', d, o)[0]; o += 8   # the code area's entry
        ctl = d[c:c + max(cl >> 4, 0x48)]
        code = d[k:k + struct.unpack_from('<I', ctl, 0x44)[0]]
        st = nvn2_stage(ctl, code)
        if st is None or check(label, st, ctl, code): continue
        where = f'{label}#NDSR@{c:#x}'
        out.append((where, st, ctl, code))
        if st == 'vs': prog = where
        elif st == 'ps' and prog: BAHS_VAR[prog] = BAHS_VAR[where] = f'{label}#NDSR#{prog.rsplit("@", 1)[1]}'; prog = None
    return out

def ndve_shaders(d, label):
    """The movie library's video engine pack (Movie/Ndve/Ndve-Nvn2-vid_seq5.dat.zs, The Legend of Zelda: Ocarina of Time, SDK 22: 'NDVE'): NVN2 programs laid out raw, each a 0x48-byte
    control section (version 0x14 at +8; the key takes its first 0x48 bytes) whose code area lies at the section plus +0x30 and is +0x44 bytes long; sections with 0x11 at +8 have no
    code area of their own (+0x30 0). The section runs up to its code area and has the NVN2 layout: stage byte +0x56 (5: compute), thread group +0x58, shared memory +0x64. All 20 are
    compute shaders, the decoder's colour conversion among them (the title movie's dispatch found no shader, and the title screen stood on black behind its logo).
    The sections are found by their magic and checked like any NVN2 section. Two more programs (0x11 at +8, compute, one dispatched at the title) are named only by the 'NDSR' record
    table in the header (at +0x28): records as in agl's pack (ndsr_shaders: control offset, control length << 4 | type, code offset, code length / 16 << 8 | type; offsets from the 'NDSR'),
    but among other records of other sizes, so the table is read word by word for records that point at an NVN2 control section and whose code length matches the section's +0x44"""
    if d[:4] != b'NDVE': return []
    out = []
    t = d.find(b'NDSR', 0, 0x100)
    for o in range(t + 4 if t >= 0 else len(d), min(len(d) - 16, t + 0x1000) if t >= 0 else 0, 4):
        c, cl, k, kl = struct.unpack_from('<4I', d, o)
        if cl & 0xf not in (0, 3, 6) or kl & 0xff != 7 or not 0x48 <= cl >> 4 < 0x10000: continue
        c, k, n = t + c, t + k, (kl >> 8) * 16
        if c + (cl >> 4) > len(d) or k + n > len(d) or not nvn2_ctl(d[c:c + NVN2_KEY_CTL]) or struct.unpack_from('<I', d, c + 0x44)[0] != n: continue
        ctl, code = d[c:c + (cl >> 4)], d[k:k + n]
        st = nvn2_stage(ctl, code)
        if st is None or check(label, st, ctl, code): continue
        out.append((f'{label}#NDVE#NDSR@{c:#x}', st, ctl, code))
    for m in re.finditer(re.escape(CTL_MAGIC), d):
        c = m.start()
        if c + NVN2_KEY_CTL > len(d) or not nvn2_ctl(d[c:c + NVN2_KEY_CTL]) or struct.unpack_from('<I', d, c + 8)[0] != 0x14: continue
        rel, n = struct.unpack_from('<Q', d, c + 0x30)[0], struct.unpack_from('<I', d, c + 0x44)[0]
        if not rel or c + rel + n > len(d) or not n: continue
        if rel < 0x68: continue   # the section must reach its thread group and shared memory
        ctl, code = d[c:c + rel], d[c + rel:c + rel + n]
        st = nvn2_stage(ctl, code)
        if st is None or check(label, st, ctl, code): continue
        out.append((f'{label}#NDVE@{c:#x}', st, ctl, code))
    return out

BAHS_VAR = {}   # BAHS entry label → the program variation it belongs to (bahs_variations; var_pairs pairs by it)
def bahs_variations(d, label, entries):
    """The variations of an agl BAHS file's programs, for var_pairs. The table area holds a binary array (u32 byte size, u32 count, then per binary a record: u32 record size, u32 kind
    (0 vertex, 1 fragment, 3 compute), two u32, the 16-byte entry bahs_shaders reads) and right after it a program array (u32 byte size, u32 count, then per program: u32 record size,
    u32 name length, u32 stage mask, u32 index of its first binary, its name, its macros). A program's binaries run from its first index to the next program's; the n-th vertex binary
    and the n-th fragment binary in that range are one variation. Breath of the Wild: 109 of the 543 pairs drawn on a cold start in Zora's Domain came from these files, and none was in
    shader_pairs.tsv, which paired only BNSH variations. A file whose arrays do not read back (another layout, or an entry bahs_shaders took that no record holds) gives no pairs"""
    if not entries: return
    taken = {int(e.rsplit('@', 1)[1], 16) for e in entries}
    arr = min(taken) - 0x18
    if arr < 0x20: return
    asz, acnt = struct.unpack_from('<II', d, arr)
    if arr + asz + 8 > len(d) or acnt < len(taken) - max(1, len(taken) // 100): return
    o, recs = arr + 8, []
    for _ in range(acnt):
        if o + 0x20 > arr + asz: return
        rs, kind = struct.unpack_from('<II', d, o)
        if rs < 0x20: return
        recs.append((o + 0x10, kind)); o += rs
    # every entry bahs_shaders took is a record's, but for a stray match of its scan (Donkey Kong Bananza's agl_common: 1,556 taken, 1,555 records): up to 1 % may lie
    # outside the array; only the records' entries are paired
    if o != arr + asz or len(taken - {a for a, _ in recs}) > max(1, len(taken) // 100): return
    psz, pcnt = struct.unpack_from('<II', d, o)
    if o + psz > len(d) or not pcnt: return
    q, bases = o + 8, []
    for _ in range(pcnt):
        if q + 16 > o + psz: return
        rs, _nl, _mask, base = struct.unpack_from('<IIII', d, q)
        if rs < 16 or base > acnt or (bases and base < bases[-1]): return
        bases.append(base); q += rs
    if q != o + psz: return
    bases.append(acnt)
    # NVN2 kinds 4 (task) and 5 (mesh) pair the same way: Mario Kart World 1.8.0's DrivePassShaderDefault.sharcb holds its programs as (fragment, task, mesh) or
    # (fragment, mesh) per variation, which var_pairs turns into task -> mesh and mesh -> fragment pairs (the mesh's per-primitive outputs, mesh_facts)
    for p in range(pcnt):
        seen = collections.Counter()
        for i in range(bases[p], bases[p + 1]):
            a, k = recs[i]
            if k not in (0, 1, 4, 5): continue   # compute and the other kinds pair with nothing
            if a in taken: BAHS_VAR[f'{label}#BAHS@{a:#x}'] = f'{label}#BAHS#prog{p}#var{seen[k]}'
            seen[k] += 1

def mshd_shaders(d, label):
    out, c = [], d.find(CTL_MAGIC)
    while c >= 0:
        nctl = field(d, '<I', c + 0x20, f'{label} MSHD control section @{c:#x}')[0]
        g = d.find(GFX_MAGIC, c + nctl)
        if nctl < 0x880 or g < 0 or g - c - nctl > 0x400: red(f'{label} MSHD control section @{c:#x}: length {nctl:#x}, no code area header after it')
        ncode = struct.unpack_from('<I', d, c + 0x704)[0]
        ctl, code = d[c:c + nctl], span(d, g, ncode, f'{label} MSHD @{c:#x} code area')
        if ncode < 0x34: red(f'{label} MSHD @{c:#x}: a code area of {ncode:#x} bytes, shorter than its header')
        st = sph_stage(code)
        if st != ('vs', 'ps')[len(out) % 2]: red(f'{label} MSHD @{c:#x}: stage {len(out)} is {st}, not alternating vertex / pixel')
        why = check(label, st, ctl, code)
        if why: red(f'{label} MSHD @{c:#x} {st}: {why}')
        out.append((f'{label}#MSHD#var{len(out) // 2}', st, ctl, code))
        c = d.find(CTL_MAGIC, g + ncode)
    if len(out) % 2: red(f'{label} MSHD: {len(out)} stages, not in pairs')
    return out

def nvn_dumps(d, label='/nvn_shdump'):
    """Shaders the host saved because the shader map did not have them (DM_NVN_SHDUMP=<dir>, nvn_mtl.m): <key>.ctl (the control section) + <key>.code (the code area), in folder d.
    For a shader whose parts no reader here pairs: a game may assemble one at run time (switch2mac, MIT, azmasm/switch2mac: Mario Kart World's 321 "run-time" shaders, which turned out to be
    agl BAHS programs bahs_shaders reads; runtime_shaders.py reports the NVN2 control sections no reader pairs, none on Mario Kart World 1.8.0). A saved shader whose bytes do not hash to its
    file name was changed after the game bound it, and an NVN2 control section shorter than 0xd8 bytes (a host from before it saved the whole section) has no stage byte or thread group: both
    are left out with a red line. The stage is the one the game files' copies get (nvn2_stage, sph_stage)"""
    names = sorted(f[:-5] for f in os.listdir(d) if f.endswith('.code') and os.path.isfile(os.path.join(d, f[:-5] + '.ctl'))) if os.path.isdir(d) else []
    out, bad = [], collections.Counter()
    for k in names:
        try:
            with open(os.path.join(d, k + '.ctl'), 'rb') as f: ctl = f.read()
            with open(os.path.join(d, k + '.code'), 'rb') as f: code = f.read()
        except OSError: bad['a file that could not be read'] += 1; continue
        nvn2 = nvn2_ctl(ctl)
        if nvn2: ctl = ctl[:0xd8]
        st = glslc_stage(ctl, code) if len(ctl) >= 0x24 else None   # NVN2's stage byte, or Maxwell's SPH, the compute magic or a headerless compute's thread group
        why = ('an NVN2 control section of less than 0xd8 bytes' if nvn2 and len(ctl) < 0xd8 else 'no stage' if not st else check(label, st, ctl, code)
               or ('bytes that do not hash to the file name' if skey(ctl, code) != k else None))
        if why: bad[why] += 1; continue
        out.append((f'{label}/{k}', st, ctl, code))
    if names: print(f'{label}: {len(out)} of {len(names)} saved shaders taken' + ''.join(f'\n[RED] {label}: {n} with {w}, left out' for w, n in bad.items()), flush=True)
    return out

def sched_word(code):   # PEANUTS: headerless Maxwell code starts with a scheduling word: three 21-bit control fields, so bit 63 is clear, and not all zero (glslc_shaders)
    return len(code) >= 8 and (w := struct.unpack_from('<Q', code)[0]) != 0 and not w >> 63

def glslc_stage(ctl, code):
    """A GLSLC output's stage, from its code area's header (graphics: the SPH's stage bits), or compute when the code has no header and the control's thread group (+0x748) is filled"""
    if nvn2_ctl(ctl): return nvn2_stage(ctl, code)
    headerless_cs = code[:4] not in (CS_MAGIC, GFX_MAGIC) and len(ctl) >= 0x754 and all(struct.unpack_from('<3I', ctl, 0x748))
    return 'cs' if code[:4] == CS_MAGIC or headerless_cs else sph_stage(code) if code[:4] == GFX_MAGIC and len(code) >= 0x34 else None

def glslc_layout(d, h):
    """The header of the GLSLC output at h → (the whole output's length, section count, first section header, distance between section headers), all relative to the output.
    An NVN2 output (Pokemon Pokopia's G2S containers and main: GPU code version 0xc9 at +0x30, +0x44 zero) has the same section header fields as an NVN output, further along"""
    w = lambda o: struct.unpack_from('<I', d, h + o)[0]
    if h + 0x68 <= len(d) and w(0x30) == 0xc9 and not w(0x44): return w(0x5c), w(0x64), 0xa8, 0x98
    return (w(0x44), w(0x4c), 0x90, 0x90) if h + 0x50 <= len(d) else (0, 0, 0x90, 0x90)

def glslc_section(d, h, size):
    """The GPU code sections of the GLSLC output at h, from its section headers (glslc_layout): output +0x4c = section count, section i's header at +0x90 + 0x90 i = {u32 size, u32 data offset (from the
    output), u32 type (0 = GPU code)}; a GPU code header adds +0x30 control offset, +0x34 code offset (both from the section's data), +0x38 code length, +0x3c control length.
    → [(control, code)] of each GPU code section, or None"""
    _, n, first, stride = glslc_layout(d, h); secs = []
    if not 0 < n <= 16 or h + first + stride * n > len(d): return None
    for i in range(n):
        s = h + first + stride * i
        ssz, soff, typ = struct.unpack_from('<3I', d, s)
        if typ: continue
        co, ko, kn, cn = struct.unpack_from('<4I', d, s + 0x30)
        if soff + ssz > size or co + cn > ssz or ko + kn > ssz: return None
        secs.append((d[h + soff + co:h + soff + co + cn], d[h + soff + ko:h + soff + ko + kn]))
    return secs

def glslc_program(d, h, size, label):
    """A GLSLC output of several stages, compiled together as one program (Baba Is You: each of the 120 outputs in Assets.dat holds a pixel and a vertex shader, then a reflection section): every
    GPU code section by the section headers. Its stages pair with each other (var_pairs), not as single-stage programs (separable_pairs). [] when a section fails the triple check or two share a stage"""
    secs = glslc_section(d, h, size) or []
    sts = [glslc_stage(ctl, code) for ctl, code in secs]
    if len(secs) < 2 or len(set(sts)) < len(sts) or any(not st or check(label, st, ctl, code) for st, (ctl, code) in zip(sts, secs)): return []
    return [(f'{label}#GLSLC@{h:#x}#var', st, ctl, code) for st, (ctl, code) in zip(sts, secs)]

def glslc_shaders(d, label, need=True, skip=(), sink=None, wide=False):   # PEANUTS: wide (EA BIG4 content only, ea_blob): the longer compute control section followed by a scheduling word
    """GLSLC compiler outputs (838 in 13 Sentinels' main read-only segment, one stage each): from the magic 0x19866891, +0x44 = the whole output's length; an output of one stage holds exactly one control section with the code area right after it (control +0x20 = control length),
    one of several stages is read by its section headers (glslc_program).
    The magic is only 4 bytes, so only outputs that pass the triple check are kept. Every game's main is searched: Unity's player has 11 of its own (Fire Emblem Engage, Ace Attorney Investigations
    Collection) beside the game's shaders in its bundles, KTGL and Vanillaware's engine compile theirs into main (13 Sentinels: 838), the others have none.
    need: stop when there is none (a capture file); a Koei Tecmo G2S container (idrk_shaders) or a main may hold none.
    SDK 6's GLSLC (output version 0x1d.2, Fire Emblem: Three Houses) writes 0x848- and 0x850-byte control sections (ctl_len's lower range) and compute code with no 0x12345679 header: the instructions
    start at code +0 (the first word is a scheduling word), and the stage then comes from the control's thread group (+0x748), which only compute sections fill. Its few version-0x1d.0 outputs keep
    something else at control +0x20 (odd values such as 0x136b), so a length that is not a multiple of 4 is not a control length.
    sink: append to it (a Shaders) instead of a new list, which is returned"""
    out = [] if sink is None else sink
    for m in re.finditer(b'\x91\x68\x86\x19', d):
        if any(a <= m.start() < b for a, b in skip): continue
        if m.start() + 0x48 > len(d): continue
        h = m.start(); size, _, first, _ = glslc_layout(d, h)
        if first == 0xa8:   # NVN2: its section headers say everything; its control sections are too short for the rule below
            if not 0 < size <= len(d) - h: continue
            secs = glslc_section(d, h, size) or []
            if len(secs) > 1: out += glslc_program(d, h, size, label)
            elif secs and (st := glslc_stage(*secs[0])) and not check(label, st, *secs[0]): out.append((f'{label}#GLSLC@{h:#x}', st, *secs[0]))
            continue
        c = d.find(CTL_MAGIC, h, h + size) if 0x760 < size <= len(d) - h else -1
        if c < 0: continue
        if d.find(CTL_MAGIC, c + 4, h + size) >= 0:
            out += glslc_program(d, h, size, label); continue
        nctl, ncode = (struct.unpack_from('<I', d, c + 0x20)[0], struct.unpack_from('<I', d, c + 0x704)[0]) if c + 0x708 <= h + size else (0, 0)   # 0: a control section the output does not hold
        ctl, code = d[c:c + nctl], d[c + nctl:c + nctl + ncode]
        st = glslc_stage(ctl, code) if nctl >= 0x760 and not nctl & 3 and c + nctl + ncode <= h + size else None
        if not st or check(label, st, ctl, code):
            # SDK 4's GLSLC (output version 0x20.4, Dark Souls Remastered: 44 of main's 72 outputs and the pixel shaders in its archives) writes control sections whose +0x20 is
            # 12 bytes short of their length, so the code area is not right after it; the output's own section header says where both are (glslc_section). Only outputs the rule
            # above rejects are read this way: on every output it keeps (1,073 in 13 Sentinels, Three Houses, FINAL FANTASY TACTICS, Engage and Age of Calamity) both give the same key
            sec = glslc_section(d, h, size)
            if not sec or len(sec) != 1: continue
            (ctl, code), = sec; st = glslc_stage(ctl, code)
            if not st or check(label, st, ctl, code): continue
        elif st == 'cs' and not code.startswith(CS_MAGIC):
            # PEANUTS(upstream-candidate): Trails has a longer control section in the header; the shorter offset lands in constant data.
            # PEANUTS: FIFA 18 (SDK 3.4's GLSLC, sh_irradiance_prefilter.cs, the compute shader that bakes the spherical-harmonic lighting) too: 0x2408 by the section header, 0x2288 at
            # +0x20, and the bytes after +0x20's length are float constants (±1.0) that pass as headerless compute code. Its real code is headerless as well (it starts with a
            # scheduling word, not CS_MAGIC), so, for EA BIG4 content only (glslc_shaders wide, set by ea_blob; no other game's map changes), a header control section that is longer than the rule's and starts with it also wins when the header's code starts with a
            # scheduling word (sched_word): the rule's code area then begins inside the control section. The game binds the header's code (key ad6448a83337e2ef; missing from
            # the map, every player and the crowd drew black). FIFA 18: 1 of 189 outputs
            sec = glslc_section(d, h, size)
            if sec and len(sec) == 1:
                sc, sk = sec[0]
                if (sk.startswith(CS_MAGIC) or wide and len(sc) > len(ctl) and sched_word(sk)) and sc.startswith(ctl) and not check(label, st, sc, sk): ctl, code = sc, sk   # PEANUTS: or, for EA BIG4 content only (wide), a longer control section followed by a scheduling word (sched_word)
        out.append((f'{label}#GLSLC@{h:#x}', st, ctl, code))
    if not out and need: red(f'{label}: no GLSLC output')
    return out

# PEANUTS: Level-5 VFS3 v16 generation 1 (Ni no Kuni II). The payload offsets are relative to the aligned end of the index.
VFS3 = b'VFS3\x10\0\0\0\x01\0\0\0'
VFS3_STAGES = {'.vfxo': 'vs', '.pfxo': 'ps', '.gfxo': 'gs', '.cfxo': 'cs'}

def vfs3_members(f, label):
    """Read shader objects by file ID, not TOC order. Layout: masagrator/NXGameScripts, Ni No Kuni 2/VFS_Unpacker.py."""
    import io
    def take(stream, n):
        if n > 16 << 20: red(f'{label}: oversized VFS3 table or shader')
        b = stream.read(n)
        if len(b) != n: red(f'{label}: truncated VFS3 table or shader')
        return b
    def u32(stream): return int.from_bytes(take(stream, 4), 'little')
    def strings(stream, count):
        if u32(stream) != count: red(f'{label}: VFS3 string count mismatch')
        for _ in range(count): yield take(stream, u32(stream)).decode('utf-8')

    size = f.seek(0, 2); f.seek(0)
    if take(f, 12) != VFS3: red(f'{label}: unsupported VFS3 header')
    nd = u32(f); f.seek(16 + 28 * nd)
    nf = u32(f); records = take(f, 40 * nf)
    chunks, dictionaries, names = struct.unpack('<3Q', take(f, 24))
    base = (f.tell() + 15) & ~15
    if not base <= chunks <= dictionaries <= names <= size: red(f'{label}: invalid VFS3 index ranges')
    f.seek(names); strings_io = io.BytesIO(take(f, size - names))
    files = list(strings(strings_io, nf))
    for _ in strings(strings_io, nd): pass
    if strings_io.tell() != size - names: red(f'{label}: trailing VFS3 names')

    f.seek(chunks); table = io.BytesIO(take(f, dictionaries - chunks))
    if u32(table) != dictionaries - chunks - 4: red(f'{label}: invalid VFS3 chunk table size')
    blocks = []
    for _ in range(nf):
        n = u32(table)
        if n % 4: red(f'{label}: invalid VFS3 chunk list length')
        blocks.append(take(table, n))
    if table.tell() != dictionaries - chunks: red(f'{label}: trailing VFS3 chunk lists')
    table = io.BytesIO(take(f, names - dictionaries))
    count, n = struct.unpack('<II', take(table, 8))
    if n != names - dictionaries - 8: red(f'{label}: invalid VFS3 dictionary table size')
    z = zstd_mod()
    dicts = [z.ZstdDict(take(table, u32(table))) for _ in range(count)]
    if table.tell() != names - dictionaries: red(f'{label}: trailing VFS3 dictionaries')

    seen = set()
    for off, stored, raw, _, fid, parent, codec, did in struct.iter_unpack('<QQQIIIhh', records):
        if fid >= nf or fid in seen or parent >= nd or codec != 3 or not -1 <= did < count: red(f'{label}: invalid VFS3 member metadata')
        seen.add(fid)
        if base + off + stored > chunks: red(f'{label}: invalid VFS3 member range')
        name = files[fid]
        if os.path.splitext(name)[1].lower() not in VFS3_STAGES: continue
        if raw > 16 << 20: red(f'{label}/{name}: oversized VFS3 shader')
        f.seek(base + off); data = take(f, stored)
        if stored != raw:
            frame = bytearray(b'\x28\xb5\x2f\xfd\x00\x88'); pos = 0
            for (block,) in struct.iter_unpack('<i', blocks[fid]):
                n = abs(block)
                if not 0 < n <= 131072 or pos + n > stored: red(f'{label}/{name}: invalid VFS3 block range')
                frame.extend(((n << 3) | (4 if block > 0 else 0)).to_bytes(3, 'little')); frame.extend(data[pos:pos+n]); pos += n
            if pos != stored: red(f'{label}/{name}: VFS3 block sizes do not cover member')
            frame.extend(b'\x01\0\0')
            dec = z.ZstdDecompressor(zstd_dict=dicts[did] if did >= 0 else None)
            data = dec.decompress(frame, raw + 1)
            if not dec.eof or len(data) != raw: red(f'{label}/{name}: VFS3 decompressed size mismatch')
        yield name, data


SNOWDROP_RECORD = rb'[\xc5\xc6]\x00\xcd\xab'
def snowdrop_wrapped(d, label):
    """Shader cache records can themselves be SDF zstd chunks. Peek at the decoded header of each frame, and finish only frames starting with a cache record, not other assets.
    Incremental input keeps false frame magics and a large enclosing slice from causing an unbounded copy of all trailing bytes."""
    zstd = zstd_mod()
    for m in re.finditer(re.escape(ZSTD_MAGIC), d):
        h = pos = m.start(); dec = zstd.ZstdDecompressor(); head = b''
        try:
            while len(head) < 20 and not dec.eof:
                chunk = d[pos:pos + 0x20000] if dec.needs_input else b''
                if dec.needs_input and not chunk: break
                pos += len(chunk); head += dec.decompress(chunk, 20 - len(head))
        except zstd.ZstdError: continue   # a magic inside another compressed asset
        if len(head) != 20 or not re.match(SNOWDROP_RECORD, head): continue
        parts = [head]
        try:
            while not dec.eof:
                chunk = d[pos:pos + 0x20000] if dec.needs_input else b''
                if dec.needs_input and not chunk: red(f'{label} Snowdrop chunk @{h:#x}: truncated frame')
                pos += len(chunk); parts.append(dec.decompress(chunk))
        except zstd.ZstdError as e: red(f'{label} Snowdrop chunk @{h:#x}: {e}')
        yield h, pos - len(dec.unused_data), b''.join(parts)


def snowdrop_objects(raw, where):   # PEANUTS(upstream-candidate): the shader-object loop of snowdrop_shaders, shared with snowdrop_zlib
    """The shader objects of one decoded Snowdrop cache record: each GLSLC control section sits immediately before its code area; control +0x20 and +0x704 give their lengths"""
    out = []
    for cm in re.finditer(re.escape(CTL_MAGIC), raw):
        c = cm.start()
        if c + 0x708 > len(raw): continue
        nc, nk = struct.unpack_from('<I', raw, c + 0x20)[0], struct.unpack_from('<I', raw, c + 0x704)[0]
        if nc < 0x760 or nc & 3 or nk < 0x34 or c + nc + nk > len(raw): continue
        ctl, code = raw[c:c + nc], raw[c + nc:c + nc + nk]
        st = glslc_stage(ctl, code)
        if st and not check(where, st, ctl, code): out.append((f'{where}:{c:#x}', st, ctl, code))
    return out


# PEANUTS(upstream-candidate): South Park's older SDF slices store each shader cache file as a bare zlib stream, without the 20-byte c5/c6 record header the SNOWDROP reader expects; ported from nxnative's shader_split.py (snowdrop_zlib), where the profile's 4,614 shaders come from.
SNOWDROP_CACHE = b'\xd4\x00\xcd\xab'   # 0xabcd00d4: the decoded head of a bare cache record (.mcache), then its kind, 0 and twice the length of what follows its 20-byte header
ZLIB_HEADERS = re.compile(b'|'.join(re.escape(bytes((cmf, flg))) for cmf in range(8, 0x79, 16)
                                   for flg in range(256) if not flg & 32 and (cmf * 256 + flg) % 31 == 0))


def snowdrop_zlib(d, label):
    """Older SDF data slices (South Park: The Fractured But Whole, SDF version 22) store each shader cache file (camel/shadercache/nx/*.mcache) as a bare zlib stream,
    without the 20-byte c5 / c6 record header: the data slice holds only the stream, at the offset its table of contents gives. Its decoded head is a 0xabcd00d4 record, and the shader objects
    inside have the same layout as in the c5 / c6 records. Find each stream by its zlib header (CMF / FLG check) and a peek at the first decoded bytes, then decode it in full: the
    base game's slice sdf-A-0200 holds 1,994 of them, matching the game's own _DataPartList.txt. A file over 64 KB is a run of 64 KB streams, decoded one after another up to the length in its head. A cheap peek rejects the other assets; bytes inside a decoded record are skipped by position"""
    out, mv, end = [], memoryview(d), 0
    for m in ZLIB_HEADERS.finditer(d):
        h = m.start()
        if h < end or h + 26 > len(d): continue
        dec = zlib.decompressobj()
        try: head = dec.decompress(mv[h:h + 256], 20)
        except zlib.error: continue
        if len(head) < 20 or head[:4] != SNOWDROP_CACHE or head[8:12] != bytes(4) or head[12:16] != head[16:20]: continue   # +4: the record's kind (0x13c, 0x65, ...)
        nraw = struct.unpack_from('<I', head, 12)[0] + 20   # the length after the 20-byte header
        parts, got, pos = [], 0, h
        while got < nraw:   # a file over 64 KB is stored as consecutive zlib streams of 64 KB each (the list's Block column)
            size = min(nraw - got, 0x10000)
            dec, lim = zlib.decompressobj(), min(pos + size + 0x500, len(d))
            try: part = dec.decompress(mv[pos:lim], size + 1)
            except zlib.error as e: red(f'{label} Snowdrop zlib record @{h:#x}, block @{pos:#x}: {e}')
            if len(part) != size or not dec.eof: red(f'{label} Snowdrop zlib record @{h:#x}: block @{pos:#x} did not finish at {size} raw bytes')
            parts.append(part); got += size; pos = lim - len(dec.unused_data)
        end = pos
        out += snowdrop_objects(b''.join(parts), f'{label}#SDFZLIB@{h:#x}')
    return out


def snowdrop_shaders(d, label, wrapped=True):
    """Snowdrop's BERG data slices (SDF version 22): compressed shader records have a 20-byte header {0xabcd00c5 / 0xabcd00c6, flags, 0, raw length, stored length}, then zlib / zstd data.
    Kingdom Battle uses c5 with zlib (0x838-byte controls, including headerless compute), sometimes inside another zstd chunk; Sparks of Hope uses c6 with zstd. Their shader section layout is the same.
    The shader object inside keeps each control section immediately before its code area; its own +0x20 and +0x704 give their lengths. Both sections are byte-packed, without alignment.
    Sparks of Hope's base shader slice has 17,931 records with 18,016 stages (85 hold a second stage), and its update slice adds 443 records. Other assets use bare zstd frames or
    uncompressed data without this header. Some cache records are wrapped in zstd chunks; only decoded frames starting with the cache header are shader assets. Shader programs hold one stage; pairs are selected at draw time.
    Scan by the record header and peek at decoded chunk headers, not by slice names: compressed bytes can contain a coincidental frame header, which is not another asset.
    Older slices (South Park: The Fractured But Whole) store each cache file as a bare zlib stream instead, without the 20-byte header; snowdrop_zlib finds those by header and decoded head (PEANUTS)."""
    chunks = list(snowdrop_wrapped(d, label)) if wrapped else []
    out = [] if not wrapped else snowdrop_zlib(d, label); ci = 0   # PEANUTS(upstream-candidate): the bare-zlib records first
    for m in re.finditer(SNOWDROP_RECORD, d):
        h = m.start()
        while ci < len(chunks) and h >= chunks[ci][1]: ci += 1
        if ci < len(chunks) and h >= chunks[ci][0]: continue   # literal bytes inside a zstd block are not a separately stored record
        if h + 24 > len(d): continue
        zstd = d[h] == 0xc6
        if zstd:
            if d[h + 20:h + 24] != ZSTD_MAGIC: continue
        elif d[h + 20] & 0xf != 8 or int.from_bytes(d[h + 20:h + 22], 'big') % 31: continue
        nraw, nstored = struct.unpack_from('<II', d, h + 12)
        if not nstored or h + 20 + nstored > len(d): red(f'{label} Snowdrop record @{h:#x}: stored bytes out of bounds')
        stored = d[h + 20:h + 20 + nstored]
        raw = zstd_mod().decompress(stored) if zstd else zlib.decompress(stored)
        if len(raw) != nraw: red(f'{label} Snowdrop record @{h:#x}: expected {nraw} raw bytes, got {len(raw)}')
        out += snowdrop_objects(raw, f'{label}#SNOWDROP@{h:#x}')   # PEANUTS(upstream-candidate): snowdrop_objects
    for h, _, raw in chunks:
        out += snowdrop_shaders(raw, f'{label}#SDFZSTD@{h:#x}', wrapped=False)
    return out

NEEDLE = b'HNSHV002'
NEEDLE_RECORD = {False: (0x90, 0x760, 0x20), True: (0x98, NVN2_KEY_CTL, 0x30)}   # by nvn2_ctl: the descriptor's length (its control offset), the least control length, where the control holds its own
def needle_shaders(d, label):
    """Needle shader containers, embedded in main and in GFD's GSC files inside CRI CPKs (Persona 5 Royal). HNSHV002 +8 is the container's whole length, big-endian. Variant and reflection
    metadata varies; each NVN payload has a 0x90-byte little-endian section descriptor immediately before its control section: +0x30 control offset (0x90), +0x34 code offset, +0x38 code
    length, +0x3c control length, all relative to the descriptor. Both regions must fit this container, not merely the enclosing file. The 0x850-byte controls are followed by graphics
    code or headerless compute code. Each payload is a separate program, including the 121 post-effect variants in one main container; vertex/pixel pairs exist only at draw time.
    An NVN2 payload (Switch 2: Sonic Frontiers Definitive Edition's main and raw/NeedleShader.pac) has the same descriptor fields, but the descriptor is 0x98 bytes (its control offset)
    and the control section 0xd8, its own length at its +0x30 (nvn2_ctl), with the code right after it; the payload's kind follows from its control section (NEEDLE_RECORD)."""
    out = []
    for m in re.finditer(NEEDLE, d):
        h = m.start()
        if h + 12 > len(d): continue
        size = struct.unpack_from('>I', d, h + 8)[0]
        if size < min(a + b for a, b, _ in NEEDLE_RECORD.values()) or size > len(d) - h: continue   # a literal magic string in executable code is not a container
        end = h + size; c = d.find(CTL_MAGIC, h + 12, end)
        while c >= 0:
            desc, cmin, own = NEEDLE_RECORD[nvn2_ctl(d[c:min(c + NVN2_KEY_CTL, end)])]
            if size < desc + cmin: break   # too small for this kind of payload: not a container (as before NVN2 payloads were read)
            s = c - desc
            if s < h + 12 or c + cmin > end: red(f'{label} NEEDLE @{h:#x}: incomplete NVN section at {c:#x}')
            co, ko, kn, cn = struct.unpack_from('<4I', d, s + 0x30)
            if co != desc or cn < cmin or cn != struct.unpack_from('<I', d, c + own)[0]:
                red(f'{label} NEEDLE @{h:#x}: invalid control offset or control length at {s:#x}')
            if ko < co + cn or not kn or max(co + cn, ko + kn) > end - s:
                red(f'{label} NEEDLE @{h:#x}: NVN section at {s:#x} is outside its HNSHV002 container')
            ctl, code = d[c:c + cn], d[s + ko:s + ko + kn]
            st = glslc_stage(ctl, code)
            why = check(label, st, ctl, code) if st else 'unknown shader stage'
            if why: red(f'{label} NEEDLE @{h:#x}: NVN section at {s:#x}: {why}')
            out.append((f'{label}#NEEDLE@{s:#x}', st, ctl, code))
            c = d.find(CTL_MAGIC, s + ko + kn, end)
    return out

PACX4_ROOTS = {
    b'PACx403L': b'PACx402L',
    b'PACx405L': b'\0\0\0\x00405L',
}
def pacx4_unchunk(d, at, chunks, n, where):
    """The bytes of a PACx 403 part: its chunks, (stored length, length) each, back to back in d from at; a chunk whose two lengths are equal is stored as it is, the others are LZ4 blocks"""
    import lz4.block
    out = bytearray()
    for c, u in chunks:
        raw = span(d, at, c, where)
        out += raw if c == u else lz4.block.decompress(raw, uncompressed_size=u)
        at += c
    if len(out) != n: red(f'{where}: its chunks give {len(out):#x} bytes, its length is {n:#x}')
    return bytes(out)

def pacx4_parts(d, label):
    """Hedgehog Engine 2's PACx 403 archives (Sonic Frontiers Definitive Edition: the 1,435 .pac files under raw/). Header: +0x10 the root's offset, stored length and length, +0x20 the
    length of the dependency table at +0x30 (archives this one needs; 1,068 of the game's have one), +0x24 that of the root's chunk table after it: a u32 count, then (stored length,
    length) u32 pairs. The root is a PACx 402 archive: +0x10 the length of its type and file trees (from +0x30), +0x14 that of the block table after them (0 when the root holds the
    resources itself): a u64 count and a pointer to 0x20-byte entries (name pointer; stored length, length, offset in this file, chunk count, all u32; pointer to the chunk pairs).
    Each block is a PACx 402 archive with its resources as they are (NeedleShader.pac: NeedleShader.pac.000 / .001, 30 MB each, 3,626 Needle payloads). Only an archive whose root
    names a shader type is opened: decompressed whole, the game's archives give 15.6 GB, and NeedleShader.pac is the only one with a Needle container or a control section in it.
    → (name, bytes) of the root and of each block"""
    roff, rstored, rlen = struct.unpack_from('<III', span(d, 0x10, 12, f'{label}: PACx 403 header'))
    deps, ctab = struct.unpack_from('<II', d, 0x20)
    n = struct.unpack_from('<I', span(d, 0x30 + deps, 4, f'{label}: PACx 403 root chunk table'))[0]
    if not n or 4 + 8 * n > ctab: red(f'{label}: PACx 403 root chunk count {n} in a table of {ctab:#x} bytes')
    chunks = [struct.unpack_from('<II', d, 0x34 + deps + 8 * i) for i in range(n)]
    if sum(c for c, _ in chunks) != rstored: red(f'{label}: the PACx 403 root chunks do not add up to its stored length {rstored:#x}')
    root = pacx4_unchunk(d, roff, chunks, rlen, f'{label}: PACx 403 root')
    if root[:8] != PACX4_ROOTS[d[:8]]: red(f'{label}: unexpected PACx root signature {root[:8]!r}')
    if b'Shader' not in root: return []   # the type tree names no shader type (VertexShader, PixelShader, ComputeShader in NeedleShader.pac)
    trees, info = struct.unpack_from('<II', root, 0x10)
    out = [('root', root)]
    if not info: return out
    nb, tab = struct.unpack_from('<QQ', span(root, 0x30 + trees, 16, f'{label}: PACx 403 block table'))
    blocks = [struct.unpack_from('<QIIIIQ', span(root, tab + 0x20 * i, 0x20, f'{label}: PACx 403 block {i}')) for i in range(nb)]
    if 0x10 + sum(0x20 + 8 * b[4] for b in blocks) != info: red(f'{label}: the PACx 403 block table is not {info:#x} bytes')
    for i, (name, stored, ln, off, nch, cptr) in enumerate(blocks):
        nm = root[name:root.find(b'\0', name)].decode('utf-8', 'replace') if 0 <= name < len(root) else str(i)
        cks = [struct.unpack_from('<II', span(root, cptr + 8 * k, 8, f'{label}/{nm}: chunk {k}')) for k in range(nch)]
        if sum(c for c, _ in cks) != stored: red(f'{label}/{nm}: the chunks do not add up to the block\'s stored length {stored:#x}')
        out.append((nm, pacx4_unchunk(d, off, cks, ln, f'{label}/{nm}')))
    return out

IDRK, PDRK = b'IDRK0000', b'PDRK0000'
def idrk_entries(d):
    """Koei Tecmo RDB data files (Hyrule Warriors: Age of Calamity: asset/*.rdb.bin*, asset/data/*.file) are a run of IDRK entries: 'IDRK0000', u64 entry length, u64 stored length, u64 length,
    u32 0, u32 file KTID, u32 type KTID, u32 flags, a few parameter words, and the stored data at the end of the entry. Entries follow each other directly, some after padding (to 64 KB).
    ROMANCE OF THE THREE KINGDOMS 8 REMAKE's RDB (0002/root.rdb and system.rdb, indexed by .rdx) keeps the entries in .fdata files named by KTID, each starting with 'PDRK0000' and u64 0x10
    (its length), and in data/*.file as before; its entries have u32 1 or 0 where Age of Calamity's have 0, and pad to 16 bytes.
    → (start of the stored data, its end, flags, its inflated length) for each entry"""
    o = 0
    while o + 0x30 <= len(d):
        if d[o:o + 8] != IDRK:
            o = d.find(IDRK, o)
            if o < 0: return
        esz, csz = struct.unpack_from('<QQ', d, o + 8)
        yield o + esz - csz, o + esz, struct.unpack_from('<I', d, o + 0x2c)[0], struct.unpack_from('<Q', d, o + 0x18)[0]
        o += esz

def idrk_data(d, a, b, flags, head=None, sink=None):
    """An entry's data. Flag 0x100000 alone = zlib in chunks (Age of Calamity): u32 stored length + a zlib stream each, a zero length ends; the chunks inflate to at most 16 KB.
    Flag 0x400000 = chunks of another form (ROMANCE OF THE THREE KINGDOMS 8 REMAKE): u16 stored length, 8 bytes that the reader does not need, the stream; a zero length ends, and each chunk
    inflates to at most 16 KB (0x4000, which LZ4 is given as the most). The streams are LZ4 blocks when 0x100000 is set too, zlib otherwise: of that game's 51,655 entries, 49,620 have flags
    0x500000, 2,026 have 0x400000 and 9 are stored (0); all of them inflate to the length in their header. Anything else is stored. head: only the first bytes.
    sink: a compressed entry's chunks are written to it (a file) as they inflate, and nothing is returned"""
    import zlib
    new, lz4b = flags & 0x400000, flags & 0x500000 == 0x500000
    if not flags & 0x500000: return d[a:min(b, a + head) if head else b]
    out = []
    while a + 4 <= b:
        if new: cs = struct.unpack_from('<H', d, a)[0]; a += 10
        else: cs = struct.unpack_from('<I', d, a)[0]; a += 4
        if not cs: break
        if lz4b:
            import lz4.block
            r = lz4.block.decompress(d[a:a + cs], uncompressed_size=0x4000)
            if head: return r[:head]
        elif head: return zlib.decompressobj().decompress(d[a:a + min(cs, 1024)], head)
        else: r = zlib.decompress(d[a:a + cs])
        if sink is not None: sink.write(r)
        else: out.append(r)
        a += cs
    return None if sink is not None else b''.join(out)

# PEANUTS: on-device split support (see file header)
def idrk_shaders(path, label, out, only=None):
    """Koei Tecmo's KTGL keeps its shaders in G2S containers ('_S2G3000', type KTID 0x7bcd279f in Age of Calamity: 23,108 entries in three RDB files, 2.3 GB inflated), each a material's variations
    as GLSLC compiler outputs (glslc_shaders). One '_DOK0000' container (type KTID 0x20a6a0bb, the engine's system resources; once in system.rdb.bin and once in the update's .bin1) holds 151 bare
    GLSLC outputs without a G2S wrapper, among them 21 shaders the first battle draws. No other entry type holds any. The RDB files are up to 3.8 GB, so they are mapped rather than read,
    and only entries whose data starts with one of those two magics are inflated. A container that inflates to more than SPOOL bytes (Pokémon Pokopia's 2.38 GiB .fdata) is
    inflated into a temporary file, read through a mapping, instead of joined in memory; its outputs go to out as they are found (a Shaders keeps one copy of each key).
    only: the data offsets of the entries to read (the direct scan, direct_file); the others are passed over without a look at their data"""
    # PEANUTS: on-device split support (see file header) — only= above
    from romfs import mmap
    import tempfile
    with open(path, 'rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as d:
        at = InFile(label, len(d))
        for a, b, flags, n in idrk_entries(d):
            at.now(a)
            if only is not None and a not in only: continue   # PEANUTS: on-device split support (direct scan)
            if idrk_data(d, a, b, flags, 4) not in (b'_S2G', b'_DOK'): continue
            where = f'{label}#IDRK@{a:#x}'
            if n > SPOOL and flags & 0x500000:
                with tempfile.TemporaryFile() as t:
                    idrk_data(d, a, b, flags, sink=t); t.flush()
                    if t.tell():
                        with mmap.mmap(t.fileno(), 0, access=mmap.ACCESS_READ) as c: glslc_shaders(c, where, need=False, sink=out)
            else: glslc_shaders(idrk_data(d, a, b, flags), where, need=False, sink=out)

SPOOL = 32 << 20   # idrk_shaders: a container larger than this inflates into a temporary file
LARGE = 256 << 20   # InFile: a file larger than this shows its progress as it is read
AT = None   # (files done, files in all) while pooled scans in this process (J=1): InFile's count

class InFile:
    """Progress inside one large file (the phone's card sat still for minutes on Pokopia's 2.38 GiB .fdata): 'progress: <done>/<total> <n>%' at most every 2 s, the files'
    count as pooled prints it and how far into this file; only for a file over LARGE bytes and in this process (AT)"""
    def __init__(self, label, size): self.size, self.t = size, time.monotonic()
    def now(self, pos):
        if AT and self.size > LARGE and time.monotonic() - self.t >= 2:
            print(f'progress: {AT[0]}/{AT[1]} {min(99, pos * 100 // self.size)}%', flush=True); self.t = time.monotonic()

G2S, SPKG = b'_S2G3000', b'SPKG'
def kt_gz(d):
    """Koei Tecmo's older chunked zlib (Fire Emblem: Three Houses: the compressed entries of DATA1.bin and the patch*/…/*.gz files): u32 chunk size (0x10000; Pokemon Pokopia's LD_C0_R.BIN also 0x20000 and 0x80000), u32 chunk count, u32 inflated length,
    u32 stored length of each chunk, then the chunks at 0x80 alignment, each a u32 length + one zlib stream, or the plain bytes when the stored length equals the chunk's inflated length (a short last
    chunk, or one that does not compress). → the inflated data, or None when d is not in that form"""
    import zlib
    if len(d) < 16: return None
    cs, n, tot = struct.unpack_from('<III', d)
    if cs < 0x10000 or cs & (cs - 1) or not n or n != (tot + cs - 1) // cs or 12 + 4 * n > len(d): return None
    sizes = struct.unpack_from(f'<{n}I', d, 12); o = (12 + 4 * n + 0x7f) & ~0x7f; out = []
    for i, s in enumerate(sizes):
        if o + s > len(d): return None
        if s == min(cs, tot - i * cs): out.append(bytes(d[o:o + s]))
        else:
            ln = struct.unpack_from('<I', d, o)[0]
            try: out.append(zlib.decompress(d[o + 4:o + 4 + ln]))
            except zlib.error: return None
        o = (o + s + 0x7f) & ~0x7f
    return b''.join(out)

def gust_gz(d):
    """Gust's chunked zlib (Atelier Ryza DX: 156 of its 4,112 *.elixir.gz files, among them PostEffect/pe_pack.elixir.gz with the post effects' 162 GLSLC outputs; the other 3,956 are plain
    'CRAE' archives): chunks of a u32 stored length and one zlib stream (16 KB inflated, the last shorter) until a zero length, which ends the file. → the inflated data, or None when d is
    not in that form"""
    import zlib
    o, out = 0, []
    while o + 4 <= len(d):
        n = struct.unpack_from('<I', d, o)[0]; o += 4
        if not n: return b''.join(out) if out and o == len(d) else None
        if o + n > len(d) or d[o] != 0x78: return None
        z = zlib.decompressobj()
        try: out.append(z.decompress(d[o:o + n]))
        except zlib.error: return None
        if not z.eof or z.unused_data: return None
        o += n
    return None

def kt_shaders(d, label, out):
    """Three Houses' KTGL keeps its shaders in SPKG packages (patch*/nx/shader/*.spkg, and 132 entries of DATA1.bin), each holding G2S containers ('_S2G3000', as in Age of Calamity) of GLSLC outputs,
    and in '_SPK4100' packages without G2S (DATA1.bin entry 549, the post effects: 27 outputs); map and model archives in DATA1.bin carry packages of their own. So every inflated file or entry is
    searched for GLSLC outputs, and its SARC archives (the Nintendo layouts, 2D UI) for BNSH, as everywhere else"""
    z = kt_gz(d)
    if z is not None: d = z
    if b'\x91\x68\x86\x19' in d: out.extend(glslc_shaders(d, label, need=False))
    if d[:4] == b'SARC' or b'BNSH\0\0\0\0' in d: scan_blob(d, label, out)

def linkdata_index(path):
    """The index beside a LINKDATA archive, or None: Three Houses' DATA0.bin beside DATA1.bin, Pokemon Pokopia's LI_C0_R.IDX beside LD_C0_R.BIN (247 MB, 12,298 records, 700 GLSLC outputs: the same records and chunks)"""
    name = os.path.basename(path)
    idx = ('DATA0.bin' if name == 'DATA1.bin'
           else 'LI_' + name[3:-4] + '.IDX' if name.startswith('LD_') and name.endswith('.BIN')
           else 'LINKDATA.IDX' if name == 'LINKDATA.BIN'   # PEANUTS: Dark Souls Remastered's LINKDATA.BIN beside its LINKDATA.IDX
           else None)
    idx = idx and os.path.join(os.path.dirname(path), idx)
    return idx if idx and os.path.exists(idx) else None

def lnk_entries(path):   # PEANUTS(upstream-candidate): LINKDATA with its index inside
    """The entries of a LINKDATA archive that carries its own index, or None: DEAD OR ALIVE Xtreme 3 Scarlet's data_NN.lnk (data_00.lnk 4.1 GB, 7,099 entries; each DLC
    one more): char[8] 'b0NN', u64 count, u64 file size, u64 alignment (0x800), then count entries of DATA0.bin's form → [(offset, inflated length, stored length, compressed)]"""
    if not path.endswith('.lnk'): return None
    with open(path, 'rb') as f:
        h = f.read(32)
        if len(h) < 32 or h[:2] != b'b0': return None
        n, size = struct.unpack_from('<QQ', h, 8)
        if not n or size != os.path.getsize(path) or 32 + 32 * n > size: return None
        t = f.read(32 * n)
    return list(struct.iter_unpack('<QQQQ', t))

def kt_lnk(d, n):   # PEANUTS(upstream-candidate)
    """A compressed entry of a .lnk archive (lnk_entries): chunks of up to 16 KB inflated, each a u32 and its bytes at 0x10 alignment, the u32 0x8000 | the length of one zlib stream,
    or the length of the plain bytes when the chunk does not compress (data_00.lnk entry 3709: the last 784 bytes) → the n inflated bytes, or None"""
    import zlib
    out, o, got = [], 0, 0
    while got < n:
        if o + 4 > len(d): return None
        u = struct.unpack_from('<I', d, o)[0]; s = u & 0x7fff; o += 4
        if u >> 16 or not s or o + s > len(d): return None
        try: part = zlib.decompress(d[o:o + s]) if u & 0x8000 else d[o:o + s]
        except zlib.error: return None
        out.append(part); got += len(part); o = (o + s + 0xf) & ~0xf
    out = b''.join(out)
    return out if len(out) == n else None

def linkdata_entries(path):   # PEANUTS(upstream-candidate): the index beside the archive or inside it
    """A LINKDATA archive's 32-byte entries {u64 offset, u64 inflated length, u64 stored length, u64 compressed} and the inflater of its compressed entries (None: kt_shaders reads
    them as stored), from the index beside it (linkdata_index) or inside it (lnk_entries, kt_lnk) → (entries, inflate), or None"""
    idx = linkdata_index(path)
    if idx:
        with open(idx, 'rb') as f: t = f.read()
        return list(struct.iter_unpack('<QQQQ', t[:len(t) // 32 * 32])), None
    ents = lnk_entries(path)
    return (ents, kt_lnk) if ents else None

def linkdata_jobs(path, rel, parts=64):
    """A LINKDATA archive's index (linkdata_index; Three Houses' DATA1.bin is 6.9 GB) has 32-byte entries {u64 offset, u64 inflated length, u64 stored length, u64 compressed}. The entries are split into
    ranges of about equal stored size, one scan job each. → [(path, rel, (first entry, end entry)), …], or None when there is no index beside the file (or inside it: linkdata_entries)"""
    ents = linkdata_entries(path)   # PEANUTS(upstream-candidate): the index beside the file or inside it (linkdata_entries)
    if not ents: return None
    ents = ents[0]; n = len(ents); step = os.path.getsize(path) / parts; jobs, lo = [], 0   # PEANUTS(upstream-candidate): the entries' count
    for i in range(1, n + 1):
        if i == n or ents[i][0] >= (len(jobs) + 1) * step: jobs.append((path, rel, (lo, i))); lo = i
    return jobs

def linkdata_shaders(path, rel, rng, out):
    from romfs import mmap
    index = linkdata_entries(path)   # PEANUTS(upstream-candidate): beside the file or inside it
    if not index: return red(f'{path}: the LINKDATA index its scan jobs were planned from is gone')
    ents, inflate = index   # PEANUTS(upstream-candidate)
    with open(path, 'rb') as f, mmap.whole(f) as d:   # PEANUTS (#1821): slices only, read as asked from a direct NSP or XCI (romfs.mmap.whole)
        for i in range(*rng):
            off, n, stored, comp = ents[i]   # PEANUTS(upstream-candidate): ents[i]
            if n and comp and inflate: kt_shaders(inflate(d[off:off + stored], n) or red(f'{path}: entry {i} does not inflate'), f'/{rel}#{i}', out); continue   # PEANUTS(upstream-candidate)
            if n: kt_shaders(d[off:off + (stored if comp else n)], f'/{rel}#{i}', out)

KPKA = b'KPKA'
KPKA_BLOCKS = 0x20         # header feature: a block table follows the entries
KPKA_IN_BLOCKS = 0x1000000   # entry attribute: the entry's data is in the block table's blocks
SDF_STAGES = ['vs', 'hs', 'ds', 'gs', 'ps', 'cs']   # an SDF entry's stage offsets, in BNSH order
def kpka_entries(path):
    """Capcom's RE Engine PAK (Monster Hunter Rise: re_chunk_000.pak plus 16 .patch_NNN.pak, 19.6 GB): 'KPKA', u8 version 4, u8 minor version, u16 features, u32 count, u32 fingerprint,
    then count 0x30-byte entries {u64 path hash, u64 offset, u64 stored length, u64 length, u64 attributes, u64 checksum}. Monster Hunter Rise's PAKs are minor version 0 with no feature
    (its path hash is two u32 murmur hashes, lower- then upper-case path); PRAGMATA's (Switch 2) are minor version 2 with feature KPKA_BLOCKS (kpka_blocks).
    Attribute bits 0-3: 0 stored, 1 raw deflate, 2 zstd. → [(path hash, offset, stored length, length, attributes)]"""
    with open(path, 'rb') as f:
        h = f.read(16)
        if h[:4] != KPKA: return None
        ver, feat, n = h[4], struct.unpack_from('<H', h, 6)[0], struct.unpack_from('<I', h, 8)[0]
        if ver != 4 or feat & ~KPKA_BLOCKS: red(f'{path}: PAK version {ver}, features {feat:#x}: only version 4 with a plain entry table, or with a block table (0x20), is known')
        t = f.read(0x30 * n)
    return [e[:5] for e in struct.iter_unpack('<Qqqqqq', t)]

@functools.lru_cache(maxsize=8)
def kpka_blocks(path):
    """The block table of a PAK with feature KPKA_BLOCKS (PRAGMATA's re_chunk_000.pak: 51,006 blocks, 3,288 of its 88,582 entries, the Wwise packs and movies), right after the entries:
    u32 block length (0x80000), u32 block count, then one u64 per block, its stored length in bits 42-63 and its offset in the file in bits 0-41. A block whose stored length is the block length
    is stored, any other is one zstd frame of a whole block (the last block of an entry is padded). An entry with attribute KPKA_IN_BLOCKS starts at the block its offset field names, and its
    stored length is the sum of its blocks' stored lengths. → (block length, [(offset, stored length)]), or None"""
    with open(path, 'rb') as f:
        h = f.read(16)
        if h[:4] != KPKA or not struct.unpack_from('<H', h, 6)[0] & KPKA_BLOCKS: return None
        f.seek(16 + 0x30 * struct.unpack_from('<I', h, 8)[0])
        bl, nb = struct.unpack('<II', f.read(8))
        return bl, [(b & (1 << 42) - 1, b >> 42) for b in struct.unpack(f'<{nb}Q', f.read(8 * nb))]

def kpka_block_data(d, e, blocks, head=None):
    """An entry with attribute KPKA_IN_BLOCKS: its (still compressed, attribute bits 0-3) bytes, joined from its blocks"""
    bl, bs = blocks; out = bytearray(); want = min(head or e[3], e[3]); i = e[1]
    while len(out) < want:
        if i >= len(bs): red(f'PAK entry {e[0]:016x}: block {i} is past the block table ({len(bs)} blocks)'); return bytes(out)
        off, n = bs[i]; raw = d[off:off + n]
        out += raw if n == bl else zstd_mod().decompress(raw); i += 1
    return bytes(out[:want])

def kpka_data(d, e, head=None, blocks=None):
    """An entry's data (head: only its first bytes); blocks: kpka_blocks of its PAK, for an entry with attribute KPKA_IN_BLOCKS"""
    import zlib
    _, off, csz, usz, attr = e
    if attr & KPKA_IN_BLOCKS:
        if not blocks: return red(f'PAK entry {e[0]:016x}: its data is in blocks, but its PAK has no block table')
        if attr & 0xf: return red(f'PAK entry {e[0]:016x}: compression {attr & 0xf} inside blocks is not known')
        return kpka_block_data(d, e, blocks, head)
    raw = d[off:off + csz]
    if attr & 0xf == 0: return raw[:head] if head else raw
    if attr & 0xf == 1: return zlib.decompressobj(-15).decompress(raw, head or 0)
    if attr & 0xf == 2:
        zstd = zstd_mod()
        if not head: return zstd.decompress(raw)
        return zstd.ZstdDecompressor().decompress(raw, max_length=head)
    red(f'PAK entry {e[0]:016x}: compression {attr & 0xf} is not known')

def kpka_jobs(files, parts=64):
    """The game reads its PAKs as one view: a path in a later patch PAK (re_chunk_000.pak.patch_NNN.pak, in name order after re_chunk_000.pak) replaces the same path hash in earlier ones.
    Only the newest copy of each path is scanned, so shaders of replaced files do not enter the tables. → ([(path, rel, entries), …] in about equal stored sizes, the PAK paths taken)"""
    paks = [(p, r) for p, r in files if p.endswith('.pak') and kpka_entries(p) is not None]
    if not paks: return [], set()
    view = {}
    for p, r in sorted(paks, key=lambda x: x[1]):
        for e in kpka_entries(p): view[e[0]] = (p, r, e)
    jobs, cur, size, step = [], collections.defaultdict(list), 0, sum(e[2] for _, _, e in view.values()) / parts
    for p, r, e in sorted(view.values(), key=lambda x: (x[1], x[2][1])):
        cur[(p, r)].append(e); size += e[2]
        if size >= step: jobs += [(p_, r_, tuple(es)) for (p_, r_), es in cur.items()]; cur, size = collections.defaultdict(list), 0
    jobs += [(p_, r_, tuple(es)) for (p_, r_), es in cur.items()]
    return jobs, {p for p, _ in paks}

SDF_LAYOUTS = ((0x10, 0x108, 0, 8), (0x18, 0x110, 8, 0x58), (0x18, 0x110, 8, 0x60))   # (first entry, entry length, the stage record's lengths at, its control section at), sdf_shaders
def sdf_layout(d, n, label):
    """The one SDF_LAYOUTS entry under which every stage offset of every entry leads to a control section; every layout is SDF version 1"""
    def fits(lay):
        base, size, lens, at = lay
        if base + size * n > len(d): return False
        offs = [o for i in range(n) for o in struct.unpack_from('<6Q', d, base + size * i + 0x10) if o]
        return bool(offs) and all(o + at + 4 <= len(d) and d[o + at:o + at + 4] == CTL_MAGIC for o in offs)
    lay = [x for x in SDF_LAYOUTS if fits(x)]
    if len(lay) != 1: red(f'{label}: the SDF entries fit {len(lay)} of the {len(SDF_LAYOUTS)} known layouts')
    return lay[0]

def sdf_shaders(d, label):
    """RE Engine shader definition ('SDF\\0'): u16 version 1, u16 entry count, then one of three layouts (sdf_layout picks the one the file's offsets fit). Each entry has six u64 offsets at +0x10
    (vertex, hull, domain, geometry, pixel, compute; 0 = no stage), each to a stage record of {u32 control length, u32 code length} followed by the control section and the code area. Compute code has no header.
    · Monster Hunter Rise (2,685 SDF files in its PAKs, SDK 11) and Ghost Trick: a u64, then 0x108-byte entries from +0x10; the record is the two lengths, then the control section.
    · PRAGMATA (759 files, Switch 2, NVN2): two u64s, then 0x110-byte entries from +0x18 (entry +0: the offset of its name); the record is a 0x58-byte header, the lengths at +8 after a u64 hash,
      then the control section.
    · Resident Evil 4 (Switch 2, NVN2; 23 of its 821 SDF files hold entries, 20,311 stage records): PRAGMATA's entries, with a 0x60-byte record header (the control section at +0x60).
    The stages of one entry form a program, so its vertex / pixel stages are a pair"""
    ver, n = field(d, '<HH', 4, f'{label} SDF header'); out = []
    if not ver and not n: return out   # an empty definition: 16 bytes, version 0, no entries
    if ver != 1: red(f'{label}: SDF version {ver}')
    if not n: return out
    base, size, lens, at = sdf_layout(d, n, label)
    for i in range(n):
        offs = field(d, '<6Q', base + size * i + 0x10, f'{label} SDF entry {i}')
        for st, o in zip(SDF_STAGES, offs):
            if not o: continue
            nctl, ncode = field(d, '<II', o + lens, f'{label} SDF entry {i} {st}'); b = span(d, o + at, nctl + ncode, f'{label} SDF entry {i} {st}'); ctl, code = b[:nctl], b[nctl:]
            why = check(label, st, ctl, code)
            if not why and nvn2_ctl(ctl):   # NVN2: the stage from the control section or the SPH (nvn2_stage); PRAGMATA keeps its 1,407 mesh shaders in the hull slot
                got = nvn2_stage(ctl, code)
                if got == st or (st, got) == ('hs', 'ms'): st = got
                else: why = f'the stage ({got}) does not match the entry slot'
            elif not why and st != 'cs' and sph_stage(code) != st: why = 'the SPH stage does not match the entry slot'
            if why: red(f'{label} SDF entry {i} {st}: {why}')
            out.append((f'{label}#SDF#var{i}', st, ctl, code))
    return out

def kpka_shaders(path, rel, ents, out):
    from romfs import mmap
    blocks = kpka_blocks(path)
    with open(path, 'rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as d:
        for e in ents:
            if e[3] < 0x10: continue
            head = kpka_data(d, e, 4, blocks)
            if head == b'SDF\0': out.extend(sdf_shaders(kpka_data(d, e, blocks=blocks), f'/{rel}#{e[0]:016x}'))
            elif head == OCIO: out.extend(ocio_shaders(kpka_data(d, e, blocks=blocks), f'/{rel}#{e[0]:016x}'))

OCIO = b'OCIO'
def ocio_shaders(d, label):
    """RE Engine's OpenColorIO pipelines ('OCIO'): the colour transforms the frame's last passes draw with (PRAGMATA: its tonemap and display transform; the frame's final composite had no shaders
    without them, so the picture came out cyan-saturated with each new subtitle drawn over the old ones). Their shaders are stage records as in the game's SDF files (SDF_LAYOUTS): a header with the
    control section's and the code area's lengths at +8 (0x58 bytes in PRAGMATA, 0x60 in Resident Evil 4), the control section, the code area. Found by scanning for NVN2 control sections whose
    record header names their length and whose +0x44 names the code area's after them, since the file's own tables are not known. The records are packed: to 4 bytes in PRAGMATA's larger files
    (8ae6c7ee83bc0563: 63 of its 65 records; compute 2ceb3ec288321a37 at 0x3a9f3c), to 1 in Resident Evil 4's (3472b3eda9a8c309: control sections at 0x3712f3, 0x37173b, ...), so any offset is
    tried. Single stages: the program a pipeline pairs them into is in those tables"""
    out, other = [], 0
    for m in re.finditer(re.escape(CTL_MAGIC), d):
        c = m.start()
        for hl in (0x58, 0x60):   # the record header's length: its lengths are at c - hl + 8
            if c < hl: continue
            nctl, ncode = struct.unpack_from('<II', d, c - hl + 8)
            ctl, code = d[c:c + nctl], d[c + nctl:c + nctl + ncode]
            if len(code) == ncode and nctl and (not nvn2_ctl(ctl) or struct.unpack_from('<I', ctl, 0x44)[0] == ncode): break
        else: continue
        if not nvn2_ctl(ctl): other += 1; continue
        st = nvn2_stage(ctl, code)
        if (why := check(label, st, ctl, code)): red(f'{label} OCIO record @{c - hl:#x} {st}: {why}'); continue
        out.append((f'{label}#OCIO@{c - hl:x}', st, ctl, code))
    if other: print(f'[RED] {label}: {other} control sections of a GPU other than NVN2 in an OCIO file are left out (no such file has been read yet)', file=sys.stderr)
    return out

PKZL, PGDAT = b'pkzl', b'DAT\0'
PG_STAGES = {b'VSO\0': 'vs', b'HSO\0': 'hs', b'DSO\0': 'ds', b'GSO\0': 'gs', b'PSO\0': 'ps', b'CSO\0': 'cs'}
def pkz_entries(path):
    """A PlatinumGames PKZ archive (Bayonetta 3: 72 in the RomFS root, 14 GB): 'pkzl', u32 version 0x20000, u64 archive length, u32 file count, u32 entry table offset (0x20), u32 name table length,
    u32 alignment (0x1000); then one 0x20-byte entry per file {u32 name offset, u32 compression name offset (both into the name table right after the entries), u64 length, u64 offset,
    u64 stored length}. ASTRAL CHAIN's version 0x10000 uses the same layout (82 archives, 8,556 ZStandard entries); its last header word is zero instead of the v2 alignment.
    The compression is named per entry: 'OodleKraken' (main+0xcbdf80 maps it to 0xc9 and reads it through Oodle's streaming decoder), 'ZStandard' (0x65) or 'None'.
    → [(name, compression, offset, stored length, length)], or None when path is no PKZ"""
    with open(path, 'rb') as f:
        h = f.read(0x20)
        if h[:4] != PKZL: return None
        ver, _, n, eo, nl = struct.unpack_from('<IQIII', h, 4)
        if ver not in (0x10000, 0x20000): red(f'{path}: PKZ version {ver:#x}: only 0x10000 and 0x20000 are known')
        f.seek(eo); t = f.read(0x20 * n + nl)
    nm = lambda o: t[0x20 * n + o:t.index(b'\0', 0x20 * n + o)].decode()
    return [(nm(a), nm(c), off, csz, usz) for a, c, usz, off, csz in struct.iter_unpack('<IIQQQ', t[:0x20 * n])]

def pkz_jobs(files, parts=64):
    """Every entry of every PKZ in ranges of about equal stored length (all of Bayonetta 3's shaders are in root_000.pkz, but no file name is relied on). → ([(path, rel, entries), …], the PKZ paths)"""
    pk = [(p, r, pkz_entries(p)) for p, r in files if p.endswith('.pkz')]
    pk = [x for x in pk if x[2] is not None]
    jobs, step = [], sum(e[3] for _, _, es in pk for e in es) / parts
    for p, r, es in pk:
        cur, size = [], 0
        for e in es:
            cur.append(e); size += e[3]
            if size >= step: jobs.append((p, r, tuple(cur))); cur, size = [], 0
        if cur: jobs.append((p, r, tuple(cur)))
    return jobs, {p for p, _, _ in pk}

def pkz_shaders(path, rel, ents, out):
    """A range of PKZ entries (pkz_jobs), each decoded and scanned like a loose file: Oodle Kraken through the game's own decoder in the Mac host (oodle)"""
    with open(path, 'rb') as f:
        for name, comp, off, csz, usz in ents:
            f.seek(off); c = f.read(csz)
            if comp == 'None': d = c
            elif comp == 'OodleKraken': d = oodle(c, usz)
            elif comp == 'ZStandard': d = zstd_mod().decompress(c)
            else: red(f'/{rel}/{name}: compression {comp!r} is not known')
            if len(d) != usz: red(f'/{rel}/{name}: {len(d)} bytes decoded, the entry says {usz}')
            scan_blob(d, f'/{rel}/{name}', out)

CPK = b'CPK '
def cpk_jobs(files, parts=64, names=None):   # PEANUTS: names= (the targeted scan's entries, see below)
    """Every entry of every CRI CPK archive in ranges of about equal length (Bayonetta 2: six in the RomFS root, 9.5 GB, 6,091 files, 12 GB of them CRILAYLA-compressed; its shaders are BNSH
    files in shader.dat, shader2.dat and shadereff.dat, but no file name is relied on). → ([(path, rel, entries), …], the CPK paths)
    PEANUTS: names ({rel: entry names}, the targeted scan's, cpk_map_entries): only those entries of that CPK, when it has every one of them (Persona 5 Royal: its 30,646 shaders are in 10
    GSC files of ALL_USEU.CPK, which the scan otherwise reads whole in 63 ranges, ~30 min of the phone's build); else every entry, as before. The targeted scan's tables are compared with
    the profile's afterwards (profile_differs), and a difference falls back to the full scan, so a shader outside these entries is never lost"""
    import cpk
    with_head = []
    for p, r in files:
        if p.lower().endswith('.cpk'):
            with open(p, 'rb') as f: h = f.read(4)
            if h != CPK: continue
            try:
                es = cpk.files(p)
                if names and names.get(r):   # PEANUTS: the map's entries only (see the doc above)
                    # a name is an entry, or a member path inside one ('<entry>/<member>': an archive in the CPK)
                    ent = {e[0] for e in es}
                    hit = {n: next((n[:i] for i in [len(n)] + [i for i in range(len(n) - 1, 0, -1) if n[i] == '/'] if n[:i] in ent), None) for n in names[r]}
                    if all(hit.values()):
                        want_e = set(hit.values()); keep = [e for e in es if e[0] in want_e]
                        print(f'targeted CPK: /{r}: {len(keep):,} of {len(es):,} entries hold the shaders of the profile\'s shader_map.tsv; only these are read', flush=True); es = keep
                    else: print(f'[RED] /{r}: {sum(1 for v in hit.values() if not v):,} of the map\'s entries are not in the CPK; every entry is read', flush=True)
                with_head.append((p, r, es))
            except (ValueError, struct.error, KeyError, UnicodeDecodeError) as e:   # a layout cpk.py does not read: scanned as a loose file, as before CPKs were read (13 Sentinels and Catherine: Full Body were not checked)
                print(f'[RED] /{r}: the CPK cannot be read ({e}); scanned as one file', flush=True)
    jobs, step = [], sum(e[3] for _, _, es in with_head for e in es) / parts
    for p, r, es in with_head:
        cur, size = [], 0
        for e in es:
            cur.append(e); size += e[3]
            if size >= step: jobs.append((p, r, tuple(cur))); cur, size = [], 0
        if cur: jobs.append((p, r, tuple(cur)))
    return jobs, {p for p, _, _ in with_head}

# PEANUTS: the targeted scan's CPK entries (cpk_jobs' names=): {rel of a .cpk of files: {entry names}} from the map's sources, '/<cpk>/<entry>#…' (cpk_shaders labels each
# shader '/<rel>/<entry name>' + its container), the entry being the source between the CPK's path and its first '#'
def cpk_map_entries(files):
    cpks = {r for _, r in files if r.lower().endswith('.cpk')}
    if not cpks: return {}
    out = {}
    for s in map_sources():
        r = source_file(s, cpks)
        if r and len(s) > len(r) + 1 and s[len(r)] == '/': out.setdefault(r, set()).add(s[len(r) + 1:].split('#', 1)[0])
    return out

def cpk_shaders(path, rel, ents, out):
    """A range of CPK entries (cpk_jobs), each decoded (CRILAYLA or stored) and scanned like a loose file"""
    import cpk
    for e in ents:
        try: d = cpk.read(path, e)
        except (ValueError, IndexError) as x:   # a compression cpk.py does not decode: the entry is left out, and the split goes on
            print(f'[RED] /{rel}/{e[0]}: {x}; not scanned', flush=True); continue
        scan_blob(d, f'/{rel}/{e[0]}', out)

# PEANUTS begin: Media.Vision's MVGL archives in their 64-bit layout (Digimon Story Time Stranger, 010062E01FE0C000: 176,835 entries in app_0.nx64.mvgl, 6.2 GB; mvgl.py).
# Read whole, the 6.2 GB archive failed on macOS (one read() of more than 2 GB: OSError EINVAL) and gave no shader. Its shaders are the archive's 'shad' entries (the archive's own type
# field, not a file name): 28,354 vertex and 28,354 pixel shaders, each one LZ4 block holding an NX?S container (nxsh_shader)
MVGL = b'MDB1'
def mvgl_jobs(files, parts=64):
    """Every 'shad' entry of every 64-bit MVGL archive, in ranges of about equal stored length. → ([(path, rel, entry names), …], the archive paths)
    An archive whose tables do not read is left out with a red line, as ue_legacy_jobs leaves out a pak, and is not scanned as a loose file either"""
    import mvgl
    arcs, bad = [], set()
    for p, r in files:
        if not p.lower().endswith('.mvgl'): continue
        with open(p, 'rb') as f: h = f.read(0x20)
        if h[:4] != MVGL or not mvgl.wide(h): continue   # the 32-bit layout (Cyber Sleuth, an OpenGL game) is scanned as before
        a = None
        try:
            a = mvgl.Archive(p)
            arcs.append((p, r, [(n, a.files[n][2]) for n in sorted(a.files) if n.endswith('.shad')]))
        except (OSError, ValueError, struct.error) as e:
            print(f'[RED] /{r}: the MVGL archive cannot be read ({e}); its shaders are left out', flush=True); bad.add(p)
        finally:
            if a: a.f.close()
    jobs, step = [], max(1, sum(c for _, _, es in arcs for _, c in es) / parts)
    for p, r, es in arcs:
        cur, size = [], 0
        for n, c in es:
            cur.append(n); size += c
            if size >= step: jobs.append((p, r, (MVGL, tuple(cur)))); cur, size = [], 0
        if cur: jobs.append((p, r, (MVGL, tuple(cur))))
    return jobs, {p for p, _, _ in arcs} | bad

def nxsh_shader(d, label):
    """One NX?S container (NXVS vertex, NXFS pixel): +0x04 its length, +0x0c / +0x10 the control section's offset and length, +0x14 / +0x18 the code area's"""
    n, _, co, cn, ko, kn = field(d, '<IIIIII', 4, f'{label} NX?S header')
    if n != len(d): red(f'{label}: the NX?S header says {n:#x} bytes, the entry has {len(d):#x}')
    ctl, code = span(d, co, cn, f'{label} control section'), span(d, ko, kn, f'{label} code area')
    st = 'cs' if code[:4] == CS_MAGIC else sph_stage(code) if code[:4] == GFX_MAGIC else None
    why = check(label, st, ctl, code) if st else 'unknown shader stage'
    if why: red(f'{label}: {why}')
    return (label, st, ctl, code)

NXSH = re.compile(rb'NX[VFCGHD]S')
def nxsh_in(d, label, skip):
    """Every NX?S container inside d whose header holds (control section at +0x40, the code area after it, both inside its length): the shaders, and each container's span
    added to skip. Digimon Story Time Stranger keeps its engine's own shaders in main as such containers (172 pixel, 28 vertex, 2 compute), the first scene's among them; the
    control-section heuristic of raw_shaders paired none of them (the code area lies after the control section's assembly text, not at its own length)"""
    out = []
    for m in NXSH.finditer(d):
        a = m.start()
        if a & 3 or a + 0x1c > len(d): continue
        n, _, co, cn, ko, kn = struct.unpack_from('<IIIIII', d, a + 4)
        if co != 0x40 or not (0x40 <= ko and ko + kn <= n) or a + n > len(d) or d[a + co:a + co + 4] != CTL_MAGIC or co + cn > ko: continue
        ctl, code = d[a + co:a + co + cn], d[a + ko:a + ko + kn]
        st = 'cs' if code[:4] == CS_MAGIC else sph_stage(code) if code[:4] == GFX_MAGIC else None
        if not st or check(label, st, ctl, code): continue
        out.append((f'{label}#NXSH@{a:#x}', st, ctl, code)); skip.append((a, a + n))
    return out

def mvgl_shaders(path, rel, names, out):
    """A range of a 64-bit MVGL archive's 'shad' entries (mvgl_jobs): an NX?S container is read by its header, anything else scanned like a loose file"""
    import mvgl
    a = mvgl.Archive(path)
    try:
        for n in names:
            d, label = a.read(n), f'/{rel}/' + n.replace('\\', '/')
            if d[:2] == b'NX' and d[3:4] == b'S': out.append(nxsh_shader(d, label))
            else: scan_blob(d, label, out)
    finally: a.f.close()
# PEANUTS end

# PEANUTS: TT Games' DAT archives (ttdat.py), LEGO CITY UNDERCOVER.
TTDAT = 'TT Games DAT'   # job tag of a range of a DAT archive's files (ttdat_jobs)
def ttdat_jobs(files, parts=64):
    """Every file of every TT Games DAT archive (found by its index, not its name) in ranges of about equal length: LEGO CITY UNDERCOVER's five, 14.7 GB of files, 61,000 of them RFPK-
    compressed; its shaders are BNSH files in the .nnx_shaders resources, but no file name is relied on. → ([(path, rel, (TTDAT, files)), …], the DAT paths)"""
    import ttdat
    dats = []
    for p, r in files:
        if not ttdat.is_ttdat(p): continue
        try: dats.append((p, r, ttdat.files(p)))
        except (ValueError, struct.error) as e: print(f'[RED] /{r}: the DAT index cannot be read ({e}); scanned as one file', flush=True)
    jobs, step = [], max(sum(e[3] for _, _, es in dats for e in es) / parts, 1)
    for p, r, es in dats:
        cur, size = [], 0
        for e in es:
            cur.append(e); size += e[3]
            if size >= step: jobs.append((p, r, (TTDAT, tuple(cur)))); cur, size = [], 0
        if cur: jobs.append((p, r, (TTDAT, tuple(cur))))
    return jobs, {p for p, _, _ in dats}

def ttdat_shaders(path, rel, ents, out):
    """A range of a DAT archive's files (ttdat_jobs), each decoded (RFPK / ZIPX chunks, or stored) and scanned like a loose file; labels /<DAT>/<path in the archive>"""
    import ttdat
    with open(path, 'rb') as f:
        for e in ents:
            try: d = ttdat.read(path, e, f)
            except ValueError as x: print(f'[RED] /{rel}/{e[0]}: {x}; not scanned', flush=True); continue
            scan_blob(d, f'/{rel}/{e[0]}', out)

# PEANUTS: Split Diablo III packages by byte range.
D3CPK = b'D3CPK'   # job tag of a Diablo III package's byte range (d3cpk_jobs)
def d3cpk_jobs(files, parts=64):
    """Diablo III's console packages (d3cpk.py; .cpk like CRI's, another format) in byte ranges of about equal length: Diablo III: Eternal Collection 2.7.7 has 37, 16 GB.
    → ([(path, rel, (D3CPK, start, end)), …], the package paths)"""
    import d3cpk
    ds = []
    for p, r in files:
        if not p.lower().endswith('.cpk'): continue
        with open(p, 'rb') as f: h = f.read(8)
        if d3cpk.is_d3cpk(h): ds.append((p, r, os.path.getsize(p)))
    step = max(sum(n for *_, n in ds) // parts, 1 << 24)
    return [(p, r, (D3CPK, a, min(a + step, n))) for p, r, n in ds for a in range(0, n, step)], {p for p, _, _ in ds}

def d3cpk_shaders(path, rel, start, end, out):
    """A byte range of a Diablo III package (d3cpk_jobs): every zlib stream whose record starts in it (d3cpk.streams), searched for control sections each directly followed by its code area
    (control +0x704 bytes), as the game's shader SNO assets hold them (2.7.7: a control section of 0x850 bytes; the programs the game draws the title with are in ClientCommon.cpk). Each is a
    program of one stage (separable_pairs). A control section of a plausible length (0x760 to 0x880 bytes, as tfxo_shaders) not followed by its code area in the same stream is counted and named:
    in ClientCommon.cpk none is (3,528 control sections), so a stream that splits a file would show here"""
    import d3cpk
    with open(path, 'rb') as f:
        f.seek(start); d = f.read(end - start + d3cpk.SPAN)
    lost = []
    for p, _, x in d3cpk.streams(d, 0, end - start, start):
        label = f'/{rel}@{start + p:#x}'
        for m in re.finditer(re.escape(CTL_MAGIC), x):
            c = m.start()
            if c + 0x708 > len(x): continue
            n, k = struct.unpack_from('<I', x, c + 0x20)[0], struct.unpack_from('<I', x, c + 0x704)[0]
            if not 0x760 <= n <= 0x880: continue   # the magic in other data
            ctl, code = x[c:c + n], x[c + n:c + n + k]
            st = glslc_stage(ctl, code) if len(code) == k else None
            if st and not check(label, st, ctl, code): out.append((f'{label}#D3@{c:#x}', st, ctl, code))
            else: lost.append(f'{label}+{c:#x}')
    if lost: print(f'[RED] /{rel} {start:#x}..{end:#x}: {len(lost)} control section(s) not followed by their code area in the same stream, left out (first: {lost[0]})', flush=True)


# Telltale .ttarch2 (NCTT/4ATT with ZCTT chunked Deflate .t3fxpack)
TTARCH2 = b'TT2.'
def ttarch2_jobs(files, parts=64):
    jobs, seen = [], set()
    for path, r in files:
        if not path.lower().endswith('.ttarch2'): continue
        try:
            with open(path, 'rb') as f:
                h = f.read(24)
                if len(h) < 24 or h[:4] != b'NCTT' or h[12:16] != b'4ATT': continue
                name_sz, fcnt = struct.unpack_from('<II', h, 16)
                if fcnt == 0 or fcnt > 65536 or name_sz > 64 * 1024 * 1024: continue
                zoff = 24 + fcnt * 28 + name_sz
                f.seek(zoff)
                zh = f.read(12)
                if len(zh) < 12 or zh[:4] != b'ZCTT': continue
                _, count = struct.unpack_from('<II', zh, 4)
        except OSError:
            continue
        if count == 0: continue
        step = max(count // parts, 64)
        for a in range(0, count, step):
            jobs.append((path, r, (TTARCH2, zoff, a, min(a + step, count))))
        seen.add(path)
    return jobs, seen

def ttarch2_shaders(path, rel, zoff, start, end, out):
    with open(path, 'rb') as f:
        f.seek(zoff)
        _, chunk_sz, count = struct.unpack('<4sII', f.read(12))
        offs = struct.unpack(f'<{count + 1}Q', f.read((count + 1) * 8))
        lo, hi = max(0, start - 2), min(count, end + 2)
        buf = bytearray()
        win_start = win_end = 0
        for i in range(lo, hi):
            if i == start: win_start = len(buf)
            f.seek(zoff + offs[i])
            raw = f.read(offs[i + 1] - offs[i])
            dec = b''
            for wb in (-15, 15):
                try: dec = zlib.decompress(raw, wb); break
                except Exception: pass
            buf.extend(dec)
            if i + 1 == end: win_end = len(buf)
    x = bytes(buf)
    base_off = lo * chunk_sz
    label = f'/{rel}'
    for m in re.finditer(re.escape(CTL_MAGIC), x):
        c = m.start()
        if c < win_start or c >= win_end or c + 0x708 > len(x): continue
        nctl, k = struct.unpack_from('<I', x, c + 0x20)[0], struct.unpack_from('<I', x, c + 0x704)[0]
        if not 0x760 <= nctl <= 0x1000 or not 0x80 <= k <= 0x400000 or c + nctl > len(x): continue
        ctl = x[c:c + nctl]
        cands = [(c - k - g, False) for g in (4, 0, 8, 12, 16, 20, 24, 32)] + [(c + nctl + g, False) for g in (0, 4, 8, 12, 16)]
        if len(ctl) >= 0x754 and all(struct.unpack_from('<3I', ctl, 0x748)):
            cands.append((c - k - 4, True))
        for ko, raw_cs in cands:
            if ko < 0 or ko + k > len(x): continue
            code = x[ko:ko + k]
            if not raw_cs and code[:4] not in (GFX_MAGIC, CS_MAGIC): continue
            st = glslc_stage(ctl, code)
            if st and not check(label, st, ctl, code):
                out.append((f'{label}#TT2@{base_off + c:#x}', st, ctl, code))
                break


def runtime_nros(romfs, mainnso):
    """[(name, bytes)] the NROs the game runs that no RomFS file holds, read like main: DM_NRO_DIR's *.nro when it is set (the desktop packer's collection, the NSP script's
    capture), else the NROs a boot stub packs into main (dm/tools/boot_nro.py) that the RomFS's NRRs register (Mario Tennis Fever's whole game code). The phone's Prepare
    runs the split without DM_NRO_DIR, so the split takes them from the version's own ExeFS itself; loose NROs in the RomFS are scanned as RomFS files anyway"""
    d = os.environ.get('DM_NRO_DIR')
    if d: return [(os.path.basename(n), open(n, 'rb').read()) for n in sorted(glob.glob(os.path.join(d, '*.nro')))]
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tools'))
    import nro_collect
    want = nro_collect.nrr_hashes(romfs)
    if not want: return []
    got = {}
    for _, body in nro_collect.boot_stub_nros(romfs, os.path.dirname(mainnso)):
        h = hashlib.sha256(body).digest()
        if h in want: got.setdefault(h, body)
    return [(f'nro{i}.nro', got[h]) for i, h in enumerate(sorted(got))]   # named as nro_collect.py names them (nro<i>, hash order): the map's source column is the desktop split's

CRA = b'CRA.'
def cra_jobs(files, parts=64, nros=()):
    """Every file of Camelot's archive in ranges of about equal length (Mario Tennis Fever: the whole game in rom:/42, 8,671 files, 7.6 GB; cra.py). Its index is in the NRO the game decodes at run time,
    one of nros (runtime_nros). → ([(path, rel, entries), …], the archive paths)"""
    jobs, arcs = [], set()
    for p, r in files:
        with open(p, 'rb') as f: h = f.read(4)
        if h != CRA: continue
        import cra
        idx = None
        for _, body in nros:
            try: idx = cra.Index(body); break
            except cra.Error: continue
        if idx is None: red(f'/{r}: a CRA archive, and none of the game\'s {len(nros)} NROs (DM_NRO_DIR {os.environ.get("DM_NRO_DIR")}, else those a boot stub packs into main) holds its file table')
        es = idx.files()
        step = sum(e[2] for e in es) / parts
        cur, size = [], 0
        for e in es:
            cur.append(e); size += e[2]
            if size >= step: jobs.append((p, r, tuple(cur))); cur, size = [], 0
        if cur: jobs.append((p, r, tuple(cur)))
        arcs.add(p)
    return jobs, arcs

def cra_shaders(path, rel, ents, out):
    """A range of a CRA archive's files, unscrambled and scanned like loose files; sound and movies (their magics: FSTM, EBML) are left out by their first block, as unscrambling is the slow part"""
    import cra
    with open(path, 'rb') as f:
        for e in ents:
            if cra.head(f, e)[:4] in (b'FSTM', b'\x1aE\xdf\xa3'): continue
            scan_blob(cra.undo(cra.read(f, e)), f'/{rel}/{e[1]}', out)

PDAT, PDAT_PMAP = b'PDAT', b'PMAP'
PDAT_ZSTD, PDAT_CTL, PDAT_SPAN = b'\x28\xb5\x2f\xfd', CTL_MAGIC + b'\xc9\0\0\0', 1 << 20   # a PMAP frame never takes up 1 MB (the largest of Kirby Air Riders' 27,299: 186 KB inflated); pdat_shaders stops if one does
PDAT_HEAD = 0x21000   # a frame's header and whole first block (128 KB at most): zstd gives no output before it has the block

def pdat_jobs(files, parts=64):
    """The .dat archives of Kirby Air Riders' engine (phx; magic PDAT) in byte ranges of about equal length: 16.6 GB of records, each a flatbuffer whose tag is at +4, most of them one zstd frame
    each. → ([(path, rel, (PDAT, start, end)), …], the PDAT paths)"""
    ds = []
    for p, r in files:
        with open(p, 'rb') as f: h = f.read(4)
        if h == PDAT: ds.append((p, r, os.path.getsize(p)))
    step = max(sum(n for *_, n in ds) // parts, 1 << 24)
    return [(p, r, (PDAT, a, min(a + step, n))) for p, r, n in ds for a in range(0, n, step)], {p for p, _, _ in ds}

def pdat_shaders(path, rel, start, end, out):
    """A byte range of a PDAT archive (pdat_jobs). The catalog that lists the records (assets.cat, a PARC file of ID hashes) is not read: a record is found by what it is. A PMAP record is one
    shader program: its control sections (NVN2, 0xe0 to 0x128 bytes, their own length at +0x30) lie 8-aligned in the flatbuffer, each directly followed by its code area (control +0x44 bytes), as
    vertex + pixel (19,143 records), vertex + pixel + geometry (85) or one compute shader (8,071). A record too small to shrink is stored as it is, so control sections are looked for outside the frames too (one, compute)"""
    zstd = zstd_mod()
    with open(path, 'rb') as f:
        f.seek(start); d = f.read(end - start + PDAT_SPAN)
    def program(x, at, label):
        for m in re.finditer(re.escape(PDAT_CTL), x):
            c = m.start()
            if c & 7 or c + NVN2_KEY_CTL > len(x): continue
            nctl, ncode = struct.unpack_from('<I', x, c + 0x30)[0], struct.unpack_from('<I', x, c + 0x44)[0]
            if nctl < NVN2_KEY_CTL or c + nctl + ncode > len(x): red(f'{label}: the control section at {c:#x} runs past its record')
            ctl, code = x[c:c + nctl], x[c + nctl:c + nctl + ncode]
            st = nvn2_stage(ctl, code)
            if st is None or (why := check(label, st, ctl, code)): red(f'{label}: the shader at {c:#x} is not one: {why if st else "no stage"}')
            out.append((f'{label}@{at:#x}#var0', st, ctl, code))
    frames = []   # the frames' extents here, so a control section inside a stored literal of one is not read as a stored record
    p = d.find(PDAT_ZSTD, 0, end - start)
    while p >= 0:
        try:
            z = zstd.ZstdDecompressor(); head = z.decompress(d[p:p + PDAT_HEAD], max_length=8)
        except zstd.ZstdError: head = b''   # the magic inside another frame's data
        if head[4:8] == PDAT_PMAP:
            z = zstd.ZstdDecompressor(); x = z.decompress(d[p:p + PDAT_SPAN])
            if not z.eof: red(f'/{rel}: the PMAP frame at {start + p:#x} is longer than {PDAT_SPAN:#x} bytes')
            frames.append((p, p + PDAT_SPAN - len(z.unused_data)))
            program(x, start + p, f'/{rel}#PMAP')
        p = d.find(PDAT_ZSTD, p + 4, end - start)
    for m in re.finditer(re.escape(PDAT_CTL), d[:end - start]):
        c = m.start()
        if not any(a <= c < b for a, b in frames):
            n = struct.unpack_from('<I', d, c + 0x30)[0] + struct.unpack_from('<I', d, c + 0x44)[0]
            program(d[c:c + n], start + c, f'/{rel}#PMAP')

ZIP = b'PK\x03\x04'
VZIP = b'VZIP'   # Star Fox's data.zip: a zip archive behind the engine's own 18 MB index (its "vfs.zip.c"), which zipfile reads through its central directory as any other
VIPER_GLSLC = b'\x91\x68\x86\x19'
VIPER_CHUNK = 0x10000

def viper_zip_member(z, info):
    """A member of Star Fox's data.zip (its engine's vfs.zip.c): the central directory calls it stored, but a member whose size on disk differs from its file size is a chain of 64 KB chunks,
    each a u32 length and an LZ4 block of that length, compressed against the previous chunk's output as its dictionary (a chunk whose length equals what is left is stored raw).
    The CRC the directory keeps is the decoded data's, so zipfile's own read stops on it; 114,154 members, 33 GB, all check"""
    import lz4.block
    z.fp.seek(info.header_offset); h = z.fp.read(30)
    if h[:4] != ZIP: red(f'{z.filename or "zip"}/{info.filename}: no local header at {info.header_offset:#x}')
    nlen, xlen = struct.unpack_from('<HH', h, 26)
    z.fp.seek(info.header_offset + 30 + nlen + xlen); d = z.fp.read(info.compress_size); u = info.file_size
    out, off = bytearray(), 0
    while off + 4 <= len(d) and len(out) < u:
        n = struct.unpack_from('<I', d, off)[0]; off += 4; want = min(VIPER_CHUNK, u - len(out))
        if not 0 < n <= len(d) - off: red(f'{info.filename}: LZ4 chunk of {n} bytes at {off - 4:#x} runs past the member ({len(d)} bytes)')
        if n == want: out += d[off:off + n]
        else:
            try: out += lz4.block.decompress(d[off:off + n], uncompressed_size=want, dict=bytes(out[-VIPER_CHUNK:])) if out else lz4.block.decompress(d[off:off + n], uncompressed_size=want)
            except lz4.block.LZ4BlockError as e: red(f'{info.filename}: LZ4 chunk at {off - 4:#x}: {e}')
        off += n
    if off != len(d) or len(out) != u: red(f'{info.filename}: the LZ4 chunks make {len(out)} of {u} bytes from {off} of {len(d)}')
    if zlib.crc32(out) & 0xFFFFFFFF != info.CRC: red(f'{info.filename}: CRC mismatch after the LZ4 chunks')
    return bytes(out)

# PEANUTS(upstream-candidate) begin: accept equivalent local ZIP member names.
def zip_local_name(z, info):
    """Return the alternate local name only when separators are the sole discrepancy."""
    name = info.orig_filename
    if info.flag_bits or info.compress_type not in (0, 8) or not name.isascii():
        return None
    z.fp.seek(info.header_offset)
    header = z.fp.read(30)
    if len(header) != 30 or header[:4] != ZIP:
        return None
    flags, method, crc, packed, size, nlen, xlen = struct.unpack_from('<HH4xIIIHH', header, 6)
    if (flags, method, crc, packed, size) != (info.flag_bits, info.compress_type, info.CRC, info.compress_size, info.file_size):
        return None
    if nlen != len(name) or info.header_offset + 30 + nlen + xlen + packed > z.start_dir:
        return None
    local = z.fp.read(nlen)
    if b'\\' in local and local.replace(b'\\', b'/') == name.encode('ascii'):
        return local.decode('ascii')
    return None
# PEANUTS end


def zip_member(z, name):
    """A zip member's data: zipfile's, or viper_zip_member's for a member the directory calls stored at another size than its file size (Star Fox)"""
    info = z.getinfo(name)
    if info.compress_type == 0 and info.compress_size != info.file_size: return viper_zip_member(z, info)
    # PEANUTS begin: retry with the verified local name; zipfile still checks overlap and CRC.
    import zipfile
    try:
        return z.read(info)
    except zipfile.BadZipFile:
        local = zip_local_name(z, info)
        if local is None:
            raise
    from copy import copy
    local_info = copy(info)
    local_info.orig_filename = local
    data = z.read(local_info)
    if len(data) != info.file_size:
        raise zipfile.BadZipFile(f'{name}: ZIP member is shorter than its directory size')
    return data
    # PEANUTS end

def viper_shader(d, label):
    """Star Fox's shader binaries (its engine's _vrender_shader_binary_t, one per data.zip member): the GLSLC output magic, u32 code length, u32 control length, u32 0, a 64-bit hash, then the
    code area and the NVN2 control section (version 0xc9), nothing else: 2,828 members, 1,480 vertex, 1,300 pixel, 48 compute. One stage each, paired at draw time (separable_pairs).
    → [(key, stage, control, code)], or None when d is not one (another file that starts with the magic is read as before)"""
    if len(d) < 0x18 + NVN2_KEY_CTL or d[:4] != VIPER_GLSLC: return None
    ncode, nctl = struct.unpack_from('<II', d, 4)
    if 0x18 + ncode + nctl != len(d) or not ncode or not nctl: return None
    code, ctl = d[0x18:0x18 + ncode], d[0x18 + ncode:]
    if not nvn2_ctl(ctl): return None
    st = nvn2_stage(ctl, code)
    if not st: red(f'{label}: a shader binary of no known stage (control +0x56 {ctl[0x56] if len(ctl) > 0x56 else None}, code {code[:4].hex()})')
    if why := check(label, st, ctl, code): red(f'{label} ({st}): {why}')
    return [(f'{label}#VIPER', st, ctl, code)]

def zip_jobs(files, parts=64):
    """Every member of every zip archive in ranges of about equal length (Portal: the whole game in game.zip, 41,416 members, 4.6 GB inflated, Deflate or stored; its GLSLC outputs are the
    221 nxcontent/nvsb/*.nvsb files, but no name is relied on). → ([(path, rel, (ZIP, members)), …], the zip paths). An archive zipfile cannot read is scanned as one file, as before"""
    import zipfile
    zs, shown = [], time.monotonic()
    for i, (p, r) in enumerate(files):
        # the full scan gives every RomFS file (186,583 in Ocarina of Time): a 'progress' line at most twice a second, so the phone's card counts them instead of
        # standing still (the scan's own lines start again from 0 after it)
        if len(files) >= 1000 and time.monotonic() - shown >= 0.5: print(f'progress: {i}/{len(files)}', flush=True); shown = time.monotonic()
        with open(p, 'rb') as f: h = f.read(4)
        if h not in (ZIP, VZIP): continue   # VZIP: Star Fox's data.zip
        try:
            with open(p, 'rb') as source, zipfile.ZipFile(source) as z: zs.append((p, r, [(i.filename, i.file_size) for i in z.infolist() if not i.is_dir()]))
        except (zipfile.BadZipFile, OSError, ValueError) as e: print(f'[RED] /{r}: the zip cannot be read ({e}); scanned as one file', flush=True)
    jobs, step = [], sum(n for _, _, es in zs for _, n in es) / parts
    for p, r, es in zs:
        cur, size = [], 0
        for nm, n in es:
            cur.append(nm); size += n
            if size >= step: jobs.append((p, r, (ZIP, tuple(cur)))); cur, size = [], 0
        if cur: jobs.append((p, r, (ZIP, tuple(cur))))
    return jobs, {p for p, _, _ in zs}

def zip_shaders(path, rel, names, out):
    """A range of zip members (zip_jobs), each inflated and scanned like a loose file: scan_blob, then whole GLSLC outputs (Portal's .nvsb files: a 0x60-byte 'NVSB' header, then one
    GLSLC output of a vertex and a pixel shader)"""
    import zipfile
    with open(path, 'rb') as source, zipfile.ZipFile(source) as z:
        for nm in names:
            d = zip_member(z, nm); n = len(out)
            scan_blob(d, f'/{rel}/{nm}', out)
            if len(out) == n and d[:4] != b'MSHD' and b'\x91\x68\x86\x19' in d: out += glslc_shaders(d, f'/{rel}/{nm}', need=False)

def pgdat_members(d, label):
    """A PlatinumGames DAT archive: 'DAT\\0', u32 file count, then the offsets of five tables: file offsets (u32 each), extensions (4 bytes each), names (u32 name length, then one name of that
    length each), file lengths (u32 each), a name hash map. Members may be DAT archives again. → [(name, data)], or None when the tables do not fit the data (another game's file that only starts
    with the same four bytes is then scanned as before)"""
    n, ot, et, nt, st = struct.unpack_from('<5I', d, 4)
    if not n: return []
    if max(ot + 4 * n, st + 4 * n, nt + 4) > len(d): return None
    offs, sizes, w = struct.unpack_from(f'<{n}I', d, ot), struct.unpack_from(f'<{n}I', d, st), struct.unpack_from('<I', d, nt)[0]
    if nt + 4 + w * n > len(d) or any(o + s > len(d) for o, s in zip(offs, sizes)): return None
    names = [d[nt + 4 + w * i:nt + 4 + w * (i + 1)].split(b'\0')[0].decode(errors='replace') for i in range(n)]
    return [(nm, d[o:o + s]) for nm, o, s in zip(names, offs, sizes)]

def pg_shader(d, label):
    """A PlatinumGames shader object (Bayonetta 3: 8,024 in root_000.pkz's shader*.dat and autoshadereff.dat): 'VSO\\0' / 'PSO\\0' / 'CSO\\0' / 'HSO\\0' / 'DSO\\0' (the stage), 4 version bytes
    (bytes 6 and 7: the GPU code version, 1.9 to 1.16, which the engine checks against the driver's, main+0xd0da20), u32 control length, u32 control offset (0x18), u32 code length, u32 code offset; nothing else. One stage each: the engine binds its programs per stage,
    so they are paired as single-stage programs (separable_pairs)"""
    st = PG_STAGES[d[:4]]
    nctl, octl, ncode, ocode = struct.unpack_from('<4I', d, 8)
    if octl + nctl > len(d) or ocode + ncode > len(d): red(f'{label}: shader object sections out of bounds')
    ctl, code = d[octl:octl + nctl], d[ocode:ocode + ncode]
    why = check(label, st, ctl, code)
    if not why and st != 'cs' and sph_stage(code) != st: why = f'the SPH stage {sph_stage(code)} does not match the object\'s magic'
    if why: red(f'{label} ({st}): {why}')
    return [(f'{label}#PGSO', st, ctl, code)]

def pg_sized_shader(d, label):
    """PlatinumGames' binding-table form: u32 prefix length (including itself), bindings, u32 code length, code, u32 control length, control. NieR:Automata's 1,371 objects in five DATs
    all have a 0x88-byte prefix and 0x880 control bytes; keys match the objects passed to NVN at boot. Recognize the section boundaries and NVN magics, without relying on a title or filename."""
    if len(d) < 12: return []
    prefix = struct.unpack_from('<I', d)[0]
    if prefix < 4 or prefix & 3 or prefix + 8 > len(d): return []
    ncode = struct.unpack_from('<I', d, prefix)[0]
    codeoff, ctlsize = prefix + 4, prefix + 4 + ncode
    if ncode < 0x80 or ctlsize + 4 > len(d) or d[codeoff:codeoff + 4] not in (GFX_MAGIC, CS_MAGIC): return []
    nctl = struct.unpack_from('<I', d, ctlsize)[0]
    ctloff = ctlsize + 4
    if nctl < 0x760 or ctloff + nctl != len(d) or d[ctloff:ctloff + 4] != CTL_MAGIC: return []
    ctl, code = d[ctloff:], d[codeoff:ctlsize]
    st = 'cs' if code[:4] == CS_MAGIC else sph_stage(code)
    if st is None: red(f'{label}: binding-table shader has an unknown SPH stage')
    why = check(label, st, ctl, code)
    if why: red(f'{label} ({st}): {why}')
    return [(f'{label}#PGSO', st, ctl, code)]

MTARC, MTSPK = b'ARC\0', b'SPK\0'
# PEANUTS(upstream-candidate) begin: detect both ARC v7 entry widths, ARC v9, and stream SPK records.
def _zlib_header(d):
    return len(d) >= 2 and (d[0] & 0xf) == 8 and (d[0] >> 4) <= 7 and (d[0] * 256 + d[1]) % 31 == 0

def mtarc_members(d, label):
    """Capcom MT Framework ARC: magic, u16 version, u16 count, then a table.
    Version 7 entries are 0x90 bytes in The Great Ace Attorney Chronicles (128-byte path)
    and 0x50 bytes in Resident Evil 6 (64-byte path). Four little-endian u32s
    follow the path: type hash, stored size, size (low 29 bits) with flags, offset.
    A member is stored if its sizes match, and zlib-compressed otherwise.
    Version 9 (Resident Evil HD Remaster: 3,899 archives) has 0x54-byte entries:
    a 64-byte path, type hash, stored size, size, flags (2 in every entry) and offset;
    the first member starts at 0x8000. Every member there is a zlib stream, even when
    the stored size equals the size (a 0x10-byte member is stored in 0x18 bytes).
    """
    import zlib
    if len(d) < 8: red(f'{label}: truncated ARC header')
    ver, n = struct.unpack_from('<HH', d, 4)
    if ver not in (7, 9): red(f'{label}: ARC version {ver}: only versions 7 and 9 are known')
    if not n: return

    def inflate(data, usz, path):
        dec = zlib.decompressobj()
        try: out = dec.decompress(data, usz + 1)
        except zlib.error as e: red(f'{label}#{path}: invalid ARC zlib stream: {e}')
        if not dec.eof or len(out) != usz:
            red(f'{label}#{path}: incomplete ARC zlib stream or {len(out):#x} bytes, the entry says {usz:#x}')
        return out

    if ver == 9:
        stride, table_end = 0x54, 8 + 0x54 * n
        if table_end > len(d): red(f'{label}: ARC v9 has no complete directory with in-bounds members')
        rows = []
        for i in range(n):
            o = 8 + stride * i
            path = d[o:o + 64].split(b'\0', 1)[0].decode('latin-1')
            stored, size, _flags = struct.unpack_from('<3I', d, o + 68)
            off, = struct.unpack_from('<I', d, o + 80)
            if not stored and not size and not off:
                rows.append((path, 0, 0, 0)); continue   # an empty member needs no offset
            if off < table_end or off + stored > len(d):
                red(f'{label}: ARC v9 has no complete directory with in-bounds members')
            rows.append((path, stored, size, off))
        for path, stored, size, off in rows:
            data = d[off:off + stored]
            if stored != size:
                data = inflate(data, size, path)
            elif _zlib_header(data):
                # A stored-looking v9 member may still be a complete zlib stream of the same length.
                dec = zlib.decompressobj()
                try: inflated = dec.decompress(data, size + 1)
                except zlib.error: inflated = None
                if inflated is not None and dec.eof and not dec.unused_data and len(inflated) == size: data = inflated
            if len(data) != size: red(f'{label}#{path}: {len(data):#x} bytes, the entry says {size:#x}')
            yield path.replace('\\', '/'), data
        return

    def strict(path_size):
        """The table at this width, or None unless every path is printable and non-empty and every entry lies inside the file, after the table and after the entry before it"""
        stride = path_size + 16
        end = 8 + stride * n
        if end > len(d): return None
        rows = []
        for i in range(n):
            o = 8 + stride * i
            path = d[o:o + path_size].split(b'\0', 1)[0].decode('latin-1')
            csz, usz, off = struct.unpack_from('<3I', d, o + path_size + 4)
            if not path or not path.isprintable() or off < end or off + csz > len(d):
                return None
            rows.append((path, csz, usz & 0x1fffffff, off))
            end = off + csz
        return rows

    def wide():
        """The 0x90 table read the way the reader always has, with no order or bounds checks of its own: entries may be out of order or overlap"""
        rows = []
        for i in range(n):
            o = 8 + 0x90 * i
            path = d[o:o + 0x80].split(b'\0')[0].decode('latin-1')
            csz, usz, off = struct.unpack_from('<3I', d, o + 0x84)
            rows.append((path, csz, usz & 0x1fffffff, off))
        return rows

    def member(path, csz, usz, off):
        return d[off:off + csz] if csz == usz else zlib.decompress(memoryview(d)[off:off + csz])

    def wide_reads():
        """Whether every 0x90 entry decodes to its stated length (what failed with a struct, zlib or [RED] length error before the 0x50 layout was known)"""
        try:
            return all(len(member(*r)) == r[2] for r in wide())
        except (struct.error, zlib.error):
            return False

    # The Great Ace Attorney Chronicles' 0x90 archives keep the reading they always had: the strict checks only decide whether an archive the 0x90 reading
    # cannot decode is a 0x50 one (Resident Evil 6). A consistent 0x90 table is taken at once; any other is decoded once to check it first.
    rows = strict(128)
    if rows is None:
        if wide_reads():
            rows = wide()
            # Short-entry header padding can masquerade as an all-zero wide table.
            if all(csz == usz == off == 0 for _, csz, usz, off in rows):
                rows = strict(64) or rows
        else: rows = strict(64)
    if rows is None: red(f'{label}: no consistent ARC v7 entry layout (0x90 or 0x50)')
    for path, csz, usz, off in rows:
        data = member(path, csz, usz, off)
        if len(data) != usz: red(f'{label}#{path}: {len(data):#x} bytes, the entry says {usz:#x}')
        yield path.replace('\\', '/'), data

def mtspk_headed(d, c):
    """Whether the control section at c has Resident Evil HD Remaster's 0x20-byte shader header directly in front of it:
    {the package hash (SPK +4), control + code length, two u32, 0, control length, code length, control length}."""
    if c < 0x28 or c + 0x708 > len(d): return False
    h, total, _, _, zero, nctl, ncode, nctl2 = struct.unpack_from('<4s7I', d, c - 0x20)
    return h == d[4:8] and zero == 0 and nctl >= 0x708 and nctl == nctl2 and total == nctl + ncode \
        and nctl == struct.unpack_from('<I', d, c + 0x20)[0] and ncode == struct.unpack_from('<I', d, c + 0x704)[0]

def mtspk_headed_shaders(d, label):
    """Resident Evil HD Remaster's shader packages (sc\\NX_64\\root, Title and Game, each the only member of sa/NX_64/<name>.arc, ARC version 9: 1,726, 56 and 17,322 shaders): every shader is a
    record of variable-length binding data, then a 0x20-byte header (mtspk_headed), then the control section (0x850 bytes on SDK 5) and directly after it the code area. The records are not
    back to back, so each control section is found by its magic and accepted only with that header in front of it; every control magic in the package must belong to one. Paired as
    single-stage programs (separable_pairs), as the other SPK forms. Records are yielded one at a time, as in mtspk_shaders."""
    c, end, n, read = d.find(CTL_MAGIC), 8, d.count(CTL_MAGIC), 0
    while c >= 0:
        if c < end + 0x20 or not mtspk_headed(d, c): red(f'{label} SPK: control section at {c:#x} without a shader header')
        nctl, ncode = struct.unpack_from('<2I', d, c - 0x0c)
        g = c + nctl
        if ncode < 0x34 or g + ncode > len(d) or d[g:g + 4] != GFX_MAGIC: red(f'{label} SPK: no graphics code area after the control at {c:#x}')
        ctl, code = d[c:g], d[g:g + ncode]
        st = sph_stage(code)
        why = check(label, st, ctl, code) if st else 'no stage in the SPH'
        if why: red(f'{label} SPK @{c:#x}: {why}')
        yield f'{label}#MTSPK@{c:#x}', st, ctl, code
        read += 1
        end = g + ncode
        c = d.find(CTL_MAGIC, end)
    if read != n: red(f'{label} SPK: {n} control magics, {read} shaders read')

def mtspk_shaders(d, label):
    """MT Framework's shader package ('SPK\\0'; The Great Ace Attorney Chronicles keeps its only one, sc\\NX_64\\root, in sa/NX_64/root.arc): after the package's tables every shader is a
    code area followed directly by its control section, back to back to the end of the file (230 vertex shaders, then 230 pixel shaders). Each control section names its code length (+0x704),
    so the code area is the bytes right before it, and every block must start where the previous one ended. The tables that say which vertex and pixel shaders the engine combines are not
    read, so the shaders are paired as single-stage programs (separable_pairs).
    Resident Evil 6 (SDK 6.5.0) uses the same control and code layout in its four
    packages. Resident Evil HD Remaster's packages carry a header in front of each
    control section instead (mtspk_headed_shaders). Records are yielded one at a time,
    so mtarc_shaders adds them to its list without first building a second list of the
    package (GameStage is 424 MB).
    """
    c = d.find(CTL_MAGIC)
    if c < 0: red(f'{label} SPK: no shader control section')
    if mtspk_headed(d, c):
        yield from mtspk_headed_shaders(d, label)
        return
    end = None
    while c >= 0:
        nctl, ncode = struct.unpack_from('<I', d, c + 0x20)[0], struct.unpack_from('<I', d, c + 0x704)[0]
        a = c - ncode
        if a < 0 or d[a:a + 4] != GFX_MAGIC or end is not None and a != end: red(f'{label} SPK control section @{c:#x}: its code area does not end right before it')
        ctl, code = d[c:c + nctl], d[a:c]
        st = sph_stage(code)
        why = check(label, st, ctl, code) if st else 'no stage in the SPH'
        if why: red(f'{label} SPK @{a:#x}: {why}')
        yield f'{label}#MTSPK@{a:#x}', st, ctl, code
        end = c + nctl; c = d.find(CTL_MAGIC, end)
    if end != len(d): red(f'{label} SPK: the last shader ends at {end}, not at the end of the package ({len(d):#x})')

# PEANUTS(upstream-candidate) end
def mtarc_shaders(d, label, out):
    for path, m in mtarc_members(d, label):
        if m[:4] == MTSPK: out.extend(mtspk_shaders(m, f'{label}#{path}'))

SCNE, ZSTD_MAGIC = b'SCNE', bytes.fromhex('28b52ffd')
LZ4_FRAME_MAGIC = bytes.fromhex('04224d18')   # the frame of HAL's other .cmp container (the ubin/ map data)
def bea_members(d, label):
    """NintendoWare Bezel Engine archive ('.bea', magic 'SCNE', a NintendoWare binary file of version 0x10100; Big Brain Academy: Brain vs. Brain keeps nearly all of RomFS in 603 of them):
    +0x20 u64 entry count, +0x28 u64 offset of the entry pointer array (u64 each), each pointing at a 0x30-byte 'ASST' entry {+0x10 u16 kind, u16 alignment shift, u32 stored length,
    u32 length, +0x20 u64 data offset, +0x28 u64 name offset (u16 length + the path)}. Every entry of the game's 7,665 is one zstd frame (kind 2, and 258 for the one sound project),
    even the two whose stored length equals their length, so the frame magic decides.
    Bezel Engine 2.9 (version 0x60000; Super Mario Party Jamboree's 949 archives, 127,203 entries) keeps the entries themselves at +0x28, back to back, each 0x48 bytes (its size is the u32 at
    'ASST' +4): an 8-byte type tag ('_G3DSHA', '_TEXDATA', …) at +0x1c and a 16-byte hash come before the data and name offsets, which are the last two u64 of the entry in both forms.
    → (path, data) of each entry"""
    n, arr = struct.unpack_from('<QQ', d, 0x20)
    inline = d[arr:arr + 4] == b'ASST'
    zstd, o = None, arr
    for i in range(n):
        if not inline: o = struct.unpack_from('<Q', d, arr + 8 * i)[0]
        if d[o:o + 4] != b'ASST': red(f'{label}: entry {i} @{o:#x} is not an ASST entry')
        size = struct.unpack_from('<I', d, o + 4)[0] if inline else 0x30
        csz, usz = struct.unpack_from('<II', d, o + 0x14)
        off, nm = struct.unpack_from('<QQ', d, o + size - 0x10)
        if inline: o += size
        path = d[nm + 2:nm + 2 + struct.unpack_from('<H', d, nm)[0]].decode('utf-8', 'replace')
        data = d[off:off + csz]
        if data[:4] == ZSTD_MAGIC:
            zstd = zstd or zstd_mod(); data = zstd.decompress(data)
        if len(data) != usz: red(f'{label}/{path}: {len(data):#x} bytes, the entry says {usz:#x}')
        yield path, data

TFXO = b'.tfxo file\0'
def tfxo_shaders(d, label):
    """YEBIS (Silicon Studio's post-effect library: bloom, glare, depth of field, SSAO …) keeps its compiled effects in one '.tfxo file' (Pokémon Sword 1.3.2: a 39.5 MB zlib stream in main,
    3,155 shaders, see tfxo_streams): a text header (the file length, the shader count, 'hlsl', 'TexUtil_NVN_NX', the technique list 'tech_…,vs_…,ps_…'), then the shaders, each a control section
    (its own length at +0x20: 0x850 on SDK 7) directly followed by its code area (control +0x704 bytes). The effect sets each stage as a program of its own (separable_pairs)"""
    out = []
    for m in re.finditer(re.escape(CTL_MAGIC), d):
        a = m.start()
        if a + 0x24 > len(d): continue   # the magic too near the end to start a control section
        n = struct.unpack_from('<I', d, a + 0x20)[0]
        if not 0x760 <= n <= 0x880: continue
        ctl = span(d, a, n, f'{label}: the control section at {a:#x}'); ncode = struct.unpack_from('<I', ctl, 0x704)[0]; code = d[a + n:a + n + ncode]
        st = 'cs' if code[:4] == CS_MAGIC else sph_stage(code) if code[:4] == GFX_MAGIC else None
        if not st: red(f'{label}: the control section at {a:#x} is not followed by a code area')
        why = check(label, st, ctl, code)
        if why: red(f'{label}: shader at {a:#x}: {why}')
        out.append((f'{label}#TFXO@{a:#x}', st, ctl, code))
    return out

def tfxo_streams(d, label):
    """YEBIS effect files linked into a module as zlib streams (Pokémon Sword: one, at main+0x1c98ed9 in 1.3.2, read through the engine's own inflate): a stream is taken when its first bytes
    inflate to the '.tfxo file' header"""
    import zlib
    out = []
    for m in ZLIB_HEAD.finditer(d):
        try: head = zlib.decompressobj().decompress(d[m.start():m.start() + 4096], len(TFXO))   # a dynamic block's code tables come first
        except zlib.error: continue
        if head != TFXO: continue
        z = zlib.decompressobj(); x = z.decompress(d[m.start():])
        out += tfxo_shaders(x, f'{label}@{m.start():#x}')
    return out

RFRM, SNVN = b'RFRM', b'SNVN'
# PEANUTS(upstream-candidate): nxnative Prime 4 reader, including zstd SNVN records and 60-byte pack entries.
SNVN_STREAM = re.compile(b'x|' + re.escape(bytes.fromhex('28b52ffd')))   # where a program record's stream may start: a zlib header, or a zstd frame (snvn_records)
def rfrm_order(d, o):   # the byte order of the RFRM form or chunk at o, from its u64 length at +4: big-endian in Tropical Freeze (the Wii U engine), little-endian in Metroid Prime
    # Remastered; the reading that is a length is the small one (the other has the length's low bytes at the top)
    return '<' if struct.unpack_from('<Q', d, o + 4)[0] < struct.unpack_from('>Q', d, o + 4)[0] else '>'

def rfrm_chunk(d, o):   # a Retro Studios RFRM chunk at o: fourcc, u64 data length, u32 version, u32 version; its data follows at +0x18. → (fourcc, data start, data end, byte order)
    e = rfrm_order(d, o)
    return d[o:o + 4], o + 0x18, o + 0x18 + struct.unpack_from(e + 'Q', d, o + 4)[0], e

# PEANUTS(upstream-candidate) begin: Retro SNVN zstd records and 60-byte ADIR entries
def snvn_records(d, a, b, label, e='>'):
    """The program records of an SNVN chunk's data d[a:b]: each a u32 code length, u32 control length, a byte (0), u32 stream length (in the chunk's byte order e), then a zlib stream that inflates to
    exactly the two lengths: every stage's code area back to back, then their control sections in the same order (0x840 bytes each on SDK 4, 0x880 on SDK 12; control +0x704 = its code length).
    The tables before the records differ between files (MaterialArchive.arc's SNVN has one of 1,374 (offset, length) pairs, a material's has none), so the records are found by their
    own lengths: a zlib header whose preceding 13 bytes give a stream that ends at exactly that length and inflates to exactly code + control bytes. Metroid Prime 4: Beyond (SDK 19)
    has the same 13 bytes before a zstd stream instead (the program's frame, then an empty one, both inside the stream length), and control sections of 0x880 bytes still, most with the
    12-byte entries of +0x7e8 after them (nctl 0x1118 for two stages, one with two entries; so nctl is only a multiple of 4); 44 bytes the lengths do not count follow each stream. → [(offset, [(ctl, code), …])]"""
    import zlib
    out, i = [], a + 12
    while m := SNVN_STREAM.search(d, i + 1, b):
        i = m.start()
        ncode, nctl, _, nz = struct.unpack_from(e + 'IIBI', d, i - 13)
        if not (nctl and not nctl % 4 and nctl < 1 << 20 and ncode < 1 << 24 and 0 < nz <= b - i): continue
        if d[i] == 0x78:
            z = zlib.decompressobj()
            try: y = z.decompress(d[i:i + nz])
            except zlib.error: continue
            if not z.eof or z.unused_data: continue
        else:
            try: y = zstd_mod().decompress(d[i:i + nz])
            except Exception: continue   # not a stream of whole frames: the magic's four bytes inside other data
        if len(y) != ncode + nctl: continue
        stages, k, c = [], 0, ncode
        while c < len(y):
            if y[c:c + 4] != CTL_MAGIC: red(f'{label} SNVN record @{i:#x}: no control section at {c:#x}')
            n, nk = struct.unpack_from('<I', y, c + 0x20)[0], struct.unpack_from('<I', y, c + 0x704)[0]
            x, xn = struct.unpack_from('<II', y, c + 0x7e8)   # data GLSLC put after the section, not in its own length: 4 vertex stages of Metroid Prime Remastered's
            if xn and x >= n: n = x + xn                       # MaterialArchive.arc have 16 12-byte entries at +0x880 (+0x7e8 0x880, +0x7ec 0xc0, +0x7f0 16)
            stages.append((y[c:c + n], y[k:k + nk])); k += nk; c += n
            if c < len(y) and y[c:c + 4] != CTL_MAGIC: c = ncode + (c - ncode + 15 & ~15)   # Metroid Prime 4: the next section starts on 16 bytes (one entry after a first stage: 0x890)
        if k != ncode: red(f'{label} SNVN record @{i:#x}: the code areas end at {k:#x}, the control sections start at {ncode:#x}')
        out.append((i, stages)); i += nz - 1
    return out


def snvn_shaders(d, label):
    """Retro Studios' engine (Donkey Kong Country: Tropical Freeze): NVN programs in SNVN chunks, beside the D3D bytecode (DXBC) of the same materials in an SDX chunk.
    MaterialArchive.arc is one RFRM 'MTRL' form holding both (3,468 stages in 1,374 programs); the .pak archives hold more in their MTRL resources (rfrm_shaders). Each record is one
    program, so its stages pair with each other (var_pairs)"""
    out, p = [], d.find(SNVN)
    while p >= 0:
        _, a, b, e = rfrm_chunk(d, p)
        for i, stages in snvn_records(d, a, b, label, e):
            for ctl, code in stages:
                st = glslc_stage(ctl, code)
                why = check(label, st, ctl, code) if st else 'no stage in the code area'
                if why: red(f'{label} SNVN record @{i:#x}: {why}')
                out.append((f'{label}#SNVN@{i:#x}#var', st, ctl, code))
        p = d.find(SNVN, b)
    return out

def retro_lzss8(s, n):
    """Retro's LZSS on 8-bit units (CLZSSDecompressor::DecompressBuffer8, Tropical Freeze main+0xb4714): a flag byte read from its high bit; a set bit is a back reference
    of two bytes (length = high nibble + 3, distance = the other 12 bits), a clear one a literal byte. → the first n bytes, or None when the stream runs out or points before its start"""
    out, i, flags, left = bytearray(), 0, 0, 0
    try:
        while len(out) < n:
            if not left: flags, i, left = s[i], i + 1, 8
            if flags & 0x80:
                ln, dist = (s[i] >> 4) + 3, (s[i] & 0xf) << 8 | s[i + 1]; i += 2
                if not 0 < dist <= len(out): return None
                for _ in range(ln): out.append(out[-dist])
            else:
                out.append(s[i]); i += 1
            flags, left = flags << 1 & 0xff, left - 1
    except IndexError: return None
    return bytes(out[:n])

def retro_main_forms(d, label):
    """RFRM forms compressed into main with CBufferedCompression: a type byte and three zero bytes, then the data. Tropical Freeze's startup material archive
    (NMaterialStartup::get_startup_archive_compressed_buffer, main+0x1510cf8, 5,870 bytes; ImportStartupArchive inflates it at boot) is type 1, LZSS on 8-bit units (retro_lzss8),
    an RFRM 'MTRL' form like MaterialArchive.arc: four programs, among them the CGraphicsUtilCache quads that draw the title logo. Its SNVN copies of shared code areas carry
    other control sections (+0x7d0 differs) than MaterialArchive.arc's, so they are keys of their own. Found by the stream's first literals 'RFRM'; the form's own length (+4) gives the size"""
    out = []
    for m in re.finditer(b'RFRM', d):
        p = m.start()
        if p < 5 or d[p - 5] != 1 or d[p - 4:p - 1] != b'\0\0\0': continue
        head = retro_lzss8(d[p - 1:], 0x20)
        if not head or head[:4] != RFRM or head[0x14:0x18] != b'MTRL': continue
        x = retro_lzss8(d[p - 1:], 0x20 + struct.unpack_from(rfrm_order(head, 0) + 'Q', head, 4)[0])
        if x: out += snvn_shaders(x, f'{label}@{p - 5:#x}')
    return out

def rfrm_shaders(d, label):
    """A Retro Studios RFRM file: a 'PACK' archive (the .pak files) or a single form (MaterialArchive.arc, an 'MTRL' form). A pack's 'ADIR' chunk lists its resources: u32 count, then
    the entries, in the chunk's byte order. Tropical Freeze's (big-endian, the chunk right in the pack) are 36 bytes {fourcc type, 16-byte GUID, u64 offset, u64 length}; Metroid Prime
    Remastered's (little-endian, the chunk in a 'TOCC' form, the pack's first) are 52 bytes {fourcc type, 16-byte GUID, u32 version, u32 version, u64 offset, u64 length, u64 stored length},
    the stored length shorter for a compressed resource (none of its 778 MTRL resources is). Only 'MTRL' resources hold shaders (795 in Tropical Freeze's packs): an RFRM form whose data
    after its 0x20-byte header is a zlib stream, holding an RFRM 'MTRL' form with an SNVN chunk (in Metroid Prime Remastered after an 'EXPT' chunk). Metroid Prime 4: Beyond's entries
    are 60 bytes, the 52 and a u64 0, and the data of its MTRL forms is a zstd stream; its other resource types may be stored compressed (CBufferedCompression, as in retro_main_forms)"""
    if d[0x14:0x18] != b'PACK': return snvn_shaders(d, label)
    out, a = [], d.find(b'ADIR', 0x20)
    if a < 0: red(f'{label}: RFRM PACK without an ADIR chunk')
    _, _, end, o = rfrm_chunk(d, a)
    n = struct.unpack_from(o + 'I', d, a + 0x18)[0]
    size = (end - a - 0x1c) // n if n else 36
    if size not in (36, 52, 60) or a + 0x1c + n * size != end: red(f'{label}: ADIR of {n} entries in {end - a - 0x1c:#x} bytes, neither 36, 52 nor 60 bytes each')
    for i in range(n):
        e = a + 0x1c + size * i
        if d[e:e + 4] != b'MTRL': continue
        off, ln = struct.unpack_from(o + 'QQ', d, e + (20 if size == 36 else 28))
        stored = ln if size == 36 else struct.unpack_from(o + 'Q', d, e + 44)[0]
        if stored != ln: red(f'{label}: MTRL resource {d[e + 4:e + 20].hex()} is stored compressed ({stored:#x} of {ln:#x} bytes), which this reader does not decode')
        r = d[off:off + ln]
        if r[:4] != RFRM: red(f'{label}: MTRL resource {d[e + 4:e + 20].hex()} is not an RFRM form')
        if r[0x20:0x21] == b'\x78': r = zlib.decompress(r[0x20:])
        elif r[0x20:0x24] == ZSTD_MAGIC: r = zstd_mod().decompress(r[0x20:])
        out += snvn_shaders(r, f'{label}/{d[e + 4:e + 20].hex()}')
    return out


GFPAK = b'GFLXPACK'
# PEANUTS end


def gfpak_members(d, label):
    """Game Freak's GFPAK archive (Pokémon Sword: 7,699 '.gfpak' files under bin/archive, 7.9 GB): 'GFLXPACK', u32 version 0x1000, u32 0, u32 file count, u32 folder count,
    u64 offset of the file table, u64 offset of the file hashes (FNV-1a 64 of each path; no names are stored), u64 offset of the folder table pointers. The file table holds
    0x18 bytes per file {u16 level, u16 compression, u32 length, u32 stored length, u32 0, u64 data offset}: compression 0 stored, 1 zlib, 2 LZ4 (one block), 3 Oodle Kraken (pkNX).
    Every entry of Sword's is LZ4; Pokémon Legends: Arceus's are Oodle Kraken, decoded with the game's own decoder as Trinity's packs are (oodle; profile_guess.py build_sources
    has the NSP script set DM_OODLE_HOST for them). Inside: BNTX textures, BNSH shader archives (the models' and effects'), the models and animations. → (#index, data) of each entry"""
    if d[8:12] != b'\0\x10\0\0': red(f'{label}: GFPAK version {d[8:12].hex()}, not 0x1000')
    n, _, files = struct.unpack_from('<IIQ', d, 0x10)
    for i in range(n):
        ct, usz, csz, off = struct.unpack_from('<2xHII4xQ', d, files + 0x18 * i)
        raw = d[off:off + csz]
        if ct == 2:
            import lz4.block
            data = lz4.block.decompress(raw, uncompressed_size=usz)
        elif ct == 1: data = __import__('zlib').decompress(raw)
        elif ct == 0: data = raw
        elif ct == 3: data = oodle(raw, usz)
        else: red(f'{label}: entry {i} has compression {ct}, which this reader does not decode')
        if len(data) != usz: red(f'{label}#{i}: {len(data):#x} bytes, the entry says {usz:#x}')
        yield f'#{i}', data

NLG_DICT = bytes.fromhex('5824f3a9')
def nlg_dict(d, label):
    """Next Level Games' archive index (Luigi's Mansion 3: '<name>.dict' beside '<name>.data', every RomFS file but the Wwise banks): u32 magic 0xa9f32458, u8 4, u8 1, u8 compressed,
    u8 0, u32 the largest stored chunk, u8 chunk count, u8 record count, u8 name count, u8 0; then one 0x18-byte record per variant {u32 hash, u16 top-level entry count of its
    table, u16, u8 chunk of each of its 16 sections (0 = none)}, one 0x10-byte chunk per piece of data {u32 offset, u32 length, u32 stored length (one zlib stream), u16 alignment
    (log2 in the low 5 bits), u8 file, u8 GPU memory}, and the file names ('.data', '.debug', '.nxpc'). Record v's own entry table is chunk v: 12 bytes per entry {u32 kind (bit 31: a
    list of w1 entries from entry w2; bits 27..30 section; bits 22..26 log2 alignment), u32 length, u32 offset in the section}. The game reads the archive in main+0x1ba00 (Luigi's
    Mansion 3 1.4.0). → (compressed, records [(top, chunks)], chunks [(offset, length, stored, file)], file names)"""
    nchunk, nrec = (d[0xc], d[0xd]) if len(d) >= 0x10 else (0, 0)
    co = 0x10 + 0x18 * nrec
    # The layout above, checked before it is read: Mario Strikers: Battle League's (another revision, PR #282) stopped the split with an IndexError that named no file
    if len(d) < co + 0x10 * nchunk or nrec > nchunk or any(c >= nchunk for i in range(nrec) for c in d[0x18 + 0x18 * i:0x28 + 0x18 * i]):
        red(f'{label}: the index ({len(d):#x} bytes, header {d[4:0x10].hex(" ")}) is not in the layout of Luigi\'s Mansion 3\'s archives, the only one nlg_dict reads')
    comp, nname = d[6], d[0xe]
    recs = [(struct.unpack_from('<H', d, 0x14 + 0x18 * i)[0], list(d[0x18 + 0x18 * i:0x28 + 0x18 * i])) for i in range(nrec)]
    chunks = [struct.unpack_from('<3I2xB', d, co + 0x10 * i) for i in range(nchunk)]
    names = d[co + 0x10 * nchunk:].split(b'\0')[:nname]
    return comp, recs, chunks, [n.decode('latin-1') for n in names]

def nlg_walk(tab, start, count, out):
    """The plain entries of a variant's table in the game's order (lists inline, depth first; main+0x1cbd0)"""
    for i in range(start, start + count):
        w0, w1, w2 = struct.unpack_from('<3I', tab, 12 * i)
        if w0 >> 31: nlg_walk(tab, w2, w1, out)
        else: out.append(i)

def nlg_patch_section(tab, order, s, old, body, cut, end, size):
    """An update's section s, rebuilt as the game does after loading the old one (main+0x1c8d0 and main+0x1cbd0, Luigi's Mansion 3 1.4.0): the entries of section s in table order are packed
    from the start of the section at their alignment, each taking its data from the old section (offsets below its length) or from the update's body (the rest, counted from the old length),
    and the entry's offset becomes the new one. The game does it in place and keeps a copy of old[cut:end] for the data the packing overwrites before it is read; this does the same"""
    buf = bytearray(max(len(old), size)); buf[:len(old)] = old
    keep, cur = bytes(old[cut:end]) if end else b'', 0
    for i in order:
        w0, n, src = struct.unpack_from('<3I', tab, 12 * i)
        if (w0 >> 27) & 0xf != s: continue
        al = 1 << ((w0 >> 22) & 0x1f) if w0 & 0x7c00000 else 1
        cur = (cur + al - 1) & -al
        if src >= len(old): buf[cur:cur + n] = body[src - len(old):src - len(old) + n]
        elif end and cut <= src < end: buf[cur:cur + n] = keep[src - cut:src - cut + n]
        elif src != cur: buf[cur:cur + n] = bytes(buf[src:src + n])
        struct.pack_into('<I', tab, 12 * i + 8, cur); cur += n
    return bytes(buf[:size])

def nlg_shaders(path, label, out):
    """Shaders of a Next Level Games archive (nlg_dict). Luigi's Mansion 3 keeps all 5,149 of the base game (5,317 in update 1.4.0) in init: section 8 of each variant starts with the control
    sections back to back (0x850 bytes each), section 7 with their code areas in the same order (a compute code area without a header), and the engine makes one program per stage. An update
    ships '<name>.patch' beside the unchanged archive: u64 the variants it patches (bit = record), u32 offset, stored and inflated length of its body (one zlib stream: 16 u32 section
    offsets, 16 u16 alignments, then each section's new data), then per patched variant (in record order) 0xd0 bytes {u32 offset, stored length and entry count of its new table (one zlib
    stream), u16 top-level entry count, u16, u32 new length of each of 16 sections, 16 u32 end and 16 u32 start of the old data the packing overwrites before reading it} (main+0x1bb60).
    Every variant whose files are in RomFS is read (the 13 even records; the odd ones point into '.nxpc', which is not shipped), and the shaders found pair by order (checked one by one)"""
    import zlib
    d = open(path, 'rb').read(); stem = path[:-len('.dict')]
    comp, recs, chunks, names = nlg_dict(d, label)
    files = {i: open(stem + nm, 'rb').read() for i, nm in enumerate(names) if os.path.exists(stem + nm)}
    patch = open(stem + '.patch', 'rb').read() if os.path.exists(stem + '.patch') else None
    cache = {}
    def chunk(ci):
        if ci not in cache:
            off, n, stored, f = chunks[ci]
            raw = files[f][off:off + (stored if comp else n)]   # an archive stored as is keeps 0 there (Movies, flow)
            cache[ci] = zlib.decompressobj().decompress(raw) if comp else raw[:n]
            if len(cache[ci]) != n: red(f'{label}: chunk {ci} inflates to {len(cache[ci]):#x} bytes, the index says {n:#x}')
        return cache[ci]
    mask, body = 0, b''
    if patch:
        mask, (boff, bstored, bn) = struct.unpack_from('<Q', patch)[0], struct.unpack_from('<3I', patch, 8)
        body = zlib.decompress(patch[boff:boff + bstored])
        if len(body) != bn: red(f'{label}: the patch body inflates to {len(body):#x} bytes, its header says {bn:#x}')
        bsec = struct.unpack_from('<16I', body)
    for v, (top, secs) in enumerate(recs):
        if any(chunks[ci][3] not in files for ci in [v] + [c for c in secs if c]): continue   # a variant of a file the game does not ship
        if mask >> v & 1:
            r = struct.unpack_from('<4I48I', patch, 0x18 + 0xd0 * bin(mask & ((1 << v) - 1)).count('1'))
            tab = bytearray(zlib.decompress(patch[r[0]:r[0] + r[1]]))
            if len(tab) != 12 * r[2]: red(f'{label}: variant {v} patch table has {len(tab)} bytes for {r[2]} entries')
            order = []; nlg_walk(tab, 0, r[3] & 0xffff, order)
            sec = {}
            def section(s):
                if s not in sec:
                    old = chunk(secs[s]) if secs[s] else b''
                    sec[s] = nlg_patch_section(tab, order, s, old, body[bsec[s]:bsec[s + 1] if s < 15 else len(body)], r[36 + s], r[20 + s], r[4 + s])
                return sec[s]
            live = [s for s in range(16) if r[4 + s]]
        else:
            section = lambda s: chunk(secs[s]); live = [s for s in range(16) if secs[s]]
        for c in [s for s in live if section(s)[:4] == CTL_MAGIC]:
            ctls = section(c); n = struct.unpack_from('<I', ctls, 0x20)[0]
            for k in live:   # the section whose data pairs with every control section in turn: code areas back to back from its start
                if k == c: continue
                code, found, p, i = section(k), [], 0, 0
                while ctls[i * n:i * n + 4] == CTL_MAGIC:
                    ctl = ctls[i * n:(i + 1) * n]; ln = struct.unpack_from('<I', ctl, 0x704)[0]; cd = code[p:p + ln]
                    st = glslc_stage(ctl, cd)
                    if not st or check(label, st, ctl, cd): found = None; break
                    found.append((f'{label}#NLG{v}:{c}@{i * n:#x}', st, ctl, cd)); p += ln; i += 1
                if found: out.extend(found); break
            else: red(f'{label}: variant {v} section {c} holds control sections, but no section of the variant holds their code areas in order')

BHD5, DCX, BND3 = b'BHD5', b'DCX\0', b'BND3'
def bhd5_entries(path):
    """FromSoftware's dvdbnd archive (Dark Souls Remastered: dvdbnd0.bdt and dvdbnd1.bdt, 3.6 GB, starting 'BDF3'), indexed by the .bhd5 file beside it: 'BHD5', 0xff (little-endian), u32 1, u32 file size,
    u32 bucket count, u32 0, u64 bucket table offset; each 16-byte bucket {u32 count, u32, u64 offset} points at count 16-byte entries {u32 path hash, u32 size, u64 offset in the .bdt}.
    The index holds only path hashes, no names. → [(hash, offset, size)], or None when there is no index beside the file"""
    idx = path[:-4] + '.bhd5'
    if not path.endswith('.bdt') or not os.path.exists(idx): return None
    with open(idx, 'rb') as f: d = f.read()
    if d[:5] != BHD5 + b'\xff': red(f'{idx}: not a little-endian BHD5 index')
    nb, tab = struct.unpack_from('<I4xQ', d, 0x10)
    out = []
    for i in range(nb):
        n, _, at = struct.unpack_from('<IIQ', d, tab + 16 * i)
        out += [(h, off, size) for h, size, off in struct.iter_unpack('<IIQ', d[at:at + 16 * n])]
    return out

def bdt_jobs(files, parts=64):
    """The entries of every dvdbnd archive, in ranges of about equal stored size, one scan job each. → ([(path, rel, entries), …], the .bdt paths taken)"""
    jobs, taken = [], set()
    for p, r in files:
        ents = bhd5_entries(p)
        if ents is None: continue
        taken.add(p); ents.sort(key=lambda e: e[1]); step, cur, size = sum(e[2] for e in ents) / parts, [], 0
        for e in ents:
            cur.append(e); size += e[2]
            if size >= step: jobs.append((p, r, tuple(cur))); cur, size = [], 0
        if cur: jobs.append((p, r, tuple(cur)))
    return jobs, taken

def undcx(d, label):
    """FromSoftware's DCX container (big-endian): 'DCX\\0', +0x18 'DCS\\0' u32 length, u32 stored length, +0x24 'DCP\\0' + the method, +0x44 'DCA\\0' u32 8, then the stream. Dark Souls Remastered
    uses only DFLT (a zlib stream) on all 5,184 of its DCX entries"""
    import zlib
    n, csz = struct.unpack_from('>II', d, 0x1c)
    if d[0x28:0x2c] != b'DFLT' or d[0x44:0x48] != b'DCA\0': red(f'{label}: DCX method {d[0x28:0x2c]}: only DFLT is known')
    out = zlib.decompress(d[0x4c:0x4c + csz])
    if len(out) != n: red(f'{label}: DCX holds {len(out):#x} bytes, its header says {n:#x}')
    return out

def bnd3_members(d, label):
    """FromSoftware's BND3 archive: 'BND3', 8 bytes of version, u8 format, u8 big-endian, u8 bit-big-endian, u8 0, i32 count, i32 header end, 8 bytes 0, then count 28-byte entries {u8 flags, 3 bytes 0,
    i32 length, u64 offset, i32 ID, u32 name offset, i32 unpacked length} (the formats Dark Souls Remastered uses, 0x5c and 0x7c: 64-bit offsets, IDs, names and the unpacked length). Names are
    Shift JIS paths ('N:\\FRPG\\Source\\Shader\\…') or base names. → (name, data) of each entry"""
    if d[12] not in (0x5c, 0x7c) or d[13]: red(f'{label}: BND3 format {d[12]:#x}, big-endian {d[13]}: only formats 0x5c and 0x7c, little-endian, are known')
    for i in range(struct.unpack_from('<i', d, 0x10)[0]):
        _, n, off, _, nm, usz = struct.unpack_from('<B3xiQiIi', d, 0x20 + 28 * i)
        if n != usz: red(f'{label}: BND3 entry {i} is compressed ({n:#x} of {usz:#x} bytes)')
        name = d[nm:d.index(b'\0', nm)].decode('shift-jis', 'replace').replace('\\', '/')
        yield name.split('/Source/', 1)[-1], d[off:off + n]

def bdt_shaders(path, rel, ents, out):
    """Dark Souls Remastered's shaders: GLSLC outputs, one per BND3 entry ('.vpo' vertex, '.fpo' pixel; 3,225 in six DCX-compressed BND3 archives in dvdbnd0.bdt, 3,088 of them the
    FLVER material shaders). The engine combines vertex and pixel shaders per draw, so they are paired as single-stage programs (separable_pairs)"""
    from romfs import mmap
    with open(path, 'rb') as f, mmap.whole(f) as m:   # PEANUTS (#1821): slices only, read as asked from a direct NSP or XCI (romfs.mmap.whole)
        for h, off, n in ents:
            label = f'/{rel}#{h:08x}'; d = m[off:off + n]
            if d[:4] == DCX: d = undcx(d, label)
            if d[:4] != BND3 or b'\x91\x68\x86\x19' not in d: continue   # the game's other BND3 archives use other formats (0x78) and hold no shaders
            for nm, b in bnd3_members(d, label):
                if b[:4] == b'\x91\x68\x86\x19': out.extend(glslc_shaders(b, f'{label}/{nm}'))

class LzxError(Exception): pass

# MonoGame's compressed XNB (Stardew Valley: 3,535 of its 3,549 .xnb files): ContentManager.cs knows
# ContentCompressedLzx = 0x80 and ContentCompressedLz4 = 0x40 (XNA's LZX flag was 0x40, MonoGame's own writer
# uses these). The LZX is as XMemCompress writes it: a CHMLib-style LZX decoder (jedwing/CHMLib src/lzx.c, from
# cabextract) with a 2^16 window, inside XNB block framing (MonoGame's LzxDecoderStream): each block is two
# bytes, 0xff then the u16be output and input sizes, or the u16be input size with an 0x8000 output. The LZ4 is
# one raw LZ4 block (its Lz4DecoderStream)
LZX_EXTRA = (0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14,
             15, 15, 16, 16, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17)
LZX_BASE = (0, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128, 192, 256, 384, 512, 768, 1024, 1536, 2048, 3072,
            4096, 6144, 8192, 12288, 16384, 24576, 32768, 49152, 65536, 98304, 131072, 196608, 262144, 393216,
            524288, 655360, 786432, 917504, 1048576, 1179648, 1310720, 1441792, 1572864, 1703936, 1835008, 1966080, 2097152)

def _lzx_table(nsyms, nbits, length):
    """make_decode_table: a huffman lookup table out of canonical code lengths (David Tritscher's, as in cabextract)"""
    table = [0] * ((1 << nbits) + nsyms * 2)
    pos, bit_num, table_mask = 0, 1, 1 << nbits
    bit_mask = table_mask >> 1
    next_symbol = bit_mask
    while bit_num <= nbits:
        for sym in range(nsyms):
            if length[sym] == bit_num:
                leaf = pos
                pos += bit_mask
                if pos > table_mask: raise LzxError('decode table overrun')
                for i in range(leaf, pos): table[i] = sym
        bit_mask >>= 1; bit_num += 1
    if pos != table_mask:
        for sym in range(pos, table_mask): table[sym] = 0
        pos <<= 16; table_mask <<= 16; bit_mask = 1 << 15
        while bit_num <= 16:
            for sym in range(nsyms):
                if length[sym] == bit_num:
                    leaf = pos >> 16
                    for fill in range(bit_num - nbits):
                        if table[leaf] == 0:
                            table[next_symbol << 1] = 0
                            table[(next_symbol << 1) + 1] = 0
                            table[leaf] = next_symbol; next_symbol += 1
                        leaf = table[leaf] << 1
                        if (pos >> (15 - fill)) & 1: leaf += 1
                    table[leaf] = sym
                    pos += bit_mask
                    if pos > table_mask: raise LzxError('decode table overflow')
            bit_mask >>= 1; bit_num += 1
    if pos != table_mask and any(length[:nsyms]): raise LzxError('a bad or incomplete huffman table')
    return table

class LzxState:
    """The decoder state, which lives for the whole XNB: the ring window, the LRU offsets and the block in progress"""
    def __init__(self, window_bits=16):
        self.window_size = 1 << window_bits
        self.window = bytearray(self.window_size)
        self.posn = 0
        self.R0 = self.R1 = self.R2 = 1
        self.main_elements = 256 + ((window_bits << 1) << 3)   # position slots: window<<1
        self.header_read = False
        self.block_type = 0
        self.block_remaining = 0
        self.intel_filesize = 0
        self.intel_curpos = 0
        self.intel_started = False
        self.frames_read = 0
        self.main_len = bytearray(256 + 50 * 8 + 64)   # + LZX_LENTABLE_SAFETY: deltas are applied to them across blocks
        self.length_len = bytearray(249 + 1 + 64)
        self.main_tbl = self.length_tbl = self.al_tbl = None   # an LZX block can span XNB frames, so the tables persist with the state
        self.al_len = None
        self.d = b''
        self.ip = 0
        self.bb = 0
        self.bl = 0

    def _ensure(self, n):
        while self.bl < n:
            self.bb = (self.bb << 16) | (self.d[self.ip] | (self.d[self.ip + 1] << 8) if self.ip + 1 < len(self.d) else 0)   # a 16-bit overread past the block end is allowed, as in the C code
            self.bl += 16; self.ip += 2

    def _remove(self, n): self.bl -= n; self.bb &= (1 << self.bl) - 1

    def _read(self, n):
        self._ensure(n)
        v = self.bb >> (self.bl - n)
        self._remove(n)
        return v

    def _huffsym(self, table, nbits, maxsyms, lens):
        self._ensure(16)
        i = table[self.bb >> (self.bl - nbits)]
        if i >= maxsyms:
            k = 0
            while True:
                if self.bl - nbits - 1 - k < 0: raise LzxError('a huffman code longer than the bitstream')
                i = (i << 1) | ((self.bb >> (self.bl - nbits - 1 - k)) & 1)
                k += 1
                i = table[i]
                if i < maxsyms: break
        self._remove(lens[i])
        return i

    def _read_lens(self, lens, first, last):
        pre_len = [self._read(4) for _ in range(20)]
        pre = _lzx_table(20, 6, pre_len)
        x = first
        while x < last:
            z = self._huffsym(pre, 6, 20, pre_len)
            if z == 17:
                y = self._read(4) + 4
                while y: lens[x] = 0; x += 1; y -= 1
            elif z == 18:
                y = self._read(5) + 20
                while y: lens[x] = 0; x += 1; y -= 1
            elif z == 19:
                y = self._read(1) + 4
                z = self._huffsym(pre, 6, 20, pre_len)
                z = lens[x] - z
                if z < 0: z += 17
                while y: lens[x] = z; x += 1; y -= 1
            else:
                z = lens[x] - z
                if z < 0: z += 17
                lens[x] = z; x += 1

    def decompress(self, src, outlen):
        self.d, self.ip, self.bb, self.bl = src, 0, 0, 0
        togo = outlen
        if not self.header_read:
            if self._read(1):
                self.intel_filesize = (self._read(16) << 16) | self._read(16)
            self.header_read = True
        while togo > 0:
            if self.block_remaining == 0:
                if self.block_type == 3:   # after an uncompressed block the bitstream returns to a byte boundary
                    if self.block_length & 1: self.ip += 1
                    self.bb = 0; self.bl = 0
                self.block_type = self._read(3)
                self.block_remaining = self.block_length = (self._read(16) << 8) | self._read(8)
                al_table = pre = None
                if self.block_type == 2:
                    self.al_len = [self._read(3) for _ in range(8)]
                    self.al_tbl = _lzx_table(8, 7, self.al_len)
                if self.block_type in (1, 2):
                    self._read_lens(self.main_len, 0, 256)   # the lengths are deltas against the previous block's, so they persist
                    self._read_lens(self.main_len, 256, self.main_elements)
                    self.main_tbl = _lzx_table(256 + 50 * 8, 12, self.main_len)
                    if self.main_len[0xE8]: self.intel_started = True
                    self._read_lens(self.length_len, 0, 249)
                    self.length_tbl = _lzx_table(249 + 1, 12, self.length_len)
                elif self.block_type == 3:
                    self.intel_started = True
                    self._ensure(16)
                    if self.bl > 16: self.ip -= 2   # align the bitstream, as the C code does (the bits stay in the buffer)
                    self.R0 = int.from_bytes(self.d[self.ip:self.ip + 4], 'little'); self.ip += 4
                    self.R1 = int.from_bytes(self.d[self.ip:self.ip + 4], 'little'); self.ip += 4
                    self.R2 = int.from_bytes(self.d[self.ip:self.ip + 4], 'little'); self.ip += 4
                else: raise LzxError(f'block type {self.block_type}')
            if self.ip > len(self.d) and (self.ip > len(self.d) + 2 or self.bl < 16): raise LzxError('the block ended early')
            this_run = min(self.block_remaining, togo)
            togo -= this_run
            self.block_remaining -= this_run
            self.posn &= self.window_size - 1
            if self.posn + this_run > self.window_size: raise LzxError('a run straddles the window')
            posn = self.posn
            if self.block_type == 3:
                if self.ip + this_run > len(self.d): raise LzxError('the uncompressed block runs past the block')
                self.window[posn:posn + this_run] = self.d[self.ip:self.ip + this_run]
                self.ip += this_run; posn += this_run
            else:
                main, length, al_table, al_len = self.main_tbl, self.length_tbl, self.al_tbl, self.al_len
                while this_run > 0:
                    main_element = self._huffsym(main, 12, 256 + 50 * 8, self.main_len)
                    if main_element < 256:
                        self.window[posn] = main_element; posn += 1; this_run -= 1
                        continue
                    main_element -= 256
                    match_length = main_element & 7
                    if match_length == 7:
                        match_length += self._huffsym(length, 12, 249 + 1, self.length_len)
                    match_length += 2
                    match_offset = main_element >> 3
                    if match_offset > 2:
                        if self.block_type == 2:
                            extra = LZX_EXTRA[match_offset]
                            match_offset = LZX_BASE[match_offset] - 2
                            if extra > 3:
                                extra -= 3
                                match_offset += (self._read(extra) << 3) + self._huffsym(al_table, 7, 8, al_len)
                            elif extra == 3:
                                match_offset += self._huffsym(al_table, 7, 8, al_len)
                            elif extra > 0:
                                match_offset += self._read(extra)
                            else:
                                match_offset = 1
                        else:
                            if match_offset != 3:
                                match_offset = LZX_BASE[match_offset] - 2 + self._read(LZX_EXTRA[match_offset])
                            else:
                                match_offset = 1
                        self.R2, self.R1, self.R0 = self.R1, self.R0, match_offset
                    elif match_offset == 0: match_offset = self.R0
                    elif match_offset == 1: match_offset = self.R1; self.R1, self.R0 = self.R0, match_offset
                    else: match_offset = self.R2; self.R2, self.R0 = self.R0, match_offset
                    posn += match_length
                    if posn > self.window_size: raise LzxError('a match overruns the window')
                    this_run -= match_length
                    src = posn - match_length - match_offset
                    if src < 0: src += self.window_size
                    if match_offset >= match_length and src + match_length <= self.window_size:
                        self.window[posn - match_length:posn] = self.window[src:src + match_length]
                    else:
                        w = self.window; dst = posn - match_length
                        for i in range(match_length): w[dst + i] = w[(src + i) % self.window_size]
            self.posn = posn
        start = self.posn - outlen if self.posn else self.window_size - outlen
        out = bytes(self.window[start:self.posn or self.window_size])
        self.frames_read += 1
        if self.frames_read <= 32768 and self.intel_filesize != 0:   # the Intel E8 transform
            if outlen <= 6 or not self.intel_started:
                self.intel_curpos += outlen
            else:
                data = bytearray(out)
                curpos, filesize, pos, end = self.intel_curpos, self.intel_filesize, 0, outlen - 10
                self.intel_curpos = curpos + outlen
                while pos < end:
                    b = data[pos]; pos += 1
                    if b != 0xE8: curpos += 1; continue
                    abs_off = int.from_bytes(data[pos:pos + 4], 'little', signed=True)
                    if -curpos <= abs_off < filesize:
                        rel_off = abs_off - curpos if abs_off >= 0 else abs_off + filesize
                        data[pos:pos + 4] = (rel_off & 0xFFFFFFFF).to_bytes(4, 'little')
                    pos += 4
                    curpos += 5
                out = bytes(data)
        return out

def xnb_decompress(d, first_block=False):
    """The decompressed content of a compressed XNB (flags 0x80 LZX, 0x40 LZ4; the u32 at 6 is the file size,
    the u32 at 10 the decompressed size). first_block stops after the first LZX block: the reader names sit
    at the start of the content, so an effect file is recognized there without decompressing the rest"""
    dec_size = struct.unpack_from('<I', d, 10)[0]
    body = d[14:struct.unpack_from('<I', d, 6)[0]]
    if d[5] & 0x80:
        st = LzxState(16)
        out = bytearray(); p = 0
        while len(out) < dec_size:
            hi = body[p]; p += 1
            if hi == 0xFF:
                dst_size = (body[p] << 8) | body[p + 1]; src_size = (body[p + 2] << 8) | body[p + 3]; p += 4
            else:
                dst_size = 0x8000
                src_size = (hi << 8) | body[p]; p += 1
            if src_size == 0 or dst_size == 0: break
            out += st.decompress(body[p:p + src_size], dst_size)
            p += src_size
            if first_block: break
        return bytes(out)
    if d[5] & 0x40:
        import lz4.block
        return lz4.block.decompress(body, uncompressed_size=dec_size)
    return d[14:]

class _Rd:   # a little-endian reader over bytes, with .NET's BinaryReader strings (7-bit encoded length + UTF-8)
    def __init__(s, d, p): s.d, s.p = d, p
    def u8(s): s.p += 1; return s.d[s.p - 1]
    def un(s, f): v = struct.unpack_from(f, s.d, s.p); s.p += struct.calcsize(f); return v[0] if len(v) == 1 else v
    def raw(s, n): s.p += n; return s.d[s.p - n:s.p]
    def str(s):
        n = sh = 0
        while True:
            b = s.u8(); n |= (b & 0x7f) << sh; sh += 7
            if b < 0x80: return s.raw(n)

MGFX = b'MGFX'
def mgfx_effect(d, p, label):
    """A MonoGame effect at d[p:] (Celeste: MonoGame for the Switch, its C# compiled to C++ by Sickhead's BRUTE; 13 in Content/Effects/*.xnb, whose XNB 'S' files are read by EffectReader,
    and SpriteBatch's in main): 'MGFX', u8 version 8, u8 profile, u32 effect key; the constant buffers {name, i16 size, u8 count, {u8 parameter, u16 offset} each}; the shaders {u8 vertex (1) or
    pixel (0), u32 length, the bytecode, u8 sampler count, {u8 type, u8 texture slot, u8 sampler slot, u8 has state (then 20 bytes of state), name, u8 parameter} each, u8 count + constant buffer
    indices, u8 count + attributes {name, u8 usage, u8 index, i16 location}}; the bytecode is u32 control length, the control section, u32 code length, the code area. Then the parameters and the
    techniques and passes, read to the end so that a misread shows: a pass names its vertex and pixel shader by index, 255 for none. → [(label, stage, ctl, code)], or None when the header is not
    version 8's or its first shader is not an NVN one (four bytes 'MGFX' anywhere in a main).
    Version 10 (Kynseed: MonoGame 3.8.1+, 31 XNB files in Content) is version 8's layout with u32 counts (constant buffers, their parameters, shaders, parameters, annotations, techniques, passes) and
    u32 pass shader indices (0xffffffff for none), and the XNB effect ends in a second 'MGFX'.
    Version 5 (Bastion: MonoGame 3.0's EffectReader, 24 XNB files in Content/Effects and 7 .dx11.mgfxo files in Resources) has no effect key and no constant buffer names, each shader's
    bytecode is a whole GLSLC output of one stage, and its shaders are written in MonoGame's DirectX layout: no sampler names and no attribute list"""
    v5, v10 = d[p + 4:p + 5] == b'\x05', d[p + 4:p + 5] == b'\x0a'
    if d[p + 4:p + 5] != b'\x08' and not v5 and not v10: return None
    r = _Rd(d, p + (6 if v5 else 10))
    count = (lambda: r.un('<I')) if v10 else r.u8   # version 10 writes every count and shader index as u32
    none = 0xffffffff if v10 else 255
    try:
        for _ in range(count()):
            if not v5: r.str()
            r.raw(2); r.raw((6 if v10 else 3) * count())
        if d[r.p + 6:r.p + 10] != b'\x91\x68\x86\x19' if v5 else d[r.p + (13 if v10 else 10):r.p + (17 if v10 else 14)] != CTL_MAGIC: return None   # shader count, then the first shader's stage, length (and control length)
    except (IndexError, struct.error): return None   # a stray 'MGFX' whose version-10 counts run past the data
    def no_annotations():
        if count(): red(f'{label} MGFX @{p:#x}: annotations (MonoGame writes none)')
    out = []
    for i in range(count()):
        vs, n = r.u8(), r.un('<I')
        if r.p + n > len(d):   # a shader whose length runs past the data: a stray 'MGFX' in other content, not an effect
            if label.endswith('.xnb'): red(f'{label} MGFX @{p:#x}: shader {i} claims {n:#x} bytes past the end of the file')
            return None
        bc = r.raw(n)
        if v5:
            g = glslc_shaders(bc, f'{label} MGFX @{p:#x} shader {i}', need=False)
            if vs > 1 or len(g) != 1 or bc[:4] != b'\x91\x68\x86\x19' or struct.unpack_from('<I', bc, 0x44)[0] != n: red(f'{label} MGFX @{p:#x} shader {i}: {n:#x} bytes, not one GLSLC output of one stage')
            (_, st, ctl, code), = g
        else:
            nctl = struct.unpack_from('<I', bc, 0)[0]; ncode = struct.unpack_from('<I', bc, 4 + nctl)[0] if 8 + nctl <= n else -1
            if vs > 1 or 8 + nctl + ncode != n: red(f'{label} MGFX @{p:#x} shader {i}: {n:#x} bytes, not a control section and a code area')
            ctl, code = bc[4:4 + nctl], bc[8 + nctl:]
            st = sph_stage(code) if code[:4] == GFX_MAGIC else None
        why = check(label, st, ctl, code) if st == ('ps', 'vs')[vs] else f'the SPH stage is {st}, the effect says {("pixel", "vertex")[vs]}'
        if why: red(f'{label} MGFX @{p:#x} shader {i}: {why}')
        out.append((f'{label}#MGFX@{p:#x}#{i}', st, ctl, code))
        for _ in range(r.u8()):
            r.raw(3)
            if r.u8(): red(f'{label} MGFX @{p:#x} shader {i}: a sampler state (none in the version 5 effects seen)') if v5 else r.raw(20)   # address u / v / w, border colour, filter, max anisotropy, max mip level, mip LOD bias
            if not v5: r.str()
            r.u8()
        r.raw(r.u8())
        if not v5:
            for _ in range(r.u8()): r.str(); r.raw(4)
    def params():   # {u8 class, u8 type, name, semantic, annotations, u8 rows, u8 columns, elements, struct members, the value when it has neither} each → how many
        n = count()
        for _ in range(n):
            typ = r.raw(2)[1]; r.str(); r.str(); no_annotations()
            rows, cols = r.u8(), r.u8()
            if params() + params(): continue
            if typ in (1, 2, 3): r.raw(4 * rows * cols)   # bool, int32, single
            elif typ == 4: r.str()
        return n
    params()
    for _ in range(count()):   # techniques
        r.str(); no_annotations()
        for _ in range(count()):   # passes: name, annotations, vertex / pixel shader index, then the blend, depth-stencil and rasterizer states when present
            r.str(); no_annotations(); v, f = count(), count()
            if v != none and v >= len(out) or f != none and f >= len(out): red(f'{label} MGFX @{p:#x}: a pass names shader {v} / {f} of {len(out)}')
            for n in (18, 25, 12):
                if r.u8(): r.raw(n)
    # in Bastion's 24 XNB files the length in front of 'MGFX' (EffectReader reads that many bytes) runs to the file's end, about 0xff0 bytes past the effect, all zeros
    tail = d[r.p:].strip(b'\0')   # version 10's XNB effects end in a second 'MGFX'
    if r.p > len(d) or label.endswith('.xnb') and tail and not (v10 and tail == MGFX): red(f'{label} MGFX @{p:#x}: the effect ends at {r.p:#x}, the file at {len(d):#x}')
    return out

def mgfx_shaders(d, label):
    out = []
    for m in re.finditer(MGFX, d): out += mgfx_effect(d, m.start(), label) or []
    if label.endswith('.xnb') and b'EffectReader' in d[:0x200] and not out: red(f'{label}: an XNB effect without an MGFX version 5, 8 or 10 effect of NVN shaders')
    return out

def rel_targets(img):
    """A module image's relative relocations: {slot: target}, both module offsets. RELA's R_AARCH64_RELATIVE entries (type 0x403) carry the target as their addend; DT_RELR (SDK 20, tag 36,
    size tag 35) packs slots whose own 8 bytes are the target: an even entry is a slot (the next slot follows it), an odd one a bitmap of the 63 slots after the last (as loader.c relr_apply)"""
    m = struct.unpack_from('<I', img, 4)[0]; o = m + struct.unpack_from('<i', img, m + 4)[0]; t = {}
    while o + 16 <= len(img):
        tag, v = struct.unpack_from('<qQ', img, o); o += 16
        if tag == 0: break
        t.setdefault(tag, v)
    out = {}
    for i in range(0, t.get(8, 0) if 7 in t else 0, 24):
        off, info, add = struct.unpack_from('<QQq', img, t[7] + i)
        if info & 0xffffffff == 0x403: out[off] = add
    nxt = 0
    for i in range(0, t.get(35, 0) if 36 in t else 0, 8):
        e = struct.unpack_from('<Q', img, t[36] + i)[0]
        if not e & 1: out[e] = struct.unpack_from('<Q', img, e)[0]; nxt = e + 8; continue
        for b in range(63):
            if e >> (b + 1) & 1: s = nxt + 8 * b; out[s] = struct.unpack_from('<Q', img, s)[0]
        nxt += 8 * 63
    return out

def adrp_targets(d, lo, hi):
    """Addresses in [lo, hi) that the code builds with adrp + add on the same register (the add within the next 8 instructions) → the offsets of those adds, all module offsets. Every word of
    the image is tried (a data word that decodes so only adds a candidate)"""
    w, out = memoryview(d)[:len(d) & ~3].cast('I'), collections.defaultdict(list)
    for i, x in enumerate(w):
        if x & 0x9f000000 != 0x90000000: continue
        rd = x & 31; page = (i * 4 & ~0xfff) + ((((x >> 5 & 0x7ffff) << 2 | x >> 29 & 3) << 44 >> 44) << 12)
        if not lo - 0x1000 <= page < hi: continue
        for j, y in enumerate(w[i + 1:i + 9]):
            if y & 0xffc00000 == 0x91000000 and y >> 5 & 31 == rd:
                t = page + (y >> 10 & 0xfff)
                if lo <= t < hi: out[t].append((i + 1 + j) * 4)
                break
    return out

SUMO_NX, NVNSH, SUMO_MUX = b'Ninty_NX' + bytes(8), b'NVNsh\0', b'MuxFDMR\x02'

def sumo_members(d, label):
    """Sumo's MuxFDMR v2: two buffer lengths at +24/+32, one or two zlib streams whose stored lengths start at +40."""
    if len(d) < 44: red(f'{label}: truncated MuxFDMR header')
    head, n = struct.unpack_from('<I', d, 8)[0], d[18]
    if d[17] != 2 or n not in (1, 2) or head != 44 + 4 * n or head > len(d): red(f'{label}: unsupported MuxFDMR layout')
    sizes = struct.unpack_from('<' + 'I' * n, d, 40)
    if head + sum(sizes) != len(d): red(f'{label}: MuxFDMR streams do not fit the file')
    import zlib
    for i, size in enumerate(sizes):
        expected = struct.unpack_from('<I', d, 24 + 8 * i)[0]
        z = zlib.decompressobj()
        raw = z.decompress(d[head:head + size], expected + 1)
        if not z.eof or z.unused_data or len(raw) != expected: red(f'{label}: MuxFDMR stream {i} length does not match its header')
        yield f'#MUX{i}', raw
        head += size

def sumo_program(d, base, size, co, ko, cn, kn, label, stage=None):
    if base < 0 or size < 0x34 or base + size > len(d) or cn < 0x760 or kn < 0x40 or min(co, ko) < 0x34 or max(co + cn, ko + kn) > size or not (co + cn <= ko or ko + kn <= co):
        red(f'{label}: shader ranges do not fit the container')
    ctl, code = d[base + co:base + co + cn], d[base + ko:base + ko + kn]
    st = glslc_stage(ctl, code)
    if not st or stage is not None and st != stage: red(f'{label}: invalid shader stage')
    why = check(label, st, ctl, code)
    if why: red(f'{label}: {why}')
    return label, st, ctl, code

def sumo_shaders(d, label):
    """Sumo's Ninty_NX descriptors use container-relative ranges and their own relative offset; NVNsh v1 stores one stage per record. As with Needle's, a magic whose container
    does not fit the data is a literal in executable code, not a container (the split reads main whole, where a stop would end it); a container that fits must be valid."""
    out = []
    for m in re.finditer(re.escape(SUMO_NX), d):
        r = m.start() - 0x30
        if r < 0: continue
        base = r - struct.unpack_from('<Q', d, r + 0x28)[0]
        if base < 0 or r < base + 0x38: continue
        size = struct.unpack_from('<Q', d, base + 8)[0]
        if r + 0x40 > base + size or base + size > len(d): continue
        if struct.unpack_from('<I', d, base + 4)[0] != 1: red(f'{label}: unsupported Ninty_NX container version')
        co, ko, cn, kn = struct.unpack_from('<QQII', d, r)
        out.append(sumo_program(d, base, size, co, ko, cn, kn, f'{label}#SUMO@{r:#x}'))
    for m in re.finditer(re.escape(NVNSH), d):
        h = m.start()
        if h + 0x34 > len(d) or not 0x34 <= struct.unpack_from('<I', d, h + 8)[0] <= len(d) - h: continue
        if struct.unpack_from('<H', d, h + 6)[0] != 1: red(f'{label}: unsupported NVNsh version')
        size, stage = struct.unpack_from('<I', d, h + 8)[0], struct.unpack_from('<I', d, h + 28)[0]
        if stage >= len(STAGES): red(f'{label}: invalid NVNsh stage {stage}')
        co, ko, kn, cn = struct.unpack_from('<4I', d, h + 32)
        out.append(sumo_program(d, h, size, co, ko, cn, kn, f'{label}#NVNSH@{h:#x}', STAGES[stage]))
    return out

def phyre_shaders(d, label):
    """Phyre's NVN code immediately precedes its control section, unaligned in RYHP effects; loose blobs also prefix their two lengths (FFX/X-2)."""
    out = []
    for m in re.finditer(re.escape(CTL_MAGIC), d):
        c = m.start()
        if c + 0x708 > len(d): continue
        cn = struct.unpack_from('<I', d, c + 0x20)[0]
        kn = struct.unpack_from('<I', d, c + 0x704)[0]
        k = c - kn
        if k < 0 or kn < 0x80 or cn < 0x760 or c + cn > len(d) or d[k:k + 4] != GFX_MAGIC: continue
        ctl, code = d[c:c + cn], d[k:c]
        st = sph_stage(code)
        if st and not check(label, st, ctl, code): out.append((f'{label}#PHYRE@{k:#x}', st, ctl, code))
    return out


def raw_shaders(d, label, known=()):
    """Control sections in main that are in no GLSLC output and no BNSH file: a shader compiled offline whose control section and code area the code hands to nvnShaderData itself (Advance Wars 1+2:
    Re-Boot Camp, Unity 2020.2 with Bink 2: the movie player's 32: 2 vertex, 22 pixel and 8 compute shaders; without them its movies drew white). Most are 0x20-byte records in data {code area
    pointer, control section pointer, u32 code length, u32 control length} (two tables, main+0x49eae50 and +0x49fb5c0), found as two relocated slots, the second pointing at the control section and
    the first at a code area of the length its control +0x704 gives. The rest the code uses by address (main+0x1546b4c, +0x1547efc): adrp + add to the control section and to a code area it copies
    from, which lies right after the control section's own length (control +0x20, at 16-byte alignment) or right before it. Only a code area the code builds the address of is taken: both neighbours
    can look right, so the one whose address the code builds nearest to the control section's (within 1 KB) is taken: main+0x4a2c670 is a compute shader whose code is the 0x100 bytes before it (adds 0x20 apart,
    main+0x1548014 / +0x1548034); after it lies another vertex shader's code area, whose first 0x100 bytes pass the header and length checks, and that area is the vertex shader main+0x4a2d290 takes from
    before itself (main+0x1548358 / +0x1548374, 0x324 bytes from the first). PEANUTS(upstream-candidate): where the code builds no address at all (FINAL FANTASY XII THE ZODIAC AGE's 7 offline programs, whose code area lies right before
    the control section), the neighbour that passes the stage and length checks is taken, and only when exactly one of the two neighbours passes them. Control sections found at unaligned offsets (the rest of
    that game's programs, at main+0xfca50d and +0xfd1699, whose code areas lie 0x200 and 0x100 bytes before them) are taken only by that neighbour rule, and left out in silence when no neighbour passes, a
    control magic at an odd offset being very often just bytes. Compute code areas have no header (SDK 10), so the stage is
    glslc_stage's, and a headerless one is checked by its length only, never
    across a control section. known: the control sections the other readers took from this main (Celeste's MonoGame effect in main holds some outside any GLSLC output or BNSH file), left out.
    Of 25 mains on hand only that one has such control sections, so the tables of every other game stay as they were"""
    skip = []
    for m in re.finditer(b'\x91\x68\x86\x19', d):
        size, _, first, _ = glslc_layout(d, m.start())
        if (0 if first == 0xa8 else 0x760) < size <= len(d) - m.start(): skip.append((m.start(), m.start() + size))
    for m in re.finditer(b'BNSH\0\0\0\0', d): skip.append((m.start(), m.start() + struct.unpack_from('<I', d, m.start() + 0x1c)[0]))
    nx = nxsh_in(d, label, skip)   # PEANUTS(upstream-candidate): Media.Vision's NX?S containers, read by their headers (Digimon Story Time Stranger: 202 in main)
    ctls = [c for m in re.finditer(re.escape(CTL_MAGIC), d) if not (c := m.start()) & 3 and not any(a <= c < b for a, b in skip) and d[c:c + struct.unpack_from('<I', d, c + 0x20)[0]] not in known]
    # PEANUTS(upstream-candidate): the rest of FINAL FANTASY XII THE ZODIAC AGE's offline programs sit at offsets that are not 4-byte aligned (control 0xfca50d with its code area at 0xfca30d,
    # control 0xfd1699 with its code area at 0xfd1599), which the aligned scan above never looks at. Such a match is collected with the same skip ranges and known filter and taken only by the
    # neighbour rule at the end: no data record points at an unaligned control section and the game's code builds the address of none, so the table lookup and the built-address evidence stay
    # with the aligned records. One with no valid neighbour is left out in silence, a control magic at an odd offset being very often just bytes. taken: the control sections and code areas of the
    # programs taken, so a match inside an already taken program does not take it a second time.
    raws = [c for m in re.finditer(re.escape(CTL_MAGIC), d) if (c := m.start()) & 3 and c + 0x708 <= len(d) and not any(a <= c < b for a, b in skip) and d[c:c + struct.unpack_from('<I', d, c + 0x20)[0]] not in known]
    if not ctls and not raws: return nx   # PEANUTS(upstream-candidate): nx, was []
    rel, code_of, cset = rel_targets(d), {}, set(ctls)
    for s, c in rel.items():
        if c not in cset or c in code_of: continue
        code_len = struct.unpack_from('<I', d, c + 0x704)[0]
        if s - 8 in rel and struct.unpack_from('<I', d, s + 8)[0] == code_len:
            code_of[c] = rel[s - 8]
        # PEANUTS(upstream-candidate): Tomodachi Life's offline compute records
        # hold {control pointer, code pointer, reserved, u64 control length, u64 code length}.
        elif s + 40 <= len(d) and s + 8 in rel:
            control_len = struct.unpack_from('<I', d, c + 0x20)[0]
            code = rel[s + 8]
            if struct.unpack_from('<QQQ', d, s + 16) == (0, control_len, code_len) and d[code:code + 4] == CS_MAGIC and code + code_len <= len(d):
                code_of[c] = code
    built = adrp_targets(d, min(ctls) - 0x100000, max(ctls) + 0x100000) if any(c not in code_of for c in ctls) else {}
    out, taken = [], []   # PEANUTS(upstream-candidate): taken: the control sections and code areas of the programs taken
    for c in ctls:
        nctl, n = struct.unpack_from('<I', d, c + 0x20)[0], struct.unpack_from('<I', d, c + 0x704)[0]
        ctl, why = d[c:c + nctl], 'no code area: no data record points at one, and the code builds the address of none right after or right before it'
        near = lambda k: min(abs(a - b) for a in built[k] for b in built[c])   # how close the code builds this code area's address to the control section's
        neigh = ((c + nctl + 15) & ~15, c - n)
        cand = [code_of[c]] if c in code_of else sorted((k for k in neigh if k in built and c in built and near(k) < 0x400), key=near)
        chosen = c in code_of or bool(cand)   # where the code area is comes from the code, not from which neighbour looks right
        if not cand:
            # PEANUTS(upstream-candidate): FINAL FANTASY XII THE ZODIAC AGE's 7 offline programs build no address at all (no relocation slot points at them and
            # no adrp + add builds one near them), so a control section with no built-address evidence keeps the neighbour that passes the stage and length checks.
            cand = [k for k in neigh if 0 <= k and k + n <= len(d) and CTL_MAGIC not in d[k:k + n]]
        found = []
        for k in cand:
            code = d[k:k + n]; st = glslc_stage(ctl, code) if k >= 0 and CTL_MAGIC not in code else None
            if st and not check(label, st, ctl, code):
                found.append((st, code, k))
                if chosen: break
        if not chosen and not found: found = flush_code(d, label, c, nctl, n, ctl)   # PEANUTS(upstream-candidate): neither neighbour passes (flush_code)
        if not chosen and len(found) != 1: found = []   # both neighbours pass the checks, so which one the control section owns stays unknown
        for st, code, k in found: out.append((f'{label}#RAW@{c:#x}', st, ctl, code)); taken += [(c, c + nctl), (k, k + n)]; why = None
        if why: print(f'[RED] {label} control section @{c:#x}: {why}; left out', flush=True)
    for c in raws:
        nctl, n = struct.unpack_from('<I', d, c + 0x20)[0], struct.unpack_from('<I', d, c + 0x704)[0]
        if any(a <= c < b for a, b in taken) or not 0x760 <= nctl <= len(d) - c or not 0x80 <= n <= len(d) - c: continue   # inside a program already taken, or lengths no control section has
        ctl = d[c:c + nctl]
        found = []
        for k in ((c + nctl + 15) & ~15, c - n):
            if not 0 <= k or k + n > len(d) or CTL_MAGIC in d[k:k + n]: continue
            code = d[k:k + n]; st = glslc_stage(ctl, code)
            if st and not check(label, st, ctl, code): found.append((st, code, k))
        if not found: found = flush_code(d, label, c, nctl, n, ctl)   # PEANUTS(upstream-candidate): neither neighbour passes (flush_code)
        if len(found) != 1: continue   # no neighbour passes, or both do: taken only when exactly one passes, as for an aligned control section, and left out in silence
        st, code, k = found[0]
        out.append((f'{label}#RAW@{c:#x}', st, ctl, code)); taken += [(c, c + nctl), (k, k + n)]
    return nx + out   # PEANUTS(upstream-candidate): nx

def flush_code(d, label, c, nctl, n, ctl):
    """PEANUTS(upstream-candidate): the code area that starts exactly at the control section's end (c + its length, no 16-byte alignment), for raw_shaders when neither of its
    two neighbours passes the stage and length checks: The Elder Scrolls V: Skyrim's movie programs are packed {control section, code area} back to back in main (main+0x20e0cf0, 3
    records 0x9e1 apart, two of them at unaligned offsets; main+0x21216c8, 48 records), so the aligned neighbour lies past the code's first bytes whenever the control length is not a
    multiple of 16, and the previous record's code ends 0x10 before the control section. The game's two vertex shaders of the opening movie (c654c9273c80debb, 8f865c34471ac9d7,
    dumped by the host with DM_NVN_SHDUMP) are this control section and this code area. Tried only where nothing passed before, so a control section taken before keeps its code
    area → [(stage, code, offset)] or []"""
    k = c + nctl
    if k == (k + 15) & ~15 or k + n > len(d) or CTL_MAGIC in d[k:k + n]: return []   # the aligned neighbour, already tried
    code = d[k:k + n]; st = glslc_stage(ctl, code)
    return [(st, code, k)] if st and not check(label, st, ctl, code) else []

ONEPACK = b'ONEPACK\0'
# PEANUTS begin: the FlatBuffers readers check every offset against the file (GitHub issue #561: a garbled index in Pokémon Legends: Z-A's data.trpfs pointed
# past its end, and the split stopped with a raw struct.error). FbOutside names the place; trpfs_jobs and trinity_shaders say the game file is damaged
class FbOutside(Exception):
    def __init__(self, at, n, size): super().__init__(f'{n} bytes at {at:#x} lie outside the {size:#x} bytes of the file'); self.at, self.size = at, size

def fb_u(fmt, d, at):
    """struct.unpack_from(fmt, d, at)[0], or FbOutside when the bytes are not inside d"""
    n = struct.calcsize(fmt)
    if not 0 <= at <= len(d) - n: raise FbOutside(at, n, len(d))
    return struct.unpack_from(fmt, d, at)[0]

def fb_array(fmt, d, st, n):
    """n values of one struct format from st, or FbOutside when they are not inside d"""
    w = struct.calcsize(fmt)
    if not (0 <= st and 0 <= n and w * n <= len(d) - st): raise FbOutside(st, w * n, len(d))
    return struct.unpack_from(f'<{n}{fmt[-1]}', d, st)

def damaged(where, e):
    """The split's end for an index that points outside its own file: a damaged or incomplete game file, which a retry cannot mend (PrepareText.toolStopped)"""
    red(f'{where}: the game file is damaged: its index points outside it ({e}). Copy or dump the game again, then import it again')
# PEANUTS end

def fb_text(d, s):   # PEANUTS: a string's bytes inside the file and readable as text, else FbOutside (a garbled descriptor is a damaged file, GitHub issue #561)
    """FlatBuffers: the string at s (u32 length, then its bytes)"""
    n = fb_u('<I', d, s)
    if n > len(d) - s - 4: raise FbOutside(s + 4, n, len(d))
    try: return bytes(d[s + 4:s + 4 + n]).decode()
    except UnicodeDecodeError: raise FbOutside(s + 4, n, len(d)) from None

def fb_field(d, t, i):
    """FlatBuffers: absolute offset of field i of the table at t, None when the field is absent"""
    vt = t - fb_u('<i', d, t)   # PEANUTS: offsets checked (fb_u)
    if 4 + 2 * i >= fb_u('<H', d, vt): return None
    off = fb_u('<H', d, vt + 4 + 2 * i)
    return t + off if off else None

def fb_vec(d, t, i):
    """FlatBuffers: (start, count) of the vector in field i"""
    p = fb_field(d, t, i)
    if p is None: return 0, 0
    p += fb_u('<I', d, p)   # PEANUTS: offsets checked (fb_u)
    return p + 4, fb_u('<I', d, p)

def fb_refs(d, t, i):   # the tables / strings a vector of offsets points at
    st, n = fb_vec(d, t, i)
    return [st + 4 * k + v for k, v in enumerate(fb_array('<I', d, st, n))]   # PEANUTS: offsets checked (fb_array)

def fb_root(d, at=0): return at + fb_u('<I', d, at)   # PEANUTS: offsets checked (fb_u)

def trpfs_jobs(files, parts=64, targeted=False):   # PEANUTS: select Trinity packs for a known shader map
    """Game Freak's Trinity engine (Pokémon Legends: Z-A): almost everything is in arc/data.trpfs, packs of files, with arc/data.trpfd as their index, both FlatBuffers. The descriptor's root table:
    0 file hashes [u64], 1 pack names [string], 2 file infos [{0 pack index u64}] (in file hash order), 3 pack infos [{0 pack size u64, 1 file count u64}]. The file system: 'ONEPACK\\0', u64 offset of its
    root table {0 pack name hashes [u64], 1 pack offsets [u64]}, each pack a table of its own at its offset. A pack is named through its first file's hash (its own name hash is not a plain FNV-1a of the
    descriptor's name). → ([(path, rel, ((pack offset, pack name), …)), …] in about equal sizes, the paths taken)"""
    from romfs import mmap
    jobs, taken = [], set()
    sources = map_sources() if targeted else ()   # PEANUTS: the map is read once, not once per archive root
    for p, r in files:
        if not p.endswith('.trpfs') or not os.path.exists(p[:-1] + 'd'): continue
        with open(p, 'rb') as f:
            if f.read(8) != ONEPACK: continue
        fd = open(p[:-1] + 'd', 'rb').read()
        try:   # PEANUTS: an index that points outside its own file is a damaged game file (damaged), not a struct.error
            fr = fb_root(fd)
            hashes = fb_array('<Q', fd, *fb_vec(fd, fr, 0))
            names = [fb_text(fd, s) for s in fb_refs(fd, fr, 1)]
            pack_of = {h: fb_u('<Q', fd, fb_field(fd, t, 0)) if fb_field(fd, t, 0) is not None else 0 for h, t in zip(hashes, fb_refs(fd, fr, 2))}
            sizes = [fb_u('<Q', fd, fb_field(fd, t, 0)) for t in fb_refs(fd, fr, 3)]
        except FbOutside as e: damaged(f'/{r[:-1]}d', e)
        with open(p, 'rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as d:
            try:   # PEANUTS: the same for the packs' table at the end of the file
                sr = fb_root(d, fb_u('<Q', d, 8)); st, n = fb_vec(d, sr, 1)
                packs = []
                for off in fb_array('<Q', d, st, n):
                    pr = fb_root(d, off); h0 = fb_vec(d, pr, 0)
                    if not h0[1] or fb_u('<Q', d, h0[0]) not in pack_of: red(f'{r}: the pack at {off:#x} has no file the descriptor lists')
                    i = pack_of[fb_u('<Q', d, h0[0])]
                    if i >= min(len(names), len(sizes)): raise FbOutside(off, 8, len(d))   # a pack index past the descriptor's lists
                    packs.append((off, names[i], sizes[i]))
            except FbOutside as e: damaged(f'/{r}', e)
        # PEANUTS begin: a Trinity source records the pack name after the archive path. Compare all result tables before accepting this subset.
        if targeted:
            prefix = r + '#'
            wanted = {source[len(prefix):].split('#', 1)[0] for source in sources if source.startswith(prefix)}
            if wanted and wanted.issubset(name for _, name, _ in packs):
                count = len(packs)
                # The map names first appearances. Other packs of the same resource types can pair those shaders again.
                suffixes = tuple({'.' + '.'.join(name.rsplit('.', 2)[-2:]) for name in wanted if name.count('.') >= 2 and name.endswith('.trpak')})
                packs = [pack for pack in packs if pack[1] in wanted or pack[1].endswith(suffixes)]
                print(f'targeted Trinity: /{r}: reading {len(packs):,} of {count:,} packs', flush=True)
        # PEANUTS end
        cur, size, step = [], 0, sum(s for _, _, s in packs) / parts
        for off, name, s in sorted(packs):
            cur.append((off, name)); size += s
            if size >= step: jobs.append((p, r, tuple(cur))); cur, size = [], 0
        if cur: jobs.append((p, r, tuple(cur)))
        taken |= {p, p[:-1] + 'd'}
    return jobs, taken

FB_CAS = 'Frostbite cas'
def frostbite_jobs(files, parts=64):
    """Frostbite (EA SPORTS FC 27): its shaders are the CompiledBytecode resources of the bundles (frostbite.resources), stored in the cas files. → ([(cas path, rel, (FB_CAS, ((offset,
    stored size, size, name), …))), …] in about equal stored sizes, the paths taken: every .toc and .cas file, which hold nothing a loose scan reads (31.8 GB in FC 27)"""
    import frostbite
    roots = {p[:-len('Data/layout.toc')] for p, _ in files if p.endswith(os.sep + os.path.join('Data', 'layout.toc'))}
    jobs, taken = [], set()
    for root in sorted(roots):
        if not frostbite.is_frostbite(root): continue
        rel_of = {p: r for p, r in files if p.startswith(root)}
        # PEANUTS: tables that do not describe their files end the split as a damaged game file, with the file's name, and not as a bare ValueError that the
        # build's card answers with a Retry that stops at the same place every time (PrepareText.toolStopped; as damaged() for Trinity, GitHub issue #561)
        try: res = frostbite.resources(root, frostbite.COMPILED_BYTECODE)
        except frostbite.Damaged as e:
            red(f'/{rel_of.get(e.path, os.path.relpath(e.path, root))}: the game file is damaged: it is not what the game\'s tables say ({e}). Copy or dump the game again, then import it again')
        taken |= {p for p in rel_of if p.endswith(('.toc', '.cas'))}
        by_cas = collections.defaultdict(list)
        for (cas, off, stored), (size, name) in res.items(): by_cas[cas].append((off, stored, size, name))
        step = sum(stored for (_, _, stored) in res) / parts
        for cas in sorted(by_cas):
            cur, size_ = [], 0
            for e in sorted(by_cas[cas]):
                cur.append(e); size_ += e[1]
                if size_ >= step: jobs.append((cas, rel_of[cas], (FB_CAS, tuple(cur)))); cur, size_ = [], 0
            if cur: jobs.append((cas, rel_of[cas], (FB_CAS, tuple(cur))))
    return jobs, taken

def frostbite_shaders(path, rel, ents, out):
    """A range of one cas file's CompiledBytecode resources (frostbite_jobs), each decoded with the game's Oodle and read as one shader (frostbite.nvn_shader). Labels: /<cas>#<resource name>"""
    import frostbite
    from romfs import mmap
    with open(path, 'rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as d:
        for off, stored, size, name in ents:
            label = f'/{rel}#{name}'
            sh = frostbite.nvn_shader(frostbite.read(d, off, stored, size, oodle))
            if sh is None: print(f'[RED] {label}: a CompiledBytecode resource without a VNVN record; left out', flush=True); continue
            code, ctl = sh; st = glslc_stage(ctl, code)
            why = check(label, st, ctl, code) if st else 'no stage in the code area header'
            if why: print(f'[RED] {label}: {why}; left out', flush=True); continue
            out.append((label, st, ctl, code))

def smash_arc_jobs(files, parts=128):
    """Super Smash Bros. Ultimate's data.arc (17.6 GB, smash_arc.py): the game's current files, in ranges of about equal stored size. → ([(path, rel, entries), …], the paths taken)"""
    import smash_arc
    jobs, taken = [], set()
    for p, r in files:
        if not p.endswith('.arc'): continue   # only .arc files are opened (MT Framework's ARC archives share the extension, not the magic)
        with open(p, 'rb') as f:
            if f.read(8) != smash_arc.MAGIC: continue
        ents = smash_arc.files(p, regions=True); taken.add(p)   # every region's files: some effects exist only in other regions'
        cur, size, step = [], 0, sum(e[2] for e in ents) / parts
        for e in ents:
            cur.append(e); size += e[2]
            if size >= step: jobs.append((p, r, tuple(cur))); cur, size = [], 0
        if cur: jobs.append((p, r, tuple(cur)))
    return jobs, taken

def smash_arc_shaders(path, rel, ents, out):
    """Each file of a range scanned as a file of its own: GLSLC outputs in the SSBH shader databases ('HBSS' … 'RDHS', the .nushdb files: 41 in 13.0.5), BNSH in the effects ('EFFN') and the UI
    layout archives (SARC). Labels name the file by its format (an SSBH resource by its type, 'SHDR') and its path's hash40: /data.arc/SHDR#<hash40>"""
    from romfs import mmap
    import smash_arc
    with open(path, 'rb') as f, mmap.whole(f) as d:   # PEANUTS (#1821): slices only, read as asked from a direct NSP or XCI (romfs.mmap.whole)
        for e in ents:
            if not e[3]: continue
            b = smash_arc.read(d, e)
            kind = b[0x13:0x0f:-1] if b[:4] == b'HBSS' else b[:4]
            label = f'/{rel}/{kind.decode("latin1") if kind.isalnum() else "data"}#{e[0]:010x}'
            n = len(out); scan_blob(b, label, out)
            if len(out) == n and b'\x91\x68\x86\x19' in b: out.extend(glslc_shaders(b, label, need=False))

_OODLE = None
_OODLE_OOZ = False   # _OODLE is the ooz worker
def ooz_cannot(comp):
    """An Oodle stream whose first block is LZNA (decoder type 5) or Bitknit (11): the ooz worker has neither decoder (dm/third_party/ooz/unoodle.cpp) and refuses it"""
    return len(comp) >= 2 and (comp[0] & 0x0F) == 0x0C and (comp[1] & 0x7F) in (5, 11)

def oodle_ask(comp, n):
    """The game's own decoder: OodleLZ_Decompress (Trinity's packs are Oodle Mermaid, Pokémon Legends: Arceus's GFPAK entries Oodle Kraken, and Oodle is linked into main), or LZ5_decompress_safe (DRAGON QUEST XI S's legacy Unreal paks):
    one Mac host per worker process in its tool mode (dm/host/hle_oodle.c, DM_OODLE_SERVE), fed over a pipe. DM_OODLE_HOST = the host, DM_OODLE_MODULES = the rewritten modules it loads
    (the NSP script sets both for a game with Trinity packs, Oodle PKZ or GFPAK entries, or legacy Unreal paks, profile_guess.py shader_sources). → (the decoded bytes or None, the host is gone)
    A stream the ooz worker cannot decode (ooz_cannot) goes to the game's own decoder where there is one (ooz_split.game_decoder): a running ooz worker is closed for it, and the
    game's decoder then takes the streams after it too. Without a game decoder (the PC builder) nothing changes: the ooz worker refuses the stream, as before"""
    global _OODLE, _OODLE_OOZ
    import ooz_split
    own = ooz_cannot(comp) and ooz_split.game_decoder()
    if own and _OODLE is not None and _OODLE_OOZ: oodle_close()
    if _OODLE is None:
        import tempfile
        host, mods = os.environ.get('DM_OODLE_HOST'), os.environ.get('DM_OODLE_MODULES')
        # PEANUTS begin: on the phone there is no host executable: the title's host library in a worker process, as for an Unreal game's shader archives (ue_ondevice.py DeviceOodle;
        # PackService sets DM_UE_HOST, DM_UE_HOST_LIB and DM_UE_MODULES for the split step). Pokemon Legends: Arceus's 678 GFPAK archives stopped the build there without it
        dev, lib, dmods = os.environ.get('DM_UE_HOST', ''), os.environ.get('DM_UE_HOST_LIB', ''), os.environ.get('DM_UE_MODULES', '')
        # PEANUTS: the ooz worker (DM_OODLE_OOZ, the PC builder's; DM_OODLE_OOZ_LIB, the phone's: ooz_split.py) answers the same requests instead of the game's own
        # decoder, without waiting for the rewrite. It is not the game's code, so its output counts only once the split's tables are the profile's (main, ooz_check)
        if ooz := (None if own else ooz_split.argv()): argv = ooz; ooz_split.mark()
        elif (not host or not mods) and dev and lib and dmods:
            import shlex, ue_ondevice, rewrite_wait
            rewrite_wait.wait()   # PEANUTS: the rewrite beside the split must have written the modules (#120)
            argv = shlex.split(dev) + ['-I', '-c', ue_ondevice.HOST_CODE, lib, dmods]
        elif not host or not mods: red('Oodle- or LZ5-compressed game files: set DM_OODLE_HOST (the Mac host, make -C dm/host GAME=<id> dmhost) and DM_OODLE_MODULES (the rewritten modules) to decode them with the game\'s own decoder')
        else: argv = [host, mods]
        _OODLE_OOZ = bool(ooz)
        err = tempfile.TemporaryFile()
        _OODLE = (subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=err, env=dict(os.environ, DM_OODLE_SERVE='1')), err)
        # PEANUTS end
    p, err = _OODLE
    try:
        p.stdin.write(struct.pack('<QQ', len(comp), n)); p.stdin.write(comp); p.stdin.flush()
        got = struct.unpack('<Q', p.stdout.read(8))[0]
    except (BrokenPipeError, struct.error): got = None
    if got == n: return p.stdout.read(n), False
    return None, got != 0   # 0: the decoder refused the stream, and the host goes on

def oodle_said():   # what the host wrote so far
    assert _OODLE
    _OODLE[1].seek(0)
    return _OODLE[1].read().decode(errors='replace')

def oodle_red(comp, n) -> NoReturn:
    import ooz_split
    said = oodle_said()[-3000:]
    oodle_close()   # PEANUTS(upstream-candidate): restart a dead worker (e.g. unoodle guard page) so later files in the same job are not poisoned
    who = f'the ooz worker ({ooz_split.name()}; not the game\'s own decoder)' if _OODLE_OOZ else 'the game\'s own decoder (run by the app\'s host)'   # PEANUTS: the message names the decoder that failed; the host runs on a phone as on a Mac
    red(f'{who} failed on a {len(comp)} → {n} byte stream; ---- host output ----\n' + said)   # PEANUTS: who

def oodle(comp, n):
    s, _ = oodle_ask(comp, n)
    if s is None: oodle_red(comp, n)
    return s

def oodle_supposed(comp, n):
    """A stream a blind scan only supposes (uepak.shader_map_entries): None when the decoder refuses it, or main has no decoder to refuse it (hle_oodle.c lzd_find: OCTOPATH TRAVELER's Unreal 4.18 links no
    Oodle). A host that is gone for any other reason is red, as it says nothing about the stream"""
    s, gone = oodle_ask(comp, n)
    if gone:
        import ooz_split
        said = oodle_said()
        if ooz_split.argv() and 'the decoder left its buffers' in said:   # PEANUTS(upstream-candidate): a false-positive probe hit unoodle's guard page; restart cleanly and return None
            oodle_close(); return None
        if 'no streaming decoder to find' not in said: oodle_red(comp, n)
    return s

def trinity_shaders(path, rel, packs, out):
    """A range of Trinity packs (trpfs_jobs). Pack table: 0 file hashes [u64], 1 files [{1 compression i8 (3 = Oodle; stored otherwise), 2 level u8, 3 length u64, 4 data [u8]}]; each file is scanned like a loose one"""
    from romfs import mmap
    first, lost = '', 0   # PEANUTS: a file the decoder refuses costs that file, not its whole range of packs (as ue_packages); → ('unreadable', the first reason, how many), or None
    with open(path, 'rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as d:
        for off, name in packs:
            pr = fb_root(d, off); hs = fb_vec(d, pr, 0)
            for k, t in enumerate(fb_refs(d, pr, 1)):
                c, ln = fb_field(d, t, 1), fb_field(d, t, 3)
                comp, n = (fb_u('<b', d, c) if c is not None else 0), (fb_u('<Q', d, ln) if ln is not None else 0)   # PEANUTS: offsets checked (fb_u; FbOutside: the caller says the file is damaged)
                st, sz = fb_vec(d, t, 4)
                if not 0 <= st <= len(d) - sz: raise FbOutside(st, sz, len(d))   # PEANUTS: a slice past the end would come out short in silence
                label = f'/{rel}#{name}#{fb_u("<Q", d, hs[0] + 8 * k):016x}'   # PEANUTS: offsets checked (fb_u)
                if comp == 3:
                    # PEANUTS begin: the decoder answered 0 (it refused this stream, the host goes on): this file is left out and named with where it lies and a hash of its bytes, so a log
                    # tells a damaged game file from a stream the decoder does not take (GitHub issue #462: Pokémon Violet 4.0.0, one 284517 → 1729136 byte stream). A host that is gone
                    # (None) fails every file after it: that ends the range as before
                    data, gone = oodle_ask(d[st:st + sz], n)
                    if data is None:
                        if gone: oodle_red(d[st:st + sz], n)
                        import hashlib
                        said = [l for l in oodle_said().splitlines() if 'OODLE ERROR' in l or 'DM_OODLE_SERVE: request' in l][-2:]
                        why = (f'{label}: the game\'s own decoder (run by the app\'s host) failed on a {sz} → {n} byte stream at {st:#x} of the file (sha256 {hashlib.sha256(d[st:st + sz]).hexdigest()[:16]})'
                               + ''.join('; ' + l.strip() for l in said))
                        first = first or why; lost += 1
                        if lost <= 8: print(f'[RED] {why} (its shaders are left out)', flush=True)
                        continue
                    # PEANUTS end
                elif sz == n: data = d[st:st + sz]
                else: red(f'/{rel}#{name}: file {k} has compression {comp} ({sz} → {n} bytes), which is not known')
                scan_blob(data, label, out)
    return ('unreadable', first, lost) if lost else None

UE3_TAG = bytes.fromhex('c1832a9e')   # an Unreal package's tag; Unreal Engine 3 has a positive file version after it (u16, Batman: Arkham Knight 0x360), or a whole-file chunk block size (0x10000/0x20000/0x40000, BioShock Infinite Startup.xxx); Unreal Engine 4 has a negative legacy version (i32)
def ue3_package(head): return head[:4] == UE3_TAG and len(head) >= 8 and (0 < struct.unpack_from('<H', head, 4)[0] < 0x8000 or struct.unpack_from('<I', head, 4)[0] in (0x10000, 0x20000, 0x40000))

def _ue3_block_decode(blk, u):
    """Decode one UE3 compressed chunk block (zlib, LZ4 block as in BioShock Infinite, else Oodle)."""
    if blk[:1] == b'\x78':
        try: return zlib.decompress(blk)
        except zlib.error: pass
    try:
        import lz4.block as _lz4b
        dec = _lz4b.decompress(blk, uncompressed_size=u)
        if len(dec) == u: return dec
    except Exception:
        pass
    return oodle(blk, u)

def ue3_body(d, label):
    """An Unreal Engine 3 package with its compressed chunks decoded: the summary, then chunks, each {tag, u32 block size, u32 compressed and raw size of the chunk, then per block a u32
    compressed and raw size} and the blocks (Batman: Arkham Knight: blocks of 0x20000 bytes, Oodle Mermaid, 8C 0A; BioShock Infinite: LZ4 blocks, including whole-file compressed packages
    whose first chunk sits at offset 0 and 32 KB zero-padded tails; a block stored whole has its two sizes equal). Zlib and LZ4 blocks are decoded here,
    the others go to the game's own decoder (oodle). A package without chunks is returned as it is"""
    whole = len(d) >= 16 and d[:4] == UE3_TAG and struct.unpack_from('<I', d, 4)[0] in (0x10000, 0x20000, 0x40000)
    i = 0 if whole else d.find(UE3_TAG, 4)
    if i < 0: return d
    out = [] if whole else [d[:i]]
    while i < len(d):
        if d[i:i + 4] != UE3_TAG:
            if not any(d[i:]): break   # BioShock Infinite: 32 KB zero padding after the last chunk
            red(f'{label}: no compressed chunk at {i:#x} (the chunks do not run to the end of the package)')
        if i + 16 > len(d): red(f'{label}: truncated compressed chunk at {i:#x}')
        bs, cs, us = struct.unpack_from('<III', d, i + 4)
        if not bs: red(f'{label}: chunk at {i:#x} has block size 0')
        nb = (us + bs - 1) // bs; o = i + 16 + 8 * nb
        for k in range(nb):
            c, u = struct.unpack_from('<II', d, i + 16 + 8 * k)
            blk = span(d, o, c, f'{label} chunk at {i:#x} block {k}')
            out.append(blk if c == u else _ue3_block_decode(blk, u)); o += c
        i = o
    return b''.join(out)

DNBC_MAGIC = b'DNBC'
def _ue3_dnbc_extract(buf, label, base_off, out):
    """Extract NVN shader records from uncompressed BioShock Infinite DNBC shader blobs."""
    pos = 0
    while True:
        o = buf.find(DNBC_MAGIC, pos)
        if o < 0 or o + 0x20 > len(buf): break
        ver, csz, coff, ctlsz, ctloff, xsz, xoff = struct.unpack_from('<7I', buf, o + 4)
        cs = o + 0x20 + coff; ts = o + 0x20 + ctloff
        if (ver == 1 and csz >= 0x40 and 0x760 <= ctlsz <= 0x10000
                and cs + csz <= len(buf) and ts + ctlsz <= len(buf)
                and buf[cs:cs + 4] in (GFX_MAGIC, CS_MAGIC) and buf[ts:ts + 4] == CTL_MAGIC):
            ctl, code = buf[ts:ts + ctlsz], buf[cs:cs + csz]
            st = 'cs' if code[:4] == CS_MAGIC else sph_stage(code)
            why = check(label, st, ctl, code) if st else 'no stage in the code area header'
            if why: red(f'{label}: DNBC shader record at {base_off:#x}+{o:#x} ({st}): {why}')
            out.append((f'{label}#UE3@{base_off:x}+{o:x}', st, ctl, code))
            pos = max(o + 4, o + 0x20 + xoff + xsz)
        else:
            pos = o + 4

def _dnbc_at(d, bs, label, out):
    """An LZ4 block of DNBC records at bs, its u32 raw and stored sizes in the 8 bytes before it, decoded and read (_ue3_dnbc_extract) → the block's end, or 0 when there is none"""
    if not 8 <= bs < len(d): return 0
    uncomp, comp = struct.unpack_from('<II', d, bs - 8)
    if not (0x100 <= uncomp <= 0x400000 and 0x20 <= comp <= uncomp + 0x1000 and bs + comp <= len(d)): return 0
    import lz4.block
    try: dec = lz4.block.decompress(d[bs:bs + comp], uncompressed_size=uncomp)
    except Exception: return 0
    if dec[:4] != DNBC_MAGIC: return 0
    _ue3_dnbc_extract(dec, label, bs, out)
    return bs + comp

def ue3_dnbc_shaders(d, label):
    """BioShock Infinite (UE3) stores shaders in LZ4-compressed (or raw) DNBC blocks in GlobalShaderCache-NX.bin and .xxx packages. A compressed block's DNBC magic is its
    first literal, 1 to 3 bytes after the block's start (the LZ4 token, and up to two literal length bytes)"""
    if DNBC_MAGIC not in d: return []
    out, pos, end_cov = [], 0, 0
    while (o := d.find(DNBC_MAGIC, pos)) >= 0:
        if o < end_cov: pos = end_cov; continue
        end = 0
        if o >= 9:
            for back in (1, 2, 3):
                t0 = d[o - back]
                if ((back == 1 and 4 <= (t0 >> 4) < 15) or (back > 1 and (t0 >> 4) == 15)) and (end := _dnbc_at(d, o - back, label, out)): break
        if end: end_cov = pos = end
        else: _ue3_dnbc_extract(d[o:min(len(d), o + 0x200000)], label, o, out); pos = o + 4
    return out

def ue3_dnbc_direct(d, label, offsets):
    """Direct-scan counterpart of ue3_dnbc_shaders: decode only the recorded DNBC offsets of a BioShock Infinite file."""
    out = []
    for off in offsets:
        if not _dnbc_at(d, off, label, out) and d[off:off + 4] == DNBC_MAGIC: _ue3_dnbc_extract(d[off:min(len(d), off + 0x200000)], label, off, out)
    return out

def ue3_shaders(d, label):
    """Shader records of an Unreal Engine 3 game's shader caches (Batman: Arkham Knight: GlobalShaderCache-Switch.bin, 'BMSG', 1,847 shaders; CombinedShaderCache-Switch.xxx, a package holding
    22,874 once its chunks are decoded, ue3_body; none of 68 other packages sampled holds any; BioShock Infinite: LZ4-compressed DNBC blocks in GlobalShaderCache-NX.bin and .xxx packages):
    u32 record length, u32 code area length, u32 control length (0x880), on the global cache one more u32,
    then the code area, right followed by its control section. Found by the control section's magic, its code area length (+0x704) back to the code area's magic, and the two lengths in front.
    The engine combines vertex and pixel shaders per draw, so they are paired as single-stage programs (separable_pairs)"""
    if DNBC_MAGIC in d:
        dnbc = ue3_dnbc_shaders(d, label)
        if dnbc: return dnbc
    out = []
    for m in re.finditer(re.escape(CTL_MAGIC), d):
        c = m.start()
        if c + 0x708 > len(d): continue
        n = struct.unpack_from('<I', d, c + 0x704)[0]; a = c - n
        if a < 12 or d[a:a + 4] not in (GFX_MAGIC, CS_MAGIC): continue
        nctl = next((lc for k in (4, 8) if a - k - 4 >= 0 for ln, lc in [struct.unpack_from('<II', d, a - k - 4)] if ln == n and 0x760 <= lc <= 0x1000), None)
        if nctl is None or c + nctl > len(d): continue
        ctl, code = d[c:c + nctl], d[a:c]
        st = 'cs' if code[:4] == CS_MAGIC else sph_stage(code)
        why = check(label, st, ctl, code) if st else 'no stage in the code area header'
        if why: red(f'{label}: shader record at {c:#x} ({st}): {why}')
        out.append((f'{label}#UE3@{c:x}', st, ctl, code))
    return out

UE_LEGACY, UE_IO = 'UE legacy pak', 'UE IoStore'
# PEANUTS(upstream-candidate): pure asset/audio/video/locale extensions inside legacy UE paks that never hold inline shaders.
UE_LEGACY_SKIP_EXTS = {'.wem', '.bnk', '.ubulk', '.bk2', '.png', '.ttf', '.otf', '.ufont', '.res', '.locres', '.locmeta', '.ini', '.txt', '.json', '.csv', '.xml', '.pem', '.dict', '.brk', '.icu', '.nrm', '.cfu', '.cnv', '.ace', '.tps', '.uplugin', '.uproject', '.upluginmanifest', '.dat'}
def ue_map_entries(files):
    """PEANUTS(upstream-candidate): the targeted scan's UE legacy pak members (ue_legacy_jobs' names=): {rel of a .pak of files: {member labels}} from shader_map.tsv ('/<pak>#<member>#UE…')."""
    paks = {r for _, r in files if r.lower().endswith('.pak')}
    if not paks: return {}
    out = {}
    for s in map_sources():
        r = source_file(s, paks)
        if r and len(s) > len(r) + 1 and s[len(r)] == '#': out.setdefault(r, set()).add(s[len(r) + 1:].split('#', 1)[0])
    return out
def ue_legacy_jobs(files, parts=64, mains=(), names=None):   # PEANUTS(upstream-candidate): names= (the targeted scan's pak members, ue_map_entries)
    """Unreal paks whose shaders are inline in the cooked packages (uepak.inline_shaders): legacy paks (version 4, DRAGON QUEST XI S: pakchunk0-Switch.pak and pakchunk1-Switch.pak, 13.8 GB,
    and the update's *_0_P.pak) and version 11 paks without shader code archives (OCTOPATH TRAVELER II: Majesty-Switch.pak, 3.3 GB). The engine mounts them all as one view, and a patch pak
    (name ending in _P.pak) wins over the others for the same path. Only the newest copy of each path is scanned. With IoStore on (Mario & Luigi: Brothership) the cooked packages are the export bundles
    of the containers beside such a pak, the pak holding only the global shader cache of the shaders: those chunks are scanned too, the newest copy of each chunk ID (uepak.mount_order).
    A pak whose index is encrypted (Little Nightmares II: Helios-Switch.pak, version 8, every entry encrypted too) is opened with the AES key from mains, the ExeFS main of every version
    (uepak.Keys), and its jobs carry the key: (UE_LEGACY, names, key). An encrypted container (DRAGON BALL Sparking! ZERO: every pakchunk*-Switch.utoc, the index of the pak beside each
    encrypted too) is read with the key that opens that pak, else the first key found, and its jobs carry it: (UE_IO, chunks, key).
    → ([(pak path, rel, (UE_LEGACY, names[, key])) or (TOC path, rel, (UE_IO, chunk indices[, key])), …] in about equal raw sizes, the pak and container paths taken)"""
    key_of = uepak.Keys(mains)
    def key(p):
        try: return key_of(p)
        except (OSError, ValueError, struct.error): return None
    def inline(p):
        try: return uepak.inline_shaders(p, key(p))
        except (OSError, ValueError, struct.error): return None
    paks, archived = [], set()
    for p, r in files:
        if not p.endswith('.pak'): continue
        kind = inline(p)
        if kind is True: paks.append((p, r))
        elif kind is False: archived.add(p)   # main_shaders reads these code archives; a raw scan can mistake embedded bytes for standalone NVN records
    if not paks: return [], archived
    view, keys, mounts = {}, {}, {}   # PEANUTS(upstream-candidate): mounts for targeted member matching
    for p, r in sorted(paks, key=lambda x: (x[1].endswith('_P.pak'), x[1])):   # patch paks last, so they replace; one view per pak folder (one per version given)
        try:   # all of a pak's names or none: a patch pak read halfway would still replace the base pak's files
            keys[p] = key_of(p); pk = uepak.Pak(p, keys[p]); mounts[p] = pk.mount
            view.update({(os.path.dirname(p), posixpath.normpath(pk.mount + name)): (p, r, name, pk.entry(name)['raw']) for name in pk.files if pk.version != 6 or os.path.splitext(name)[1].lower() not in UE_LEGACY_SKIP_EXTS})   # PEANUTS(upstream-candidate): posixpath, pak paths use '/' on every host; skip pure non-shader asset extensions
            for name in pk.deleted: view.pop((os.path.dirname(p), posixpath.normpath(pk.mount + name)), None)   # PEANUTS(upstream-candidate): a patch pak's deletion records hide the older copy, as in the engine (uepak.DELETED)
        except (OSError, ValueError) as e: print(f'[RED] /{r}: the pak cannot be read ({e}); its shaders are left out', flush=True)
    if names:   # PEANUTS(upstream-candidate): targeted UE legacy pak scan: read only the members named by shader_map.tsv (profile_differs falls back to full scan if anything differs)
        label_of = lambda p, name: re.sub(r"^(\.\./)+", "", posixpath.normpath(mounts[p] + name))
        keep = {k: v for k, v in view.items() if (m := names.get(v[1])) and label_of(v[0], v[2]) in m}
        found_m = {(v[1], label_of(v[0], v[2])) for v in keep.values()}
        want_m = {(r, m) for r, ms in names.items() for m in ms}
        if want_m and want_m <= found_m:
            print(f'targeted UE pak: {len(keep):,} of {len(view):,} members hold the shaders of the profile\'s shader_map.tsv; only these are read', flush=True)
            view = keep
        elif want_m:
            print(f'[RED] targeted UE pak: {len(want_m - found_m):,} of the map\'s pak members were not found; every member is read', flush=True)
    chunks, taken, folders = {}, archived | {p for p, _ in paks}, {os.path.dirname(p) for p, _ in paks}
    for p, r in sorted(((p, r) for p, r in files if p.endswith('.utoc') and os.path.dirname(p) in folders), key=lambda x: uepak.mount_order(x[0])):
        try: t = uepak.Toc(p)
        except (OSError, ValueError, struct.error) as e: print(f'[RED] /{r}: the container cannot be read ({e}); its shaders are left out', flush=True); continue
        bundles = t.export_bundles()
        if not bundles: continue
        if t.encrypted:
            beside = p[:-len('.utoc')] + '.pak'
            keys[p] = (key(beside) if os.path.exists(beside) else None) or next(iter(key_of.found), None)
            if not keys[p]: print(f'[RED] /{r}: the container is encrypted and no key of the game opens the pak beside it; its shaders are left out', flush=True); continue
        taken.update([p, *t.ucas_paths()])
        chunks.update({(os.path.dirname(p), t.ids[i]): (p, r, i, t.ranges[i][1]) for i in bundles})
    jobs = []
    def job(p, r, tag, ns): return (p, r, (tag, tuple(ns), keys[p]) if keys.get(p) else (tag, tuple(ns)))
    for tag, items in ((UE_LEGACY, view.values()), (UE_IO, chunks.values())):
        cur, size, step = collections.defaultdict(list), 0, sum(v[3] for v in items) / parts
        for p, r, name, raw in sorted(items, key=lambda x: (x[1], x[2])):
            cur[(p, r)].append(name); size += raw
            if size >= step: jobs += [job(p_, r_, tag, ns) for (p_, r_), ns in cur.items()]; cur, size = collections.defaultdict(list), 0
        jobs += [job(p_, r_, tag, ns) for (p_, r_), ns in cur.items()]
    return jobs, taken

_PAKS = {}
def ue_packages(items, out, shown=8, oodle_inline=False):   # PEANUTS: oodle_inline (ue_legacy_shaders: v6 paks)
    """Cooked packages [(label, read() → bytes)] of one job, each scanned on its own: one that does not read costs that package, not the rest of its job (a job is about 1/64 of a pak's bytes, up to
    thousands of files), and only the first few of a job get a line, as a host that is gone fails every package after it, each with its output.
    → extra for scan_file's result: ('unreadable', the first reason, how many), or None"""
    first, lost = '', 0
    for label, read in items:
        try: ue_inline_shaders(read(), label, out, oodle_inline)   # PEANUTS: oodle_inline
        except (Exception, SystemExit) as e:   # red() is a SystemExit
            why = unreadable_why(e, label); first = first or why; lost += 1
            if lost <= shown: print(f'[RED] {why} (its shaders are left out)', flush=True)
    return ('unreadable', first, lost) if lost else None

def ue_legacy_shaders(path, rel, names, out, key=None):
    """Files of an Unreal pak with inline shaders (ue_legacy_jobs), each decoded block by block (Zlib and LZ4 in uepak.py; others with the game's own decoder, DRAGON QUEST XI S: LZ5) and scanned
    for the shader records the engine keeps inline; key: the AES key of a pak whose index and entries are encrypted (ue_legacy_jobs) → ue_packages's extra"""
    pk = _PAKS.get(path) or _PAKS.setdefault(path, uepak.Pak(path, key))
    label = lambda name: re.sub(r"^(\.\./)+", "", posixpath.normpath(pk.mount + name))   # PEANUTS(upstream-candidate): posixpath: pak paths use '/' on every host
    return ue_packages(((f'/{rel}#{label(name)}', lambda name=name: pk.read(name, decode=oodle)) for name in names), out, oodle_inline=pk.version == 6)   # PEANUTS(upstream-candidate): UE 4.20's inline Oodle records only in v6 paks (BORDERLANDS 3)

def ue_io_shaders(path, rel, chunks, out, key=None):
    """Export bundles of an IoStore container (ue_legacy_jobs), decoded with the game's own decoder as far as its blocks need it, and scanned as a pak's cooked packages are; labelled by the package's
    path where the container has a directory index, so that shader_groups and the shader map read as for a pak; key: an encrypted container's AES key (ue_legacy_jobs) → ue_packages's extra"""
    t, names = _PAKS.get(path) or _PAKS.setdefault(path, (lambda k: (k, k.names()))(uepak.Toc(path, key)))
    return ue_packages(((f'/{rel}#{names.get(i) or t.ids[i].hex()}', lambda i=i: t.read(i, decode=oodle)) for i in chunks), out)

ZLIB_HEAD = re.compile(b'\x78[\x01\x5e\x9c\xda]')
def ue_inline_shaders(d, label, out, oodle_inline=False):   # PEANUTS: oodle_inline: also scan for UE 4.20's {u64 raw, u32 comp, Oodle} records (v6 paks only)
    """Shaders kept inline in cooked Unreal packages (UE 4.18, DRAGON QUEST XI S: each material's shader map in its .uexp, 38 to 87 shaders in the ones looked at, and the engine's global shaders in
    Engine/GlobalShaderCache-GLSL_SWITCH.bin, 945): each shader's code is a byte array (i32 length, then the bytes) holding one zlib stream, which inflates to an LSLG record as in the shader code
    archives (uepak.lslg). Found by the zlib header and the length in front of it: a stream that inflates whole from exactly that many bytes and starts with LSLG (every such stream in the files
    looked at). A record stored without compression (LSLG right after its length) is taken too.
    Unreal Engine 4.27 (OCTOPATH TRAVELER II: no shader code archives, each material's shaders in its .uexp, the global ones in Engine/GlobalShaderCache-SF_GLSL_SWITCH.bin) keeps them as the
    entries of FShaderMapResourceCode: the code (i32 length, then an LZ4 block, the engine's shader compression since 4.26), the raw size (i32) and the frequency (u8). Found by the LZ4 block's
    first literals, which are the record's LSLG: the token (and its literal length bytes) right in front, the length before them, and a block that decodes to exactly the raw size after it.
    The engine combines vertex and pixel shaders per draw (separable_pairs)"""
    import zlib, lz4.block
    def take(s, at):
        rec = uepak.lslg(s)
        if not rec: red(f'{label}: the shader record at {at:#x} is not an LSLG record of the known layout')
        tag, ctl, code = rec; st = UE_TAG.get(tag)
        if not st: red(f'{label}: the shader record at {at:#x} has stage tag {tag}')
        why = check(label, st, ctl, code)
        if why: red(f'{label}: shader at {at:#x} ({st}): {why}')
        out.append((f'{label}#UE{at:x}', st, ctl, code))
    for m in ZLIB_HEAD.finditer(d):
        i = m.start(); n = int.from_bytes(d[i - 4:i], 'little') if i >= 4 else 0
        if not 2 <= n <= len(d) - i: continue
        z = zlib.decompressobj()
        try: s = z.decompress(d[i:i + n])
        except zlib.error: continue
        if z.eof and not z.unused_data and s[:4] == b'LSLG': take(s, i)
    for m in re.finditer(b'LSLG', d):
        i = m.start(); n = int.from_bytes(d[i - 4:i], 'little') if i >= 4 else 0
        if 2 <= n <= len(d) - i and uepak.lslg(d[i:i + n]): take(d[i:i + n], i); continue
        for j in range(i - 1, max(i - 6, 4) - 1, -1):   # an LZ4 block whose first literals start here: token at j, then (literal length 15 and up) its length bytes
            t, ext = d[j] >> 4, d[j + 1:i]
            if (t < 15 and ext) or (t == 15 and not (ext and ext[-1] < 0xff and all(x == 0xff for x in ext[:-1]))): continue
            n = int.from_bytes(d[j - 4:j], 'little')
            if not 8 <= n <= len(d) - j - 5: continue
            raw = int.from_bytes(d[j + n:j + n + 4], 'little')
            try: s = lz4.block.decompress(d[j:j + n], uncompressed_size=raw)
            except Exception: continue
            if len(s) == raw and s[:4] == b'LSLG': take(s, j); break
    # The same tables of the shader map with the code in Oodle: Unreal Engine 5.4 for the Switch 2 (Yoshi and the Mysterious Book) with an NVN2 record that has no LSLG (uepak.sage_record), and
    # Unreal Engine 5.1 for the Switch (DRAGON BALL Sparking! ZERO: SP_GLSL_SWITCH, its global shader cache's 2,125 entries all LSLG records, taken as above).
    # A table is proved by its first entry, as the streams above are by their decode: a stream the decoder refuses, or a stored one that is no record, makes it no table. A stream that decodes to exactly
    # its raw size is one, so a record of another layout stays red below, as does any later entry that fails
    first = {}
    def proved(row):
        at, n, raw, _ = row
        s = d[at:at + n] if n == raw else oodle_supposed(bytes(d[at:at + n]), raw)
        if s is None or (n == raw and not (uepak.lslg(s) or uepak.sage_record(s))): return False
        first[at] = s
        return True
    map_rows = uepak.shader_map_entries(d, proved)   # PEANUTS(upstream-candidate): the blind UE 4.20 Oodle scan below skips the offsets these rows took
    for at, n, raw, f in map_rows:
        s = first.pop(at, None)
        if s is None: s = d[at:at + n] if n == raw else oodle(bytes(d[at:at + n]), raw)
        if s[:4] == b'LSLG':
            if n != raw: take(s, at)   # one stored as it is, its length in front, the scan for LSLG above took already
            continue
        rec = uepak.sage_record(s)
        if not rec: red(f'{label}: the shader record at {at:#x} (frequency {f}) is not a record of the known layout')
        _, ctl, code = rec; st = nvn2_stage(ctl, code)
        why = check(label, st, ctl, code) if st else 'no stage'
        if why: red(f'{label}: shader at {at:#x} ({st}): {why}')
        out.append((f'{label}#UE{at:x}', st, bytes(ctl), bytes(code)))
    # PEANUTS(upstream-candidate): UE 4.20 inline Oodle-compressed LSLG shaders (Borderlands 3 update v196608: GlobalShaderCache-GLSL_SWITCH.bin and material .uexp):
    # each shader is {u64 raw_size, u32 comp_size, Oodle stream → LSLG}. Guard against offsets already taken by shader_map_entries above and check the Oodle quantum size.
    taken_at = {at for at, _, _, _ in map_rows}
    for m in (uepak.OODLE_BLOCK.finditer(d) if oodle_inline else ()):   # PEANUTS: v6 paks only (ue_legacy_shaders); every other game keeps dev's scan
        i = m.start()
        if i < 12 or i in taken_at or i + 6 > len(d): continue
        raw, comp = struct.unpack_from('<QI', d, i - 12)
        if not (16 <= comp < raw <= (1 << 24) and raw >= 0x890 and i + comp <= len(d)): continue
        qsz = ((d[i + 2] << 16) | (d[i + 3] << 8) | d[i + 4]) & 0x3ffff
        if not ((raw <= 0x40000 and 5 <= comp - qsz <= 9) or (raw > 0x40000 and 0 < qsz < comp)): continue
        s = oodle_supposed(bytes(d[i:i + comp]), raw)
        if s is not None and s[:4] == b'LSLG' and uepak.lslg(s):
            try: take(s, i)
            except SystemExit: continue   # PEANUTS: a blind hit that is no valid shader is skipped, it does not cost the package

# PEANUTS begin: nxnative ARH2 / mixed Maxwell-NVN2 HCPS reader for Xenoblade X DE.
def arh_entries(d):
    """Monolith ARH1/ARH2 index → (path, ARD offset, stored size). The ARH1 XOR trie
    reconstructs full paths; the metadata table supplies the actual file bounds.
    Format: https://github.com/roccodev/ard-tools/blob/master/docs/arh1.md
    Xenoblade 3 2.2.1: 76,445 entries in bf3.arh, 9.05 GB in bf3.ard."""
    if d[:4] == b'arh2':
        # ARH2 (Xenoblade X DE) replaces paths with hashes. Entries are
        # (u64 hash, u32 disk size, u32 expanded size); offsets accumulate
        # aligned disk sizes, which already include any XBC1 wrapper.
        # Layout: Nenkai/XbxDeTool, ArchiveHeaderFile.cs; checked against sts.arh.
        if len(d) < 16: red('ARH2: truncated header')
        count, align = struct.unpack_from('<2I', d, 4)
        if not align or align & (align - 1): red('ARH2: invalid file alignment')
        if count > (len(d) - 16) // 16: red('ARH2: index table out of bounds')
        out, off = [], 0
        for i in range(count):
            key, size, _ = struct.unpack_from('<Q2I', d, 16 + i * 16)
            if size: out.append((f'/#{key:016x}', off, size))
            off += (size + align - 1) & -align
        return out
    if len(d) < 48 or d[:4] != b'arh1': return []
    _, count, so, sn, no, nn, fo, fn, key = struct.unpack_from('<9I', d, 4)
    if nn != count * 8 or any(o > len(d) or n > len(d) - o for o, n in ((so, sn), (no, nn), (fo, fn * 24))): red('ARH1: index table out of bounds')
    key = (key ^ 0xf3f35353).to_bytes(4, 'little')
    # The format encrypts whole u32 words; a final partial word stays plain.
    dec = lambda o, n: bytes(v ^ key[i & 3] for i, v in enumerate(d[o:o + (n & ~3)])) + d[o + (n & ~3):o + n]
    strings = dec(so, sn); nodes = list(struct.iter_unpack('<ii', dec(no, nn)))
    names = {}
    for i, (nxt, prev) in enumerate(nodes):
        if nxt >= 0 or prev < 0: continue
        off = -nxt
        if off >= len(strings) or (end := strings.find(b'\0', off)) < 0 or end + 5 > len(strings) or not strings[off:end].isascii(): red('ARH1: invalid path suffix')
        fid = struct.unpack_from('<I', strings, end + 1)[0]; prefix = []; cur = i; seen = set()
        while cur:
            if cur in seen or not 0 <= cur < len(nodes): red('ARH1: invalid path trie')
            seen.add(cur); parent = nodes[cur][1]
            if not 0 <= parent < len(nodes): red('ARH1: invalid path parent')
            ch = cur ^ nodes[parent][0]
            if not 0 <= ch < 128: red('ARH1: invalid path character')
            prefix.append(ch); cur = parent
        names[fid] = (bytes(reversed(prefix)) + strings[off:end]).decode('ascii')
    out = []
    for i in range(fn):
        off, size, raw, flags, fid = struct.unpack_from('<Q4I', d, fo + i * 24)
        # HasXbc1Header (bit 1): stored size excludes the 48-byte wrapper.
        if size: out.append((names.get(fid, f'#{fid}'), off, size + (48 if flags & 2 else 0)))
    return out

# PEANUTS end


# PEANUTS begin: nxnative ARH2 / mixed Maxwell-NVN2 HCPS reader for Xenoblade X DE.
def arh_jobs(files, parts=64):
    jobs, used = [], set()
    for path, rel in files:
        if not path.endswith('.arh'): continue
        with open(path, 'rb') as f: d = f.read()
        if d[:4] not in (b'arh1', b'arh2'): continue
        ard = path[:-4] + '.ard'
        if not os.path.isfile(ard): red(f'{rel}: ARH index has no ARD data file')
        entries = arh_entries(d); length = os.path.getsize(ard)
        if any(o > length or n > length - o for _, o, n in entries): red(f'{rel}: ARD entry out of bounds')
        step = max(1, (len(entries) + parts - 1) // parts)
        jobs += [(ard, rel[:-4] + '.ard', (b'ARH', entries[i:i + step])) for i in range(0, len(entries), step)]
        used.update((path, ard))
    return jobs, used

# PEANUTS end


def xbc_data(d, off):
    """An XBC1 stream: 48-byte header, stored / zlib / zstd payload. Return
    (decoded bytes, end), or None for bytes that merely resemble a header."""
    if off + 48 > len(d) or d[off:off + 4] != b'xbc1': return None
    kind, raw, size = struct.unpack_from('<3I', d, off + 4)
    if kind not in (0, 1, 3) or not size or off + 48 + size > len(d): return None
    data = d[off + 48:off + 48 + size]
    if kind == 1: data = zlib.decompress(data)
    elif kind == 3: data = zstd_mod().decompress(data)
    if len(data) != raw: red(f'XBC1 @{off:#x}: expected {raw} bytes, decoded {len(data)}')
    return data, off + 48 + size


def monolith_cmp_data(d, off):
    """Firehawk effect archives: cmp\\0zlib, stored/raw sizes, zlib payload.
    These independently compressed shader resources sit inside XBC1 entries."""
    if off + 16 > len(d) or d[off:off + 8] != b'cmp\0zlib': return None
    size, raw = struct.unpack_from('<2I', d, off + 8)
    if not size or size > len(d) - off - 16: return None
    z = zlib.decompressobj()
    try: data = z.decompress(d[off + 16:off + 16 + size]) + z.flush()
    except zlib.error as e: red(f'cmp zlib @{off:#x}: damaged payload ({e})')
    if not z.eof or z.unused_data or len(data) != raw: red(f'cmp zlib @{off:#x}: payload does not match stored/raw sizes')
    return data, off + 16 + size


# PEANUTS begin: nxnative ARH2 / mixed Maxwell-NVN2 HCPS reader for Xenoblade X DE.
def hcps_shaders(d, base, label):
    """HCPS shader programs (Monolith's wishp, also embedded in models/map
    streams). SLCT gives the control/code ranges and variant descriptors; each
    NVSD's final stage record gives their sizes. Pair stages within each variant.
    Layout cross-checked against xc3_lib/src/spch.rs and the game's own bytes."""
    def span(off, n):
        if off < base or off > len(d) or n > len(d) - off: red(f'{label} HCPS @{base:#x}: section out of bounds')
        return d[off:off + n]
    span(base, 72)
    table, count = struct.unpack_from('<2I', d, base + 8)
    slct_off, slct_size, code_off, code_size, ctl_off, ctl_size = struct.unpack_from('<6I', d, base + 24)
    span(base + table, count * 8)
    slcts, codes, ctls = (span(base + o, n) for o, n in ((slct_off, slct_size), (code_off, code_size), (ctl_off, ctl_size)))
    if not code_size and not ctl_size: return []   # source-only GLSL programs (DLC model streams), no NVN binaries to extract
    out = []
    for i in range(count):
        s = struct.unpack_from('<I', d, base + table + 8 * i)[0]
        if s + 72 > len(slcts) or slcts[s:s + 4] != b'SLCT': red(f'{label} HCPS: invalid SLCT {i}')
        num, ptr = struct.unpack_from('<2I', slcts, s + 16)
        c, cn, k, kn = struct.unpack_from('<4I', slcts, s + 40)
        ce, ke = c + cn, k + kn
        if s + ptr + num * 8 > len(slcts) or ce > len(ctls) or ke > len(codes): red(f'{label} HCPS SLCT {i}: variant range out of bounds')
        for j in range(num):
            po, pn = struct.unpack_from('<2I', slcts, s + ptr + j * 8); p = s + po
            if pn < 32 or p + pn > len(slcts): red(f'{label} HCPS: invalid NVSD')
            vo, vn = struct.unpack_from('<2I', slcts, p + 24)
            if not vn or vo + vn * 20 > pn: red(f'{label} HCPS: invalid NVSD stage records')
            _, vs, ps, vc, pc = struct.unpack_from('<5I', slcts, p + vo + (vn - 1) * 20)
            pend, kend = c + vc + pc, k + vs + ps
            if pend > ce or kend > ke: red(f'{label} HCPS: program exceeds SLCT range')
            # A vertex bundle can include a geometry stage (shd_lgt.wishp:
            # 768-byte vertex + 256-byte geometry, two 0x880 controls). NVSD's
            # vertex size covers both; each NVN control gives its own code size.
            while c < pend:
                # One asset can contain both Maxwell and NVN2 HCPS programs
                # (Xenoblade X DE). Read each control's own version and lengths.
                if c + NVN2_KEY_CTL > pend: red(f'{label} HCPS: truncated control')
                nvn2 = nvn2_ctl(ctls[c:c + NVN2_KEY_CTL])
                if not nvn2 and c + 0x708 > pend: red(f'{label} HCPS: truncated control')
                nc = struct.unpack_from('<I', ctls, c + (0x30 if nvn2 else 0x20))[0]
                nk = struct.unpack_from('<I', ctls, c + (0x44 if nvn2 else 0x704))[0]
                if nc < (NVN2_KEY_CTL if nvn2 else 0x760) or c + nc > pend or not nk or k + nk > kend: red(f'{label} HCPS: shader exceeds program range')
                ctl, code = ctls[c:c + nc], codes[k:k + nk]; c += (nc + 7) & ~7; k += nk
                st = nvn2_stage(ctl, code) if nvn2 else glslc_stage(ctl, code)
                why = check(label, st, ctl, code) if st else 'unknown stage'
                if why: red(f'{label} HCPS SLCT {i} variant {j}: {why}')
                out.append((f'{label}#HCPS@{base:#x}#var{i}.{j}', st, ctl, code))
            if k != kend: red(f'{label} HCPS: unused program code bytes')
        if c != ce or k != ke: red(f'{label} HCPS SLCT {i}: unused control/code bytes')
    return out

# PEANUTS end


def slct_shaders(d, base, label):
    """A standalone SLCT has its control/code offsets relative to itself.
    Monolith embeds this form in main, without an HCPS header. Present those
    same relative sections to the HCPS reader; no code or control bytes change.
    Its text-bearing control sections are individually aligned to eight bytes."""
    if base + 72 > len(d): return []
    c, cn, k, kn = struct.unpack_from('<4I', d, base + 40)
    size = max(c + cn, k + kn)
    if min(c, k) < 72 or size > len(d) - base: return []
    header = bytearray(80); header[:4] = b'HCPS'
    struct.pack_into('<2I', header, 8, 72, 1)
    struct.pack_into('<6I', header, 24, 80, size, 80, size, 80, size)
    return hcps_shaders(bytes(header) + d[base:base + size], 0, f'{label}#SLCT@{base:#x}')


def monolith_shaders(d, label, out):
    """Scan decoded archive entries and their XBC1 streams without relying on
    extensions: model streams and map data embed HCPS alongside other assets."""
    pos = 0; compressed = []
    # Separate literal scans use Python's fast substring search. Alternation's
    # character-set search is costly across the archive's decoded texture data.
    markers = sorted((m.start(), magic == b'xbc1', len(magic)) for magic in (b'xbc1', b'cmp\0zlib') for m in re.finditer(magic, d))
    for off, xbc, size in markers:
        if off < pos: continue
        result = xbc_data(d, off) if xbc else monolith_cmp_data(d, off)
        pos = off + size if result is None else result[1]
        if result is not None:
            compressed.append((off, pos))
            monolith_shaders(result[0], f'{label}#{"XBC1" if xbc else "cmp-zlib"}@{off:#x}', out)
    ci = 0
    for m in re.finditer(b'HCPS', d):
        base = m.start()
        while ci < len(compressed) and compressed[ci][1] <= base: ci += 1
        if ci < len(compressed) and compressed[ci][0] <= base: continue   # a zstd literal is not a decoded container
        if base + 8 <= len(d) and struct.unpack_from('<I', d, base + 4)[0] in (1000, 1010): out.extend(hcps_shaders(d, base, label))
    # Effect asset packs keep complete GLSLC outputs alongside HCPS programs.
    # As above, compressed literals are visited only after decoding their stream.
    out.extend(glslc_shaders(d, label, need=False, skip=compressed))


def arh_shaders(path, rel, entries, out):
    with open(path, 'rb') as f:
        for name, off, size in entries:
            f.seek(off); data = f.read(size)
            monolith_shaders(data, f'/{rel}{name}', out)


GZIP_FLOOR = 1 << 30   # ungzip's budget for any file: deflate reaches about 1000x on repetitive data, and a file over budget counts as unreadable, which stops a registered game's build even if it holds no shaders

def ungzip(d, label):
    """Validate every gzip member and bound decoded bytes before looking for shader containers."""
    import gzip, io
    limit = max(GZIP_FLOOR, NEST * len(d))
    try:
        with gzip.GzipFile(fileobj=io.BytesIO(d)) as stream: out = stream.read(limit + 1)
    except (OSError, EOFError, zlib.error) as e: red(f'{label}: invalid gzip stream ({e})')
    if len(out) > limit: red(f'{label}: gzip stream expands beyond its {limit:#x} byte budget')
    return out


# PEANUTS begin: Yaz0 in C (dm/peanuts/pack_worker/nxyaz0.c) where this Python has the module: the phone's Python home (lib-dynload), the PC builder's peanuts/.build/pymod
try: import _nxyaz0
except ImportError: _nxyaz0 = None
# PEANUTS end

def yaz0(s, label='Yaz0'):
    """Yaz0 decompression (Super Mario 3D World + Bowser's Fury: almost all of RomFS is .szs = SARC wrapped in Yaz0). Pure Python runs at about 20–45 MB/s per core, under a minute for the whole 4.7 GB RomFS in parallel, and needs no extra dependency.
    Group header bits: 1 = one literal byte; 0 = back-reference, 2 bytes {length high nibble, 12-bit distance} (distance + 1); length 0 reads one more byte + 0x12, else + 2. Overlapping copies are expanded by their period"""
    if _nxyaz0 and (d := _nxyaz0.decode(s)) is not None: return d   # PEANUTS: the same bytes in C; None where the loop below stops with an error, which it then names
    n = int.from_bytes(s[4:8], 'big'); out = bytearray(); si = 16
    try:
        while len(out) < n:
            h = s[si]; si += 1
            for _ in range(8):
                if h & 0x80:
                    out.append(s[si]); si += 1
                else:
                    b1, b2 = s[si], s[si + 1]; si += 2
                    dist, ln = ((b1 & 15) << 8 | b2) + 1, b1 >> 4
                    if ln: ln += 2
                    else: ln = s[si] + 0x12; si += 1
                    st = len(out) - dist
                    if st < 0: red(f'{label}: a back-reference at {si:#x} reaches {-st:#x} bytes before the start')
                    out += out[st:st + ln] if dist >= ln else (out[st:] * (ln // dist + 1))[:ln]
                if len(out) >= n: break
                h <<= 1
    except IndexError: red(f'{label}: the Yaz0 stream ends at {len(s):#x} with {len(out):#x} of its {n:#x} bytes decoded')
    return bytes(out[:n])

def sarc_members(d, label='SARC'):
    """(name, bytes) of each member of a SARC: the header, SFAT (its entries), SFNT (the names), then the data, where every member lies. A member range outside the data
    (one spanning the whole archive would be scanned as the archive again, without end) is a damaged archive"""
    hl, bom, size, doff = field(d, '<HHII', 4, f'{label} SARC header')
    n = field(d, '<H', hl + 6, f'{label} SFAT header')[0]
    names = hl + 12 + 16 * n + 8
    if not names <= doff <= len(d): red(f'{label}: SARC data at {doff:#x}, its {n} entries and the names end at {names:#x}, the archive at {len(d):#x}')
    for i in range(n):
        h, attr, s, e = struct.unpack_from('<IIII', d, hl + 12 + 16 * i)
        if not s <= e <= len(d) - doff: red(f'{label}: SARC member {i} at {s:#x}..{e:#x} of the data lies outside its {len(d) - doff:#x} bytes')
        if attr >> 24:   # up to the name's own NUL: splitting the rest of the archive per member was quadratic (Fire Emblem Fortune's Weave's Layout/Common.arc.zst: 6 minutes)
            o = names + (attr & 0xffffff) * 4; z = d.find(b'\0', o)
            nm = d[o:z if z >= 0 else len(d)].decode('utf-8', 'replace')
        else: nm = f'#{i}'
        yield nm, d[doff + s:doff + e]

NV_STAGES = ['vs', 'ps', 'gs', 'hs', 'ds', 'cs']   # NVN stage order
COMMON, TREES = None, {}   # Unity common strings and borrowed type trees (given when the pool starts)
ZDICTS, _ZD = {}, {}       # zstd dictionaries by ID (given when the pool starts) and their digested form in this process

LARGE_FILE = int(os.environ.get('DM_SPLIT_LARGE', 256 << 20))   # bytes: a file read whole at least this large is read by one pool worker at a time (scan_file_in)
LARGE_LOCK = None   # the pool's lock for such files; None in this process (InProcess runs one job at a time)

# PEANUTS: on-device split support (see file header): the direct parameter, before upstream's large_lock
def _pool_init(common, trees, zdicts={}, direct=None, large_lock=None):
    global COMMON, TREES, ZDICTS, DIRECT, LARGE_LOCK
    COMMON, TREES, ZDICTS, DIRECT, LARGE_LOCK = common, trees, zdicts, direct, large_lock

def zs_dicts(romfs):
    """Tears of the Kingdom compresses its RomFS files with zstd dictionaries (the frame header names one, ID 1 for the shader packages). They ship as Pack/ZsDic.pack.zs:
    a SARC (itself plain zstd) of *.zsdic files, each a zstd dictionary (magic 0xEC30A437, then its ID). → {ID: dictionary}; {} without that file (Mario's .zs are plain zstd)"""
    p = os.path.join(romfs, 'Pack/ZsDic.pack.zs')
    if not os.path.exists(p): return {}
    d = zstd_mod().decompress(open(p, 'rb').read())
    return {struct.unpack_from('<I', m, 4)[0]: m for _, m in sarc_members(d, '/Pack/ZsDic.pack.zs') if m[:4] == bytes.fromhex('37a430ec')}

def zs_dict_id(d):
    """The zstd dictionary a frame names (0: none)"""
    fhd = d[4] if len(d) > 5 and d[:4] == ZSTD_MAGIC else 0
    n, o = (0, 1, 2, 4)[fhd & 3], 6 - (fhd >> 5 & 1)   # dictionary ID size; it follows the window descriptor, which single-segment frames omit
    return int.from_bytes(d[o:o + n], 'little')

def unzs_dict(d, did, where):
    """zstd frames that name dictionary did, decompressed with it from ZDICTS"""
    zstd = zstd_mod()
    if did not in ZDICTS: red(f'{where}: a frame needs zstd dictionary {did}, which Pack/ZsDic.pack.zs does not have')
    if did not in _ZD: _ZD[did] = zstd.ZstdDict(ZDICTS[did])
    return zstd.decompress(d, zstd_dict=_ZD[did])

import shutil
_ZSTD_CMD = shutil.which('zstd')

def unzs(path):
    """A zstd file decompressed: frames without a dictionary through the zstd command as before (fed the bytes: inside a RomFS image the path is not a file the command can open),
    frames that name one with that dictionary from ZDICTS"""
    d = open(path, 'rb').read()
    did = zs_dict_id(d)
    if not did:
        if _ZSTD_CMD: return subprocess.run([_ZSTD_CMD, '-d', '-c', '-q'], input=d, capture_output=True, check=True).stdout
        return zstd_mod().decompress(d)   # no zstd command (the phone, android/ONDEVICE.md): the module, the same bytes
    return unzs_dict(d, did, path)

def frame_size(f):
    """The uncompressed size a zstd or LZ4 frame header records, None when it records none"""
    if f[:4] == LZ4_FRAME_MAGIC:   # FLG, BD, then the 8-byte content size when FLG bit 3 is set
        return int.from_bytes(f[6:14], 'little') if len(f) > 14 and f[4] & 8 else None
    fhd = f[4] if len(f) > 5 else 0
    single, n = fhd >> 5 & 1, (fhd >> 5 & 1, 2, 4, 8)[fhd >> 6]   # a single-segment frame always records it (1 byte at least), others only with a size flag
    if not n: return None
    o = 6 - single + (0, 1, 2, 4)[fhd & 3]   # after the window descriptor and the dictionary ID
    return int.from_bytes(f[o:o + n], 'little') + (256 if n == 2 else 0)

def unsized(d, where):
    """A size-prefixed frame (HAL's .cmp containers, Kirby and the Forgotten Land): a 4-byte little-endian uncompressed size, then a zstd frame (with a dictionary as for a zstd file)
    or an LZ4 frame (its ubin/ map data) → the frame decompressed. Bytes whose frame header records another size are not such a container and are returned as they are (Tears of the
    Kingdom's 1,202 Cave/…/C.crbin.<hash>/*.quad files: the word before the frame is that hash). A frame that records none must decompress to exactly the prefix's size; one that does not,
    or does not decompress, is reported and returned as it is. So is a dictionary ZDICTS does not have, rather than stopping the split as for a zstd file: the ID may be any bytes after a magic at +4"""
    n, f = struct.unpack_from('<I', d)[0], d[4:]
    if frame_size(f) not in (None, n): return d
    did = zs_dict_id(f)
    try:
        if f[:4] == LZ4_FRAME_MAGIC:
            import lz4.frame
            dec = lz4.frame.decompress(f)
        elif did and did not in ZDICTS: dec = None
        else: dec = unzs_dict(f, did, where) if did else zstd_mod().decompress(f)
    except (MemoryError, ImportError): raise   # PEANUTS (issue #120): not a property of the bytes; scan_file makes the file unreadable this once, which split_reuse.py never keeps
    except Exception as e: why = str(e) or type(e).__name__
    else:
        if dec is None: why = f'the frame needs zstd dictionary {did}, which Pack/ZsDic.pack.zs does not have'
        elif len(dec) == n: return dec
        else: why = f'the size prefix says {n} bytes, the frame holds {len(dec)}'
    if (dec := chained(d)) is not None: return dec   # PEANUTS(upstream-candidate): Big Ant Studios' chunk chains (Tiebreak), tried only where HAL's reading fails, so other games read as before
    print(f'[RED] {where}: a size-prefixed frame that did not open ({why}): the file is read as it is', flush=True)   # a container that stays closed holds its shaders unread
    return d

def chained(d):
    """PEANUTS(upstream-candidate): Big Ant Studios' RomFS files (Tiebreak: Official Game of the ATP and WTA, 42,321 of its 54,867 files): a chain of chunks, each a 4-byte little-endian
    length that counts itself, then a zstd frame of at most 256 KiB decoded, or the chunk's bytes stored as they are (105 files have such chunks); the first chunk is a frame and the chain ends
    exactly at the file's end → the chunks decoded and joined, or None for any other bytes"""
    o, chunks = 0, []
    while o < len(d):
        n = struct.unpack_from('<I', d, o)[0] if o + 8 <= len(d) else 0
        if n < 8 or o + n > len(d) or not chunks and d[o + 4:o + 8] != ZSTD_MAGIC: return None
        chunks.append(d[o + 4:o + n]); o += n
    try: return b''.join(zstd_mod().decompress(c) if c[:4] == ZSTD_MAGIC else c for c in chunks)
    except MemoryError: raise
    except Exception: return None

def ue_pak_footer(d):
    """Whether the blob ends in an Unreal pak footer (uepak.magic_back's places of the magic)"""
    return any(len(d) >= back and d[len(d) - back:len(d) - back + 4] == struct.pack('<I', uepak.PAK_MAGIC) for back in (0x2c, 0xc8, 0xcc, 0xcd))

def bigant_shaders(d, label):
    """PEANUTS(upstream-candidate): Big Ant Studios' shader blob (Tiebreak: one RomFS file, 76.8 MB decoded, 5,729 graphics and 154 compute shaders): control sections and a pool of code areas
    (one after the other, each exactly its control's +0x704 long), paired by the blob's own records {u32 code area offset from the pool's start (its first code area), u32 control section offset
    from the record's second word}. The graphics records are in the order of their control sections; the compute ones are not, so pairing goes by record, never by order or by length (one
    compute length is shared by 30). A record is found by value: an aligned word whose value puts a code header at pool + value, followed by a word that points at a control magic; it is kept
    only when the control's code length fits before the next code area. A control section with more than one such code area is reported and left out"""
    ctls = {m.start() for m in re.finditer(re.escape(CTL_MAGIC), d) if not m.start() & 3}
    codes = [m.start() for m in re.finditer(re.escape(GFX_MAGIC) + b'|' + re.escape(CS_MAGIC), d) if not m.start() & 3]
    if not ctls or not codes: return []
    pool = codes[0]; at = {a - pool: i for i, a in enumerate(codes)}
    words = memoryview(d)[:len(d) // 4 * 4].cast('I')
    if sys.byteorder != 'little': words = [int.from_bytes(d[o:o + 4], 'little') for o in range(0, len(d) // 4 * 4, 4)]
    found = {}
    for i in range(len(words) - 1):
        k = at.get(words[i])
        if k is None: continue
        c = 4 * (i + 1) + words[i + 1]
        if c not in ctls or c + 0x708 > len(d): continue
        a, end = codes[k], codes[k + 1] if k + 1 < len(codes) else len(d)
        if struct.unpack_from('<I', d, c + 0x704)[0] <= end - a: found.setdefault(c, set()).add(a)
    # PEANUTS(upstream-candidate) begin: AO Tennis 2 (SDK 8.3.0): its 153 compute code areas have no code header, so the records above miss them; they sit after the last headered code
    # area, and a record still names each. Only controls left unpaired are looked up, so a blob whose controls all paired (Tiebreak) reads as before
    if missing := ctls - found.keys():
        for i in range(len(words) - 1):
            c = 4 * (i + 1) + words[i + 1]
            if c in missing and c + 0x708 <= len(d) and (a := pool + words[i]) > codes[-1] and a + struct.unpack_from('<I', d, c + 0x704)[0] <= len(d) and sched_word(d[a:a + 8]): found.setdefault(c, set()).add(a)
    # PEANUTS(upstream-candidate) end
    out = []
    for c in sorted(found):
        if len(found[c]) > 1:
            print(f'[RED] {label} control @{c:#x}: {len(found[c])} records give it different code areas: left out', flush=True); continue
        ctl = d[c:c + ctl_len(d[c:c + 0x880])]; a = found[c].pop()
        code = d[a:a + struct.unpack_from('<I', d, c + 0x704)[0]]
        st = glslc_stage(ctl, code); why = check(label, st, ctl, code) if st else 'no stage'
        if why: print(f'[RED] {label} control @{c:#x}: {why}: left out', flush=True)
        else: out.append((f'{label}#BIGANT@{c:#x}', st, ctl, code))
    if out and len(out) != len(ctls): print(f'[RED] {label}: {len(out)} of its {len(ctls)} control sections paired with a code area', flush=True)
    return out

def unity_program(code, where, stage=None):
    """Unity's Switch program code → [(stage, control, code)]; stage = the subprogram's stage from m_ParsedForm, which only the pre-2019.3 layout needs"""
    if len(code) >= 0x14 and code[0x10:0x14] == CTL_MAGIC:   # before 2019.3: 0x10 header + control section + code area, one stage
        if stage is None: red(f'{where}: pre-2019.3 subprogram whose stage is not in m_ParsedForm')
        nctl, ncode = struct.unpack_from('<2i', code, 8); a = 0x10; end = a + nctl + ncode
        ctl, cd = code[a:a + nctl], code[a + nctl:end]
        why = check(where, stage, ctl, cd) if end <= len(code) else 'block out of bounds'
        if why: red(f'{where} {stage}: {why}')
        if end != len(code): red(f'{where}: program code is {len(code):#x} bytes, but control section + code area end at {end:#x}')
        return [(stage, ctl, cd)]
    h = struct.unpack_from('<24i', code, 0); out = []; end = 0x60
    for i, st in enumerate(NV_STAGES):
        off, nctl, ncode = h[6 + i], h[12 + i], h[18 + i]
        if off == -1: continue
        a = 0x60 + off; ctl, cd = code[a:a + nctl], code[a + nctl:a + nctl + ncode]
        why = check(where, st, ctl, cd) if a + nctl + ncode <= len(code) else 'block out of bounds'
        if why: red(f'{where} {st}: {why}')
        out.append((st, ctl, cd)); end = max(end, a + nctl + ncode)
    if end != len(code): red(f'{where}: program code is {len(code):#x} bytes, but the stage blocks end at {end:#x}')
    return out

def unity_stages(o):
    """Shader object → {subprogram index: stage}, from the passes of m_ParsedForm (progVertex / progFragment / ... m_SubPrograms[].m_BlobIndex)"""
    m = {}
    for sub in (o.get('m_ParsedForm') or {}).get('m_SubShaders', []):
        for p in sub.get('m_Passes', []):
            for field, st in (('progVertex', 'vs'), ('progFragment', 'ps'), ('progGeometry', 'gs'), ('progHull', 'hs'), ('progDomain', 'ds')):
                for sp in (p.get(field) or {}).get('m_SubPrograms', []): m.setdefault(sp.get('m_BlobIndex'), st)
    return m

def unity_code_blobs(o):
    """Shader object → the subprogram indices that hold program code, or None when every entry does (before Unity 2022). Unity 2022 also keeps the parameters of each program in the blob
    as entries of their own (m_ParameterBlobIndices of each program), and the player's programs are m_PlayerSubPrograms[tier][].m_BlobIndex (Ace Attorney Investigations Collection, Unity 2022.3).
    Both fields came together: UnityPy's type trees for 2020.3.18 (Engage) and 2021.3 have neither, so older games read every entry as before"""
    progs = [p.get(f) or {} for sub in (o.get('m_ParsedForm') or {}).get('m_SubShaders', []) for p in sub.get('m_Passes', [])
             for f in ('progVertex', 'progFragment', 'progGeometry', 'progHull', 'progDomain')]
    if not any('m_ParameterBlobIndices' in p for p in progs): return None
    return {sp['m_BlobIndex'] for p in progs for tier in p.get('m_PlayerSubPrograms', []) for sp in tier}

def unity_compute(x, base, trees):
    """ComputeShader objects (class 72) of a serialized file → [(where, 'cs', control, code)]: each kernel variant's code is a program code with one stage, compute (Monster Train 2,
    Unity 2022.3: the post-processing stack's 12 compute shaders, its colour grading LUT baker among them, in Data/sharedassets2.assets). Raises NoTree in the first pass, so the file is scanned
    again with the borrowed trees and unityfs.py's layouts; in the second pass a class still without a tree is reported and its kernels left out, as before compute shaders were read.
    Unity 2022.3 lists a kernel's variants in uniqueVariants; Unity 2020.3 keys them by keyword set in variantMap (AI: THE SOMNIUM FILES - nirvanA Initiative's bundles, whose type trees say so).
    Unity 2019.4 has no variant wrapper: each named kernel holds its code directly (Pokemon Brilliant Diamond's GPU skinning)."""
    import unityfs
    out = []; empty = []   # PEANUTS(upstream-candidate): empty = the kernel variants without code (below)
    try:
        for cid, pid, o in unityfs.serialized_objects(x, COMMON, {unityfs.CLASS_COMPUTE_SHADER}, trees):
            for v in o['variants']:
                for k in v['kernels']:
                    variants = k['uniqueVariants'] if 'uniqueVariants' in k else [p['second'] for p in k['variantMap']] if 'variantMap' in k else [k]
                    for i, u in enumerate(variants):
                        where = f'{base}#{o["m_Name"]}#{k["name"]}.{i}'
                        # PEANUTS(upstream-candidate): a kernel variant with 0 bytes of code is no program (My Time at Sandrock's `shader` bundle: SkyboxCompute's
                        # CubemapFilteringSecondPassCS). unity_program raised on it, and the whole file went as unreadable, its 152 Shader objects with it
                        if not u['code']: empty.append(where); continue
                        # PEANUTS(upstream-candidate): a DirectX program (Unity 5.5, Ben 10: EyeHistogram also carries its D3D11 variant) is another platform's, never NVN's.
                        # unity_program raised on it, and the whole file went as unreadable, its Shader objects with it
                        if bytes(u['code'][:4]) == b'DXBC': continue
                        out.extend((where, st, ctl, cd) for st, ctl, cd in unity_program(u['code'], where, 'cs'))
        if empty: print(f'unity compute: {len(empty)} kernel variant(s) without code left out (first: {empty[0]})', flush=True)   # PEANUTS(upstream-candidate): counted, not silent
    except unityfs.NoTree as e:
        if not TREES: raise
        print(f'[RED] {base}: ComputeShader objects that no bundle lends a type tree to and unityfs.py has no layout for, their kernels are left out ({e})', flush=True)
        return []
    # The NSP script may derive shader-only tables when a new reader adds compute kernels to a registered build.
    # Emit the actual reader's key/source evidence; guessing from asset names could admit unrelated table changes.
    for where, _, ctl, code in out:
        print('unity compute source: ' + json.dumps([skey(ctl, code), where]), flush=True)
    return out

def unity_pass_pairs(o, programs):
    """Legacy one-stage programs → vertex / pixel-input-cover pairs within each parsed pass and platform.
    Unity selects the stages separately; their blob indices differ even with the same keywords (Obra Dinn's OneBit/Rope: vertex 0, pixel 8).
    Cover every pixel input of the pass, including variants with stage-specific keywords and stripped-variant fallbacks, without assuming equal keyword lists
    or forming the full Cartesian product. These supplemental pairs feed output padding through pso_pairs.tsv, leaving existing evidence-pair tables unchanged."""
    pairs = set()
    for sub in (o.get('m_ParsedForm') or {}).get('m_SubShaders', []):
        for p in sub.get('m_Passes', []):
            for plat in {plat for plat, _ in programs}:
                stages = {}
                for field, stage in (('progVertex', 'vs'), ('progFragment', 'ps')):
                    stages[stage] = {}
                    for sp in (p.get(field) or {}).get('m_SubPrograms', []):
                        program = programs.get((plat, sp.get('m_BlobIndex')))
                        if program and program[0] == stage:
                            _, ctl, code = program
                            stages[stage][skey(ctl, code)] = code
                cover = pixel_input_cover(stages['ps'])
                pairs.update((v, f) for v in stages['vs'] for f in cover)
    return pairs

def _unity_shaders_iter(sers, label, out, trees):
    import unityfs
    if COMMON is None: red(f'{label}: a Unity asset, but main has no Unity common string table')
    pairs = set(); empty = []   # PEANUTS(upstream-candidate): empty = the subprograms without code (below)
    for node, x in sers:
        if not unityfs.is_serialized(x): continue
        for cid, pid, o in unityfs.serialized_objects(x, COMMON, {unityfs.CLASS_SHADER}, trees):
            name = o['m_ParsedForm']['m_Name'] if 'm_ParsedForm' in o else o.get('m_Name', '?')
            stages = unity_stages(o)
            legacy = {}
            for plat, k, sp in unityfs.shader_programs(o, unity_code_blobs(o)):
                where = f'{label}{":" + node if node else ""}#{name}#var{plat}.{k}'
                # PEANUTS(upstream-candidate): a blob entry of 0 bytes, or one whose program code is 0 bytes, is no program: left out and counted, as unity_compute
                # does for a kernel without code. Reading it raised, and the whole file went as unreadable. None was met in a game's files yet
                code = unityfs.subprogram(sp)[4] if sp else b''
                if not code: empty.append(where); continue
                programs = unity_program(code, where, stages.get(k))
                out.extend((where, st, ctl, cd) for st, ctl, cd in programs)
                if len(code) >= 0x14 and code[0x10:0x14] == CTL_MAGIC: legacy[plat, k] = programs[0]
            pairs |= unity_pass_pairs(o, legacy)
        out.extend(unity_compute(x, f'{label}{":" + node if node else ""}', trees))
        out.extend(unity_text_glslc(x, f'{label}{":" + node if node else ""}'))
    if empty: print(f'unity shaders: {len(empty)} subprogram(s) without code left out (first: {empty[0]})', flush=True)   # PEANUTS(upstream-candidate): counted, not silent
    return pairs

def unity_shaders(d, label, out, trees):
    """Shaders and compute shaders in a UnityFS bundle or serialized file → out and legacy pass pairs; raises NoTree when no type tree is available"""
    import unityfs
    sers = unityfs.iter_bundle_files(io.BytesIO(d), only_serialized=True) if d[:8] == b'UnityFS\0' else [('', d)]
    return _unity_shaders_iter(sers, label, out, trees)

def unity_text_glslc(x, base):
    """Whole GLSLC outputs that a game keeps in a TextAsset of a serialized file → [(where, stage, control, code)]. FINAL FANTASY CRYSTAL CHRONICLES Remastered Edition (Unity 2018.4.2f1)
    draws its maps and effects with programs of its own, outside Unity's Shader objects: the TextAsset shader.switch.vfxsb in Data/resources.assets (11 MB, header word 0x20160817) holds
    1,160 GLSLC outputs of a vertex and a pixel stage each (1,207 distinct keys), which the game hands to NVN itself; without them its ground tiles and effects were not drawn.
    The bytes are only decoded when the file holds the GLSLC magic, and glslc_shaders keeps only outputs that pass its checks, so files without such TextAssets give what they gave before"""
    import unityfs
    if b'\x91\x68\x86\x19' not in x: return []
    out = []
    for pid, name, b in unityfs.text_assets(x, COMMON):
        if b'\x91\x68\x86\x19' in b: out += glslc_shaders(b, f'{base}#{name}', need=False)
    return out

# PEANUTS(upstream-candidate): Level-5 NNDXDHSC v1 objects (Inazuma Eleven: Victory Road, GitHub PR #243)
def nndx_shader(d, label):
    """Level-5 NNDXDHSC v1: binding tables, a single stage's code and control sections, then metadata."""
    version, tag = field(d, '<II', 8, label)
    st = {1: 'vs', 2: 'ps', 3: 'gs', 6: 'cs'}.get(tag)
    if version != 1 or not st: red(f'{label}: unknown NNDXDHSC version {version} or stage {tag}')
    co, cn, so, sn = field(d, '<4I', 0x48, label)
    if co < 0x80 or cn == 0 or co + cn > so: red(f'{label}: invalid NNDXDHSC code range')
    code, ctl = span(d, co, cn, label), span(d, so, sn, label)
    why = check(label, st, ctl, code)
    if why: red(f'{label}: {why}')
    if st != 'cs' and sph_stage(code) != st: red(f'{label}: NNDXDHSC stage differs from the graphics header')
    return (f'{label}#NNDX', st, ctl, code)

NEST = 16   # archives in archives scan_blob opens (SARC, PlatinumGames' DAT): real files nest a few. A damaged or crafted one could nest one per header's length, or have every
            # member point at the same inner archive, its work doubling with each level. Two budgets of NEST times the file bound the work: left[0], the members a file's archives open,
            # each counted by what it takes up in its archive, and left[1], what its Yaz0 members expand to. Counting a Yaz0 member by what it expands to in the first budget paid twice
            # for the same bytes, once for the member and once for its members (GitHub issue #640: Mario Kart 8 Deluxe's UI/<lang>/race.sarc, 204 KB, holds one layout archive
            # that expands 9 times, which then added up to 18 times the file)
def scan_blob(d, label, out, depth=0, left=None):
    if depth > NEST: red(f'{label}: archives nested more than {NEST} deep')
    had = len(out)   # the shaders found before this blob: bigant_shaders reads it only when no reader below found one in it (the standalone SLCT scan included)
    if d[:8] == b'NNDXDHSC': out.append(nndx_shader(d, label)); return   # PEANUTS(upstream-candidate): a Level-5 single-stage object
    if d[:4] == b'SHN!': out.extend(shn_shaders(d, label)); return
    if d[:8] == SUMO_MUX:
        members = list(sumo_members(d, label))
        if left is None: left = [NEST * sum(len(member) for _, member in members)] * 2   # as with Yaz0, count decoded bytes, not compressed bytes
        for nm, member in members: scan_blob(member, label + nm, out, depth + 1, left)
        return
    if d[:4] in (b'HCPS', b'xbc1', b'DRSM') or d[:8] == b'cmp\0zlib':
        monolith_shaders(d, label, out)
        return
    if d[:8] in PACX4_ROOTS:   # LZ4 chunks: as with Yaz0, the budget counts decoded bytes
        parts = pacx4_parts(d, label)
        if left is None: left = [NEST * max(len(d), sum(len(p) for _, p in parts))] * 2
        for nm, p in parts: scan_blob(p, f'{label}/{nm}', out, depth + 1, left)
        return
    for m in re.finditer(b'SLCT\x03\x10\0\0', d): out.extend(slct_shaders(d, m.start(), label))
    stored = len(d)   # what the member takes up in its archive
    if d[:4] == b'Yaz0':
        if left is not None:   # charged by its header before it is decoded
            left[1] -= int.from_bytes(d[4:8], 'big')
            if left[1] < 0: red(f'{label}: the Yaz0 archive members expand to more than {NEST} times the file')
        d = yaz0(d, label)
    if left is None: left = [NEST * len(d)] * 2   # the file itself: what its archives' members may add up to, and what their Yaz0 may expand to
    else:
        left[0] -= stored
        if left[0] < 0: red(f'{label}: the archive members add up to more than {NEST} times the file (members that overlap)')
    if d[:4] == b'SARC':
        for nm, m in sarc_members(d, label): scan_blob(m, f'{label}/{nm}', out, depth + 1, left)
        return
    if d[:4] == b'NARC':   # Camelot's containers (cra.py): each member packed by its first byte, so its size says nothing about the budget above
        import cra
        for i, m in enumerate(cra.narc_members(d, label)): scan_blob(cra.undo(m), f'{label}/{i}', out, depth + 1)
        return
    if d[:4] == b'BAHS': out.extend(bahs_shaders(d, label)); return
    if d[:4] == b'NDSR': out.extend(ndsr_shaders(d, label)); return
    if d[:4] == b'NDVE': out.extend(ndve_shaders(d, label)); return
    if shaders := sead_prim_shaders(d, label): out.extend(shaders); return
    if d[:len(TFXO)] == TFXO: out.extend(tfxo_shaders(d, label)); return
    if d[:4] == b'MSHD': out.extend(mshd_shaders(d, label)); return
    if d[:4] == PGDAT and len(d) >= 0x1c and (mem := pgdat_members(d, label)) is not None:   # PlatinumGames
        for nm, m in mem: scan_blob(m, f'{label}/{nm}', out, depth + 1, left)
        return
    if d[:4] in PG_STAGES and len(d) >= 0x18 and d[(o := struct.unpack_from('<I', d, 0xc)[0]):o + 4] == CTL_MAGIC: out.extend(pg_shader(d, label)); return
    if shaders := pg_sized_shader(d, label): out.extend(shaders); return
    if (shaders := viper_shader(d, label)) is not None: out.extend(shaders); return   # Star Fox's shader binaries
    if d[:4] == b'VIPR':   # Star Fox's resource containers: two of them wrap the engine's NDSR upscaler networks (ounce-nvn2-upper_left_ndsr.bin), 40 shaders each, as a file inside
        for m in re.finditer(b'NDSR', d):
            if m.start() + 0x20 <= len(d) and d[m.start() + 4:m.start() + 6] == b'\x00\x01': out.extend(ndsr_shaders(d[m.start():], f'{label}#NDSR@{m.start():#x}'))
        return
    for m in re.finditer(b'BNSH\0\0\0\0', d):
        if m.start() + 0x20 > len(d): continue   # too near the end for a BNSH header
        size = struct.unpack_from('<I', d, m.start() + 0x1c)[0]
        if m.start() + size <= len(d) and d[m.start() + 0x60:m.start() + 0x64] == b'grsc': out.extend(bnsh_shaders(d, m.start(), label))
    if MGFX in d: out.extend(mgfx_shaders(d, label))
    if NEEDLE in d: out.extend(needle_shaders(d, label))
    if SUMO_NX in d or NVNSH in d: out.extend(sumo_shaders(d, label))
    # PEANUTS(upstream-candidate): Big Ant Studios' shader blob (Tiebreak), read only where no other reader found a shader and the blob holds no BNSH file or GLSLC output, so other games' tables stay as they were.
    # Never in main, which has its own readers after this one (raw_shaders, glslc_shaders): in Xenoblade Chronicles: Definitive Edition's main it paired one more control section
    # beside the six of its SLCT, the split's table then differed from the profile's and every phone build stopped (#1381)
    # Never an Unreal pak: its shaders are read from the pak itself (uepak.py), and in Biomutant's update pak this reader paired one of 4,355 control sections and the split stopped
    if len(out) == had and not label.startswith('main') and not ue_pak_footer(d) and CTL_MAGIC in d and b'BNSH\0\0\0\0' not in d and b'\x91\x68\x86\x19' not in d: out.extend(bigant_shaders(d, label))

def group(label):
    """source group (second half of the package file name)"""
    if label.startswith('main'): return 'main'
    for k, g in GROUPS:   # the profile's shader_groups, first match wins
        if k in label: return g
    return 'other'

def ps_inputs(code):
    """Generic attributes a pixel shader reads: SPH words 6–13 are the input map, 8 bits for each of the 32 attributes (Ryujinx ShaderHeader.ImapTypes), non-zero = read; the translated MSL inputs are exactly user(locn<attribute>)"""
    return {i for i in range(32) if struct.unpack_from('<I', code, 0x30 + 4 * (6 + (i >> 2)))[0] >> ((i & 3) * 8) & 0xff}

def pixel_input_cover(shaders):
    """{pixel key: code} → a deterministic greedy cover of their generic inputs; ties take the smaller key."""
    ins = {k: ps_inputs(code) for k, code in shaders.items()}
    left, cover = set().union(*ins.values()) if ins else set(), []
    while left:
        k = min(ins, key=lambda k: (-len(ins[k] & left), k)); cover.append(k); left -= ins[k]
    return cover

# PEANUTS: Diablo III records contain one stage each; Big Ant's blob pairs its vertex and pixel shaders only per draw (AO Tennis 2: 178 vertex, 1,815 pixel, no pair table).
SINGLE_STAGE = ('#GLSLC@', '#VIPER', '#UE', '#MTSPK@', '#MGFX@', '#NLG', '#PGSO', '#NNDX', '#RAW@', '#TFXO@', '#NEEDLE@', '#SNOWDROP@', '#PHYRE@', '#SUMO@', '#NVNSH@', '#D3@', '#BIGANT@') + shader_readers.SINGLE_STAGE   # sources whose every shader is a program of one stage: GLSLC outputs, Unreal's shader records, MT Framework's shader package (BNSH variations, Unity programs, MSHD and SDF pair theirs);
# Unreal Engine 3's shader caches (ue3_shaders, '#UE3@'); MonoGame's effects, whose passes may name no vertex shader and keep the one bound (Celeste: 10 of its 13 effects draw through SpriteBatch's vertex shader, which is in main); Next Level Games'
# archives (Luigi's Mansion 3 makes 5,317 programs of one stage each at boot); PlatinumGames' shader objects (Bayonetta 3: one stage each, pg_shader); control sections loose in main
# (Advance Wars 1+2: Re-Boot Camp's Bink shaders, raw_shaders), which no file pairs; YEBIS's effect file (tfxo_shaders); and Sumo's Ninty_NX descriptors and NVNsh records, one stage
# each (Team Sonic Racing: 2,116 vertex and 2,399 pixel programs, sumo_shaders); and the tags shader_readers.py's readers declare (SINGLE_STAGE)
def separable_pairs(keys):
    """Single-stage programs (13 Sentinels: each GLSLC output becomes a program with one stage, and BindProgram's stage bits combine vertex and pixel programs per draw; Unreal combines its shaders per draw
    from the pipeline state) have their real pairs only at draw time. vs_pad uses only the union of the locations the paired pixel shaders read, so every single-stage vertex shader is paired with
    a "cover": the fewest pixel shaders whose read locations together equal those of all pixel shaders (greedy, ties go to the smaller key); padded that way, a vertex shader links with any pixel shader.
    All pairs would be 376 × 375 rows; the cover needs a few rows × 376. No single-stage vertex shader, no cover"""
    single = [v for v in keys if keys[v][1] == 'vs' and any(s in keys[v][0] for s in SINGLE_STAGE) and '#var' not in keys[v][0]]   # '#var': a GLSLC output of several stages (glslc_program)
    if not single: return set(), []
    cover = pixel_input_cover({k: v[3] for k, v in keys.items() if v[1] == 'ps'})
    return {(v, p) for v in single for p in cover}, cover

SMASH_ARC = struct.pack('<Q', 0xABCDEF9876543210)   # smash_arc.MAGIC (scan_file reads only the first bytes, without importing the reader)
BND2 = b'bnd2'
DRP = struct.pack('<I', 0x7F0E5359)   # drp.MAGIC, Crc32("DRPF") (scan_file reads only the first bytes, without importing the reader)   PEANUTS(upstream-candidate)

def bnd2_resources(d, label):
    """The resources of a Criterion Bundle 2 ('bnd2', Burnout Paradise's format; version 3 in Need for Speed: Hot Pursuit Remastered): → [(resource ID, type, block, data)].
    Header: +0x04 version, +0x08 platform, +0x10 entry count, +0x14 entry table offset, +0x18 four block data offsets (u32), +0x28 flags (bit 0: resources zlib-compressed).
    An entry is 0x50 bytes: +0x00 resource ID u64, +0x08 import hash u64, +0x10 four uncompressed sizes, +0x20 four sizes on disk (each with the alignment in the top
    nibble), +0x30 four offsets (from that block's data offset), +0x40 import offset, +0x44 type ID, +0x48 import count u16, flags u8, stream index u8.
    A resource has up to four blocks (0: main memory, 1: graphics memory). Hot Pursuit Remastered's SHADERS.BNDL keeps one whole GLSLC output in block 1 of each type 0x8 resource (2,112)"""
    ver, _, _, cnt, eoff, *datoff, flags = field(d, '<10I', 4, f'{label}: bnd2 header')
    table_end = eoff + cnt * 0x50
    if ver not in (2, 3) or eoff < 0x30 or table_end > len(d): red(f'{label}: bnd2 version {ver} with {cnt} entries at {eoff:#x} is not a layout this reader knows')
    out = []
    for i in range(cnt):
        e = eoff + i * 0x50
        rid, = struct.unpack_from('<Q', d, e); typ, = struct.unpack_from('<I', d, e + 0x44)
        unpacked = struct.unpack_from('<4I', d, e + 0x10)
        sizes = struct.unpack_from('<4I', d, e + 0x20); offs = struct.unpack_from('<4I', d, e + 0x30)
        for k in range(4):
            n = sizes[k] & 0x0FFFFFFF; expected = unpacked[k] & 0x0FFFFFFF
            where = f'{label}: bnd2 resource {rid:016x} block {k}'
            if not n:
                if expected: red(f'{where}: declares {expected} bytes and has none stored')
                continue
            start = datoff[k] + offs[k]
            if start < table_end: red(f'{where}: its data at {start:#x} starts inside the resource table')
            raw = span(d, start, n, where)
            if flags & 1:
                dec = zlib.decompressobj()
                try: raw = dec.decompress(raw, expected + 1)
                except zlib.error as e: red(f'{where}: damaged zlib stream ({e})')
                if not dec.eof or len(raw) != expected: red(f'{where}: incomplete zlib stream or decompressed size differs from declared size {expected}')
            elif len(raw) != expected: red(f'{where}: stored size differs from declared size {expected}')
            out.append((rid, typ, k, raw))
    return out

def bnd2_shaders(d, label):
    """GLSLC outputs in the resources of a Criterion Bundle 2 (bnd2_resources), each resource block scanned with glslc_shaders. Bundles without shaders (tracks, vehicles, UI) cost one
    inflate of each resource; the outputs' magic decides, not the resource type, whose numbering is per game"""
    found = []
    for rid, typ, k, r in bnd2_resources(d, label):
        if b'\x91\x68\x86\x19' in r: found += glslc_shaders(r, f'{label}/{rid:016x}.{typ:x}.{k}', need=False)
    return found

HEAPS_CACHE = 'shaders.cache.nx'

def heaps_pak_files(f):
    """The files of a Heaps PAK archive, open at +0 → [(path, offset in the archive, size)], or None when it is not one (other engines' .pak files share the magic's first bytes).
    'PAK', a version byte, i32 header size (it counts these bytes, and the file data starts there), i32 data size; version 1 then holds a 64-character hash. The root entry follows, then 'DATA'.
    An entry: u8 name length, name, u8 flags; a folder (bit 0) has i32 child count and its children, a file has its position in the data (f64 with bit 1, else i32), i32 size, i32 checksum"""
    head = f.read(12)
    if len(head) < 12 or head[:3] != b'PAK' or head[3] > 1: return None
    size, dsize = struct.unpack_from('<ii', head, 4)
    if not 12 < size <= 1 << 28 or dsize < 0: return None
    h = f.read(size - 12); out = []
    def entry(p, path):
        n = h[p]; name = h[p + 1:p + 1 + n].decode('utf-8'); fl = h[p + 1 + n]; p += n + 2
        path = f'{path}/{name}' if name else path
        if fl & 1:
            cnt, = struct.unpack_from('<i', h, p); p += 4
            for _ in range(cnt): p = entry(p, path)
            return p
        pos = struct.unpack_from('<d', h, p)[0] if fl & 2 else struct.unpack_from('<i', h, p)[0]; p += 8 if fl & 2 else 4
        n, _ = struct.unpack_from('<iI', h, p)
        out.append((path, size + int(pos), n))
        return p + 8
    try: end = entry(64 if head[3] else 0, '')
    except (IndexError, struct.error, UnicodeDecodeError, RecursionError): return None
    return out if h[end:end + 4] == b'DATA' else None

def heaps_shaders(d, label):
    """Heaps' hxsl.CacheFile for the Switch (Dead Cells' shaders.cache.nx): a table of programs, then each stage's GLSL; a GLSL that was compiled ends with a comment holding the base64 of its
    GLSLC output, //BIN=<base64>#. Dead Cells: 1,222 of its 1,271 sources have one, the others are vertex shaders the outputs already hold, since an output is the whole program"""
    found = []
    for m in re.finditer(rb'//BIN=([A-Za-z0-9+/]+={0,2})#', d):
        found += glslc_shaders(base64.b64decode(m[1]), f'{label}@{m.start():#x}', need=False)
    if not found: red(f'{label}: no GLSLC output in //BIN= comments')
    return found

# PEANUTS(upstream-candidate): Alchemy's igArchive (iga_entries, iga_member, iga_shaders), first met on Crash Team Racing Nitro-Fueled
IGA = b'IGA\x1a'
IGA_BLOCK = 0x8000

def iga_entries(f):
    """The files of an Alchemy igArchive version 13 (Vicarious Visions, Crash Team Racing Nitro-Fueled: 401 .pak files, 9.6 GB), open at +0 → (sector size, [(name, offset, length, blocks)]).
    Header: 'IGA\x1a', u32 version, u32 table size, u32 file count, u32 sector size (0x800), two hash search words, u32 counts of the large, medium and small block tables,
    u64 name table offset, u32 name table size, u32 flags. Then a u32 hash per file, a 16-byte record per file {u32 offset, u32 ordinal, u32 length, u32 mode}, the large (u32),
    medium (u16) and small (u8) block tables, and at the name table offset a u32 offset per file to its two names (the build path, then the path in the archive).
    mode 0xFFFFFFFF: the file is stored as it is (blocks None). Else its top 4 bits name the compression (2 = LZMA, the only one this game has) and the rest is the index of the
    file's first entry in a block table: the small one for a file of at most 0x7F sectors, the medium one up to 0x7FFF sectors, else the large one (none in this game: read by the
    same rule, not checked on a file). A file has one entry per 0x8000 bytes: the top bit says the block is compressed, the other bits are its sector from the file's offset.
    Checked on all 74,311 files of the game's 401 archives: every block decodes to its length"""
    h = f.read(0x38)
    if len(h) < 0x38 or h[:4] != IGA: return None
    ver, _, nf, sector, _, _, nl, nm, ns = struct.unpack_from('<9I', h, 4)
    noff, nsz = struct.unpack_from('<QI', h, 0x28)
    if ver not in (12, 13): red(f'igArchive version {ver}: only 12 and 13 are known')   # PEANUTS(upstream-candidate): Crash N. Sane Trilogy uses igArchive v12
    if not sector or nf > 1 << 24 or max(nl, nm, ns) > 1 << 26 or nsz > 1 << 28: red('igArchive: a header count out of range')
    base = 0x38 + 4 * nf; tl = base + 16 * nf; tm = tl + 4 * nl; ts = tm + 2 * nm
    f.seek(0); t = f.read(ts + ns); f.seek(noff); names = f.read(nsz)
    if len(t) < ts + ns or len(names) < 4 * nf: red('igArchive: its tables end past the file')
    tabs = ((ts, 1, ns), (tm, 2, nm), (tl, 4, nl)); out = []
    for i in range(nf):
        off, _, length, mode = struct.unpack_from('<4I', t, base + 16 * i)
        a = struct.unpack_from('<I', names, 4 * i)[0]; a = names.find(b'\0', a) + 1; b = names.find(b'\0', a)
        if a <= 0 or b < 0: red(f'igArchive: file {i} has no name')
        name = names[a:b].decode('utf-8', 'replace')
        if mode == 0xFFFFFFFF: out.append((name, off, length, None)); continue
        if mode >> 28 != 2: red(f'igArchive: {name}: compression {mode >> 28} is not known (2, LZMA, is)')
        n = -(-length // IGA_BLOCK); at, w, cnt = tabs[0 if length <= 0x7f * sector else 1 if length <= 0x7fff * sector else 2]
        first = mode & 0xfffffff
        if first + n > cnt: red(f'igArchive: {name}: its blocks end past the block table')
        vals = struct.unpack_from('<' + ' BH I'[w] * n, t, at + w * first); top = 1 << 8 * w - 1
        out.append((name, off, length, tuple((v & top - 1, bool(v & top)) for v in vals)))
    return sector, out

def iga_member(f, sector, off, length, blocks):
    """A file of an igArchive (iga_entries), decoded. A compressed block: u32 stored length, the 5 LZMA property bytes, then the raw LZMA stream of at most 0x8000 bytes"""
    if blocks is None: f.seek(off); return f.read(length)
    import lzma
    out = bytearray()
    for sec, packed in blocks:
        want = min(IGA_BLOCK, length - len(out)); f.seek(off + sec * sector)
        if not packed: out += f.read(want); continue
        h = f.read(9)
        if len(h) < 9: red('igArchive: a block ends past the file')
        n, = struct.unpack_from('<I', h); pr = h[4]
        if pr >= 9 * 5 * 5: red('igArchive: a block with LZMA properties out of range')
        flt = dict(id=lzma.FILTER_LZMA1, dict_size=max(struct.unpack_from('<I', h, 5)[0], 4096), lc=pr % 9, lp=pr // 9 % 5, pb=pr // 45)
        try: d = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[flt]).decompress(f.read(n), max_length=want)
        except lzma.LZMAError as e: red(f'igArchive: a block does not decode ({e})')
        if len(d) != want: red(f'igArchive: a block decodes to {len(d)} bytes, not {want}')
        out += d
    if len(out) != length: red(f'igArchive: {len(out)} bytes read of a file of {length}')
    return bytes(out)

def iga_shaders(path, rel, found):
    """Whole GLSLC outputs in the files of an igArchive (Crash Team Racing Nitro-Fueled: 2,582 in the 86 shader .igz files of archives/shaders_nx.pak, one stage each; its other
    400 archives hold none). Every file is decoded and looked at, by no name"""
    with open(path, 'rb') as f:
        sector, ents = iga_entries(f)
        for name, off, length, blocks in ents:
            d = iga_member(f, sector, off, length, blocks)
            if b'\x91\x68\x86\x19' in d: found += glslc_shaders(d, f'/{rel}/{name}', need=False)

# PEANUTS(upstream-candidate): PH3's archive layout: https://github.com/ph3at/p3a-format/blob/master/p3a.h
def p3a_shaders(path, rel, out):
    """Read the member index even in non-shader P3As: an update can put an NVN member in z_patch.p3a.
    Seek to just those members, never materialize the model, image or audio archives."""
    total = os.path.getsize(path)
    with open(path, 'rb') as f:
        header = f.read(0x30)
        flags, version, count = field(header, '<IIQ', 8, rel)
        if version != 1200 or flags & ~1: red(f'{rel}: unsupported P3A version {version}, flags {flags:#x}')
        extra, stride = field(header, '<II', 0x28, rel)
        start = 0x20 + extra
        end = start + count * stride
        if extra < 16 or stride < 0x130 or end > total or count * stride > 128 << 20:
            red(f'{rel}: invalid P3A file index')
        f.seek(start); table = f.read(count * stride)
        if len(table) != count * stride: red(f'{rel}: truncated P3A file index')
        dictionary = None
        if flags & 1:
            magic, length = field(f.read(16), '<8sQ', 0, rel)
            if magic != b'P3ADICT\0' or length > min(total - end - 16, 16 << 20):
                red(f'{rel}: invalid P3A zstd dictionary')
            dictionary = zstd_mod().ZstdDict(f.read(length))
            end += 16 + length
        for pos in range(0, len(table), stride):
            name = table[pos:pos + 256].split(b'\0', 1)[0]
            if not name.lower().endswith(b'.nvn'): continue
            label = f'/{rel}/{name.decode("utf-8")}'
            codec, stored, size, off = struct.unpack_from('<4Q', table, pos + 256)
            if off < end or stored > total - off or max(stored, size) > 64 << 20:
                red(f'{label}: invalid P3A shader extent')
            f.seek(off); data = f.read(stored)
            if len(data) != stored: red(f'{label}: truncated P3A member')
            if codec == 1:
                import lz4.block
                data = lz4.block.decompress(data, uncompressed_size=size)
            elif codec in (2, 3):
                if codec == 3 and dictionary is None: red(f'{label}: missing P3A zstd dictionary')
                dec = zstd_mod().ZstdDecompressor(zstd_dict=dictionary if codec == 3 else None)
                data = dec.decompress(data, size + 1)
                if not dec.eof or dec.unused_data: red(f'{label}: invalid P3A zstd frame')
            elif codec != 0: red(f'{label}: unsupported P3A compression {codec}')
            if len(data) != size: red(f'{label}: incorrect P3A member size')
            # A named shader that fails the GLSLC layout checks is an unreadable file, not zero shaders.
            out.extend(glslc_shaders(data, label))

# PEANUTS begin: EA BIG4 archives (eabig.py): FIFA 18's shaders are NXSHADER effects (.fxo, an 'NXSHADER' header and a whole GLSLC output) in a BIG4 archive that is
# chunk-compressed and EASF-encrypted inside datax.big. Only members named .big or .fxo are read: the other 99% of the 13 GB (models, textures, sound) hold no shaders, and the
# archive's table names them, so the scan reads the table and those members only. An EASF member's key comes from main's code (eabig.key_for); main's paths reach the pool's
# workers through DM_SPLIT_MAINS, which main() sets. An EASF member with a key name main has no key for is left out without a red line: the game keys those from its database
EA_MEMBERS = ('.big', '.fxo')
_EA_IMG = []

def ea_main_image():
    if not _EA_IMG:
        for p in filter(None, os.environ.get('DM_SPLIT_MAINS', '').split('\n')):
            _EA_IMG.append(nso_image(p)); break
        if not _EA_IMG: red('an EASF file needs main for its key, and DM_SPLIT_MAINS names none')
    return _EA_IMG[0]

def ea_blob(d, label, found, depth=0):
    import eabig
    if depth > NEST: red(f'{label}: archives nested more than {NEST} deep')
    if d[:4] == eabig.EASF:
        if (k := eabig.key_for(ea_main_image, d)) is None: return
        d = eabig.easf_decrypt(k, d)
    if d[:8] in eabig.CHUNK:
        if d[:8] not in (b'chunkzip', b'chunzstd'): return   # EA's other codecs: no shader container has been seen in one
        d = eabig.unchunk(d, label)
    if d[:4] == eabig.BIG4:
        for nm, off, n in eabig.big4_entries(d[:eabig.big4_header_len(d[:16], len(d))], len(d)):
            if nm.lower().endswith(EA_MEMBERS): ea_blob(d[off:off + n], f'{label}/{nm}', found, depth + 1)
        return
    if d[:8] == b'NXSHADER': found += glslc_shaders(d, label, need=False, wide=True)

def ea_big4_table(path):
    """The entries of a RomFS file that really is an EA BIG4 archive (magic, header length within the file and MAX_HEADER, entry table inside the header, every entry inside the file), else None:
    another game's file that begins with BIG4 goes on to the other readers"""
    import eabig
    try:
        size = os.path.getsize(path)
        with open(path, 'rb') as f:
            hl = eabig.big4_header_len(f.read(16), size); f.seek(0)
            return eabig.big4_entries(f.read(hl), size)
    except (eabig.Error, OSError): return None

def ea_big_shaders(path, rel, found, entries):
    """The shaders of a BIG4 archive in the RomFS: each member named .big or .fxo of its table (ea_big4_table, ea_blob)"""
    with open(path, 'rb') as f:
        for nm, off, n in entries:
            if nm.lower().endswith(EA_MEMBERS):
                f.seek(off); ea_blob(f.read(n), f'/{rel}/{nm}', found, 1)
# PEANUTS end

# PEANUTS begin: Yacht Club Games' YCD containers (ycd.py): Mina the Hollower keeps its 114 shaders as members of shaders.pak.yc, each {u32 control length, u32 code length,
# control section, code area} with no BNSH or GLSLC wrapper, and names its programs (vertex variant, pixel variant) in the shaders/shader.db member of the same archive.
# A .pak.yc is read by its member table: shader members are taken whole (checked like any section, the stage from the SPH and from the name), shader.db gives the pairs, and
# every other member is scanned as a loose file would be. A file that starts with YCD but is no member table (the engine's sound banks and controller maps) goes on to the other readers
YCD_STAGE = {'.vert.bin': 'vs', '.frag.bin': 'ps', '.comp.bin': 'cs', '.geom.bin': 'gs', '.tesc.bin': 'hs', '.tese.bin': 'ds'}

def ycd_pak_table(path):
    """The members of a RomFS file that really is a YCD member table (ycd.pak_entries), else None"""
    import ycd
    try:
        size = os.path.getsize(path)
        with open(path, 'rb') as f:
            _, end = ycd.header(f.read(0x48), size); f.seek(0)
            return ycd.pak_entries(f.read(end), size)
    except (ycd.Error, OSError, struct.error, IndexError): return None

def ycd_shaders(path, rel, found, entries):
    """The shaders of a .pak.yc (ycd_pak_table) → the (vertex key, pixel key) pairs its shader.db names"""
    import ycd
    keys, progs = {}, []
    with open(path, 'rb') as f:
        for nm, off, n in entries:
            f.seek(off); m = f.read(n); label = f'/{rel}#YCD/{nm}'
            want = next((st for ext, st in YCD_STAGE.items() if nm.endswith(ext)), None)
            sec = ycd.shader_member(m) if want else None
            if sec:
                ctl, code = sec; st = glslc_stage(ctl, code)
                why = 'not an NVN shader' if st is None else f'the SPH stage {st} does not match the name' if st != want else check(label, st, ctl, code)
                if why: print(f'[RED] {label}: {why}; left out', flush=True); continue
                found.append((label, st, ctl, code)); keys[nm] = skey(ctl, code)
            elif nm.endswith('/shader.db'):
                try: progs += [(p, posixpath.dirname(nm), v, ps) for p, v, ps in ycd.db_programs(m)]
                except ycd.Error as e: print(f'[RED] {label}: {e}; its programs give no pairs', flush=True)
            else: scan_blob(m, label, found)   # every other member, as a loose file is scanned
    pairs = set()
    for p, d, v, ps in progs:
        vk, pk = keys.get(f'{d}/{v}.vert.bin'), keys.get(f'{d}/{ps}.frag.bin')
        if vk and pk: pairs.add((vk, pk))
    lone = {k for nm, k in keys.items() if nm.endswith('.vert.bin')} - {v for v, _ in pairs}
    if lone: print(f'[RED] /{rel}: {len(lone)} vertex shader(s) in no shader.db program, unpaired', flush=True)
    return pairs
# PEANUTS end

# PEANUTS begin: Blobfish's .hvp archives (hvp.py), Godot 3.6.1: Brotato compiles its 12 custom materials offline into SERZ shader packages, zoe/nx/<name>.zfx in boot.hvp
# (one LZO1X stream each), and hands their sections to nvnProgramSetShadersExt at run time; none of it is in main, so before this reader 7 of the vertex shaders the game draws with
# were missing and up to a fifth of the draws in a wave were skipped. A package holds its variants' stages as records {u32 code length, u32 control length, code area, control section},
# every vertex shader first, then every pixel shader in the same order (custom_flash_shader_instancing.zfx: 8 and 8), and a keyword tree after them picks the variant;
# variant i is (vertex i, pixel i), labelled <package>#ZFX#var<i> so that var_pairs pairs them. Every other member is scanned as a loose file would be. A file that only starts like an .hvp goes on to the other readers
def hvp_table(path):
    """(bytes, entries) of a RomFS file that really is an .hvp archive (hvp.entries), else None"""
    import hvp
    try:
        with open(path, 'rb') as f: d = f.read()
        return d, hvp.entries(d)
    except (hvp.Error, OSError, struct.error): return None

def zfx_shaders(d, label):
    """The stage records of a SERZ shader package → [(where, stage, control, code)]; vertex i and pixel i share the label <package>#ZFX#var<i>, which var_pairs pairs"""
    recs, p = [], 0
    while (p := d.find(GFX_MAGIC, p)) >= 8:
        ncode, nctl = struct.unpack_from('<II', d, p - 8)
        if d[p + ncode:p + ncode + 4] != CTL_MAGIC or p + ncode + nctl > len(d): p += 4; continue
        code, ctl = d[p:p + ncode], d[p + ncode:p + ncode + nctl]
        st, where = glslc_stage(ctl, code), f'{label}#{len(recs)}'
        why = 'not an NVN graphics shader' if st not in ('vs', 'ps') else check(where, st, ctl, code)
        if why: print(f'[RED] {where}: {why}; left out', flush=True)
        else: recs.append((where, st, ctl, code))
        p += ncode + nctl
    vs, ps = [r for r in recs if r[1] == 'vs'], [r for r in recs if r[1] == 'ps']
    if len(vs) != len(ps):
        print(f'[RED] {label}: {len(vs)} vertex and {len(ps)} pixel shaders, unpaired', flush=True)
        return recs
    return [(f'{label}#ZFX#var{i}', st, ctl, code) for stage in (vs, ps) for i, (_, st, ctl, code) in enumerate(stage)]

def hvp_shaders(rel, found, table):
    """The shaders of an .hvp archive (hvp_table) into found"""
    import hvp
    d, es = table
    for e in es:
        label = f'/{rel}#HVP/{e[0]}'
        try: m = hvp.read(d, e)
        except hvp.Error as x: print(f'[RED] {label}: {x}; left out', flush=True); continue
        if m[:4] == b'\x12\0\0\0' and m[4:8] == b'SERZ': found += zfx_shaders(m, label)
        else: scan_blob(m, label, found)
# PEANUTS end

UE_TAG ={'SV': 'vs', 'SH': 'hs', 'SD': 'ds', 'SG': 'gs', 'SP': 'ps', 'SC': 'cs'}
def main_imports(img):   # the names main imports (its dynamic symbols)
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../tools')); import nso_syms
    return {s for s, defined, _ in nso_syms.dynsyms(img) if not defined}

def glslc_module(exefs):   # a module of the profile's that defines glslcCompile, beside main in its ExeFS (profile_guess.py build_sources); None: main's import is never bound
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../tools')); import nso_syms
    for m in GAME.words('modules', 'main'):
        p = os.path.join(exefs, m)
        if m != 'main' and os.path.exists(p) and any(s == 'glslcCompile' and defined for s, defined, _ in nso_syms.dynsyms(nso_image(p))): return m
    return None

def ue_shaders(d, label):
    """An Unreal Engine shader code archive with every shader decoded (Octopath Traveler 0: the two .ushaderbytecode files of its pak, whose shaders are Oodle-compressed; the NSP script decodes them
    on the Mac with the game's own Oodle, uepak.py): each shader is an LSLG record holding one stage's code area and control section (uepak.lslg); the stage is the record's tag (SV vertex,
    SP pixel, SC compute), checked against the archive entry's frequency. The engine combines vertex and pixel shaders per draw, so they are paired as single-stage programs (separable_pairs).
    Unreal Engine 5.6 for the Switch 2 (Orbitals: SF_GLSL_SWITCH2 / SP_GLSL_SWITCH2) keeps NVN2 records with no LSLG in the archives, as 5.4's cooked packages do (uepak.sage_record): the stage is
    then the record's own (nvn2_stage), checked against the frequency in Unreal Engine 5's numbering, where 1 and 2 are mesh and amplification (task) instead of hull and domain"""
    a, out = uepak.archive(d), []
    for i, (off, size, raw, fr) in enumerate(a['shaders']):
        if size != raw: red(f'{label}: shader {i} is still compressed (an archive the NSP script has not decoded)')
        s = d[a['code'] + off:a['code'] + off + size]
        rec = uepak.lslg(s)
        if not rec and not uepak.sage_record(s) and (bare := uepak.nvn_record(s)):   # LSLG's body without its front (uepak.nvn_record): the stage is the code's own
            ctl, code = bare; st = 'cs' if code[:4] == CS_MAGIC else sph_stage(code)
            if not st or uepak.FREQ.get(fr) != st: red(f'{label}: shader {i} is a {st} shader but has frequency {fr}')
            why = check(label, st, ctl, code)
            if why: red(f'{label}: shader {i} ({st}): {why}')
            out.append((f'{label}#UE{i}', st, bytes(ctl), bytes(code)))
            continue
        if not rec:
            sage = uepak.sage_record(s)
            if not sage: red(f'{label}: shader {i} is neither an LSLG record nor an NVN2 one')
            _, ctl, code = sage; st = nvn2_stage(ctl, code)
            if st not in {0: ('vs',), 1: ('ms',), 2: ('ts',), 3: ('ps',), 4: ('gs',), 5: ('cs',)}.get(fr, ()): red(f'{label}: shader {i} is a {st} shader but has frequency {fr}')
            why = check(label, st, ctl, code)
            if why: red(f'{label}: shader {i} ({st}): {why}')
            out.append((f'{label}#UE{i}', st, bytes(ctl), bytes(code)))
            continue
        tag, ctl, code = rec; st = UE_TAG.get(tag)
        if not st or uepak.FREQ.get(fr) != st: red(f'{label}: shader {i} has tag {tag} but frequency {fr}')
        why = check(label, st, ctl, code)
        if why: red(f'{label}: shader {i} ({st}): {why}')
        out.append((f'{label}#UE{i}', st, ctl, code))
    return out

def mesh_facts(key, st, ctl, code, keys, mesh_pairs):
    """The translator's layout of an NVN2 task / mesh program (dmsh_xlate job "mesh", Ryujinx StructuredIr/MeshShaderInfo.cs; after azmasm/switch2mac nx2_split.py, MIT):
    "local" the workgroup (control +0x58 threads), "mesh" [max vertices (+0x60), max primitives (+0x62), task memory bytes (+0x5a), the per-vertex planes, then -1 and the
    per-primitive values]. The planes come from the SPH's output map in attribute order (byte 0x35 bit 3 the point size, bits 4..7 position x y z w, from byte 0x36 the
    generic vectors, 4 bits each): code 132 the point size, 0..3 position, 4 + 4 g + c generic g component c. "mesh_topology" the vertices per output primitive
    (control +0x5f) when it is not 3 (triangles, the translator's default): 1 for points (Zelda: Ocarina of Time's five point meshes, one index byte per primitive;
    lines are not seen and refused). The per-primitive values are the output map of the program's second header, at control +0x64 in the code area (0: none;
    a geometry-type header, which NVK reads as a passthrough geometry stage's for per-primitive attributes; after pahorema/kartnative docs/reference/shaders-sm86.md, MIT).
    The flat inputs (pixel SPH from byte 0x18, 2 bits per component, 1 = flat) of the pixel shaders its BAHS variation draws it with (var_pairs) that the mesh does not write
    per vertex must be those values: Mario Kart World 1.8.0's 19 mesh programs agree; a difference is a red line. A task program has [0, 0, task memory bytes].
    "pair": the mesh's pixel shaders / the task's mesh programs, for the library build"""
    def warn(why):   # one program's layout not understood: a red line, and no layout (the translator then refuses it), not the end of the split
        print(f'[RED] {st} program {key}: {why}', flush=True); return {'local': [max(threads, 1), 1, 1], 'shared': 0, 'pair': pairs}
    threads, payload = struct.unpack_from('<HH', ctl, 0x58); maxv, maxp = struct.unpack_from('<HH', ctl, 0x60)
    pairs = sorted(b for a, b, t in mesh_pairs if a == key)
    if not threads: return warn('control +0x58 thread count is 0')
    if st == 'ts': return {'local': [threads, 1, 1], 'shared': 0, 'mesh': [0, 0, payload], 'pair': pairs}
    # the planes follow the output map in attribute order, one plane per output component: the point size (byte 0x35 bit 3, attribute 0x6c: Ocarina of Time's
    # point meshes store it in plane 0, before position), position and the generic vectors. Any other output-map bit (the other system values before position at
    # 0x30..0x35 bits 0..2, colours / clip distances after the generics) would be a plane whose meaning is not known and shift every one after it: none in Mario
    # Kart World 1.8.0's 19 mesh programs or Ocarina of Time's 500
    if any(code[0x30:0x35]) or code[0x35] & 0x7 or any(code[0x46:0x50]): return warn('its SPH output map has outputs besides the point size, position and the generic vectors, whose planes are not known')
    topology = ctl[0x5f]
    if topology not in (1, 3): return warn(f'control +0x5f output topology {topology} (vertices per primitive) is neither points (1) nor triangles (3)')
    planes = [132] * (code[0x35] >> 3 & 1) + [c for c in range(4) if code[0x35] >> (4 + c) & 1] + [4 + i for i in range(128) if code[0x36 + i // 8] >> (i % 8) & 1]
    layout = [maxv, maxp, payload, *planes]
    flats, reads = set(), set()
    for ps in pairs:
        pcode = keys[ps][3] if ps in keys else b''
        if len(pcode) < 0x38: continue
        imap = [(pcode[0x18 + i // 4] >> (i % 4 * 2)) & 3 for i in range(128)]
        flats.add(tuple(4 + i for i in range(128) if imap[i] == 1 and 4 + i not in planes))
        reads |= {i // 4 for i in range(128) if imap[i]}
    if len(flats) > 1: print(f'[RED] mesh program {key}: its pixel shaders {pairs} differ in flat inputs, one per-primitive layout cannot serve them', flush=True)
    second = struct.unpack_from('<I', ctl, 0x64)[0]
    if second and len(code) < second + 0x50: return warn(f'control +0x64 {second:#x} is past its code area ({len(code):#x} bytes)')
    h = code[second:second + 0x50] if second else bytes(0x50)
    if any(h[0x30:0x35]) or h[0x35] & 0xf or any(h[0x46:0x50]): return warn('its per-primitive header has outputs besides position and the generic vectors')
    prim = tuple(c for c in range(4) if h[0x35] >> (4 + c) & 1) + tuple(4 + i for i in range(128) if h[0x36 + i // 8] >> (i % 8) & 1)
    if flats and next(iter(flats)) != prim: print(f'[RED] mesh program {key}: per-primitive values {list(prim)} (second header) are not the flat inputs {list(next(iter(flats)))} of its pixel shaders {pairs}', flush=True)
    if prim: layout += [-1, *prim]
    # -2: generic vectors the pixel shaders read that the mesh writes neither per vertex nor per primitive, given as (0, 0, 0, 1) like a vertex shader's padded outputs
    have = {(c - 4) // 4 for c in planes + list(prim) if 4 <= c < 132}
    pad = sorted(reads - have)
    if pad: layout += [-2, *pad]
    return {'local': [threads, 1, 1], 'shared': 0, 'mesh': layout, **({'mesh_topology': topology} if topology != 3 else {}), 'pair': pairs}

def var_pairs(found):
    """(vertex key, pixel key) within the same BNSH variation; (vertex key, pixel key, 'prog') within the same BAHS program variation (bahs_variations).
    The tables stay separate; dmsh_build.py pads against both, as the pipeline prebuild uses both. found: a list of (where, stage, control, code), or a Shaders"""
    var = collections.defaultdict(dict)
    for where, st, key in (found.seen if isinstance(found, Shaders) else ((w, s, skey(c, k)) for w, s, c, k in found)):
        g = where if '#var' in where else BAHS_VAR.get(where)
        if g: var[g][st] = key
    out = {(v['vs'], v['ps']) + (('prog',) if '#BAHS#prog' in g else ()) for g, v in var.items() if 'vs' in v and 'ps' in v}
    out |= {(v['ms'], v['ps'], 'mesh') for v in var.values() if 'ms' in v and 'ps' in v}   # NVN2 mesh -> pixel, task -> mesh (kept out of the vertex tables: mesh_facts)
    return out | {(v['ts'], v['ms'], 'task') for v in var.values() if 'ts' in v and 'ms' in v}

def unreadable_why(e, name):
    why = str(e).removeprefix('[RED] ') if isinstance(e, SystemExit) else f'{type(e).__name__}: {e}'
    return why if why.lstrip('/').startswith(name.lstrip('/')) else f'{name}: {why}'   # most red lines name the file already

def scan_file(args):
    """→ (relative path, {key: …}, pairs, extra); extra = this file's Unity type trees, 'defer' (no type tree, scanned again in the second pass), or ('unreadable', why).
    A file no reader can read (a format revision the reader does not know: its red line, or the exception it raised) is left out, and the split goes on: one such
    archive used to end the whole split with nothing written (PR #282: one of Mario Strikers: Battle League's 879 Next Level Games archives). main reports them.
    A file of DIRECT (DM_SPLIT_DIRECT) is read at its recorded containers (direct_file), whole when that cannot be done"""
    # PEANUTS: on-device split support (see file header) — the DIRECT branch below
    try:
        if DIRECT and len(args) == 2 and (t := DIRECT.get(args[1])) and (r := direct_file(args, *t)) is not None: return r   # PEANUTS
        return scan_file_in(args)
    except (Exception, SystemExit) as e:   # red() is a SystemExit
        why = unreadable_why(e, args[1])
        print(f'[RED] {why} (its shaders are left out)', flush=True)
        return args[1], {}, set(), ('unreadable', why)

# PEANUTS(upstream-candidate) begin: REDengine 3 shader cache readers, ported from nxnative a4c82979 (The Witcher 3)
RDHS, FZLC = b'RDHS', b'FZLC'

def rdhs_shaders(path, label):
    """REDengine 3's shader caches (The Witcher 3: Wild Hunt — Complete Edition, shadernx.cache in content/content0, content/patch0 and each DLC's content/: 28,491 material shaders).
    From +0, records {u64 hash, u8 1, u32 raw length, u32 stored length, then one zstd frame of the stored length}; each frame is one whole GLSLC output. The records end where the index
    (material and technique names with their record hashes) begins: the 16-byte footer is {u64 index offset, 'RDHS', u32 version 3}. The records must end exactly at the index"""
    zstd = zstd_mod(); out = []
    with open(path, 'rb') as f:
        size = f.seek(0, 2); f.seek(size - 16); idx, magic, ver = struct.unpack('<Q4sI', f.read(16))
        if magic != RDHS or ver != 3 or not 0 <= idx <= size - 16: red(f'{label}: footer {magic!r} version {ver}, index {idx:#x}: not a version 3 RDHS shader cache')
        f.seek(0); d = f.read(idx)
    pos = n = 0
    while pos < idx:
        where = f'{label}: record {n} at {pos:#x}'
        if pos + 17 > idx: red(f'{where}: header runs past the index at {idx:#x}')
        flag, raw, stored = struct.unpack_from('<BII', d, pos + 8)
        start, end = pos + 17, pos + 17 + stored
        if flag != 1 or stored < 4 or end > idx or d[start:start + 4] != ZSTD_MAGIC:
            red(f'{where}: flag {flag}, stored {stored}, not a zstd frame inside the records')
        try: blob = zstd.decompress(d[start:end])
        except zstd.ZstdError as e: red(f'{where}: invalid zstd frame ({e})')
        if len(blob) != raw: red(f'{where} decompresses to {len(blob)} bytes, its header says {raw}')
        got = glslc_shaders(blob, f'{label}@{pos:#x}', need=False)
        if not got: red(f'{where} holds no whole GLSLC output')
        out += got; pos = end; n += 1
    return out

def fzlc_shaders(path, label):
    """REDengine 3's static shader cache (staticshadernx.cache in content/content0: the 619 engine shaders, lighting, post-processing and all 46 compute shaders; the DLC copies are empty 804-byte
    stubs). Header {'FZLC', u32 chunk count, u32 first chunk's offset}, then per chunk {u32 stored length, u32 raw length, u32 next chunk's offset}; each chunk is one zstd frame of at most 1 MiB.
    The GLSLC outputs run across chunk boundaries, so the chunks are joined before the outputs are read"""
    zstd = zstd_mod()
    with open(path, 'rb') as f: d = f.read()
    count, at = field(d, '<II', 4, label)
    if 12 + 12 * count > at or at > len(d): red(f'{label}: {count} chunks with data at {at:#x} in {len(d)} bytes')
    parts = []
    for i in range(count):
        stored, raw, nxt = struct.unpack_from('<3I', d, 12 + 12 * i)
        where = f'{label}: chunk {i} at {at:#x}'
        if not stored:
            if raw: red(f'{where}: {raw} decoded bytes but no stored data')
            continue
        # a chunk whose stored length equals its raw length is kept uncompressed (the DLC stubs: one 28-byte chunk, next offset 0)
        end = at + stored
        if end > len(d) or i + 1 < count and nxt != end: red(f'{where}: stored {stored}, next {nxt:#x}: inconsistent')
        p = d[at:end]
        if stored != raw:
            if not p.startswith(ZSTD_MAGIC): red(f'{where}: compressed data has no zstd frame header')
            try: p = zstd.decompress(p)
            except zstd.ZstdError as e: red(f'{where}: invalid zstd frame ({e})')
        if len(p) != raw: red(f'{where} decompresses to {len(p)} bytes, its entry says {raw}')
        parts.append(p); at = end
    return glslc_shaders(b''.join(parts), label, need=False)
# PEANUTS(upstream-candidate) end

class _Split:
    """This module's names for the readers of shader_readers.py, looked up when a reader asks: the pool sets some after the import (LARGE_LOCK, TREES ...), a test
    replaces some (oodle), and under split_pool.py's workers this module is not in sys.modules under its own name"""
    def __getattr__(self, name):
        try: return globals()[name]
        except KeyError: raise AttributeError(name) from None
_SS = _Split()

def scan_file_in(args):
    path, rel = args[:2]
    stem, ext = os.path.splitext(path)
    if ext in ('.data', '.patch', '.debug', '.nxpc') and os.path.exists(stem + '.dict'): return rel, {}, set(), {}   # read through its Next Level Games index (nlg_shaders)
    with open(path, 'rb') as f: head = f.read(16)
    found = Shaders(); trees = {}
    # the archive and container readers, by their magics: shader_readers.py (one ssr_<name>.py each), in the order they had here
    if len(args) > 2 and args[2][0] == TTARCH2:   # chunks of a Telltale .ttarch2 (ttarch2_jobs)
        ttarch2_shaders(path, rel, args[2][1], args[2][2], args[2][3], found)
        return rel, uniq_keys(found), var_pairs(found), trees
    if (res := shader_readers.scan(_SS, path, rel, head, args, found, trees)) is not None: return res
    # a file read whole: one of LARGE_FILE bytes or more is read by one worker at a time (LARGE_LOCK). Orbitals Deluxe Edition has a 6.4 GB IoStore container and
    # 0.1 to 0.9 GB videos; with every worker holding one, its full scan ran a 32 GB PC out of memory. Their shader markers occur in them by chance, so they are read
    large = head[:4] != ZSTD_MAGIC and LARGE_LOCK is not None and os.path.getsize(path) >= LARGE_FILE
    if large and LARGE_LOCK is not None: LARGE_LOCK.acquire()   # PEANUTS(upstream-candidate): large already implies the lock exists
    try: return scan_whole(path, rel, head, found, trees)
    finally:
        if large and LARGE_LOCK is not None: LARGE_LOCK.release()   # PEANUTS(upstream-candidate): large already implies the lock exists

def scan_whole(path, rel, head, found, trees):   # scan_file_in for a file no archive reader took: read whole, decoded by its first bytes, then scanned
    if head[:8] == b'UnityFS\0':
        import unityfs
        try:
            with open(path, 'rb') as f:
                pairs = _unity_shaders_iter(unityfs.iter_bundle_files(f, only_serialized=True), '/' + rel, found, trees if not TREES else dict(TREES))
        except unityfs.NoTree: return rel, {}, set(), 'defer'
        return rel, uniq_keys(found), var_pairs(found) | {(a, b, 'prog') for a, b in pairs}, trees
    d, kind = plain_blob(path, rel, head)   # PEANUTS: on-device split support — plain_blob factored out below for direct_file's reuse (see file header)
    if kind == 'shn':   # PEANUTS: upstream's SHN! branch, through plain_blob
        found += shn_shaders(d, '/' + rel)
        return rel, uniq_keys(found), var_pairs(found), trees
    if kind == 'monolith':
        scan_blob(d, '/' + rel, found)
        return rel, uniq_keys(found), var_pairs(found), trees
    if kind == 'phyre':
        found += phyre_shaders(d, '/' + rel)
        return rel, uniq_keys(found), var_pairs(found), trees
    if d[:3] == b'XNB' and d[4] == 5 and d[5] & 0xC0 and len(d) > 14:   # a compressed XNB (Stardew Valley: 3,535 LZ4 files, 8 LZX): only effects (EffectReader) carry MGFX shaders, and for LZX the reader names sit in the first block, so it decides whether the rest is worth decoding
        if d[5] & 0x80:
            head_d = xnb_decompress(d, first_block=True)
            if b'EffectReader' not in head_d: return rel, {}, set(), {}
            d = head_d if len(head_d) >= struct.unpack_from('<I', d, 10)[0] else xnb_decompress(d)
        else:
            d = xnb_decompress(d)
    if d[:8] == b'UnityFS\0' or (d[8:11] == b'\0\0\0' and __import__('unityfs').is_serialized(d)):
        import unityfs
        try: pairs = unity_shaders(d, '/' + rel, found, trees if not TREES else dict(TREES))
        except unityfs.NoTree: return rel, {}, set(), 'defer'
        return rel, uniq_keys(found), var_pairs(found) | {(a, b, 'prog') for a, b in pairs}, trees
    elif b'BNSH\0\0\0\0' not in d and b'BAHS' not in d and d[:4] != b'MSHD' and d[:4] != b'NDSR' and d[:4] != b'NARC' and d[:4] != b'NDVE' and not (d[:4] == b'SARC' and b'Yaz0' in d) and b'\x91\x68\x86\x19' not in d and MGFX not in d and NEEDLE not in d and d[:8] not in PACX4_ROOTS and d[:8] != SUMO_MUX and SUMO_NX not in d and NVNSH not in d and not (CTL_MAGIC in d and GFX_MAGIC in d): return rel, {}, set(), {}   # a SARC may hold Yaz0 members, a NARC packed ones (cra.undo). PEANUTS(upstream-candidate): loose control sections with code areas (Big Ant's shader blob, bigant_shaders)
    else:
        scan_blob(d, '/' + rel, found)
        # whole GLSLC outputs in a file no other reader takes (FINAL FANTASY TACTICS - The Ivalice Chronicles: its engine's technique files, resources_nx/…/shader/*.tec, 261 outputs beside
        # main's 49). Metroid Dread's MSHD files hold GLSLC outputs too, which mshd_shaders already reads; no other profile's loose files hold any
        if not found and d[:4] != b'MSHD' and b'\x91\x68\x86\x19' in d: found += glslc_shaders(d, '/' + rel, need=False)
    return rel, uniq_keys(found), var_pairs(found), trees

def plain_blob(path, rel, head):
    """A file of no archive reader's, read as scan_file_in's last branch reads it: zstd by its magic (Paper Mario: The Thousand-Year Door names its zstd files .zst: 8,726, its shaders
    among them), standard gzip (Skyward Sword HD's Shaders.arc.gz wraps paired GLSLC outputs; the later probes see the decoded bytes, not the gzip timestamp), Gust's chunked zlib (gust_gz),
    HAL's .cmp containers (Kirby and the Forgotten Land: 7,201 of them, 5,121 zstd frames with 19,364 BNSH inside and 2,080 LZ4 frames; read raw, the split found 121 shaders and the game
    asked for 900 it did not have), Yaz0. → (the bytes, kind): kind 'monolith' for a loose Monolith container (HCPS / XBC1 / DRSM / cmp-zlib, which Xenoblade DE ships without an ARH/ARD
    archive; the generic prefilter would drop even HCPS), 'phyre' for a Phyre program, else None (the bytes then unsized and Yaz0-decoded, for the probes that follow)"""
    if head[:4] == ZSTD_MAGIC: d = unzs(path)
    else:
        with open(path, 'rb') as f: d = f.read()
    if d[:4] == b'SHN!': return d, 'shn'   # PEANUTS: upstream's shader archive of its own reader (shn_shaders), asked before the gzip probe as upstream's scan_whole asked
    if d[:3] == b'\x1f\x8b\x08': d = ungzip(d, '/' + rel); head = d[:16]
    if head[4:5] == b'\x78' and path.endswith('.gz') and (z := gust_gz(d)) is not None: d = z
    if d[:4] in (b'HCPS', b'xbc1', b'DRSM') or d[:8] == b'cmp\0zlib': return d, 'monolith'
    if d[:4] == b'RYHP' or d[8:12] == GFX_MAGIC: return d, 'phyre'
    if head[:4] != ZSTD_MAGIC and head[4:8] in (ZSTD_MAGIC, LZ4_FRAME_MAGIC): d = unsized(d, '/' + rel)
    if d[:4] == b'Yaz0': d = yaz0(d, '/' + rel)
    return d, None

# ---- Direct scan (DM_SPLIT_DIRECT=1, with DM_SPLIT_TARGETED=1): the recorded containers of a file instead of the whole file ----
# The map's source column names where each key first appears, down to its container: '/Common/Effect/common.ptcl#BNSH@0x1140000#var43' is the BNSH container at 0x1140000 of that file,
# '/ShaderData/alCloudShader.szs/alCloudShader.sharcb#BAHS@0x10198' an entry of the BAHS file that is a member of that SARC, '/motor_asset_re/0x.fdata#IDRK@0x1234#GLSLC@0x56' a GLSLC output in the
# G2S container of the IDRK entry whose data starts at 0x1234. The full scan of a file reads all of it (every container, every variation, and the substring probes over the whole file:
# Mario Kart 8 Deluxe's 6,597 files took the phone two hours). A file whose sources all have one of these three forms is read at those containers only: the file is loaded as the full scan
# loads it (plain_blob, the SARC members on the way), each recorded container is parsed whole (bnsh_shaders / bahs_shaders / idrk_shaders, the same readers, in the full scan's order), and
# nothing else is looked at. The shaders of the recorded containers are the full scan's, with the same labels; a container the map does not name holds only copies of shaders found
# earlier, and is left out (its variations could pair those copies anew, as a file of shader_files.tsv can: then the tables differ from the profile's, and main() falls back to the targeted
# scan, then the full one). A file with any other source form, no source (shader_files.tsv's), an archive reader's head, a member the archive lacks or a container not at its offset is
# scanned whole, as today. The results (scan_file's tuple) are interchangeable with a scan job's: ScanCache keeps them in their own folder (<DM_SPLIT_RESUME>/direct)
DIRECT = None   # {relative path: ([(member path, kind, offset)], (the map's keys of the file))} of the files the direct scan reads (direct_targets), given when the pool starts
DIRECT_FORMS = re.compile(r'#BNSH@(0x[0-9a-f]+)#var[0-9]+$|#BAHS@(0x[0-9a-f]+)$|#IDRK@(0x[0-9a-f]+)#GLSLC@0x[0-9a-f]+(#var)?$|#UE3@([0-9a-f]+)\+[0-9a-f]+$')

def source_file(s, rels):
    """The RomFS file of a map source (without its leading '/'): the shortest prefix ending at a '/', '#' or ':' or the end that is a file of the dump (rels), or None"""
    # PEANUTS: Recover the source package from the shader record.
    if '#D3@' in s: s = s.split('#D3@', 1)[0].rsplit('@', 1)[0]   # d3cpk_shaders names the archive followed by the stream offset
    return next((s[:i] for i in [i for i, ch in enumerate(s) if ch in '/#:'] + [len(s)] if s[:i] in rels), None)   # ':' a Unity bundle's member (profile_files)

# PEANUTS: on-device split support (see file header)
def map_sources(keys=False):
    """The RomFS sources of the profile's shader_map.tsv, without their leading '/' (main's and the captures' are not RomFS files: NOT_ROMFS); with keys, {(source, key)}"""
    srcs = set()
    with open(GAME.table('shader_map.tsv'), encoding='utf-8') as f:
        for ln in f:
            c = ln.rstrip('\n').split('\t')
            if len(c) > 4 and c[0].endswith('.bin') and c[4].startswith('/') and not c[4].startswith(NOT_ROMFS): srcs.add((c[4][1:], c[3]) if keys else c[4][1:])
    return srcs

# PEANUTS: on-device split support (see file header)
def direct_targets(files):
    """DM_SPLIT_DIRECT=1: {relative path: ([(member path, kind, offset)], (the map's keys of the file, sorted))} of the files among files ((path, rel) of the targeted scan's plain jobs) whose
    every map source is a recorded container (DIRECT_FORMS); kind 'BNSH' with the container's offset, 'BAHS' with 0 (the member is the BAHS file, parsed whole), 'IDRK' with the entry's data
    offset. The member path is '' for the file itself, else '/<member>[/<member>]' inside its SARCs, as scan_blob labels them. The keys are direct_file's self-check"""
    rels = {r for _, r in files}
    out, keys, plain = collections.defaultdict(set), collections.defaultdict(set), set()
    for s, k in map_sources(keys=True):
        r = source_file(s, rels)
        if r is None: continue
        m = DIRECT_FORMS.search(s, len(r))
        if not m: plain.add(r); continue
        member = s[len(r):m.start()]
        if m.group(1): out[r].add((member, 'BNSH', int(m.group(1), 16)))
        elif m.group(2): out[r].add((member, 'BAHS', 0))
        elif m.group(3) and not member: out[r].add((member, 'IDRK', int(m.group(3), 16)))
        elif m.group(5) and not member: out[r].add((member, 'UE3', int(m.group(5), 16)))
        else: plain.add(r); continue
        keys[r].add(k)
    return {r: (sorted(t), tuple(sorted(keys[r]))) for r, t in out.items() if r not in plain}

# PEANUTS: on-device split support (see file header)
def direct_file(args, targets, keys):
    """scan_file's result for a file of DIRECT: its recorded containers only; None when the file is to be scanned whole (another reader's head, a member or container not where the
    map says, a reader's error: the whole scan then says what is wrong, as before). keys: the map's keys of this file; a result without every one of them (a container that moved,
    a variation the reader files elsewhere) is dropped and the file scanned whole, so a mismatch costs that file's whole scan and never the tables' comparison"""
    path, rel = args
    large = False   # PEANUTS: this read holds upstream's lock for large files (LARGE_LOCK, scan_file_in), as the whole scan's read of the same file does
    try:
        with open(path, 'rb') as f: head = f.read(16)
        found = Shaders()
        stem, ext = os.path.splitext(path)
        if ext in ('.data', '.patch', '.debug', '.nxpc') and os.path.exists(stem + '.dict') or head[:4] == NLG_DICT: return None
        if head[:8] in (IDRK, PDRK):
            if any(k != 'IDRK' for _, k, _ in targets): return None
            idrk_shaders(path, '/' + rel, found, only={o for _, _, o in targets})
        elif head[:4] == b'BMSG' or ue3_package(head):
            if any(k != 'UE3' for _, k, _ in targets): return None
            with open(path, 'rb') as f: raw = f.read()
            d = ue3_body(raw, '/' + rel) if ue3_package(head) else raw
            want = set(keys)
            found += [r for r in ue3_dnbc_direct(d, '/' + rel, sorted({o for _, _, o in targets})) if skey(r[2], r[3]) in want]
        else:
            if any(k in ('IDRK', 'UE3') for _, k, _ in targets): return None
            if head[:8] == b'UnityFS\0' or head[:4] in (BND2, SPKG, RFRM, b'BERG', MTARC, SCNE, b'BMSG', b'SRYK') or head[:3] == b'PAK' or head[:8] == GFPAK or ue3_package(head) or head[:4] == b'\0\0\1\0' and path.endswith('.gz'): return None
            large = head[:4] != ZSTD_MAGIC and LARGE_LOCK is not None and os.path.getsize(path) >= LARGE_FILE   # PEANUTS (see large above)
            if large and LARGE_LOCK is not None: LARGE_LOCK.acquire()   # PEANUTS(upstream-candidate): large already implies the lock exists
            d, kind = plain_blob(path, rel, head)
            if kind or d[:3] == b'XNB' or d[:8] == b'UnityFS\0' or (d[8:11] == b'\0\0\0' and __import__('unityfs').is_serialized(d)): return None
            if not direct_blob(d, '/' + rel, {m: [(k, o) for _, k, o in g] for m, g in __import__('itertools').groupby(targets, key=lambda t: t[0])}, found):
                print(f'direct: /{rel}: a recorded member or container is not where the map says; the file is scanned whole', flush=True); return None
        missing = [k for k in keys if k not in found.uniq]
        if missing:
            print(f'direct: /{rel}: its recorded containers lack {len(missing)} of the map\'s {len(keys)} keys of this file (first: {missing[0]}); the file is scanned whole', flush=True)
            return None
        return rel, uniq_keys(found), var_pairs(found), {}
    except (Exception, SystemExit) as e:
        print(f'direct: /{rel}: {str(e).removeprefix("[RED] ")}; the file is scanned whole', flush=True)
        return None
    finally:
        if large and LARGE_LOCK is not None: LARGE_LOCK.release()   # PEANUTS(upstream-candidate): large already implies the lock exists; release before a fallback whole scan

def direct_blob(d, label, targets, found):
    """The recorded containers of a blob into found: targets = {member path: [(kind, offset)]}, '' the blob itself. A Yaz0 blob is decoded; the members are those of a SARC, taken in its
    order (the full scan's: the first copy of a key keeps its label). False when a member or container is not where the map says"""
    if d[:4] == b'Yaz0': d = yaz0(d, label)
    own = targets.get('')
    if own is not None:
        if len(targets) > 1 or d[:4] == b'SARC': return False   # scan_blob reads a SARC's members, never the archive itself
        for kind, off in sorted(own, key=lambda t: t[1]):
            if kind == 'BAHS':
                if d[:4] != b'BAHS': return False
                found += bahs_shaders(d, label)
            else:
                if off + 0x64 > len(d) or d[off:off + 8] != b'BNSH\0\0\0\0' or off + struct.unpack_from('<I', d, off + 0x1c)[0] > len(d) or d[off + 0x60:off + 0x64] != b'grsc': return False
                found += bnsh_shaders(d, off, label)
        return True
    if d[:4] != b'SARC': return False
    left = dict(targets)
    for nm, m in sarc_members(d, label):
        sub = {k[len(nm) + 1:]: v for k, v in left.items() if k == '/' + nm or k.startswith('/' + nm + '/')}
        if not sub: continue
        if not direct_blob(m, f'{label}/{nm}', sub, found): return False
        for k in list(left):
            if k == '/' + nm or k.startswith('/' + nm + '/'): del left[k]
    return not left

def uniq_keys(found):
    """{key: entry} of the first copy of each key (a Shaders, or a list of (where, stage, control, code))"""
    if isinstance(found, Shaders): return found.uniq
    s = Shaders(); s.extend(found); return s.uniq

def last_entries(found):   # {key: entry} of the last copy of each key, unchecked (main's and the host's saved shaders, as before)
    return {k: entry(w, s, c, code, k) for w, s, c, code in found for k in [skey(c, code)]}

def nso_image(path):   # an NSO's image (dm/tools/nso.py); nso.Error (a ValueError) on a damaged file
    import nso
    with open(path, 'rb') as f: return bytes(nso.load(f.read(), path).image)

def posix_rel(path, root):   # a file's path in the RomFS, with '/' on every system (Windows' relpath gives '\\'): the readers match these, and the map's source column records them
    r = os.path.relpath(path, root)
    return r.replace(os.sep, '/') if os.sep != '/' else r

def scan_batch(jobs):   # scan_file over a batch of jobs, in a pool worker
    return [scan_file(j) for j in jobs]

SPILL = int(os.environ.get('DM_SPLIT_SPILL', 32 << 20))   # bytes: a worker's pickled result larger than this comes back through a file (scan_batch_spilled)

def scan_batch_spilled(jobs):
    """scan_batch in a pool worker, its result pickled here: ('b', bytes) when small, ('f', path) of a temporary file holding it when larger than SPILL.
    The pool sends a worker's result back through a pipe in one write; on Windows a write of a very large result (one archive's shaders, hundreds of MB)
    fails with WinError 87 (ERROR_INVALID_PARAMETER) in multiprocessing's PipeConnection, and the split stopped (Pokemon Pokopia, issue #202).
    unspill reads it back in the parent and deletes the file"""
    data = pickle.dumps(scan_batch(jobs), protocol=pickle.HIGHEST_PROTOCOL)
    if len(data) <= SPILL: return 'b', data
    import tempfile
    fd, path = tempfile.mkstemp(prefix='dm_split_', suffix='.pkl')
    try:
        with os.fdopen(fd, 'wb') as f: f.write(data)
    except BaseException:
        _remove(path); raise
    return 'f', path

def unspill(v):   # scan_batch_spilled's value → scan_batch's result; a file is deleted once read. Read with ResultUnpickler: only the types a scan result holds
    kind, x = v
    if kind == 'f':
        try:
            with open(x, 'rb') as f: return ResultUnpickler(f).load()
        finally: _remove(x)
    return ResultUnpickler(__import__('io').BytesIO(x)).load()


class InProcess:
    """J=1: the pool's jobs run in this process, one after the other, no worker processes (the phone's packer runs in the app's process, which must not
    fork: android/ONDEVICE.md); submit computes at once, map lazily"""
    def __init__(self, initializer, initargs): initializer(*initargs)
    def __enter__(self): return self
    def __exit__(self, *exc): pass
    def submit(self, fn, *a):
        f = cf.Future()
        try: f.set_result(fn(*a))
        except BaseException as e: f.set_exception(e)
        return f
    def map(self, fn, it): return map(fn, it)

# PEANUTS: on-device split support (see file header): the direct parameter and DM_SPLIT_WORKER's pipe workers
def pool(J, common, trees, zdicts, direct=None):
    """The scan's workers: J processes sharing one lock for the large files read whole (LARGE_LOCK), or this process when J is 1 (InProcess). DM_SPLIT_WORKER=<command>
    (the phone's split, PackService): the workers are processes of that command, which runs Python as `python3 -c` does, over pipes (split_pool.py: the phone's Python has
    no python executable and no _multiprocessing, so those workers share no lock and read their large files as before); workers that do not come up leave the scan in this
    process, with one line saying why"""
    print(f"split: J={J}, workers {os.environ.get('DM_SPLIT_WORKER') or 'in this process'}", flush=True)
    if J > 1 and (cmd := os.environ.get('DM_SPLIT_WORKER')):
        import shlex, split_pool
        try:
            fd, sep, _ = os.environ.get('DM_NUP_FD', '').partition(':')   # a .nup read through a descriptor of this process (nup.py): the workers read it through the same one
            return split_pool.PipePool(shlex.split(cmd), J, os.path.abspath(__file__), _pool_init, (common, trees, zdicts, direct), pass_fds=(int(fd),) if sep and fd.isdigit() else ())
        except (OSError, RuntimeError, pickle.PickleError, ValueError) as e:
            print(f'split: the pool workers did not start ({cmd}: {e}); the scan runs in this process (DM_SPLIT_WORKER)', flush=True)
            J = 1
    if J <= 1: return InProcess(_pool_init, (common, trees, zdicts, direct))
    import multiprocessing
    return cf.ProcessPoolExecutor(J, initializer=_pool_init, initargs=(common, trees, zdicts, direct, multiprocessing.Lock()))

class ScanCache:
    """The scan's finished jobs kept in a folder (DM_SPLIT_RESUME), so a split stopped part way scans only the jobs it had not finished. The phone's split runs
    for half an hour and is stopped often (thermal and battery pauses, Android ending the app, a reboot); without this, every stop started it over from 0.
    Each flush writes the results finished since the last one as <n>.pkl ({job index: scan_file's result}) to a temporary name, synced, then renamed: a file is
    there whole or not at all, and one that still does not load (a reboot before the rename reached the disk) is dropped and its jobs are scanned again. Files
    are read back with ResultUnpickler, which builds only the types a scan result holds, so a file someone else put there cannot run code. The folder's 'digest'
    names the inputs (scan_digest); another digest empties the folder first. The caller deletes the folder once the split's outputs are in place. With no folder
    (d None), nothing is kept. The cache is a help, never a reason to fail: a folder that cannot be written (full, an I/O error) gives one red line, and the
    split goes on without it"""
    EVERY = 2.0   # seconds between flushes: a kill loses the results finished since the last flush (about 2 s of scanning, plus the batches in progress); an interrupt flushes first

    def __init__(self, d, digest=''):
        self.d, self.have, self.on_disk, self.reuse_files, self.new, self.seq, self.last, self.checked = d, {}, {}, {}, {}, 0, time.monotonic(), False
        self._loaded = (None, None)
        if not d: return
        try: self._open(d, digest)
        except OSError as e: self._off(e)
        if self.have: print(f'resuming the split: {len(self.have)} file(s) already scanned ({d})', flush=True)

    def _open(self, d, digest):
        os.makedirs(d, exist_ok=True)
        dg = os.path.join(d, 'digest')
        old = None
        if os.path.isfile(dg):
            with open(dg) as f: old = f.read().strip()
        if old != digest:
            for f in os.listdir(d): _remove(os.path.join(d, f))
            self._write('digest', digest.encode())
            return
        for f in sorted(os.listdir(d)):
            stem, ext = os.path.splitext(f)
            if ext != '.pkl' or not stem.isdigit():
                if f != 'digest': _remove(os.path.join(d, f))   # a temporary file a stop left
                continue
            full = os.path.join(d, f)
            try:
                with open(full, 'rb') as fh: part = ResultUnpickler(fh).load()
                if not isinstance(part, dict) or not all(isinstance(k, int) for k in part): raise ValueError('not {job index: result}')
            except Refused as e:   # a class the allow-list does not know: a planted file, or a result type ResultUnpickler must learn. Said, never silent
                print(f'[RED] {full}: {e}; the file is dropped and its files are scanned again', flush=True)
                _remove(full); continue
            except Exception:   # cut by a reboot: its jobs are scanned again
                _remove(full); continue
            for k in part: self.have[k] = None; self.on_disk[k] = full
            del part
            self.seq = max(self.seq, int(stem) + 1)

    def _off(self, e):
        print(f'[RED] the split cannot keep its results in {self.d} ({e}): it goes on, but a stop will start it over', flush=True)
        self.d, self.new = None, {}

    def _write(self, name, data):
        tmp = os.path.join(self.d, name + '.tmp')
        with open(tmp, 'wb') as f:
            f.write(data); f.flush(); os.fsync(f.fileno())
        os.replace(tmp, os.path.join(self.d, name))

    def add(self, first, results):   # the results of jobs first, first + 1, ...
        if not self.d: return
        for i, r in enumerate(results): self.new[first + i] = r
        if time.monotonic() - self.last >= self.EVERY: self.flush()

    def flush(self):
        if self.d and self.new:
            data = pickle.dumps(self.new, pickle.HIGHEST_PROTOCOL)
            if not self.checked:   # the first write: a result type the allow-list refuses would make every kept file useless on reading; say which, keep nothing
                try: ResultUnpickler(__import__('io').BytesIO(data)).load()
                except Refused as e: self._off(f'{e}: ResultUnpickler.ALLOWED must take it'); return
                self.checked = True
            name = f'{self.seq}.pkl'
            try: self._write(name, data)
            except OSError as e: self._off(e); return
            full = os.path.join(self.d, name)
            for k in self.new: self.have[k] = None; self.on_disk[k] = full
            self.new, self.seq = {}, self.seq + 1
        self.last = time.monotonic()

    def has_batch(self, first, n):
        return all(first + i in self.have for i in range(n))

    def _load_one(self, path):
        if self._loaded[0] == path: return self._loaded[1]
        with open(path, 'rb') as fh: part = ResultUnpickler(fh).load()
        self._loaded = (path, part)
        return part

    def drop_loaded(self):
        self._loaded = (None, None)

    def drop_file(self, path, err=None):   # a kept .pkl that failed to load: drop every key pointing to it once so later batches do not re-open it
        if self._loaded[0] == path: self._loaded = (None, None)
        dropped = [k for k, p in self.on_disk.items() if p == path]
        for k in dropped:
            self.on_disk.pop(k, None)
            if self.have.get(k) is None: self.have.pop(k, None)
        if dropped:
            why = f' ({err})' if err else ''
            print(f'scan cache: {os.path.basename(path)} could not be read{why}; rescanning {len(dropped)} job(s)', flush=True)
        return dropped

    def cached_all(self, batches):   # buffered path (pn active): read each kept .pkl at most once instead of bouncing per batch
        kept, by_file = {}, {}
        for first, b in batches:
            if not self.has_batch(first, len(b)): continue
            if any(first + i in self.reuse_files for i in range(len(b))):
                r = self.cached(first, len(b))
                if r is not None: kept[first] = r
                continue
            need = {self.on_disk[first + i] for i in range(len(b)) if self.have[first + i] is None and first + i in self.on_disk}
            if not need:
                kept[first] = [self.have[first + i] for i in range(len(b))]
            elif len(need) == 1:
                by_file.setdefault(next(iter(need)), []).append((first, len(b)))
            else:
                r = self.cached(first, len(b))
                if r is not None: kept[first] = r
        for path, group in by_file.items():
            try: part = self._load_one(path)
            except Exception as e: self.drop_file(path, e); continue
            for first, n in group:
                if all(first + i in part or self.have.get(first + i) is not None for i in range(n)):
                    kept[first] = [self.have[first + i] if self.have[first + i] is not None else part[first + i] for i in range(n)]
        self.drop_loaded()
        return kept

    def cached(self, first, n):   # the results of jobs first .. first + n - 1 when all of them are kept, else None
        if not self.has_batch(first, n): return None
        out = []
        for i in range(n):
            k = first + i
            v = self.have[k]
            if v is None:
                rf = self.reuse_files.get(k)
                if rf is not None:
                    try:
                        with open(rf, 'rb') as fh: v = ResultUnpickler(fh).load()
                        if not (isinstance(v, tuple) and len(v) == 4): raise ValueError('not a scan result')
                    except Exception:
                        self.reuse_files.pop(k, None)
                        self.have.pop(k, None)
                        try: os.unlink(rf)
                        except OSError: pass
                        return None
                else:
                    full = self.on_disk.get(k)
                    if not full: return None
                    try: v = self._load_one(full)[k]
                    except Exception as e:
                        self.drop_file(full, e)
                        return None
            out.append(v)
        return out

def _remove(p):   # a file, or a folder with what is in it
    if os.path.isdir(p) and not os.path.islink(p): __import__('shutil').rmtree(p)
    else: os.unlink(p)

class Refused(pickle.UnpicklingError): pass   # ResultUnpickler: a class not on its allow-list

class ResultUnpickler(pickle.Unpickler):
    """Reads ScanCache's files, which may sit on shared storage (the phone's /storage/emulated/0) where other apps can write: it builds only the types a scan
    result holds (dicts, tuples, sets, bytes, strings and numbers need no class; Unity type trees are unityfs.Node) and refuses any other, so a planted file
    cannot name a function to call"""
    ALLOWED = {('builtins', 'set'), ('builtins', 'frozenset'), ('builtins', 'bytearray'), ('unityfs', 'Node')}
    def find_class(self, module, name):
        if (module, name) not in self.ALLOWED: raise Refused(f'{module}.{name} is not a type a scan result holds')
        return getattr(__import__(module), name)

_CLOSURE = {}
def import_closure(start, folders):
    """The Python files of folders that start imports, directly or through each other: every import statement (inside functions too) and __import__ with a
    literal name, resolved by file name in each folder (every match, so a name in two folders counts both). A module loaded by path or by a name built at
    run time is not followed (none is in the split today; peanuts/tests/test_split_digest_closure.py fails on a new one). A file that cannot be read or
    parsed makes it every module of the folders, the wider digest of before"""
    import ast
    key = (start, tuple(folders))
    if key in _CLOSURE: return _CLOSURE[key]
    seen, todo = set(), [start]
    while todo:
        f = todo.pop()
        if f in seen: continue
        seen.add(f)
        try:
            with open(f, encoding='utf-8', errors='replace') as fh: tree = ast.parse(fh.read())
        except (OSError, SyntaxError, ValueError, RecursionError):   # never a smaller digest by accident: every module of the folders, as before
            _CLOSURE[key] = sorted({os.path.join(d, x) for d in folders if os.path.isdir(d) for x in os.listdir(d) if x.endswith('.py')} | {start},
                                   key=lambda x: (os.path.basename(x), x))
            return _CLOSURE[key]
        for n in ast.walk(tree):
            names = [a.name for a in n.names] if isinstance(n, ast.Import) else [n.module] if isinstance(n, ast.ImportFrom) and n.module and not n.level else []
            if isinstance(n, ast.Call) and getattr(n.func, 'id', None) == '__import__' and n.args and isinstance(n.args[0], ast.Constant) \
                    and isinstance(n.args[0].value, str):
                names.append(n.args[0].value)
            for m in names:
                for d in folders:
                    g = os.path.join(d, m.split('.')[0] + '.py')
                    if os.path.isfile(g): todo.append(g)
    _CLOSURE[key] = sorted(seen, key=lambda x: (os.path.basename(x), x))
    return _CLOSURE[key]

def digest_sources():
    """The files a scan's results depend on besides the inputs: shader_split.py and every module of this folder, dm/tools and dm/games it imports (import_closure:
    romfs, unityfs, uepak, cpk, frostbite, smash_arc, profile_guess, game, nso, ...; a tool the split never imports, such as docs_patches.py, does not start
    the scan over) and what the scan reads of the game's profile: game.tsv (the shader_* keys:
    source groups, key skip; modules) and the profile's Python. Not its other tables: the split writes those (shader_map.tsv ...) or never reads them (README,
    c1_full.tsv, cb_extent.tsv, the shader build's tables); shader_facts_manual.tsv is merged into the outputs after the scan"""
    here = os.path.abspath(os.path.dirname(os.path.abspath(__file__)))
    folders = [here] + [os.path.normpath(os.path.join(here, x)) for x in ('../../tools', '../../games', '../../peanuts')]   # dm/peanuts: nsp_romfs.py (romfs.py)
    out = list(import_closure(os.path.abspath(__file__), folders))
    prof = str(GAME.dir)
    out += [os.path.join(prof, f) for f in sorted(os.listdir(prof)) if f == 'game.tsv' or f.endswith('.py')]
    return out

def scan_digest(argv, jobs, sources=None):
    """ScanCache's digest: the split's arguments and environment (with DM_PACKER_COMMIT, the app's commit on the phone), every job (with its file's size and
    modification time) and the content of the tools and the profile (digest_sources)"""
    h = hashlib.sha256()
    h.update(repr((argv, [os.environ.get(k) for k in ('DM_GAME', 'DM_GLSLC_CAPTURE', 'DM_UE_SHADERS', 'DM_PACKER_COMMIT', 'DM_NRO_DIR', 'DM_SPLIT_DECODER')])).encode())   # PEANUTS: DM_SPLIT_DECODER (ooz_split.py): ooz's results apart
    for j in jobs:
        try: st = os.stat(j[0]); t = (st.st_size, st.st_mtime_ns)
        except OSError: t = None
        h.update(repr((j, t)).encode())
    if KEEP is not None: h.update(('\0keep\0' + ','.join(sorted(KEEP))).encode())   # DM_SPLIT_SELECTED: which shaders' code the results hold
    for p in digest_sources() if sources is None else sources:
        h.update(f'\0{os.path.basename(p)}\0'.encode())
        with open(p, 'rb') as f: h.update(hashlib.sha256(f.read()).digest())
    return h.hexdigest()

def pn_split():   # PEANUTS: dm/peanuts/reuse/split_reuse.py (issue #120): the scan results of unchanged game files, kept across builds; None on a computer (no PN_REUSE_DIR) or with PN_REUSE=0
    if os.environ.get('PN_REUSE') == '0' or not os.environ.get('PN_REUSE_DIR'): return None
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../peanuts/reuse'))
    import split_reuse
    return split_reuse

def pooled(ex, jobs, total, start=0, chunk=1, cache=None, pn=None, sink=None, workers=None):   # PEANUTS: pn (split_reuse.Context)
    """scan_file over jobs in the pool, the results in job order, with a 'progress: <done>/<total>' line at most twice a second (the NSP script shows it as
    the stage's count). The count is of the jobs finished in any order: counted in order it would stall behind one slow archive range while the others finish.
    start is the index of the first job among all the split's jobs (the count's start and ScanCache's keys); batches the cache holds whole are not scanned again.
    When sink is given, each result is handed to sink(r) in job order as soon as its batch is ready instead of holding all results in memory"""
    cache = cache or ScanCache(None)
    if pn: pn.fill(cache, jobs, start, chunk)   # PEANUTS: kept results of unchanged files into the cache (split_reuse.py)
    batches = pn.batches(jobs, start, chunk, cache) if pn and not pn.off else [(start + i, jobs[i:i + chunk]) for i in range(0, len(jobs), chunk)]   # PEANUTS: pn: each kept job a batch of its own
    stream = sink is not None and (not pn or hasattr(pn, 'record'))
    if stream:
        from collections import deque
        is_cached = {first for first, b in batches if cache.has_batch(first, len(b))}
        done, shown = start + sum(len(b) for first, b in batches if first in is_cached), 0.0
        if is_cached: print(f'progress: {done}/{total}', flush=True); shown = time.monotonic()
        todo = deque((first, b) for first, b in batches if first not in is_cached)
        ready, next_idx = {}, 0
        def drain():
            nonlocal next_idx, done
            while next_idx < len(batches):
                first, b = batches[next_idx]
                if first in is_cached:
                    r = cache.cached(first, len(b))
                    if r is None:
                        requeue = []
                        for f_i, b_i in batches[next_idx:]:
                            if f_i in is_cached and (f_i == first or not cache.has_batch(f_i, len(b_i))):
                                is_cached.discard(f_i)
                                done -= len(b_i)
                                for i in range(len(b_i)):
                                    cache.have.pop(f_i + i, None)
                                    cache.on_disk.pop(f_i + i, None)
                                    cache.reuse_files.pop(f_i + i, None)
                                    if pn and not pn.off: pn.unfill(f_i + i)
                                requeue.append((f_i, b_i))
                        merged = sorted([*requeue, *todo], key=lambda t: t[0])
                        todo.clear()
                        todo.extend(merged)
                        break
                    is_cached.discard(first)
                elif first in ready:
                    r = ready.pop(first)
                else:
                    break
                for j, item in enumerate(r):
                    sink(item)
                    if pn and not pn.off: pn.record(first + j - start, item, start)
                next_idx += 1
        try:
            global AT
            limit = max((workers or getattr(ex, '_max_workers', 4)) * 2, 4)
            if pn and not pn.off and pn.expect:   # verify sampled reuse files first so Stale raises before sink() mutates caller state
                check_todo, rest = deque(), deque()
                for first, b in todo:
                    (check_todo if any((first + j - start) in pn.expect for j in range(len(b))) else rest).append((first, b))
                todo = rest
                if isinstance(ex, InProcess):
                    while check_todo:
                        first, b = check_todo.popleft()
                        AT = (done, total)
                        r = scan_batch(b); cache.add(first, r); done += len(b)
                        for j, item in enumerate(r): pn.verify(jobs, first + j - start, item)
                        if cache.d: cache.flush()
                        if cache.d and cache.has_batch(first, len(r)): is_cached.add(first)
                        else: ready[first] = r
                        if done == start + len(jobs) or time.monotonic() - shown >= 0.5: print(f'progress: {done}/{total}', flush=True); shown = time.monotonic()
                else:
                    c_futures = {}
                    while c_futures or check_todo:
                        while check_todo and len(c_futures) < limit:
                            first, b = check_todo.popleft()
                            c_futures[ex.submit(scan_batch_spilled, b)] = first
                        finished, _ = cf.wait(c_futures, timeout=0.5, return_when=cf.FIRST_COMPLETED)
                        for f in finished:
                            first = c_futures.pop(f)
                            r = unspill(f.result()); cache.add(first, r); done += len(r)
                            for j, item in enumerate(r): pn.verify(jobs, first + j - start, item)
                            if cache.d: cache.flush()
                            if cache.d and cache.has_batch(first, len(r)): is_cached.add(first)
                            else: ready[first] = r
                        if not (c_futures or check_todo) or time.monotonic() - shown >= 0.5: print(f'progress: {done}/{total}', flush=True); shown = time.monotonic()
                pn.check_verified()
            drain()
            if isinstance(ex, InProcess):
                while todo:
                    first, b = todo.popleft()
                    AT = (done, total)
                    r = scan_batch(b); cache.add(first, r); done += len(b)
                    ready[first] = r; drain()
                    if done == start + len(jobs) or time.monotonic() - shown >= 0.5: print(f'progress: {done}/{total}', flush=True); shown = time.monotonic()
            else:
                futures = {}
                def refill():
                    while todo:
                        if len(futures) + len(ready) >= limit:
                            if next_idx >= len(batches) or todo[0][0] != batches[next_idx][0]:
                                break
                        first, b = todo.popleft()
                        futures[ex.submit(scan_batch_spilled, b)] = first
                refill()
                while futures or todo:   # a timed wait, not as_completed: the count is shown every half second even while one slow range is all that is left
                    if not futures:
                        refill()
                        continue
                    finished, _ = cf.wait(futures, timeout=0.5, return_when=cf.FIRST_COMPLETED)
                    for f in finished:   # each result into the cache as it comes
                        first = futures.pop(f)
                        r = unspill(f.result()); cache.add(first, r); done += len(r)
                        ready[first] = r
                    drain(); refill()
                    if not (futures or todo) or time.monotonic() - shown >= 0.5: print(f'progress: {done}/{total}', flush=True); shown = time.monotonic()
            drain()
        finally:
            AT = None
            cache.flush()   # also on an interrupt (KeyboardInterrupt): what finished is kept
            cache.drop_loaded()
        if pn and not pn.off: pn.finish(jobs)
        return []
    kept = cache.cached_all(batches)
    done, shown = start + sum(len(r) for r in kept.values()), 0.0
    if kept: print(f'progress: {done}/{total}', flush=True); shown = time.monotonic()
    todo = [(first, b) for first, b in batches if first not in kept]
    try:
        if isinstance(ex, InProcess):
            for first, b in todo:
                AT = (done, total)
                kept[first] = r = scan_batch(b); cache.add(first, r); done += len(b)
                if done == start + len(jobs) or time.monotonic() - shown >= 0.5: print(f'progress: {done}/{total}', flush=True); shown = time.monotonic()
        else:
            futures = {ex.submit(scan_batch_spilled, b): first for first, b in todo}
            pending = set(futures)
            while pending:   # a timed wait, not as_completed: the count is shown every half second even while one slow range is all that is left
                finished, pending = cf.wait(pending, timeout=0.5, return_when=cf.FIRST_COMPLETED)
                for f in finished:   # each result into the cache as it comes
                    kept[futures[f]] = r = unspill(f.result()); cache.add(futures[f], r); done += len(r)
                if not pending or time.monotonic() - shown >= 0.5: print(f'progress: {done}/{total}', flush=True); shown = time.monotonic()
    finally:
        AT = None
        cache.flush()   # also on an interrupt (KeyboardInterrupt): what finished is kept
        cache.drop_loaded()
    out = [r for first, _ in batches for r in kept[first]]   # PEANUTS: named, for pn below
    if pn: pn.store(jobs, out, start)   # PEANUTS: the new results kept; split_reuse.Stale when a file scanned to check differs from its kept result
    return out


# PEANUTS begin: a list argument (RomFS, main, DLC) whose paths may hold a comma. The lists were split at every ',', so one game file named with a comma
# ("Yoru, Tomosu [0100C2901153C000].nup", or a folder above it) became two paths that do not exist and the split stopped with FileNotFoundError.
LIST_SEP = '\x1f'   # ASCII unit separator: not a character of a Windows file name, and not one anybody types into a POSIX one

def path_list(arg):
    """The paths of a list argument: parted at LIST_SEP when it has one; else the argument whole when it names something that is there (a file, a folder, a
    node of a .nup: what the phone's split and pack_android.py pass, one path each); else parted at ',' as before (scripts/build_ipa_from_nsp.py's lists)"""
    if LIST_SEP in arg: return arg.split(LIST_SEP)
    try: there = os.path.exists(arg)
    except ValueError: there = False   # a list whose first part names a file that is no .nup
    return [arg] if there else arg.split(',')


INDEXED = re.compile(r'([0-9]+)=(.+)', re.S)   # an add-on root with its index: pack_android.py's <index>=<root>

def dlc_roots(arg):
    """[(name, root)] of the DLC argument. An add-on's files are tagged aoc/<name>/..., its index (the name the profile's tables and the host's DM_AOC_DIR give
    it): an entry <index>=<root> that names nothing there gives it (pack_android.py, whose roots end in romfs: <file>.nup:addon/<title ID>/romfs,
    dlc/<title ID>/0/romfs), and a list of those is parted at LIST_SEP only; else None, the root's own name (the phone's nsp-direct.tsv:aoc/<index>, the Mac
    script's aoc/<index>.img), the list read by path_list as before"""
    def indexed(e):
        try: return INDEXED.fullmatch(e) if not os.path.exists(e) else None
        except ValueError: return None   # a list whose first part names a file that is no .nup (path_list)
    parts = arg.split(LIST_SEP) if indexed(arg.split(LIST_SEP)[0]) else path_list(arg)
    return [(m[1], m[2]) if (m := indexed(e)) else (None, e) for e in parts]
# PEANUTS end


# PEANUTS begin: the split with the ooz Oodle decoder first, when one is given (ooz_split.py), and with the game's own decoder again when ooz's output is not
# the profile's: its tables differ from the profile's, or the split stopped while ooz was in use. ooz's output is written only once its tables are the profile's
def main():
    import ooz_split
    prof, mains = GAME.table('shader_map.tsv'), path_list(sys.argv[2])
    try:
        if not ooz_split.begin(prof, mains, os.environ.get('DM_SPLIT_RESUME')): return save(*split_once())
        try:
            out, paths = split_once()
            why = ooz_check(out, paths, mains) if ooz_split.fallback() else None   # without a game decoder (the PC builder) pack_android.py checks the keys, as before
        except (Exception, SystemExit) as e:   # red() is a SystemExit; an interrupt (KeyboardInterrupt: the app's stop) is not caught
            if isinstance(e, MemoryError) or not ooz_split.fallback(): raise
            why = str(e) if isinstance(e, OozDiffers) else 'the split stopped: ' + (str(e).removeprefix('[RED] ') if isinstance(e, SystemExit) else f'{type(e).__name__}: {e}')[:500]
        if why is None: return save(out, paths)
        oodle_close()
        ooz_split.off(why, prof, mains)
        save(*split_once())
    finally:
        oodle_close(); ooz_split.end()

def ooz_check(out, paths, mains):
    """None when the tables of a split whose Oodle streams the ooz worker decoded are the profile's (profile_differs: byte for byte, but for the keys
    shader_optional.tsv or the other listed versions give to another build), else why not"""
    if not os.path.isfile(GAME.table('shader_map.tsv')): return 'the profile has no shader_map.tsv'
    why = profile_differs(out, paths[3], paths[4], single_shader_version(mains))
    if why: return f'it {why}'
    print('split: decoded with the ooz worker; its tables are the profile\'s', flush=True)
    return None

def oodle_close():
    """The Oodle worker of this process goes (oodle_ask starts the next one from the environment as it is then)"""
    global _OODLE
    if _OODLE:
        p, err = _OODLE; _OODLE = None
        try: p.stdin.close(); p.wait(10)
        except Exception: p.kill()
        err.close()

def save(out, paths):
    pkg, mapout, factsout, pairsout, psopairsout = paths
    stage('saving the shaders found')
    write_outputs(out, pkg, mapout, factsout, pairsout, psopairsout)
    if d := os.environ.get('DM_SPLIT_DIFF_DIR'):   # PEANUTS: the tables written, kept as final.<name> (a profile regenerated from a device's full scan: the build deletes its own copies)
        import shutil
        os.makedirs(d, exist_ok=True)
        for p in (mapout, factsout, pairsout, psopairsout):
            if p and os.path.isfile(p): shutil.copyfile(p, os.path.join(d, 'final.' + os.path.basename(p)))
# PEANUTS end

def split_once():   # PEANUTS: was main(); its outputs are written by save
    romfs_l, main_l, pkg, mapout, factsout = sys.argv[1:6]
    pairsout = sys.argv[6] if len(sys.argv) > 6 else None
    psopairsout = sys.argv[7] if len(sys.argv) > 7 else None   # pso_pairs.tsv: supplemental BAHS program variations and legacy Unity pass-input covers
    if len(sys.argv) > 8 and sys.argv[8] == '--dump':   # PEANUTS (#1570): the add-ons the game dump holds (a folder or a .nup), found by pack_dump, each with its index
        if len(sys.argv) != 10: red('--dump requires one game dump path')
        from pathlib import Path
        sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
        import pack_dump
        try: app, _, found = pack_dump.scan(Path(sys.argv[9]))
        except pack_dump.Error as e: red(str(e))
        addons = [(str(pack_dump.dlc_index(tid, app)), str(found[tid])) for tid in sorted(found)]
    else:   # extra content has no ExeFS; each root is the extracted DLC index, or is given it (dlc_roots) (PEANUTS: path_list, was split(','))
        addons = dlc_roots(sys.argv[8]) if len(sys.argv) > 8 and sys.argv[8] else []
    dlc_n, dlc_v = zip(*addons) if addons else ((), ())
    # Several versions (base game + update): the RomFS and main arguments are comma-separated and paired one to one; the output is their union (keys are content hashes, shaders shared by versions appear once).
    # The first version's source column is unchanged; later versions are prefixed with their workspace directory name (e.g. v327680): /v327680/Shader/…, main@v327680. They sort after the first version, so existing rows keep their package indices.
    romfs_v, main_v = [nup.default_romfs(r) for r in path_list(romfs_l)], path_list(main_l)   # PEANUTS: path_list (was split(',')): a path may hold a comma
    dlc_v = [nup.default_romfs(root) for _, root in addons]
    if len(romfs_v) != len(main_v): red(f'{len(romfs_v)} RomFS and {len(main_v)} main: they must pair one to one')
    os.environ['DM_SPLIT_MAINS'] = '\n'.join(main_v[::-1])   # PEANUTS: the newest main first, for the readers that need main in the pool's workers (ea_main_image)
    files, results, common, dumps, nros = [], [], None, [], []
    ue_archived = False   # PEANUTS: the decoded shader code archives were taken (scan_jobs: ue_archived_files)
    for i, (romfs, mainnso) in enumerate(zip(romfs_v, main_v)):
        tag = os.path.basename(os.path.dirname(os.path.abspath(romfs))) if i else ''
        stage('listing the game\'s files')
        files += sorted(((os.path.join(dp, f), (tag + '/' if tag else '') + posix_rel(os.path.join(dp, f), romfs)) for dp, _, fs in os.walk(romfs) for f in fs), key=lambda t: t[1])   # by the '/' path: the same order on every system
        stage('reading the game\'s code')  # PEANUTS: build text in the player's words (0.1.8)
        img = nso_image(mainnso)
        stage('looking for shaders in the game\'s code')
        if not i:
            import unityfs
            try: common = unityfs.common_strings(img)
            except ValueError: common = None   # not a Unity game
        found = []; scan_blob(img, 'main' + ('@' + tag if tag else ''), found)
        found += glslc_shaders(img, 'main' + ('@' + tag if tag else ''), need=False)
        found += tfxo_streams(img, 'main' + ('@' + tag if tag else ''))   # YEBIS's effect file, a zlib stream in main (Pokémon Sword)
        found += retro_main_forms(img, 'main' + ('@' + tag if tag else ''))   # Retro's startup material archive, LZSS in main (Donkey Kong Country: Tropical Freeze)
        found += shader_readers.scan_main(_SS, img, 'main' + ('@' + tag if tag else ''))   # the readers of main's own data: shader_readers.py MAIN (ssr_<name>.py)
        found += raw_shaders(img, 'main' + ('@' + tag if tag else ''), {c[:struct.unpack_from('<I', c, 0x20)[0]] for _, _, c, _ in found})   # compared at their own length, as raw_shaders reads them
        # NROs the game decodes at run time (Mario Tennis Fever: main is a boot stub, and the real code's data holds 11 shaders the game draws its UI and sky with): scanned like main, as no RomFS file holds them
        if not i:
            nros = runtime_nros(romfs, mainnso)
            for n, body in nros: scan_blob(body, f'main/{n}', found)
        # GLSLC outputs the game compiles at run time, captured on the Mac (hle_glslc.c): <version dir>/glslc_capture, or DM_GLSLC_CAPTURE. A game needs them when main holds GLSL sources and
        # calls glslcCompile in a module it loads (Fire Emblem: Three Houses; profile_guess.py shader_sources). Captain Toad: Treasure Tracker imports it with agl's GLSL sources, but no module defines it
        cap = os.environ.get('DM_GLSLC_CAPTURE') or os.path.join(os.path.dirname(os.path.abspath(romfs)), 'glslc_capture')
        names = sorted(f for f in os.listdir(cap) if f.endswith('.glslc') and not f.startswith('._')) if os.path.isdir(cap) else []   # AppleDouble metadata beside captures on external drives
        if not names and glsl_sources(img) and 'glslcCompile' in main_imports(img) and glslc_module(os.path.dirname(os.path.abspath(mainnso))):
            print(f'[RED] main holds GLSL sources and imports glslcCompile, but there are no captured GLSLC outputs in {cap}: the shaders the game compiles at run time will have no translation', flush=True)
        for nm in names: found += glslc_shaders(open(os.path.join(cap, nm), 'rb').read(), f'/glslc_capture/{nm}')
        # Shaders the host saved because the map did not have them (DM_NVN_SHDUMP, nvn_dumps): <version dir>/nvn_shdump, or DM_NVN_SHDUMP_DIR. Taken last, after every
        # file (below): a saved copy has only the control bytes the host keeps, so a shader a file also holds takes the file's copy
        dumps += nvn_dumps(os.environ.get('DM_NVN_SHDUMP_DIR') or os.path.join(os.path.dirname(os.path.abspath(romfs)), 'nvn_shdump'))
        # Unreal Engine shader code archives decoded on the Mac (uepak.py): <version dir>/ue_shaders, or DM_UE_SHADERS; needed when the RomFS has Unreal paks
        ued = os.environ.get('DM_UE_SHADERS') or os.path.join(os.path.dirname(os.path.abspath(romfs)), 'ue_shaders')
        names = sorted(f for f in os.listdir(ued) if f.endswith('.ushaderbytecode') and not f.startswith('._')) if os.path.isdir(ued) else []   # PEANUTS(upstream-candidate): AppleDouble metadata, not decoded shader archives
        v1_names = []
        if not names:   # PEANUTS: version 1 archives (UE 4.20, Spyro Reignited Trilogy), zlib-compressed: decoded here, on the PC and on the phone alike (uepak.v1_archives)
            v1 = uepak.v1_archives(romfs, mains=[mainnso])
            for nm, b in v1: found += ue_shaders(b, f'/ue_shaders/{nm}')
            names = v1_names = [nm for nm, _ in v1]
        if not names:
            # PEANUTS: test for the archive itself. IoStore can hold a library beside a pak containing only other assets.
            try: needs_archives = uepak.unreal_paks(romfs, inline=False, mains=[mainnso]) or uepak.io_shader_tocs(romfs)
            except ImportError as e: red(f'the RomFS has Unreal paks whose index is encrypted, and this Python has no AES to read it with ({e}): the Peanuts builder makes the module (peanuts-build, peanuts-docs/development/BUILDER.md); pack_android.py run by hand needs its folder in PYTHONPATH')
            if needs_archives and os.environ.get('DM_UE_DECODE'):
                import ue_ondevice
                ued = ue_ondevice.decode(romfs, mainnso, os.environ['DM_UE_DECODE'])
                names = sorted(f for f in os.listdir(ued) if f.endswith('.ushaderbytecode') and not f.startswith('._'))
            if needs_archives and not names:
                red(f'the RomFS has Unreal shader archives, but there are no decoded shader code archives in {ued} (the NSP script writes them)')
        for nm in names:
            if nm not in v1_names: found += ue_shaders(open(os.path.join(ued, nm), 'rb').read(), f'/ue_shaders/{nm}')   # PEANUTS: v1_names were taken above
        ue_archived = ue_archived or bool(names)   # PEANUTS
        results.append(('main', last_entries(found), var_pairs(found), {}))
    for given, romfs in zip(dlc_n, dlc_v):
        name = os.path.basename(os.path.normpath(romfs))
        tag = 'aoc/' + (given or (name.removesuffix('.img') if is_image(romfs) else name))
        files += sorted(((os.path.join(dp, f), tag + '/' + posix_rel(os.path.join(dp, f), romfs)) for dp, _, fs in os.walk(romfs) for f in fs), key=lambda t: t[1])   # by the '/' path: the same order on every system
    zdicts = {k: v for r in romfs_v + dlc_v for k, v in zs_dicts(r).items()}   # Tears of the Kingdom's zstd dictionaries (zs_dicts)
    J = int(os.environ.get('J', '8'))
    rd = os.environ.get('DM_SPLIT_RESUME')   # the phone's split (PackService): kept results from a stopped run
    # the inputs only (RomFS, main and DLC; not the output paths), and main's size and time with the jobs: main gives Unity's common strings to every scan. With --dump
    # (#1570) the add-ons it found, each with its index (the index tags their files); else the argument as given, so a kept split of such a call stays valid
    inputs = sys.argv[1:3] + ([f'{n}={r}' for n, r in zip(dlc_n, dlc_v)] if sys.argv[8:9] == ['--dump'] else sys.argv[8:])
    mains = [(m, 'main') for m in main_v]
    targeted = os.environ.get('DM_SPLIT_TARGETED') == '1'
    out = None
    if targeted:
        version = single_shader_version(main_v)   # PEANUTS: a profile can combine several builds while Prepare splits just one
        want, why = profile_files(files, main_v, version)   # PEANUTS: use the active version's unprefixed RomFS paths
        if rd:   # PEANUTS: on-device split support (see file header) — the direct, the targeted and the full scan keep their results apart, so a scan the one before fell back to resumes as that scan
            os.makedirs(rd, exist_ok=True)
            for f in os.listdir(rd):
                if f not in ('direct', 'targeted', 'full', 'direct.failed', 'targeted.failed'): _remove(os.path.join(rd, f))   # an older split's results, kept in the folder itself (direct/*.failed: PEANUTS)
        if want is not None:
            big, todo = scan_jobs(files, want, main_v, nros, ue_archived=ue_archived)   # PEANUTS: ue_archived
            dg = scan_digest(inputs, big + todo + mains)
            if not (rd and os.path.isfile(tf := os.path.join(rd, 'targeted.failed')) and open(tf).read().strip() == dg):   # PEANUTS: not on a rerun that an earlier run's targeted.failed sends to the full scan, as before the modes loop
                print(f'targeted split: {len(want):,} of {len(files):,} RomFS files hold the shaders of the profile\'s shader_map.tsv (main build {", ".join(cast(str, build_id(m)) for m in main_v)}); only these are scanned', flush=True)
            # PEANUTS: on-device split support (see file header) — the direct scan first (DM_SPLIT_DIRECT: the recorded containers of each file, direct_targets), the targeted
            # scan of the whole files when its tables differ; each keeps its own results and its own 'failed' digest (ScanCache's digest with the containers, as the results hold other shaders)
            modes: list[tuple[str, dict | None, str]] = [('targeted', None, dg)]   # PEANUTS(upstream-candidate): direct mode carries its container table
            if os.environ.get('DM_SPLIT_DIRECT') == '1' and (dt := direct_targets(todo)):
                modes.insert(0, ('direct', dt, hashlib.sha256((dg + repr(sorted(dt.items()))).encode()).hexdigest()))
            for mode, direct, mdg in modes:
                failed = os.path.join(rd, mode + '.failed') if rd else None
                if failed and os.path.isfile(failed) and open(failed).read().strip() == mdg: why = f'the {mode} scan\'s tables were found to differ from the profile\'s by an earlier run on these inputs'; continue
                if direct: print(f'direct split: {len(direct):,} of {len(todo):,} file jobs read only their recorded containers ({sum(len(t) for t, _ in direct.values()):,} containers, DM_SPLIT_DIRECT); the other {len(todo) - len(direct):,} and the {len(big):,} archive jobs are scanned whole', flush=True)
                stage(f'reading the {len(want):,} files that hold shaders')
                try:
                    out = split_tables(list(results), big, todo, dumps, J, common, zdicts, ScanCache(os.path.join(rd, mode), mdg) if rd else None, targeted=True, direct=direct)
                    stage('comparing the shaders found with the app\'s list')
                    why = profile_differs(out, pairsout, psopairsout, version)   # PEANUTS: compare with the profile's active version
                except Fallback as e: why = str(e)
                if not why:   # PEANUTS: a single version can reorder the union profile's records and relocate their sources
                    agreement = f'its tables match the profile for {version}' if version else "its tables are the profile's, byte for byte"   # PEANUTS
                    print(f'{mode} split: {agreement}', flush=True); break   # PEANUTS
                out = None; why = f'the {mode} scan ' + why
                if failed:
                    with open(failed, 'w') as f: f.write(mdg + '\n')
                if mode == modes[-1][0] and ooz_fallback(): raise OozDiffers(why)   # PEANUTS: not a full scan with ooz: main runs the split again with the game's own decoder
                if mode != modes[-1][0]: print(f'{mode} split: not taken, {why}: the whole files are scanned', flush=True)
        if out is None: print(f'targeted split: not taken, {why}: every file is scanned', flush=True)
    if out is None:
        print(f'split: looking for archives among {len(files):,} RomFS files', flush=True)   # each file is opened (zip_jobs): a minute or more on a large RomFS, before the first progress line
        stage(f'looking for packed files among {len(files):,} files')
        big, todo = scan_jobs(files, mains=main_v, nros=nros, ue_archived=ue_archived)   # PEANUTS: ue_archived
        stage(f'reading all {len(files):,} of the game\'s files')
        cd = (os.path.join(rd, 'full') if targeted else rd) if rd else None
        out = split_tables(list(results), big, todo, dumps, J, common, zdicts, ScanCache(cd, scan_digest(inputs, big + todo + mains)) if cd else None)
    return out, (pkg, mapout, factsout, pairsout, psopairsout)   # PEANUTS: written by save (main)

class Fallback(Exception): pass   # the targeted scan cannot give the full scan's outputs (split_tables)
class OozDiffers(Exception): pass   # PEANUTS: the targeted scan's tables differ from the profile's, and the ooz worker decoded some of its streams (main)
def ooz_fallback():   # PEANUTS: ooz_split.py
    import ooz_split
    return ooz_split.fallback()

def build_id(path):
    """An NSO's build ID as game.tsv's build rows write it: the first 16 of the 32 bytes at header +0x40, in hex; None when it is not an NSO"""
    with open(path, 'rb') as f: h = f.read(0x60)
    return h[0x40:0x50].hex() if len(h) >= 0x60 and h[:4] == b'NSO0' else None

NOT_ROMFS = ('/glslc_capture/', '/ue_shaders/', '/nvn_shdump')   # map sources that are no RomFS file (main's have no leading '/'): main() reads them on every run

# PEANUTS begin: the source prefixes of a multi-version profile name versions of the dump, not its folders.
def single_shader_version(mains):
    versions = GAME.words('shader_versions', '')
    if len(mains) != 1 or len(versions) < 2:
        return None
    build = build_id(mains[0])
    match = [v for v, modules in GAME.builds().items() if modules.get('main') == build and v in versions]
    return match[0] if len(match) == 1 else None


def profile_source_version(source):
    m = re.match(r'(?:/|main@)(v[0-9]+)(?:/|#|$)', source)
    if not m and source.startswith('main#'):
        # PEANUTS: Breath of the Wild's combined map appends the version to the variation label.
        m = re.search(r'@(v[0-9]+)$', source)
    return m[1] if m else None


def source_for_version(source, version):
    if version and source.startswith(f'/{version}/'):
        return source[len(version) + 1:]
    return source


def version_map_rows(text):
    # The key already hashes the shader record. Its package index and source location can differ between the union scan and a single build.
    rows = []
    for line in tables_data(text):
        c = line.split('\t')
        rows.append('\t'.join(c[:1] + c[2:4] + c[5:]) if len(c) > 4 and c[0].endswith('.bin') else line)
    return sorted(rows)


def optional_in_other_versions(others):
    path = GAME.table('shader_optional.tsv')
    if not others or not os.path.isfile(path):
        return set()
    keys = set()
    with open(path, encoding='utf-8') as f:
        for line in f:
            key, _, note = line.strip().partition('\t')
            m = re.search(r'\((v[0-9]+)\) only$', note)
            if m and m[1] in others:
                keys.add(key)
    return keys
# PEANUTS end


def profile_files(files, main_v, version=None):
    """DM_SPLIT_TARGETED=1 (the phone's split, pack_android.py's): the RomFS files that hold the shaders of the profile's shader_map.tsv, when each main's build is one
    of the profile's build rows. A map row's source names where its key first appears: a RomFS file, or a member inside one ('/Lib/agl/agl_resource.sarc.zs/agl_technique_pfx.sharcb#BAHS@...'
    is in the RomFS file Lib/agl/agl_resource.sarc.zs), with the scan's version tags (v327680/..., aoc/...). Its file is the prefix of the source, ending at a '/' or '#'
    or the end, that is a file of the dump. With them the files of the profile's shader_files.tsv, when it has one. → ({relative path}, None), or (None, why the
    targeted scan is not taken)"""
    m = GAME.table('shader_map.tsv')
    if not os.path.isfile(m): return None, 'the profile has no shader_map.tsv'
    # PEANUTS: an executable can be registered for rewriting without its RomFS having contributed to the shader map.
    builds = GAME.builds()
    versions = set(GAME.words('shader_versions', ''))
    known = {b['main'] for b in builds.values() if 'main' in b}
    unprofiled = {b['main'] for v, b in builds.items() if versions and v not in versions and 'main' in b}
    for p in main_v:
        b = build_id(p)
        if b not in known: return None, f'main\'s build {b} is not one the profile was made from ({", ".join(sorted(known)) or "it has no build rows"})'
        if b in unprofiled: return None, f'main\'s build {b} belongs to a version outside the profile\'s shader_versions'
    # PEANUTS begin: resolve the active version's paths without treating a missing required shader as optional.
    other_versions = versions - {version} if version else set()
    optional = optional_in_other_versions(other_versions)
    required_sources, named = {}, False   # named: the map has a shader row at all, wherever its source is
    with open(m, encoding='utf-8') as f:
        for ln in f:
            c = ln.rstrip('\n').split('\t')
            named = named or (len(c) > 4 and c[0].endswith('.bin'))
            if len(c) > 4 and c[0].endswith('.bin') and c[4].startswith('/') and not c[4].startswith(NOT_ROMFS):
                required_sources[c[4]] = required_sources.get(c[4], False) or c[3] not in optional
    rels, want = {r for _, r in files}, set()
    for source, required in required_sources.items():
        s = source_for_version(source, version)[1:]
        # Unity names a member after ':' and Diablo III records a CPK entry's offset as '@0x...'.
        boundaries = [m.start() for m in re.finditer(r'[/#:]|@0x[0-9a-f]+', s)] + [len(s)]
        r = next((s[:i] for i in reversed(boundaries) if s[:i] in rels), None)
        if r is None:
            if profile_source_version(source) in other_versions or not required:
                continue
            return None, f'the profile\'s shader_map.tsv names {source}, and the dump has no such file'
        want.add(r)
    # PEANUTS end
    # the files that hold only copies of shaders found earlier name no row's source, but their variations can pair them anew (Donkey Kong Bananza: 42 of its 15,576
    # pairs): the profile's shader_files.tsv (a full split's, DM_SPLIT_FILES) lists every file a shader was found in. One it names that the dump lacks is passed over:
    # the comparison with the profile's tables decides
    fl = GAME.table('shader_files.tsv')
    if os.path.isfile(fl):
        with open(fl, encoding='utf-8') as f: want |= {r for ln in f if not ln.startswith('#') and (r := source_for_version('/' + ln.rstrip('\n'), version)[1:]) in rels}   # PEANUTS: the full split's file list uses the map's version prefixes
    if not want and not named:   # PEANUTS: a provisional profile's empty map takes the full scan; a map whose every source is no RomFS file (/ue_shaders/, a GLSLC capture, main) reads 0 files
        return None, 'the profile\'s shader_map.tsv names no shaders (a provisional profile: the full scan finds them)'
    return want, None

def profile_differs(t, pairsout, psopairsout, version=None):
    """None when each table the targeted scan made is the profile's byte for byte (the profile's tables are a full scan's of the same build), else which is not.
    A file that holds only shaders found earlier is named in no row's source, but its variations can still pair them (var_pairs, mesh_facts): unless the profile's
    shader_files.tsv lists it, the targeted scan leaves it out, and this comparison sends such a dump to the full scan. A table the profile does not have is not compared.
    A registered build may lack keys of the map (shader_optional.tsv: Mario Kart World 1.8.0 as update 917504 lacks one agl compute program). The targeted scan reads the
    file each such key's row names, so a key it did not find is not in the dump: the profile's tables less those keys (absent_tables) are what a full scan of it makes"""
    # PEANUTS: most profiles have no optional keys. Only read their map for comparison below.
    absent = set()
    optional = optional_keys()
    other_versions = set(GAME.words('shader_versions')) - {version} if version else set()
    if optional or other_versions:
        have = {r[3] for r in t['rows']}
        with open(GAME.table('shader_map.tsv'), encoding='utf-8') as f:
            for line in f:
                c = line.split('\t')
                if len(c) > 4 and c[0].endswith('.bin') and c[3] not in have and (c[3] in optional or profile_source_version(c[4]) in other_versions):
                    absent.add(c[3])
    for name, text in (('shader_map.tsv', t['map']), ('shader_facts.tsv', t['facts']), ('shader_pairs.tsv', t['pairs'] if pairsout else None), ('pso_pairs.tsv', t['pso'] if psopairsout else None)):
        p = GAME.table(name)
        if text is None or not os.path.isfile(p): continue
        with open(p, encoding='utf-8', newline='') as f: want = absent_tables(name, f.read(), absent)
        if version and name in ('shader_pairs.tsv', 'pso_pairs.tsv'):   # PEANUTS: another build can pair two keys that are both present here
            optional_pairs = GAME.table(name.removesuffix('.tsv') + '_optional.tsv')
            if os.path.isfile(optional_pairs):
                with open(optional_pairs, encoding='utf-8') as f:
                    may_lack = {ln.rstrip('\n').split('\t', 1)[1] for ln in f if ln.startswith(version + '\t')}
                missing = may_lack.difference(tables_data(text))
                want = ''.join(ln for ln in want.splitlines(keepends=True) if ln.rstrip('\r\n') not in missing)
        compare = version_map_rows if version and name == 'shader_map.tsv' else tables_data   # PEANUTS: compare records by key even if this version's source order differs
        # the comment lines are left out: they name the game and the split's wording at the time, which a newer split or a renamed profile changes
        # (Orbitals Deluxe Edition: its map's first line named the title ID, the split now writes the game's name, and every file was scanned in full)
        if compare(want) != compare(text):   # PEANUTS: exact table comparison except a union map's record locations
            if d := os.environ.get('DM_SPLIT_DIFF_DIR'):   # PEANUTS: the targeted table and the profile's as compared, to see why a title falls back to the full scan
                os.makedirs(d, exist_ok=True)
                with open(os.path.join(d, 'targeted.' + name), 'w', encoding='utf-8', newline='') as f: f.write(text)   # PEANUTS
                with open(os.path.join(d, 'profile.' + name), 'w', encoding='utf-8', newline='') as f: f.write(want)   # PEANUTS
            return f'made a {name} that differs from the profile\'s'
    if absent:
        kinds = 'the other listed builds' if version else 'shader_optional.tsv'   # PEANUTS: a multi-version profile also records version tags in its map
        print(f'targeted split: compared with the profile\'s tables less the {len(absent)} shader(s) of {kinds} this dump does not have ({", ".join(sorted(absent)[:3])})', flush=True)
    return None

def tables_data(text):   # a table's lines less its comment lines ('#')
    return [ln for ln in text.splitlines() if not ln.startswith('#')]

def optional_keys():
    """The keys of the profile's shader_map.tsv that only some of its registered builds have (shader_optional.tsv; scripts/pack_android.py optional_keys)"""
    p = GAME.table('shader_optional.tsv')
    if not os.path.isfile(p): return set()
    with open(p, encoding='utf-8') as f: return {ln.split('\t')[0] for ln in f.read().splitlines() if ln and not ln.startswith('#')}

# PEANUTS: profile_differs collects the absent keys once for all four tables.
def absent_tables(name, text, absent):
    """A profile table as the split of a dump without the keys absent writes it: their rows left out, and in shader_map.tsv the later rows of each package
    renumbered (split_tables counts a package's rows as it writes them). The comment and header lines stay"""
    if not absent: return text
    out, idx = [], collections.Counter()
    for ln in text.splitlines(keepends=True):
        c = ln.rstrip('\n').split('\t')
        if ln.startswith('#') or len(c) < 2: out.append(ln); continue
        if name == 'shader_map.tsv':
            if len(c) <= 4 or not c[0].endswith('.bin'): out.append(ln); continue   # the column header
            if c[3] in absent: continue
            c[1] = str(idx[c[0]]); idx[c[0]] += 1; out.append('\t'.join(c) + '\n')
        elif not absent.intersection(c): out.append(ln)
    return ''.join(out)

# PEANUTS begin: Unreal paks and containers whose shaders are in the decoded shader code archives
def ue_archived_files(files, taken):
    """The Unreal paks (the pak magic near the end, uepak.magic_near_end) and IoStore containers (.utoc / .ucas) among files that ue_legacy_jobs did not take (taken): with the shader code
    archives decoded (split_once: <version dir>/ue_shaders, uepak.v1_archives, ue_ondevice.decode) their shaders are the archives', and the rest of their bytes is cooked assets, sound and
    movies. Read whole as plain files they were the full scan's largest reads and gave no shader in any profile (each of the 20 Unreal profiles with archives takes its shaders from
    /ue_shaders/ and main's NROs only): Crash Bandicoot 4's two version 9 paks are 8.5 GB, and on an 11 GB phone Android ended its full scan (a profile of another build) at 511 of 525 files,
    every retry, at J=1. → {path}"""
    return {p for p, _ in files if p not in taken and (p.endswith(('.utoc', '.ucas')) or (p.endswith('.pak') and uepak.magic_near_end(p)))}
# PEANUTS end

def scan_jobs(files, want=None, mains=(), nros=(), ue_archived=False):   # PEANUTS: ue_archived
    """The scan's jobs: (archive ranges, the other files). Each archive kind's index sees every file (a PAK's newest copy of a path, an index beside its data); with
    want, only the jobs of those files are kept, in the full scan's order. nros: the game's runtime NROs (runtime_nros), where Camelot's archive keeps its file table.
    PEANUTS: ue_archived (the decoded shader code archives were taken): the Unreal paks and containers ue_legacy_jobs leaves are not read (ue_archived_files)"""
    big = [j for p, r in files for j in (linkdata_jobs(p, r) or [])]   # Three Houses' 6.9 GB DATA1.bin: one job per range of entries, not one read of the whole file
    pak_jobs, paks = kpka_jobs(files)   # Monster Hunter Rise's PAKs: the newest copy of each path, in ranges of entries
    tr_jobs, trp = trpfs_jobs(files, targeted=want is not None)   # PEANUTS: Pokémon Legends: Z-A's Trinity packs (data.trpfs and its index data.trpfd), decoded by the game's own Oodle in the Mac host
    ue_jobs, uep = ue_legacy_jobs(files, mains=mains, names=ue_map_entries(files) if want is not None else None)   # Unreal paks with inline shaders: DRAGON QUEST XI S's legacy ones (the game's own LZ5 in the Mac host), OCTOPATH TRAVELER II's (Zlib); PEANUTS: targeted pak members only
    bd_jobs, bdts = bdt_jobs(files)   # Dark Souls Remastered's dvdbnd archives: the entries of each .bdt by its .bhd5 index, in ranges
    arc_jobs, arcs = smash_arc_jobs(files)   # Super Smash Bros. Ultimate's data.arc: its current files, in ranges
    pz_jobs, pkzs = pkz_jobs(files)   # Bayonetta 3's PKZ archives, Oodle Kraken decoded by the game's own decoder in the Mac host
    ck_jobs, cpks = cpk_jobs(files, names=cpk_map_entries(files) if want is not None else None)   # Bayonetta 2's CRI CPK archives (CRILAYLA entries); PEANUTS: targeted, the map's entries only
    # Portal's game.zip (Deflate members), Mario Tennis Fever's CRA archive, and Kirby Air Riders' PDAT archives. Each is found by its first bytes, so this opens each
    # file it is given: only the wanted ones, since none of them needs another file (Mario Kart World's 206,326 RomFS files took 29 s here on a Mac and minutes on a
    # Windows PC before the targeted scan had printed anything)
    vc_jobs, vc2ks = shader_readers.ssr_vc2k.jobs(_SS, files, want)   # Visual Concepts 2K's archives (NBA 2K26: the 0A index over the .iff ZIPs and streams)
    by_head = [f for f in (files if want is None else [f for f in files if f[1] in want]) if f[0] not in vc2ks]   # the archives 0A names are vc_jobs' only
    # PEANUTS: Plan parallel jobs for selected Diablo III packages.
    d3_jobs, d3s = d3cpk_jobs(by_head)
    cr_jobs, cras = cra_jobs(by_head, nros=nros)
    zp_jobs, zips = zip_jobs(by_head)
    ah_jobs, arhs = arh_jobs(files)   # Monolith's ARH1/ARD archives and embedded XBC1/HCPS programs
    fb_jobs, fbs = frostbite_jobs(files)   # EA SPORTS FC 27's Frostbite bundles, Oodle Leviathan decoded by the game's own decoder in the Mac host
    pd_jobs, pdats = pdat_jobs(by_head)
    mv_jobs, mvgls = mvgl_jobs(by_head)   # PEANUTS: Digimon Story Time Stranger's 64-bit MVGL archives
    tt_jobs, tts = ttdat_jobs(by_head)   # PEANUTS: LEGO CITY UNDERCOVER's TT Games DAT archives
    t2_jobs, t2s = ttarch2_jobs(by_head)
    bl_jobs, bls = shader_readers.ssr_bl.jobs(files, mains)   # PEANUTS: Tactics Ogre: Reborn's scrambled BL Shader.dat archive
    tg_jobs, tgs = shader_readers.ssr_tiger.jobs(_SS, by_head)   # Tomb Raider: Definitive Edition's TAFS .tiger sets
    id_jobs, idcls = shader_readers.ssr_idcl.jobs(_SS, by_head)   # PEANUTS: DOOM Eternal's id Tech 7 IDCL v12 .resources archives
    # PEANUTS: Schedule package ranges alongside other split jobs.
    big += pak_jobs + tr_jobs + ue_jobs + bd_jobs + arc_jobs + pz_jobs + ck_jobs + d3_jobs + cr_jobs + zp_jobs + ah_jobs + fb_jobs + pd_jobs + mv_jobs + tt_jobs + t2_jobs + bl_jobs + vc_jobs + tg_jobs + id_jobs   # PEANUTS: + mv_jobs, + tt_jobs, + id_jobs
    ue_skip = ue_archived_files(files, uep) if ue_archived else set()   # PEANUTS
    if ue_skip and want is None:
        print(f'split: {len(ue_skip):,} Unreal paks and containers ({sum(os.path.getsize(p) for p in ue_skip) / 2**30:.1f} GB) are not read: their shaders are in the decoded shader code archives', flush=True)
    files = [(p, r) for p, r in files if p not in ue_skip and not linkdata_jobs(p, r) and p not in vc2ks and p not in paks and p not in trp and p not in uep and p not in bdts and p not in arcs and p not in pkzs and p not in cpks and p not in d3s and p not in cras and p not in zips and p not in arhs and p not in fbs and p not in pdats and p not in mvgls and p not in tts and p not in t2s and p not in bls and p not in tgs and p not in idcls]   # PEANUTS: and mvgls, and tts, and idcls
    if want is not None: big, files = [j for j in big if j[1] in want], [f for f in files if f[1] in want]
    return big, files

def split_tables(results, big, files, dumps, J, common, zdicts, cache, targeted=False, direct=None):   # PEANUTS: direct= on-device split support (see file header)
    """Scans the jobs (results: main's, which come first) → the split's outputs, the tables as text: {'keys', 'order', 'rows', 'map', 'facts', 'pairs', 'pso', 'files', 'npairs', 'bad', 'summary'}.
    targeted: Fallback when a Unity serialized file wants a type tree, which a bundle the scan left out may lend. direct: the files read at their recorded containers (direct_targets, DIRECT)"""
    keys, trees, defer, bad = {}, {}, [], []
    scanned = {r for _, r, *_ in big + files}
    holding, holding_seen = [], set()
    per_src = collections.Counter(); pairs = set()
    def consume(item):
        rel, uniq, pr, extra = item
        if extra == 'defer':
            defer.append(rel)
            return
        if isinstance(extra, dict): trees.update(extra)
        elif isinstance(extra, tuple): bad.extend([extra[1]] * (extra[2] if len(extra) > 2 else 1))
        if (uniq or pr) and rel in scanned and rel not in holding_seen:
            holding_seen.add(rel); holding.append(rel)
        pairs.update(pr)
        for key, v in uniq.items():
            if key in keys:
                old = keys[key]
                if old[4][0] != v[4][0]: red(f'key {key} is the same but the control section or code area differs ({v[0]} / {old[0]})')
                if old[0].startswith('/aoc/') and not v[0].startswith('/aoc/'): per_src[group(old[0])] -= 1; keys[key] = v; per_src[group(v[0])] += 1
                continue
            keys[key] = v; per_src[group(v[0])] += 1
    for item in results: consume(item)
    del results
    # First pass: every file; Unity bundles carry type trees, and the Shader trees are collected on the way. Second pass: Unity serialized files without type trees are scanned again with the borrowed trees
    pnm = pn_split()   # PEANUTS: split_reuse.py (issue #120): the plain files' kept results
    pn = pnm.Context(common, zdicts, direct, KEEP, digest_sources(), ResultUnpickler) if pnm else None   # PEANUTS
    with pool(J, common, {}, zdicts, direct) as ex:   # PEANUTS: direct param above
        n = len(big) + len(files)
        pooled(ex, big, n, cache=cache, sink=consume, workers=J)   # PEANUTS begin: the files with pn; when a file scanned to check differs, all of them scanned again
        if pn and not pn.off:
            try:
                pooled(ex, files, n, len(big), chunk=16, cache=cache, pn=pn, sink=consume, workers=J)
            except Exception as e:
                if not (pnm and isinstance(e, pnm.Stale)): raise
                pn.forget(cache); pooled(ex, files, n, len(big), chunk=16, cache=cache, sink=consume, workers=J)
        else:
            pooled(ex, files, n, len(big), chunk=16, cache=cache, sink=consume, workers=J)   # PEANUTS end
    stage('sorting the shaders found')
    # PEANUTS: targeted, the second pass is tried too (Fire Emblem Engage's unity default resources borrow a tree the targeted bundles or KNOWN_TREES hold: the targeted scan was
    # abandoned for all 206,874 files); only a file still without a tree falls back, and the tables are compared with the profile's afterwards as always (profile_differs)
    if defer:
        # a hash no bundle supplied takes the layout unityfs.py has for it (KNOWN_TREES); only here, so files a bundle lends a tree to keep their place in the tables (Ace Attorney's built-ins)
        import unityfs
        for k in unityfs.KNOWN_TREES: trees.setdefault(k, unityfs.known_tree(*k))
        byrel = {r: p for p, r in files}
        with pool(J, common, trees, zdicts) as ex:
            again = ((scan_file((byrel[r], r)) for r in defer) if isinstance(ex, InProcess) else   # workers' large results through a file (scan_batch_spilled)
                     (x for v in ex.map(scan_batch_spilled, [[(byrel[r], r)] for r in defer]) for x in unspill(v)))
            for rel, uniq, pr, extra in again:
                if extra == 'defer' and targeted: raise Fallback(f'found Unity serialized files without type trees ({rel}), whose trees may come from files it left out')   # PEANUTS: targeted (above)
                if extra == 'defer': red(f'{rel}: Unity serialized file without type trees, and no bundle has a Shader type tree of the same hash to borrow')
                consume((rel, uniq, pr, extra))
    if dumps:
        dumps = [d for d in dumps if skey(d[2], d[3]) not in keys]
        consume(('nvn_shdump', last_entries(dumps), var_pairs(dumps), {}))
    mesh_pairs = {x for x in pairs if x[2:] in (('mesh',), ('task',))}; pairs -= mesh_pairs
    prog = {(a, b) for a, b, *t in pairs if t} - pairs; pairs = {x for x in pairs if len(x) == 2}
    sp, cover = separable_pairs(keys); pairs |= sp
    if cover: print(f'single-stage programs: {len({v for v, _ in sp}):,} vertex shaders are paired with a cover of {len(cover)} pixel shader(s) ({" ".join(cover)})')
    order = sorted(keys, key=lambda k: (group(keys[k][0]), keys[k][0], k))   # the same input gives byte-identical output
    for key in order:
        if keys[key][4][1]: red(f'key {key}: {keys[key][4][1]}')
    recs = collections.Counter(); rows = []; facts = {}; stat = collections.Counter()
    for key in order:
        where, st, ctl, code, _ = keys[key]
        name = f'{st}_{group(where)}.bin'
        rows.append((name, recs[name], STAGE_NAME[st], key, where)); recs[name] += 1; stat[st] += 1
        if st == 'cs':
            # NVN2: the thread group at +0x58 (32 1 1 in Donkey Kong Bananza's effects); shared memory taken from +0x64, not yet seen nonzero (unverified)
            at = (0x58, 0x64) if nvn2_ctl(ctl) else (0x748, 0x754)
            x, y, z = struct.unpack_from('<3I', ctl, at[0]); sh = struct.unpack_from('<I', ctl, at[1])[0]
            if not x * y * z: red(f'compute shader {key}: control +{at[0]:#x} thread group is 0 ({where})')
            facts[key] = {'local': [x, y, z], 'shared': (sh + 15) // 16 * 16}
        if st in ('ts', 'ms'): facts[key] = mesh_facts(key, st, ctl, code, keys, mesh_pairs)
    kinds = ' / '.join(k for k, hit in (('BNSH / BAHS', any('#BNSH@' in r[4] or '#BAHS@' in r[4] for r in rows)), ('Unity Shader', any('#var' in r[4] and '#PMAP@' not in r[4] and '#BNSH@' not in r[4] and '#MSHD#' not in r[4] and '#SDF#' not in r[4] and '#GLSLC@' not in r[4] and '#SNVN@' not in r[4] and '#ZFX#' not in r[4] for r in rows)),   # PEANUTS: '#ZFX#' (zfx_shaders)
                                        ('Blobfish ZFX', any('#ZFX#' in r[4] for r in rows)),   # PEANUTS: SERZ shader packages in .hvp archives (hvp_shaders)
                                        ('Retro Studios SNVN', any('#SNVN@' in r[4] for r in rows)),
                                        ('phx PMAP', any('#PMAP@' in r[4] for r in rows)), ('MSHD', any('#MSHD#' in r[4] for r in rows)), ('GLSLC', any('#GLSLC@' in r[4] for r in rows)), ('RE Engine SDF', any('#SDF#' in r[4] for r in rows)),
                                        ('MT Framework SPK', any('#MTSPK@' in r[4] for r in rows)), ('MonoGame MGFX', any('#MGFX@' in r[4] for r in rows)),
                                        ('PlatinumGames shader objects', any('#PGSO' in r[4] for r in rows)),
                                        ('Snowdrop shader objects', any('#SNOWDROP@' in r[4] for r in rows)),
                                        ('Needle', any('#NEEDLE@' in r[4] for r in rows)),
                                        *((kind, any(tag in r[4] for r in rows)) for kind, tag in shader_readers.KINDS),   # the registry's readers, in its order
                                        ('Unreal Engine shader code archives', any('#UE' in r[4] for r in rows))) if hit)
    tmap = (f'# kind: evidence  {NOTE} ({kinds} in RomFS + main) → control section + code area keys (dm/gfx/tools/shader_split.py)\n'
            '# column 5 records where each key first appears; no PC shader pairing supplied\n'
            'package\tindex\tstage\tdm_ctl_sha16\tsource\n' + ''.join('\t'.join(map(str, r)) + '\n' for r in rows))
    # Hand-written facts the machine code cannot give (the profile's shader_facts_manual.tsv, same row format) are merged over the generated ones, so the table stays reproducible
    manual = GAME.table('shader_facts_manual.tsv')
    if os.path.exists(manual):
        for ln in open(manual):
            if ln.strip() and not ln.startswith('#'): k, v = ln.rstrip('\n').split('\t', 1); facts[k] = {**facts.get(k, {}), **json.loads(v)}
    tfacts = ('# Answer table for translation queries (generated by dm/gfx/tools/shader_split.py, do not edit): key <TAB> fact JSON. No PC shader pairing supplied: only the thread group / shared memory of compute shaders (taken from the control section); other queries get the translator defaults\n'
              + ''.join(k + '\t' + json.dumps(facts[k], sort_keys=True, separators=(',', ':')) + '\n' for k in sorted(facts)))
    tpairs = ('# kind: evidence  vertex / pixel shader pairs within BNSH variations (generated by dm/gfx/tools/shader_split.py, do not edit): vertex key <TAB> pixel key\n'
              + ''.join(f'{a}\t{b}\n' for a, b in sorted(pairs)))
    tpso = ('# kind: evidence  supplemental vertex / pixel shader pairs (BAHS program variations and legacy Unity pass-input covers) for vertex output padding and the pipeline prebuild (generated by dm/gfx/tools/shader_split.py, do not edit): vertex key <TAB> pixel key\n'
            + ''.join(f'{a}\t{b}\n' for a, b in sorted(prog - pairs)))
    summary = (f'shaders: {len(rows)} (' + ', '.join(f'{STAGE_NAME[s]} {n}' for s, n in sorted(stat.items())) + '); sources ' + ', '.join(f'{g} {n}' for g, n in per_src.most_common())
               + f'; compute shader answers {len(facts)} rows')
    tfiles = ('# kind: evidence  the RomFS files the split found shaders in, first appearances or not (generated by dm/gfx/tools/shader_split.py with DM_SPLIT_FILES, do not edit): '
              'the targeted split reads these and the files shader_map.tsv names\n' + ''.join(r + '\n' for r in holding))
    return {'keys': keys, 'order': order, 'rows': rows, 'map': tmap, 'facts': tfacts, 'pairs': tpairs, 'pso': tpso, 'files': tfiles, 'npairs': len(pairs), 'bad': bad, 'summary': summary}

def write_outputs(t, pkg, mapout, factsout, pairsout, psopairsout):
    """The package (each record written as it is made: the package is never in memory whole) and the tables of split_tables"""
    bad = t['bad']
    if bad: print(f'[RED] {len(bad)} file(s) could not be read, their shaders are left out (first: {bad[0]})', flush=True)   # build_ipa_from_nsp.py reads this line
    for why in bad: print(f'unreadable: {why}', flush=True)   # each one, also those a resumed split kept: the phone's shaders step says why the map differs (PackService.splitMatchesProfile)
    keys = t['keys']
    os.makedirs(pkg, exist_ok=True)
    for f in os.listdir(pkg):
        if f.endswith('.bin'): os.unlink(os.path.join(pkg, f))
    outs = {}; kept = 0
    try:
        for (name, *_), key in zip(t['rows'], t['order']):
            _, _, ctl, code, (_, _, whole) = keys[key]
            if name not in outs: outs[name] = open(os.path.join(pkg, name), 'wb')
            outs[name].write(package_record(ctl, code) if whole else EMPTY_RECORD); kept += whole
    finally:
        for f in outs.values(): f.close()
    sel = os.path.join(pkg, 'selected.txt')   # the keys whose code the package holds (DM_SPLIT_SELECTED): the phone's shaders step splits again when its selection needs others
    if KEEP is not None:
        with open(sel, 'w', encoding='utf-8', newline='\n') as f: f.write(''.join(k + '\n' for k in sorted(KEEP)))
    elif os.path.exists(sel): os.unlink(sel)
    if KEEP is not None: print(f'package: the code of {kept:,} of {len(t["rows"]):,} shaders (DM_SPLIT_SELECTED: the profile\'s shader_seen.tsv and their pixel shaders); the others are empty records', flush=True)
    for path, text in ((mapout, t['map']), (factsout, t['facts']), (pairsout, t['pairs']), (psopairsout, t['pso']), (os.environ.get('DM_SPLIT_FILES'), t['files'])):
        if path:
            with open(path, 'w', encoding='utf-8', newline='\n') as f: f.write(text)   # the same bytes on every system (Windows: no CR LF, no cp1252)
    print(t['summary'] + (f'; variation pairs {t["npairs"]}' if pairsout else ''))

if __name__ == '__main__':
    import nso
    try: main()
    except nso.Error as e: red(str(e))   # a damaged code module
