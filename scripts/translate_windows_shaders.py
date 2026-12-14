#!/usr/bin/env python3
"""Translate loose NVN SPIR-V modules from the Vulkan shader build into DXIL."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

# SPIR-V execution model -> SPIRV-Cross stage and DXC profile prefix.
STAGES = {
    0: ('vert', 'vs'), 1: ('tesc', 'hs'), 2: ('tese', 'ds'),
    3: ('geom', 'gs'), 4: ('frag', 'ps'), 5: ('comp', 'cs'),
}
POINT_COORD = 'TEXCOORD31'
POINT_SIZE = 'TEXCOORD30'
POINT_COORD_INPUT = 'dxilGeneratedPointCoord'
PHYSICAL_STORE = 'PeanutsPhysicalStore'


def entry_point(module):
    if len(module) < 20 or len(module) % 4 or module[:4] != b'\x03\x02\x23\x07':
        raise ValueError('invalid little-endian SPIR-V module')
    entries = []
    pos = 20
    while pos < len(module):
        instruction = struct.unpack_from('<I', module, pos)[0]
        words, opcode = instruction >> 16, instruction & 0xffff
        end = pos + words * 4
        if not words or end > len(module):
            raise ValueError('truncated SPIR-V instruction')
        if opcode == 15:  # OpEntryPoint
            if words < 4:
                raise ValueError('truncated SPIR-V entry point')
            model = struct.unpack_from('<I', module, pos + 4)[0]
            name, delimiter, _ = module[pos + 12:end].partition(b'\0')
            if not delimiter or not re.fullmatch(rb'[a-zA-Z_][a-zA-Z0-9_]*', name):
                raise ValueError('unsupported SPIR-V entry point name')
            entries.append((model, name.decode('ascii')))
        pos = end
    if len(entries) != 1 or entries[0][0] not in STAGES:
        raise ValueError('expected one SPIR-V entry point in a supported graphics or compute stage')
    model, name = entries[0]
    return (*STAGES[model], name)


def command(args):
    process = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             encoding='utf-8', errors='replace', check=False)
    if process.returncode:
        raise ValueError(process.stdout.strip() or f'{args[0]} exited with {process.returncode}')


def point_coord_input(module):
    words = list(struct.unpack(f'<{len(module) // 4}I', module))
    point = False
    locations = set()
    at = 5
    while at < len(words):
        count, opcode = words[at] >> 16, words[at] & 0xffff
        if opcode == 71 and count == 4:  # OpDecorate
            decoration, value = words[at + 2:at + 4]
            if decoration == 11 and value == 16:  # BuiltIn PointCoord
                words[at + 2:at + 4] = 30, 31   # Location 31
                point = True
            elif decoration == 30:
                locations.add(value)
        at += count
    if not point:
        return None
    if 31 in locations:
        raise ValueError('PointCoord requires a free varying at location 31')
    return struct.pack(f'<{len(words)}I', *words)


def signature(source, name):
    match = re.search(r'^struct SPIRV_Cross_' + name + r'\s*\{([^}]+)\};', source, re.MULTILINE)
    if not match:
        return None, []
    fields = []
    for line in match[1].splitlines():
        if not line.strip():
            continue
        field = re.fullmatch(r'\s*(.+?)\s+(\w+)(\s*\[\s*\d+\s*\])?\s*:\s*(\w+)\s*;\s*', line)
        if not field:
            return None, []
        fields.append((field[4], field[1], field[3] or '', line, field[2]))
    return match, fields


def point_pixel_hlsl(source):
    match, fields = signature(source, 'Input')
    coords = [field for field in fields if field[0] == POINT_COORD]
    if len(coords) != 1:
        raise ValueError('PointCoord did not translate to a single HLSL input')
    field = coords[0]
    declared = f'    noperspective {field[1]} {POINT_COORD_INPUT} : {POINT_COORD};'
    other = [field[3] for field in fields if field[0] != POINT_COORD]
    after = re.sub(r'\bstage_input\.' + field[4] + r'\b', f'stage_input.{POINT_COORD_INPUT}', source[match.end(1):])
    return source[:match.start(1)] + '\n' + '\n'.join([declared, *other]) + '\n' + after


def point_vertex_hlsl(source):
    match, fields = signature(source, 'Output')
    if not match or not re.search(r'\bgl_PointSize\s*=', source):
        return None
    if any(field[0] in (POINT_COORD, POINT_SIZE) for field in fields):
        return None
    position = next((field[4] for field in fields if field[0] == 'SV_Position'), None)
    if not position:
        return None
    output = match[1]
    point_output = output + f'    float dxilPointSize : {POINT_SIZE};\n'
    vertex = (source[:match.start(1)] + point_output + source[match.end(1):]).replace(
        '    return stage_output;', '    stage_output.dxilPointSize = gl_PointSize;\n    return stage_output;')
    geometry = f'''struct PointVertex
{{{point_output}}};
struct PointPixel
{{
    noperspective float2 dxilPointCoord : {POINT_COORD};{output}}};
cbuffer PointViewport : register(b0, space1) {{ float2 clipPerPixel; }};
[maxvertexcount(4)]
void main(point PointVertex p[1], inout TriangleStream<PointPixel> stream)
{{
    float size = p[0].dxilPointSize;
    if (size <= 0.0f || p[0].{position}.w <= 0.0f) return;
    const float2 corners[4] = {{float2(0, 0), float2(1, 0), float2(0, 1), float2(1, 1)}};
    [unroll] for (uint i = 0; i < 4; ++i) {{
        PointPixel result;
        result.dxilPointCoord = corners[i];
'''
    geometry += ''.join(f'        result.{field[4]} = p[0].{field[4]};\n' for field in fields)
    geometry += f'''        result.{position}.xy += (corners[i] - 0.5f) * float2(1, -1) * size * clipPerPixel *
                                 result.{position}.w;
        stream.Append(result);
    }}
}}
'''
    return vertex, geometry


def runtime_depth_hlsl(source):
    return source.replace(
        'static const bool dm_gl_depth = SPIRV_CROSS_CONSTANT_ID_0;',
        'cbuffer PeanutsClipDepth : register(b1, space1) { uint peanutsClipDepth; };\n'
        '#define dm_gl_depth (peanutsClipDepth != 0)',
    )


def integer_mask_hlsl(source):
    # SPIRV-Cross emits the signed 32-bit mask of a comparison as -1 or 0.
    # DXC can evaluate this literal ternary as int64 inside abs and promote
    # the surrounding arithmetic, requiring native int64 on the adapter.
    return source.replace('? (-1) : 0)', '? int(-1) : int(0))')


def physical_store_module(module):
    # Lower a write-only physical pointer assembled from two uint32 address
    # words to a marker call. SPIRV-Cross cannot express physical pointers in
    # HLSL. The HLSL pass replaces the marker with a bounded write log.
    if struct.pack('<II', (2 << 16) | 17, 5347) not in module:
        return None
    words = list(struct.unpack(f'<{len(module) // 4}I', module))
    instructions = []
    at = 5
    while at < len(words):
        count, opcode = divmod(words[at], 65536)
        instructions.append((opcode, words[at + 1:at + count]))
        at += count
    if (17, [5347]) not in instructions:  # PhysicalStorageBufferAddresses
        return None
    def matching(opcode, predicate):
        return [operands for op, operands in instructions if op == opcode and predicate(operands)]

    def only(opcode, predicate=lambda _: True):
        matches = matching(opcode, predicate)
        if len(matches) != 1:
            raise ValueError('unsupported SPIR-V physical storage instruction or type')
        return matches[0]

    pointer_type, pointer, address_bits = only(120)  # OpConvertUToPtr
    address_width, _, address_words = only(124, lambda a: a[1] == address_bits)
    address_type, _, _, _ = only(80, lambda a: a[1] == address_words)
    _, uint, components = only(23, lambda a: a[0] == address_type)
    if components != 2 or only(21, lambda a: a[0] == uint)[1:] != [32, 0]:
        raise ValueError('expected a uint2 address for SPIR-V physical stores')
    if only(32, lambda a: a[1] == 5349) != [pointer_type, 5349, uint]:
        raise ValueError('supported physical stores use uint32 pointers')
    if only(21, lambda a: a[1] == 64) != [address_width, 64, 0]:
        raise ValueError('supported physical stores use uint64 addresses')
    if any(op == 61 and operands[2] == pointer for op, operands in instructions):  # OpLoad
        raise ValueError('reads from SPIR-V physical storage are unsupported')
    stores = matching(62, lambda a: a[0] == pointer)
    if not stores or any(store[2:] != [2, 4] for store in stores):
        raise ValueError('supported physical stores require four-byte alignment')
    if any(pointer in operands for op, operands in instructions if op not in (5, 62, 71, 120)):
        raise ValueError('the physical pointer escapes direct stores')
    void, = only(19)
    private, = only(32, lambda a: a[1:] == [6, uint])[:1]
    header = words[:5]
    marker, fn, fn_type, address, value, label, low = range(header[3], header[3] + 7)
    next_id = header[3] + 7
    def instruction(op, operands):
        return [(len(operands) + 1) << 16 | op, *operands]

    def name(identifier, text):
        data = text.encode('ascii') + b'\0'
        data += b'\0' * (-len(data) % 4)
        return instruction(5, [identifier, *struct.unpack(f'<{len(data) // 4}I', data)])

    def emit(op, operands):
        lowered.extend(instruction(op, operands))

    lowered = []
    named = declared = False
    for op, operands in instructions:
        if not named and op in (71, 72):  # SPIR-V debug names precede annotations.
            lowered.extend(name(fn, PHYSICAL_STORE))
            named = True
        if not declared and op == 54:
            emit(33, [fn_type, void, address_type, uint])
            emit(59, [private, marker, 6])
            declared = True
        if (op == 17 and operands[0] in (11, 5347) or
            op == 10 and struct.pack(f'<{len(operands)}I', *operands).rstrip(b'\0') ==
                b'SPV_KHR_physical_storage_buffer' or
            op in (5, 21, 32, 71) and operands[0] in (address_width, pointer_type) or
            op == 124 and operands[1] == address_bits or op == 120):
            continue
        if op == 14:
            operands = [0, operands[1]]  # Logical addressing.
        if op == 62 and operands[0] == pointer:
            op, operands = 57, [void, next_id, fn, address_words, operands[1]]
            next_id += 1
        emit(op, operands)
    emit(54, [void, fn, 0, fn_type])
    emit(55, [address_type, address])
    emit(55, [uint, value])
    emit(248, [label])
    emit(81, [uint, low, address, 0])
    emit(62, [marker, low])
    emit(62, [marker, value])
    emit(253, [])
    emit(56, [])
    header[3] = next_id
    return struct.pack(f'<{len(header) + len(lowered)}I', *header, *lowered)


def physical_store_hlsl(source):
    marker = re.compile(r'void ' + PHYSICAL_STORE + r'\(uint2 (\w+), uint (\w+)\)\s*\{[^}]*\}')
    def replace(match):
        address, value = match.groups()
        return f'''RWByteAddressBuffer peanutsPhysicalWrites : register(u0, space2);

void {PHYSICAL_STORE}(uint2 {address}, uint {value})
{{
    uint index, bytes;
    peanutsPhysicalWrites.InterlockedAdd(0, 1, index);
    peanutsPhysicalWrites.GetDimensions(bytes);
    if (index < (bytes - 16) / 16)
        peanutsPhysicalWrites.Store3(16 + index * 16, uint3({address}, {value}));
}}'''
    source, count = marker.subn(replace, source)
    if count != 1:
        raise ValueError('SPIRV-Cross did not emit the physical store marker')
    return source


# NVN storage buffers are bound as UAVs even when the pixel shader only
# reads them. Check the optimized program because the base alpha test can
# contain an unreachable discard. Unknown operations keep the original DXIL.
EARLY_PIXEL_OPS = frozenset("""
    createHandle loadInput storeOutput cbufferLoadLegacy bufferLoad
    sample sampleLevel sampleBias sampleGrad sampleCmp sampleCmpLevelZero
    textureLoad textureGather textureGatherCmp getDimensions calculateLOD
    binary tertiary unary isSpecialFloat legacyF32ToF16 legacyF16ToF32
    dot2 dot3 dot4
""".split())


def early_depth_candidate(source, assembly):
    if ('RWByteAddressBuffer' not in source or 'earlydepthstencil' in source.lower()
            or re.search(r'\bSV_(?:Depth\w*|Coverage|StencilRef)\b', source, re.I)
            or not re.search(r'^;\s*DepthOutput=0\s*$', assembly, re.M)):
        return False
    calls = re.findall(r'\bcall\s+[^\n@]*@([\w.]+)\(', assembly)
    if len(calls) != len(re.findall(r'\bcall\b', assembly)):
        return False
    ops = {name.split('.')[2] if name.startswith('dx.op.') else None for name in calls}
    return {'bufferLoad', 'storeOutput'} <= ops <= EARLY_PIXEL_OPS


def compile_program(dxc, profile, model, target, code):
    args = [dxc, '-E', 'main', '-T', f'{profile}_{model}', '-Fo', target]
    source = code.read_text(encoding='utf-8') if profile == 'ps' else ''
    entry = re.search(r'^SPIRV_Cross_Output main\(', source, re.M)
    if not entry or 'RWByteAddressBuffer' not in source:
        command([*args, code])
        return
    listing = code.with_suffix('.asm')
    command([*args, '-Fc', listing, code])
    assembly = listing.read_text(encoding='utf-8')
    listing.unlink()
    if early_depth_candidate(source, assembly):
        early = code.with_suffix('.early.hlsl')
        early.write_text(source[:entry.start()] + '[earlydepthstencil]\n' + source[entry.start():], encoding='utf-8')
        command([*args, early])
        early.unlink()


def alpha_test_hlsl(source):
    declaration = 'static const uint dm_alpha_func = SPIRV_CROSS_CONSTANT_ID_1;'
    if declaration not in source:
        return None
    support = re.search(r'^cbuffer support_buffer\s*:\s*register\(b\d+,\s*space0\)\s*\{', source, re.M)
    if not support or support.start() < source.index(declaration):
        raise ValueError('alpha test has no DXIL support-buffer layout')
    # Vulkan supplies the comparison through specialization. The DXIL variant
    # reads it from the padding after the reference in the same support buffer.
    return (source[:support.end()] + '\n    uint dm_alpha_func : packoffset(c0.y);' +
            source[support.end():]).replace(declaration, '', 1)


def read_only_storage_hlsl(source):
    declaration = re.compile(
        r'^([ \t]*)RWByteAddressBuffer\s+(fp_s\d+)\s*:\s*register\(u(\d+),\s*space0\);',
        re.MULTILINE,
    )
    buffers = list(declaration.finditer(source))
    if not buffers or len(buffers) != len(re.findall(r'\bRWByteAddressBuffer\b', source)):
        return None
    occupied = set(re.findall(r'\bregister\(\s*t(\d+)\s*,\s*space0\s*\)', source))
    body = declaration.sub('', source)
    for _, name, register in (match.groups() for match in buffers):
        if register in occupied or re.search(
                rf'\b{name}\b(?!\s*\.\s*(?:Load[234]?|GetDimensions)\s*\()', body):
            return None
    return declaration.sub(r'\1ByteAddressBuffer \2 : register(t\3, space0);', source)


def compile_shader(source, work, staged, cross, dxc, model, triangle_pipelines, keep_hlsl=False,
                   nvn_abi=False, read_only_storage_variants=False):
    shader_rows = []
    try:
        if not re.fullmatch(r'[a-zA-Z0-9_-]+', source.stem):
            raise ValueError('invalid shader filename')
        module = source.read_bytes()
        stage, profile, name = entry_point(module)
        dst = staged / (source.stem + '.dxil')
        point_spirv = point_coord_input(module) if stage == 'frag' and nvn_abi else None
        physical_spirv = physical_store_module(module) if nvn_abi else None
        if physical_spirv and stage != 'vert':
            raise ValueError('physical storage write replay requires a vertex stage')
        cross_source = source
        if point_spirv:
            cross_source = work / (source.stem + '.point.spv')
            cross_source.write_bytes(point_spirv)
        if physical_spirv:
            cross_source = work / (source.stem + '.physical.spv')
            cross_source.write_bytes(physical_spirv)
        cross_args = [cross, cross_source, '--hlsl', '--shader-model', model.replace('_', ''),
                      '--stage', stage, '--entry', name]
        if nvn_abi:
            cross_args += ['--hlsl-force-storage-buffer-as-uav']
        if stage == 'vert' and nvn_abi:
            cross_args += ['--hlsl-support-nonzero-basevertex-baseinstance',
                           '--hlsl-basevertex-baseinstance-binding', '0', '1']
        if triangle_pipelines and stage in ('vert', 'tesc', 'tese', 'geom'):
            # HLSL compatibility mode lets SPIRV-Cross omit stores to
            # gl_PerVertex.PointSize, which triangle rasterization ignores.
            cross_args += ['--hlsl-enable-compat']
        variants = [(dst, cross_args)]
        if stage == 'vert':
            variants.append((staged / (source.stem + '.lower-left.dxil'),
                             cross_args + ['--flip-vert-y']))
        source_digest = hashlib.sha256(module).hexdigest()

        def compile_dxil(target, code, target_profile, manifest_stage):
            compile_program(dxc, target_profile, model, target, code)
            dxil = target.read_bytes()
            if not dxil.startswith(b'DXBC'):
                raise ValueError('DXC did not produce a DXIL container')
            shader_rows.append(f'{target.name}\t{manifest_stage}\t{source_digest}\t'
                               f'{hashlib.sha256(dxil).hexdigest()}')

        for i, (target, args) in enumerate(variants):
            hlsl = work / f'{target.stem}.hlsl'
            command([*args, '--output', hlsl])
            if nvn_abi:
                translated = integer_mask_hlsl(hlsl.read_text(encoding='utf-8'))
                if point_spirv:
                    translated = point_pixel_hlsl(translated)
                if physical_spirv:
                    translated = physical_store_hlsl(translated)
                if stage == 'vert':
                    translated = runtime_depth_hlsl(translated)
                hlsl.write_text(translated, encoding='utf-8')
            compile_dxil(target, hlsl, profile, 'ps-point' if point_spirv else profile)
            if stage == 'frag' and nvn_abi:
                alpha = alpha_test_hlsl(translated)
                if alpha is not None:
                    alpha_source = work / f'{target.stem}.alpha.hlsl'
                    alpha_source.write_text(alpha, encoding='utf-8')
                    compile_dxil(staged / f'{target.stem}.alpha.dxil', alpha_source, 'ps', 'ps')
                    alpha_source.unlink()
                read_only = read_only_storage_hlsl(translated) if read_only_storage_variants and not point_spirv else None
                if read_only is not None:
                    for suffix, pixel in (('.readonly', read_only), ('.readonly.alpha', alpha_test_hlsl(read_only))):
                        if pixel is None:
                            continue
                        pixel_source = work / f'{target.stem}{suffix}.hlsl'
                        pixel_source.write_text(pixel, encoding='utf-8')
                        compile_dxil(staged / f'{target.stem}{suffix}.dxil', pixel_source, 'ps', 'ps')
                        pixel_source.unlink()
            if stage == 'vert' and nvn_abi:
                point = point_vertex_hlsl(hlsl.read_text(encoding='utf-8'))
                if point:
                    vertex, geometry = point
                    point_hlsl = work / f'{target.stem}.point.hlsl'
                    point_hlsl.write_text(vertex, encoding='utf-8')
                    compile_dxil(staged / f'{target.stem}.point.dxil', point_hlsl, 'vs', 'vs')
                    if i == 0:
                        geometry_hlsl = work / f'{source.stem}.point-geometry.hlsl'
                        geometry_hlsl.write_text(geometry, encoding='utf-8')
                        compile_dxil(staged / f'{source.stem}.point-geometry.dxil', geometry_hlsl, 'gs', 'gs')
                        if not keep_hlsl:
                            geometry_hlsl.unlink()
                    point_hlsl.unlink()
            if not keep_hlsl:
                hlsl.unlink()
        return shader_rows
    except (ValueError, OSError) as error:
        raise ValueError(f'{source.name}: {error}') from error


def linked_pixel_hlsl(vertex, pixel):
    _, produced = signature(vertex, 'Output')
    match, consumed = signature(pixel, 'Input')
    if not produced or not consumed:
        return None
    inputs = {field[0]: field[3] for field in consumed}
    last_shared = max((i for i, field in enumerate(produced) if field[0] in inputs), default=-1)
    if last_shared < 0:
        return None

    ordered = [inputs.pop(POINT_COORD)] if any(field[4] == POINT_COORD_INPUT for field in consumed) else []
    for semantic, kind, array, _, _ in produced[:last_shared + 1]:
        if semantic in inputs:
            ordered.append(inputs.pop(semantic))
        elif re.fullmatch(r'TEXCOORD\d+', semantic):
            # DXC assigns hardware registers in signature order. Leave an unused
            # input for each varying that the vertex shader exports before one
            # the pixel shader consumes.
            ordered.append(f'    {kind} dxil_link_input_{semantic}{array} : {semantic};')
    ordered.extend(inputs.values())
    if ordered == [field[3] for field in consumed]:
        return None
    return pixel[:match.start(1)] + '\n' + '\n'.join(ordered) + '\n' + pixel[match.end(1):]


def linked_flat_output(source, pixel, structure='SPIRV_Cross_Output'):
    _, consumed = signature(pixel, 'Input')
    flat = {field[0] for field in consumed if 'nointerpolation' in field[1].split()}
    if not flat:
        return None
    output = re.search(r'^struct ' + structure + r'\s*\{([^}]+)\};', source, re.MULTILINE)
    if not output:
        return None
    fields = []
    for field in output[1].splitlines(keepends=True):
        match = re.search(r':\s*(\w+)\s*;', field)
        if match and match[1] in flat and 'nointerpolation' not in field.split():
            field = re.sub(r'^(\s*)', r'\1nointerpolation ', field)
        fields.append(field)
    updated = ''.join(fields)
    if updated == output[1]:
        return None
    # D3D12's Adreno compiler requires both ends of a flat varying to agree.
    # Vulkan applies Flat at the fragment input alone.
    return source[:output.start(1)] + updated + source[output.end(1):]


def compile_linked_shaders(shader_pairs, work, staged, dxc, model):
    if not shader_pairs:
        return []
    pairs = set()
    for line in shader_pairs.read_text(encoding='utf-8').splitlines():
        if not line.strip() or line.startswith('#'):
            continue
        fields = line.split()
        if len(fields) >= 2 and all(re.fullmatch(r'[a-f0-9]{16}', key) for key in fields[:2]):
            pairs.add(tuple(fields[:2]))
    def compile_pair(pair):
        vertex, pixel = pair
        vs = work / f'{vertex}.hlsl'
        ps = work / f'{pixel}.hlsl'
        if not vs.is_file() or not ps.is_file():
            return []
        vertex_source = vs.read_text(encoding='utf-8')
        pixel_source = ps.read_text(encoding='utf-8')
        variations = [(f'{pixel}.linked-{vertex}', 'ps', linked_pixel_hlsl(vertex_source, pixel_source))]
        linked_pixel = variations[0][2]
        if linked_pixel is not None:
            variations.append((f'{pixel}.alpha.linked-{vertex}', 'ps', alpha_test_hlsl(linked_pixel)))
        geometry = work / f'{vertex}.point-geometry.hlsl'
        if geometry.is_file():
            linked = linked_flat_output(geometry.read_text(encoding='utf-8'), pixel_source, 'PointPixel')
            variations.append((f'{vertex}.point-geometry.linked-{pixel}', 'gs', linked))
        if not any(field[4] == POINT_COORD_INPUT for field in signature(pixel_source, 'Input')[1]):
            for suffix in ('', '.lower-left'):
                source = work / f'{vertex}{suffix}.hlsl'
                if source.is_file():
                    linked = linked_flat_output(source.read_text(encoding='utf-8'), pixel_source)
                    variations.append((f'{vertex}{suffix}.linked-{pixel}', 'vs', linked))
        rows = []
        for name, stage, linked in variations:
            if linked is None:
                continue
            hlsl = work / f'{name}.hlsl'
            target = staged / f'{name}.dxil'
            hlsl.write_text(linked, encoding='utf-8')
            compile_program(dxc, stage, model, target, hlsl)
            dxil = target.read_bytes()
            if not dxil.startswith(b'DXBC'):
                raise ValueError(f'{target.name}: DXC did not produce a DXIL container')
            rows.append(f'{target.name}\t{stage}\t{hashlib.sha256(linked.encode("utf-8")).hexdigest()}\t'
                        f'{hashlib.sha256(dxil).hexdigest()}')
        return rows

    with ThreadPoolExecutor(min(8, os.cpu_count() or 1)) as pool:
        return [row for group in pool.map(compile_pair, sorted(pairs)) for row in group]


def translate(inputs, output, cross, dxc, model, triangle_pipelines, nvn_base_modules=False, shader_pairs=None,
              read_only_storage_variants=False):
    inputs = inputs.resolve()
    output = output.resolve()
    shaders = sorted(path for path in inputs.glob('*.spv')
                     if not nvn_base_modules or re.fullmatch(r'[a-f0-9]{16}', path.stem))
    if not shaders:
        raise ValueError(f'no .spv modules in {inputs}')
    if output.exists():
        raise ValueError(f'the output directory already exists: {output}')
    output.parent.mkdir(parents=True, exist_ok=True)
    rows = ['# file\tstage\tsource_sha256\tdxil_sha256']
    with tempfile.TemporaryDirectory(prefix='.dxil-', dir=output.parent) as temp:
        work = Path(temp)
        staged = work / 'library'
        staged.mkdir()
        def compile_one(source):
            return compile_shader(source, work, staged, cross, dxc, model, triangle_pipelines,
                                  bool(shader_pairs), nvn_base_modules, read_only_storage_variants)

        with ThreadPoolExecutor(min(8, len(shaders), os.cpu_count() or 1)) as pool:
            for count, shader_rows in enumerate(pool.map(compile_one, shaders), 1):
                rows.extend(shader_rows)
                if count % 500 == 0:
                    print(f'Translated {count} of {len(shaders)} SPIR-V modules', flush=True)
        rows.extend(compile_linked_shaders(shader_pairs, work, staged, dxc, model))
        (staged / 'dxil.tsv').write_text('\n'.join(rows) + '\n', encoding='utf-8', newline='\n')
        os.rename(staged, output)
    return len(shaders)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('spirv_dir', type=Path, help='the spv folder produced with DMSH_VK_LOOSE=1')
    parser.add_argument('output_dir', type=Path, help='new DXIL output folder')
    parser.add_argument('--spirv-cross', default='spirv-cross')
    parser.add_argument('--dxc', default='dxc')
    parser.add_argument('--shader-model', default='6_0', choices=('6_0', '6_1', '6_2'))
    parser.add_argument('--triangle-pipelines', action='store_true', help='allow HLSL lowering of PointSize for triangle pipelines')
    parser.add_argument('--nvn-base-modules', action='store_true', help='translate the base modules of a loose NVN shader library')
    parser.add_argument('--shader-pairs', type=Path, help='profile TSV with observed vertex and pixel shader pairs')
    parser.add_argument('--read-only-storage-variants', action='store_true',
                        help='emit optional pixel shaders that bind load-only NVN storage as SRVs')
    args = parser.parse_args()
    try:
        count = translate(args.spirv_dir, args.output_dir, args.spirv_cross, args.dxc,
                          args.shader_model, args.triangle_pipelines, args.nvn_base_modules, args.shader_pairs,
                          args.read_only_storage_variants)
    except (ValueError, OSError) as error:
        sys.exit(f'[RED] {error}')
    print(f'Translated {count} SPIR-V modules to DXIL in {args.output_dir}')


if __name__ == '__main__':
    main()
