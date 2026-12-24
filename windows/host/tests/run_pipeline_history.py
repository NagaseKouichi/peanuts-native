"""Check Windows D3D12 pipeline history recovery with the host's synthetic GPU draws."""

import argparse
import os
import re
from pathlib import Path
import subprocess
import tempfile


def run():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', required=True, type=Path)
    parser.add_argument('--present', action='store_true',
                        help='Exercise history lookahead on a hidden DXGI window')
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix='nvn-warmup-') as folder:
        def check(name, recipe=None, native=None, ahead=False, scan=False, speculative=False, storage=False, textures=False, startup=False,
                  predict=False, coverage=False, mapped=False, threaded=True):
            library = Path(folder) / name
            history = library.with_suffix('.warm-v1')
            if recipe is not None:
                history.write_bytes(recipe)
            if native is not None:
                library.write_bytes(native)
            env = dict(os.environ, DM_D3D12_PIPELINE_CACHE_FILE=str(library),
                       DM_D3D12_PIPELINE_WARMUP='1', DM_D3D12_POOL_TEXTURE_UPLOADS='1' if textures else '0',
                       DM_D3D12_MATCH_FEEDBACK_LAYOUT='1' if textures else '0',
                       DM_D3D12_RETAIN_FEEDBACK='1' if textures else '0',
                       DM_D3D12_POOL_STORAGE='1' if storage else '0',
                       DM_D3D12_MAPPED_STORAGE='1' if mapped else '0',
                       DM_D3D12_SPLIT_STORAGE_COPY='1' if storage else '0')
            # The deferred presentation self-test opens a second replay. Keep
            # each history scenario on a single replay and native cache.
            env.pop('DM_D3D12_ASYNC_GAME', None)
            if coverage:
                env['DM_D3D12_RECORD_THREAD'] = '1' if threaded else '0'
                env.update(DM_D3D12_TEST_FEEDBACK_PREDICATE='1', DM_D3D12_GROUP_FEEDBACK='1',
                           DM_D3D12_TEST_DISPATCH_RUN='1', DM_D3D12_EARLY_SUBMIT='adaptive6',
                           DM_D3D12_PREFIX_PROGRESS='1', DM_D3D12_SUBMIT_DRAWS='600 10 20 200 340 440 550',
                           DM_D3D12_PREDICATE_FEEDBACK='1', DM_HORIZON_TIMING='1', DM_D3D12_HITCH_TIMING='1')
            if predict:
                env.update(DM_D3D12_PREDICT_GRAPHICS='1', DM_HORIZON_TIMING='1', DM_D3D12_HITCH_TIMING='1')
            else:
                env['DM_D3D12_PREDICT_GRAPHICS'] = '0'
            if storage:
                env['DM_D3D12_RETAIN_PACKED'] = '1'
                env['DM_D3D12_WATCH_INPUTS'] = '1'
            if speculative:
                env.update(DM_D3D12_TEST_COMPUTE_PREFETCH='1', DM_D3D12_PREFETCH_COMPUTE='1',
                           DM_HORIZON_TIMING='1', DM_D3D12_HITCH_TIMING='1')
            if scan:
                env.update(DM_D3D12_TEST_SCAN='1', DM_D3D12_SCAN_PIPELINES='1',
                           DM_HORIZON_TIMING='1', DM_D3D12_HITCH_TIMING='1')
            if ahead:
                env.update(DM_D3D12_TEST_PRESENT='1', DM_D3D12_PIPELINE_LOOKAHEAD='1',
                           DM_D3D12_STARTUP_PIPELINES=startup if isinstance(startup, str) else '1' if startup else '0',
                           DM_HORIZON_TIMING='1', DM_D3D12_HITCH_TIMING='1')
                if isinstance(startup, str):
                    env['DM_D3D12_PROFILE_DIR'] = folder
                if startup:
                    env.update(DM_D3D12_DEFER_PRESENT_COPY='1', DM_D3D12_SEPARATE_PRESENT='1',
                               DM_D3D12_OVERLAP_PRESENT='1')
                    env.pop('DM_D3D12_DISPLAY_TIMING', None)
            result = subprocess.run([args.host.resolve(), '--self-test'], env=env, check=True,
                                    stdout=subprocess.PIPE, text=True)
            if (result.stdout.count('[nvn] SetLineWidth requested') != 1 or
                    '[nvn] SetLineWidth requested 2, using 1 pixel on D3D12' not in result.stdout):
                raise RuntimeError('NVN line width fallback should report only the first non-unit width')
            if ahead and startup and 'DXGI presentation worker started' not in result.stdout:
                raise RuntimeError('Missing concurrent DXGI presentation checks')
            if ahead and startup and result.stdout.count('Reused presentation copy for buffer') < 2:
                raise RuntimeError('Missing repeated DXGI copy checks')
            if 'NVN projected triangle order and sample margins passed' not in result.stdout:
                raise RuntimeError('Missing projected triangle checks')
            if 'NVN position compaction preserves order, bits and index bounds' not in result.stdout:
                raise RuntimeError('Missing compact geometry checks')
            if 'NVN signed packed vertex mutation and restoration passed' not in result.stdout:
                raise RuntimeError('Missing packed vertex checks')
            if 'NVN RGBA8 I2F and UI2F vertex conversion passed' not in result.stdout:
                raise RuntimeError('Missing integer-to-float vertex checks')
            if 'Reflected NVN compute and guest storage readback passed' not in result.stdout:
                raise RuntimeError('Missing compute storage checks')
            if 'NVN shared and dedicated storage uploads and reuse passed' not in result.stdout:
                raise RuntimeError('Missing shared and dedicated storage checks')
            if storage and 'NVN watched storage reuse passed' not in result.stdout:
                raise RuntimeError('Missing watched storage checks')
            if 'NVN partial storage copy into cached uniform passed' not in result.stdout:
                raise RuntimeError('Missing storage copy checks')
            if 'NVN nested and null constant buffer views passed' not in result.stdout:
                raise RuntimeError('Missing constant buffer view checks')
            if 'Dynamically indexed NVN constants and one-layer array views passed' not in result.stdout:
                raise RuntimeError('Missing bounded constant replacement checks')
            if 'NVN consecutive feedback draws and D3D12 pixel readback passed' not in result.stdout:
                raise RuntimeError('Missing feedback pixel checks')
            if 'NVN first copy from recycled color target passed' not in result.stdout:
                raise RuntimeError('Missing recycled color target copy check')
            if 'NVN R32F render target and sampled blit passed' not in result.stdout:
                raise RuntimeError('Missing single-channel float blit check')
            if 'NVN sampled attachment outside the pixel output signature passed' not in result.stdout:
                raise RuntimeError('Missing read-only color attachment check')
            if 'NVN combined graphics pipeline and program replacement passed' not in result.stdout:
                raise RuntimeError('Missing combined shader pixel checks')
            if 'D3D12 pipeline library opened with 0 bytes' not in result.stdout:
                raise RuntimeError('Expected an empty native pipeline library')
            return result.stdout, history.read_bytes()

        scanned, _ = check('scan', scan=True)
        if 'queued 3 upcoming pipelines' not in scanned:
            raise RuntimeError('Expected three future states including the new color and depth pass')
        first, state = check('learn')
        log, recorded = check('feedback-coverage', coverage=True)
        direct_log, direct = check('feedback-direct', coverage=True, threaded=False)
        marker = 'Recording long segment on worker'
        if marker not in log or marker in direct_log or direct != recorded:
            raise RuntimeError('Threaded recording selection or pipeline history mismatch')
        if 'dispatch split at draw 56' not in log:
            raise RuntimeError('Missing mid-compute submission')
        if 'Long segment submissions from draw 500 to 2580' not in log:
            raise RuntimeError('Missing scaled submission schedule for 3000 draws')
        if 'NVN masked depth visibility and color preservation passed' not in log:
            raise RuntimeError('Missing masked depth visibility checks')
        if ('NVN feedback predicate visible, occluded and clear checks passed' not in log or
                log.count('feedback predicate query') < 3):
            raise RuntimeError('Missing coverage-controlled feedback copy checks')
        _, shared = check('shared-textures', textures=True)
        if shared != state:
            raise RuntimeError('Texture staging changed pipeline history')
        _, pooled = check('pooled-storage', storage=True)
        _, mapped = check('mapped-storage', storage=True, mapped=True)
        if mapped != state:
            raise RuntimeError('Mapped storage changed pipeline history')
        if pooled != state:
            raise RuntimeError('Storage reuse changed pipeline history')
        if 'NVN small BC5 sampling and post-registration mutation passed' in first:
            # Only the two sampled registrations share a fingerprint. The
            # third registration has different bytes and is never sampled.
            library = Path(folder) / 'blocks'
            usage = library.with_suffix('.block-use-v1')
            env = dict(os.environ, DM_D3D12_PIPELINE_CACHE_FILE=str(library),
                       DM_D3D12_PREFETCH_ASTC='7', DM_D3D12_RETIRE_UPLOADS='1',
                       DM_D3D12_RETIRE_PREFETCH='1',
                       DM_HORIZON_TIMING='1',
                       DM_D3D12_HITCH_TIMING='1')

            def sample():
                return subprocess.run([args.host.resolve(), '--self-test'], env=env, check=True,
                                      stdout=subprocess.PIPE, text=True).stdout

            env.update(DM_D3D12_TEST_SAMPLED_REUSE='1', DM_D3D12_PLACE_SAMPLED='1',
                       DM_D3D12_RETAIN_SAMPLED_VIEWS='1')
            cold = sample()
            env.pop('DM_D3D12_TEST_SAMPLED_REUSE')
            slots = re.findall(r'placed sampled 512x512 offset (\d+) units (\d+) fresh (\d)', cold)
            if ('NVN sampled texture replacement and neighbor passed' not in cold or len(slots) < 3
                    or slots[0][:2] != slots[2][:2] or slots[2][2] != '0'
                    or slots[0][0] == slots[1][0]):
                raise RuntimeError('Sampled texture range reuse or live neighbor check failed')
            env['DM_D3D12_PLACE_SAMPLED'] = '0'
            if ('queued texture 249,' not in cold or 'prefetch 249 valid' in cold
                    or 'NVN replacement after unused ASTC prefetch passed' not in cold):
                raise RuntimeError('Unused ASTC job was not queued and removed before replacement')
            if 'NVN consecutive temporary resource batches and GPU readback passed' not in cold:
                raise RuntimeError('Missing temporary resource batch readback')
            saved = usage.read_bytes()
            if len(saved) != 8 or 'learned block upload' in cold:
                raise RuntimeError('Unexpected cold BC texture history')
            for mode in ('1', '2', '3'):
                env['DM_D3D12_PREFETCH_ARRAY_COPIES'] = mode
                warm = sample()
                if 'prefetch 244 valid 0' not in warm or 'completed array upload 244' in warm:
                    raise RuntimeError('Consumed an array modified after registration')
                if ('queued texture 246,' not in warm or 'prefetch 247 valid 0' not in warm
                        or 'completed image upload 247' in warm or 'learned block upload 247,' in warm
                        or 'queued texture 248,' in warm or usage.read_bytes() != saved):
                    raise RuntimeError('Incorrect learned BC texture selection or invalidation')
                # A slow worker can legitimately miss first use on any adapter.
                if mode in ('1', '3') and 'completed image upload' in warm:
                    raise RuntimeError('Unexpected private copy of a small BC texture')
                if 'NVN small BC5 sampling and post-registration mutation passed' not in warm:
                    raise RuntimeError('Missing BC5 pixel checks')
            env.update(DM_D3D12_TEST_RETAIN_BC='1', DM_D3D12_RETAIN_BC='1')
            retained = sample()
            if ('NVN retired BC5 sampling and mutation passed' not in retained
                    or 'prefetch 1283 valid 0' not in retained
                    or 'reused retired BC image 1283' in retained):
                raise RuntimeError('Retired BC5 image survived a post-registration mutation')
            # The first asynchronous upload may lose the race to first use.
            # Once it has completed, both subsequent lookups are synchronous.
            if 'prefetch 1281 valid 1' in retained and (
                    'reused retired BC image 1282' not in retained
                    or 'matched retired BC image 1283' not in retained):
                raise RuntimeError('Validated immutable BC5 image was not retained')
            env.pop('DM_D3D12_TEST_RETAIN_BC')
            env.update(DM_D3D12_TEST_ASTC_BURST='1', DM_D3D12_ASTC_HELPERS='3')
            # Start each run with the same nonmatching history so the burst
            # exercises speculative uploads, including mutation before use.
            astc_usage = library.with_suffix('.astc-use-v1')
            for independent, refill in (('0', '0'), ('1', '0'), ('1', '1')):
                astc_usage.write_bytes(bytes(8))
                env['DM_D3D12_INDEPENDENT_PREFETCH'] = independent
                env['DM_D3D12_ASTC_REFILL'] = refill
                burst = sample()
                if ('NVN ASTC burst and last-image mutation passed' not in burst
                        or 'prefetch 1544 valid 0' not in burst):
                    raise RuntimeError('ASTC burst accepted stale guest pixels')
            # A 64-square image needs a real sample before admission. The
            # last registration has the same fingerprint but changes afterwards.
            env.update(DM_D3D12_TEST_SMALL_ASTC='1', DM_D3D12_SMALL_ASTC='1',
                       DM_D3D12_WARM_DECODERS='1')
            astc_usage.write_bytes(bytes(8))
            cold = sample()
            if 'queued texture 1537,' in cold or 'NVN ASTC burst and last-image mutation passed' not in cold:
                raise RuntimeError('Unlearned small ASTC was prefetched or sampled incorrectly')
            learned = sample()
            if ('prefetch 1537 valid 1' not in learned or 'prefetch 1544 valid 0' not in learned
                    or 'NVN ASTC burst and last-image mutation passed' not in learned):
                raise RuntimeError('Learned small ASTC missed validation or returned stale pixels')
            env.update(DM_D3D12_SMALL_ASTC='0', DM_D3D12_WARM_DECODERS='0')
            if 'queued texture 1537,' in sample():
                raise RuntimeError('Small ASTC prefetch ignored the opt-out')
            env.pop('DM_D3D12_TEST_SMALL_ASTC')
            env.pop('DM_D3D12_TEST_ASTC_BURST')
            env.update(DM_D3D12_TEST_BLOCK_SPARE='1', DM_D3D12_INDEPENDENT_PREFETCH='1',
                       DM_D3D12_PREFETCH_ARRAY_COPIES='3', DM_D3D12_BLOCK_SPARE='0', DM_D3D12_BLOCK_WINDOW='0')
            sample()  # Learn the sampled registration before testing pressure.
            limited = sample()
            if 'block pressure 1798,' not in limited or 'queued texture 1798,' in limited:
                raise RuntimeError('Expected a full BC prefetch pool')
            env['DM_D3D12_BLOCK_SPARE'] = '1'
            spare = sample()
            if ('queued texture 1798,' not in spare or 'prefetch 1798 valid 0' not in spare
                    or 'NVN BC5 pressure mutation passed' not in spare):
                raise RuntimeError('BC spare admission or mutation check failed')
            if 'block pressure 1801,' not in spare or 'queued texture 1801,' in spare:
                raise RuntimeError('Expected medium BC pressure with only the large slot')
            env['DM_D3D12_BLOCK_WINDOW'] = '1'
            window = sample()
            if ('queued texture 1801,' not in window or 'prefetch 1801 valid 0' not in window
                    or 'prefetch 1798 valid 0' not in window or 'NVN BC5 pressure mutation passed' not in window):
                raise RuntimeError('BC window interfered with the large slot or accepted stale pixels')
            env.pop('DM_D3D12_TEST_BLOCK_SPARE')
            usage.write_bytes(saved[:-1])
            if 'queued texture 246,' in sample() or usage.read_bytes() != saved[:-1]:
                raise RuntimeError('Truncated BC texture history was used or modified')
        compute = b'0123456789abcdef' + bytes(16)
        graphics = b'0123456789abcdeffedcba9876543210'
        if not state.startswith(compute) or state[len(state) // 2:][:32] != graphics:
            raise RuntimeError('Expected separate compute and graphics records for the same first name')
        mid = len(state) // 2
        # Two other vertex names sharing a fragment and full draw state.
        # Distinct placeholder signatures prevent a direct history hit.
        def variant(index, mask_change=False):
            record = bytearray(state[mid:])
            record[:16] = f'{index:016x}'.encode()
            record[32:40] = index.to_bytes(8, 'little')
            if mask_change:
                record[40 + 200] ^= 1  # Color write mask in GuestPipelineKey::fields.
            return bytes(record)

        # A sidecar filled by the old host must keep learning newly seen
        # states. At the new bound, preserve the file and allow live scans.
        old_full = b''.join(variant(i) for i in range(2048))
        log, after = check('extend-history', old_full)
        if 'D3D12 warmup loaded 2048 pipeline states' not in log or after != old_full + state:
            raise RuntimeError('Full legacy pipeline history stopped learning')
        # Exercise the largest supported RAM budget, including on smaller hosts.
        full = old_full + b''.join(variant(i) for i in range(2048, 32768))
        log, after = check('bounded-history', full, scan=True)
        if after != full or 'queued 3 upcoming pipelines' not in log:
            raise RuntimeError('Full history grew or prevented live pipeline scanning')

        # Same pair and state, differing only in the slope-scaled depth bias.
        slopes = bytearray()
        for i in range(4):
            record = bytearray(variant(9))
            record[32:40] = (i + 1).to_bytes(8, 'little')
            record[304:308] = (0x3f000000 + i).to_bytes(4, 'little')
            slopes.extend(record)
        log, after = check('slope-history', bytes(slopes))
        if 'D3D12 warmup loaded 2 pipeline states' not in log or after != slopes + state:
            raise RuntimeError('Variable bias crowded out unrelated pipeline states')

        for label, records, predict, expected in [
                ('disabled', variant(1) + variant(2), False, False),
                ('single', variant(1), True, False),
                ('conflicting', variant(1) + variant(2, True), True, False),
                ('matching', variant(1) + variant(2), True, True),
                ('mismatched', variant(1, True) + variant(2, True), True, True)]:
            before = state[:mid] + records
            log, after = check('predict-' + label, before, predict=predict)
            if log.count('D3D12 predicted graphics ') != int(expected) or after != before + state[mid:]:
                raise RuntimeError(f'Unexpected graphics prediction or persisted state with {label}')
        for label, recipe, expected, count in [
                ('cold', None, state, 1),
                ('graphics-only', state[mid:], state[mid:] + state[:mid], 1),
                ('learned', state, state, 0)]:
            log, after = check('compute-' + label, recipe, speculative=True)
            if log.count('queued unobserved compute aaaaaaaaaaaaaaaa') != count or after != expected:
                raise RuntimeError(f'Unexpected unused compute scheduling or history change with {label}')
            if log.count('queued unobserved compute 0123456789abcdef') != count:
                raise RuntimeError(f'Unexpected compute scheduling with {label}')
        for name, native in [('missing', None), ('invalid', b'invalid pipeline library')]:
            log, after = check(name, state, native)
            if 'D3D12 warmup loaded 2 pipeline states' not in log or after != state:
                raise RuntimeError(f'Lost or duplicated history with {name} native library')
        if args.present:
            log, after = check('ahead', state, ahead=True)
            if log.count('preparing history pipeline') != 1 or after != state:
                raise RuntimeError('Expected one graphics lookahead without a duplicate history entry')
            if 'Frame 0 preparing history pipeline' in log:
                raise RuntimeError('Startup warmup ignored opt-out')
            log, after = check('startup', state, ahead=True, startup=True)
            if log.count('Frame 0 preparing history compute 0123456789abcdef') != 1:
                raise RuntimeError('Expected one compute lookup before live registration')
            if ('Frame 0 preparing history pipeline' not in log or
                    log.count('preparing history pipeline') != 1 or after != state):
                raise RuntimeError('Expected one pre-present lookup with unchanged history')
            log, after = check('full-slopes', bytes(slopes), ahead=True, startup='full')
            if 'startup history=4 profile=0' not in log or after != slopes + state:
                raise RuntimeError('Full startup filtered distinct historical bias values')
            log, after = check('full-history', state, ahead=True, startup='full')
            if 'startup complete checked=2/2 ready=2 history_ready=2' not in log or after != state:
                raise RuntimeError('Full history did not finish before presentation')
            record = bytearray(440)
            record[:18] = b'0123456789abcdef_b'
            record[24:42] = b'fedcba9876543210_b'
            record[49] = 1
            record[104] = 70
            record[144] = 1
            record[152] = 15
            rows = ['C\t0123456789abcdef_b', 'R\tbroken', 'R\t' + record.hex(), 'R\t' + record[:432].hex()]
            record[51] = 1
            rows.append('R\t' + record.hex())
            (Path(folder) / 'pso_manifest.tsv').write_text('\n'.join(rows), encoding='ascii')
            (Path(folder) / 'shader_pairs.tsv').write_text('0123456789abcdef fedcba9876543210\n', encoding='ascii')
            log, after = check('full-profile', ahead=True, startup='full')
            if 'startup complete checked=2/2 ready=2 history_ready=0' not in log or after != state:
                raise RuntimeError('Profile prewarm failed or speculative entries leaked into history')
            # Persisted recipes must work even without the source tables. A
            # synthetic compute history overlaps the seed and takes priority.
            index = Path(folder) / 'full-profile.seeds-v1'
            saved = index.read_bytes()
            (Path(folder) / 'pso_manifest.tsv').unlink()
            (Path(folder) / 'shader_pairs.tsv').unlink()
            (Path(folder) / 'restore.seeds-v1').write_bytes(saved)
            log, after = check('restore', state[:mid], ahead=True, startup='full')
            if ('seed index=2 overlap=1' not in log or 'startup history=1 profile=1' not in log or
                    'startup complete checked=2/2 ready=2 history_ready=1' not in log or after != state):
                raise RuntimeError('Seed descriptors were lost or duplicated a real history entry')
            for mode in ('history', 'background', 'off'):
                (Path(folder) / (mode + '.seeds-v1')).write_bytes(saved)
                log, after = check(mode, state[:mid], ahead=True, startup=mode)
                if after != state:
                    raise RuntimeError(f'{mode} changed recorded history')
                if mode == 'history' and 'startup complete checked=1/1 ready=1 history_ready=1' not in log:
                    raise RuntimeError('History-only mode did not isolate the live record')
                if mode == 'off' and ('D3D12 startup history=' in log or 'D3D12 warmup served' in log):
                    raise RuntimeError('Off mode scheduled proactive work')
                if mode == 'background' and ('startup complete' in log or 'startup history=1 profile=1' not in log):
                    raise RuntimeError('Background restore blocked startup or missed the index')
            (Path(folder) / 'truncated.seeds-v1').write_bytes(saved[:-1])
            log, after = check('truncated', state, ahead=True, startup='full')
            if 'startup history=2 profile=0' not in log or after != state:
                raise RuntimeError('Truncated seeds prevented independent history recovery')
            stale = bytearray(state)
            stale[32] ^= 1  # Keep the compute name but change its signature.
            log, after = check('stale-compute', stale, ahead=True, startup=True)
            if 'preparing history compute' in log or after != stale + state[:mid]:
                raise RuntimeError('Stale compute signature warmed or blocked a live dispatch')
            # An unavailable pair must leave the live draw path usable.
            missing = state.replace(graphics, b'1' * len(graphics))
            log, after = check('missing-pair', missing, ahead=True)
            if 'preparing history pipeline' in log or after != missing:
                raise RuntimeError('Unavailable history pair was used or modified')
            log, after = check('missing-startup-pair', missing, ahead=True, startup=True)
            if 'preparing history pipeline' in log or after != missing:
                raise RuntimeError('Unavailable startup shader was used or modified')
        partial = state[:-1]
        log, after = check('partial', partial)
        if 'D3D12 warmup loaded' in log or after != partial:
            raise RuntimeError('Truncated history was used or modified')
    print('Pipeline history recovery and GPU pixel checks passed')


if __name__ == '__main__':
    run()
