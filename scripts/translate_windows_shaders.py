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


def unit_point_size(source):
    return re.findall(r'\bgl_PointSize\s*=\s*([^;]*);', source) == ['1.0f']


def small_constant_bindings(source):
    """Yield guest CBVs whose reads fit in one 256-byte D3D12 view."""
    # Match the entire generated block. An additional member, whole-array
    # use, dynamic subscript or unknown syntax must retain the full range.
    block = re.compile(
        r'^cbuffer ([vf]p_c(?:[3-9]|1[0-6])) : register\(b([1-9]\d*), space0\)\s*'
        r'\{\s*float4 (\1_\d+_m0)\[4096\] : packoffset\(c0\);\s*\};', re.M)
    for match in block.finditer(source):
        name = match[3]
        uses = list(re.finditer(r'\b' + name + r'\b', source))
        if len(uses) < 2 or not match.start() <= uses[0].start() < match.end():
            continue
        if all(re.match(r'\[(?:[0-9]|1[0-5])u?\]', source[u.end():u.end() + 5]) for u in uses[1:]):
            yield int(match[2])


def small_constant_binding(source):
    return next(small_constant_bindings(source), None)


def projected_position_hlsl(source):
    """Recognize a position-only SPIRV-Cross model, view and projection chain.

    Return the first projection row in the second uniform buffer. Match
    the actual scalar expressions, including the order of the MADs. Any
    unrecognized statement, stage input or output disables the shortcut.
    """
    if 'precise float4 gl_Position : SV_Position;' not in source:
        return None
    allowed = {'#ifndef SPIRV_CROSS_CONSTANT_ID_0', '#define SPIRV_CROSS_CONSTANT_ID_0 false',
               '#endif', '#define dm_gl_depth (peanutsClipDepth != 0)'}
    if any('#' in line and line not in allowed for line in source.splitlines()):
        return None
    header, sep, body = source.partition('static float4 gl_Position;')
    if not sep or '/*' in header or '\\' in header:
        return None
    buffers = re.findall(r'cbuffer \w+ : register\(b([12]), space0\)\s*\{\s*'
                         r'float4 (\w+)\[4096\] : packoffset\(c0\);\s*\};', header)
    if len(buffers) != 2 or set(dict(buffers)) != {'1', '2'}:
        return None
    model, view = (dict(buffers)[slot] for slot in ('1', '2'))
    shape = re.fullmatch(
        r'\s*static float gl_PointSize;\s*static float4 (_\d+);\s*'
        r'struct SPIRV_Cross_Input\s*\{\s*float4 \1 : TEXCOORD0;\s*\};\s*'
        r'struct SPIRV_Cross_Output\s*\{\s*precise float4 gl_Position : SV_Position;\s*\};\s*'
        r'void vert_main\(\)\s*\{\s*gl_PointSize = 1\.0f;\s*'
        r'gl_Position\.x = 0\.0f;\s*gl_Position\.y = 0\.0f;\s*'
        r'gl_Position\.z = 0\.0f;\s*gl_Position\.w = 1\.0f;\s*([^{}]+?)\s*'
        r'float4 (_\d+) = gl_Position;\s*'
        r'\3\.z = dm_gl_depth \? mad\(\3\.z, 0\.5f, \3\.w \* 0\.5f\) : \3\.z;\s*'
        r'gl_Position = \3;\s*\}\s*'
        r'SPIRV_Cross_Output main\(SPIRV_Cross_Input stage_input\)\s*\{\s*'
        r'\1 = stage_input\.\1;\s*vert_main\(\);\s*SPIRV_Cross_Output stage_output;\s*'
        r'stage_output\.gl_Position = gl_Position;\s*return stage_output;\s*\}\s*', body)
    if not shape:
        return None

    # Expand the expected expression tree. The generated code can compute
    # independent rows in any order and inline the first multiplication.
    names = {}
    def row(buffer, index, xyz):
        base = f'{buffer}[{index}]'
        value = f'{xyz[0]} * {base}.x'
        for term, axis in zip(xyz[1:], 'yz'):
            value = f'mad({term}, {base}.{axis}, {value})'
        return f'{value} + {base}.w'

    inputs = [f'{shape[1]}.{axis}' for axis in 'xyz']
    world = [row(model, i, inputs) for i in range(3)]
    eye = [row(view, i, world) for i in range(3)]
    scalar = rf'(?:{shape[1]}\.[xyz]|_\d+)'
    uniform = rf'(?:{model}|{view})\[\d{{1,4}}\]'
    product = rf'{scalar} \* {uniform}\.x'
    operation = re.compile(rf'(?:_\d+|{product}|_\d+ \+ {uniform}\.w|'
                           rf'mad\({scalar}, {uniform}\.[yz], (?:_\d+|{product})\))')
    for line in shape[2].splitlines():
        assignment = re.fullmatch(r'(?:float (_\d+)|(gl_Position\.[xyzw])) = (.+);', line.strip())
        if not assignment or not operation.fullmatch(assignment[3]):
            return None
        key = assignment[1] or assignment[2]
        if key in names or key == shape[1]:
            return None
        values = re.findall(r'\b_\d+\b', assignment[3])
        if sum(len(names.get(v, v)) for v in values) + len(assignment[3]) > 8192:
            return None
        names[key] = re.sub(r'\b_\d+\b', lambda m: names.get(m[0], m[0]), assignment[3])
    last = re.search(r'\[(\d{1,4})\]\.w$', names.get('gl_Position.x', ''))
    if not last or not 3 <= int(last[1]) <= 4092:
        return None
    start = int(last[1])
    if all(names.get(f'gl_Position.{axis}') == row(view, start + i, eye)
           for i, axis in enumerate('xyzw')):
        return start
    return None


def dimensions_only_hlsl(source):
    """Prove all texture references in SPIRV-Cross output only query dimensions."""
    helper = """uint2 spvTextureSize(Texture2D<float4> Tex, uint Level, out uint Param)
{
    uint2 ret;
    Tex.GetDimensions(Level, ret.x, ret.y, Param);
    return ret;
}"""
    directives = {'#ifndef SPIRV_CROSS_CONSTANT_ID_0', '#define SPIRV_CROSS_CONSTANT_ID_0 false',
                  '#endif', '#define dm_gl_depth (peanutsClipDepth != 0)'}
    if source.count(helper) != 1 or any('#' in line and line not in directives for line in source.splitlines()):
        return False
    body = source.replace(helper, '')
    declaration = re.compile(r'^Texture2D<float4> (\w+) : register\(t\d+, space0\);$', re.M)
    names = declaration.findall(body)
    body = declaration.sub('', body)
    if not names or 'Texture' in body.replace('spvTextureSize', ''):
        return False
    for name in names:
        uses = len(re.findall(r'\b' + name + r'\b', body))
        if not uses or uses != len(re.findall(r'\bspvTextureSize\(' + name + ',', body)):
            return False
    return True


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
    # DXC lowers a signed boolean mask to sitofp i1, which can lose the
    # sign on D3D12. Convert the predicate to 0/1 and negate explicitly,
    # including when the shader stores the mask in a temporary.
    face_mask = 'float(asint(asfloat(gl_FrontFacing ? (-1) : 0)))'
    # The sign test maps true to +1 and false to -1 before comparison.
    source = source.replace(f'asint(mad({face_mask}, -2.0f, -1.0f)) > 0', 'gl_FrontFacing')
    source = re.sub(r'\bfloat\(asint\(asfloat\((\w+) \? \(-1\) : 0\)\)\)',
                    r'(-float(\1))', source)
    # SPIRV-Cross can share a bitcast mask between a numeric conversion
    # and integer bit operations. Only substitute single-definition locals
    # and leave all uses of the original bits intact.
    if 'asfloat(gl_FrontFacing ? (-1) : 0)' in source:
        for name in re.findall(r'\bfloat (_\d+) = asfloat\(gl_FrontFacing \? \(-1\) : 0\);', source):
            if len(re.findall(rf'\b{name}\s*[-+*/%&|^]?=(?!=)', source)) == 1:
                source = re.sub(rf'\bfloat\(asint\({name}\)\)', '(-float(gl_FrontFacing))', source)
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


def gather_extents_hlsl(source, extents):
    """Fold mip-zero Texture2D size queries for a guarded DXIL variant."""
    sizes = {}
    for item in extents.split(','):
        if not re.fullmatch(r'[0-9]{1,5}x[1-9][0-9]{0,4}x[1-9][0-9]{0,4}', item):
            raise ValueError('invalid gather extent')
        slot, width, height = map(int, item.split('x'))
        if slot in sizes or max(width, height) > 16384:
            raise ValueError('invalid gather extent or duplicate register')
        sizes[slot] = (width, height)
    textures = {name: int(reg) for name, reg in re.findall(
        r'^Texture2D<float4> (\w+) : register\(t(\d+), space0\);$', source, re.M)}
    used = set()

    def dimension(match):
        slot = textures.get(match[1])
        if slot not in sizes:
            return match[0]
        used.add(slot)
        return f"{sizes[slot][match[2] == 'y']}.0f"

    folded = re.sub(r'float\(int2\(spvTextureSize\((\w+), uint\(0\), _\d+_dummy_parameter\)\)\.([xy])\)',
                    dimension, source)
    return folded if used == sizes.keys() else None


def affine_instances_hlsl(source, digest):
    """Pack the certified first three b1 rows of each object in instance order."""
    if hashlib.sha256(source.encode('utf-8')).hexdigest() != digest:
        return None
    signature = 'main(SPIRV_Cross_Input stage_input)'
    if (source.count(signature) != 1 or source.count('void vert_main()') != 1
            or source.count('    vert_main();') != 1 or 'SV_InstanceID' in source
            or 'cbuffer vp_c7 : register(b1, space0)' not in source
            or 'float4 vp_c7_1_m0[4096] : packoffset(c0);' not in source):
        return None
    indices = re.findall(r'vp_c7_1_m0\[([012])\]', source)
    if set(indices) != set('012') or source.count('vp_c7_1_m0') != len(indices) + 1:
        return None
    source = source.replace('void vert_main()', 'void vert_main(uint inst)')
    source = source.replace(signature, 'main(SPIRV_Cross_Input stage_input, uint inst : SV_InstanceID)')
    source = source.replace('    vert_main();', '    vert_main(inst);')
    return re.sub(r'vp_c7_1_m0\[([012])\]', r'vp_c7_1_m0[inst*3+\1]', source)


def integer_filter_hlsl(source, spec):
    """Specialize a verified twelve-tap filter at exact texel coordinates."""
    digest, coords, horizontal, vertical, zero = spec
    if hashlib.sha256(source.encode('utf-8')).hexdigest() != digest:
        return source
    if not all(re.fullmatch(r'\d+,\d+', item) for item in (coords, horizontal, vertical)):
        return source
    if not re.fullmatch(r'\d+(,\d+)*', zero):
        return source
    loads = list(re.finditer(r'^    float3 (_\d+) = \w+\.Load\(.+\.xyz;$', source, re.M))
    end = re.search(r'^    _\d+\.w = 1\.0f;', source, re.M)
    if len(loads) != 12 or not end or end.start() < loads[-1].end():
        return source
    start, stop = loads[0].start(), end.start()
    original = source[start:stop]
    fast = original
    # The first five loads form a cross. At integer coordinates the other
    # three neighborhoods have zero weight for finite input colors.
    for load in loads[5:]:
        fast = fast.replace(load[0], f'    float3 {load[1]} = 0.0f.xxx;')
    values = {var: '0.0f' for var in zero.split(',')}
    # Keep the two fractional offsets as separate zero terms. Folding them
    # both to literal zero lets DXC reassociate the normalization sum.
    for pair in (horizontal, vertical):
        dst, src = pair.split(',')
        if f'    float _{src} = ' not in original:
            return source
        values[dst] = '_' + src
    for var, value in values.items():
        fast, count = re.subn(rf'^    float _{var} = .+?;$', f'    float _{var} = {value};', fast, flags=re.M)
        if count != 1:
            return source
    x, y = coords.split(',')
    branch = f'    [branch] if(_{x}==floor(_{x}) && _{y}==floor(_{y})){{\n'
    return source[:start] + branch + fast + '    } else {\n' + original + '    }\n' + source[stop:]


def integer_layers_hlsl(source):
    """Simplify SPIRV-Cross array coordinates without changing the UV checks."""
    # An unsigned field of up to 16 bits is exact in float and already
    # inside the clamp. Exclude dynamic widths and out-of-range shifts.
    field = (r'clamp\(uint\(max\(round\(float\((spvBitfieldUExtract\(asuint\(_\d+\.[xyzw]\), '
             r'(\d{1,2})u, (\d{1,2})u\))\)\), 0\.0f\)\), 0u, 65535u\)')

    def bounded(match):
        offset, width = int(match[2]), int(match[3])
        return match[1] if 1 <= width <= 16 and offset + width <= 32 else match[0]

    source = re.sub(field, bounded, source)
    # Converting an int to float cannot produce NaN. Require consecutive
    # statements so the checked coordinate cannot change before sampling.
    layer = (r'(float3 (_\d+) = float3\(_\d+\.x, _\d+\.y, float\(int\(_\d+\)\)\);\s+'
             r'bool3 (_\d+) = isnan\(\2\);\s+'
             r'float[1-4]? _\d+ = \w+\.Sample\(\w+, float3\('
             r'\3\.x \? 0\.0f\.xxx\.x : \2\.x, \3\.y \? 0\.0f\.xxx\.y : \2\.y, )'
             r'\3\.z \? 0\.0f\.xxx\.z : (\2\.z)(?=\)\))')
    return re.sub(layer, r'\1\4', source)


def feedback_tiles_hlsl(source, *, mark=True):
    """Build matching early-depth MRT shaders with and without tile flags."""
    entry = 'SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)'
    if (source.count(entry) != 1 or source.count('    return stage_output;') != 1
            or len(re.findall(r':\s*SV_Target\d+\b', source)) < 2
            or re.search(r'\b(discard|clip|RW\w+|Interlocked\w+|earlydepthstencil)\b|'
                         r'SV_(?!Target\d+\b)', source, re.I)):
        return None
    source = integer_layers_hlsl(source)
    if not mark:
        return source.replace(entry, '[earlydepthstencil]\n' + entry)
    # Only lanes passing depth and stencil may update the flags. One wave
    # can straddle tile edges. Emit every bit, once per wave, into the low
    # half of a 64-bit D3D12 predicate. The host checks the target extent.
    source = source.replace(entry, '''RWByteAddressBuffer damage : register(u0, space2);
[earlydepthstencil]
SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input, float4 pixel : SV_Position)''')
    return source.replace('    return stage_output;', '''    uint2 tile = min(uint2(pixel.xy) / uint2(480, 270), 3u);
    uint touched = WaveActiveBitOr(1u << (tile.y * 4u + tile.x));
    if (WaveIsFirstLane()) {
        while (touched) {
            damage.InterlockedOr(firstbitlow(touched) * 8, 1u);
            touched &= touched - 1;
        }
    }
    return stage_output;''')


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


def wave_counters_hlsl(source):
    """Combine unobserved uint additions to uniform counters in wave shaders."""
    if 'WaveActiveBallot(' not in source or '.InterlockedAdd(' not in source:
        return source
    # Only accept one UAV, used exclusively for additions. Even an unused
    # return is insufficient if another instruction observes intermediate sums.
    buffers = re.findall(r'^RWByteAddressBuffer (fp_s\d+) : register\(u\d+, space0\);$', source, re.M)
    if len(buffers) != 1 or source.count('register(u') != 1:
        return source
    buf = buffers[0]
    calls = list(re.finditer(
        rf'^([ ]*)uint (_\d+);\n\1{buf}\.InterlockedAdd\(([^,\n]+), ([^,\n]+), \2\);$',
        source, re.M))
    if len(calls) + 1 != len(re.findall(rf'\b{buf}\b', source)):
        return source
    if any(len(re.findall(rf'\b{call[2]}\b', source)) != 2 for call in calls):
        return source

    # SPIRV-Cross computes these addresses from a constant-buffer field
    # and literal byte offsets. Reject temporaries with any other uses.
    bases = set()
    for base, field in re.findall(
            r'^\s*int (_\d+) = asint\((fp_c\d+_\d+_m\d+)\[\d+\]\.[xyzw]\) \+ \d+;$', source, re.M):
        if not re.search(rf'\bfloat4 {field}\[\d+\] : packoffset\(', source):
            continue
        uses = rf'\b{base}\b'
        if len(re.findall(uses, source)) == 1 + sum(len(re.findall(uses, c[3])) for c in calls):
            bases.add(base)
    for call in reversed(calls):
        indent, result, address, value = call.groups()
        if not re.fullmatch(r'_\d+', value) or not re.search(rf'\buint {value} = ', source):
            continue
        # Match the aligned byte address emitted for a reflected storage view.
        offset = re.fullmatch(
            r'int\(uint\(int\(uint\(\((_\d+) \+ \d+\) - \(asint\((fp_c\d+_\d+_m\d+)\[\d+\]\.[xyzw]\)'
            r' & \(-\d+\)\)\) >> uint\(2\)\)\)\) \* 4 \+ 0', address)
        if not offset or offset[1] not in bases or not re.search(
                rf'\bfloat4 {offset[2]}\[\d+\] : packoffset\(', source):
            continue
        # Active lanes have already taken the same conditional branch.
        # Unsigned addition wraps identically under either grouping.
        replacement = (f'{indent}uint {result};\n{indent}uint sum{result} = WaveActiveSum({value});\n'
                       f'{indent}if (WaveIsFirstLane()) {buf}.InterlockedAdd({address}, sum{result}, {result});')
        source = source[:call.start()] + replacement + source[call.end():]
    return source


def wave_depth_max_hlsl(source):
    """Reduce unsigned depth maxima for a four-word pixel tile."""
    if '.InterlockedMax(' not in source or 'SV_Depth' not in source:
        return source
    # Only a single unobserved maximum may access the UAV. Never change a
    # shader that can read back an intermediate value or use a second UAV.
    buf = re.search(r'^RWByteAddressBuffer (fp_s\d+) : register\(u\d+, space0\);$', source, re.M)
    if not buf or source.count('register(u') != 1 or len(re.findall(rf'\b{buf[1]}\b', source)) != 2:
        return source
    call = re.search(
        rf'^    uint (_\d+);\n    {buf[1]}\.InterlockedMax\((int\([^\n;]+ \* 4 \+ 0), '
        r'(uint\(max\(trunc\(_\d+ \* 16777215\.0f\), 0\.0f\)\)), \1\);$', source, re.M)
    if not call or len(re.findall(rf'\b{call[1]}\b', source)) != 2:
        return source
    result, address, value = call.groups()
    if 'spvBitfieldInsert(' not in address or 'gl_FragCoord.y' not in address:
        return source
    if re.search(r'\bdm_tile_\w+', source):
        return source
    # Reduce the first active lane's 16-byte block in one vector operation.
    # Other blocks keep the original atomic. Zero is the unsigned maximum's
    # identity, so missing components never touch a neighbouring word.
    code = f"""    uint {result};
    uint dm_tile_addr = {address};
    uint dm_tile_value = {value};
    uint dm_tile_base = WaveReadLaneFirst(dm_tile_addr & ~15u);
    [branch] if ((dm_tile_addr & ~15u) == dm_tile_base) {{
        uint dm_tile_word = (dm_tile_addr >> 2u) & 3u;
        uint4 dm_tile_max = WaveActiveMax(uint4(
            dm_tile_word == 0u ? dm_tile_value : 0u,
            dm_tile_word == 1u ? dm_tile_value : 0u,
            dm_tile_word == 2u ? dm_tile_value : 0u,
            dm_tile_word == 3u ? dm_tile_value : 0u));
        [branch] if (WaveIsFirstLane()) {{
            [unroll] for (uint dm_tile_i = 0; dm_tile_i < 4; ++dm_tile_i)
                if (dm_tile_max[dm_tile_i] != 0u)
                    {buf[1]}.InterlockedMax((dm_tile_addr & ~12u) + dm_tile_i * 4u, dm_tile_max[dm_tile_i], {result});
        }}
    }} else {{
        {buf[1]}.InterlockedMax(dm_tile_addr, dm_tile_value, {result});
    }}"""
    return source[:call.start()] + code + source[call.end():]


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
                   nvn_abi=False, read_only_storage_variants=False, feedback_tiles=False, integer_filter=None,
                   gather_extents=None, affine=None):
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
                if stage == 'frag':
                    translated = wave_counters_hlsl(translated)
                    translated = wave_depth_max_hlsl(translated)
                hlsl.write_text(translated, encoding='utf-8')
            manifest_stage = 'ps-point' if point_spirv else profile
            if stage == 'vert' and nvn_abi and i == 0 and unit_point_size(translated):
                manifest_stage = 'vs-unit'
            base = hlsl
            if stage == 'frag' and nvn_abi and integer_filter and not point_spirv:
                filtered = integer_filter_hlsl(translated, integer_filter)
                if filtered != translated:
                    # Other variants and linked programs keep the original source.
                    base = work / f'{target.stem}.integer-filter.hlsl'
                    base.write_text(filtered, encoding='utf-8')
            compile_dxil(target, base, profile, manifest_stage)
            if base != hlsl:
                base.unlink()
            if stage == 'vert' and nvn_abi and i == 0 and dimensions_only_hlsl(translated):
                shader_rows[-1] += '\tdimensions-only'
            elif stage == 'vert' and nvn_abi and i == 0:
                projection = projected_position_hlsl(translated)
                if projection is not None:
                    shader_rows[-1] += f'\tprojection-row={projection}'
            if (manifest_stage == 'vs-unit' and translated.count('cbuffer vp_c') == 2
                    and set(small_constant_bindings(translated)) == {1, 2}
                    and not shader_rows[-1].endswith('\tdimensions-only')):
                shader_rows[-1] += '\tcb-pair=1,2'
            elif nvn_abi and i == 0 and stage in ('vert', 'frag') and shader_rows[-1].count('\t') == 3:
                small = small_constant_binding(translated)
                if small is not None:
                    shader_rows[-1] += f'\tcb-page={small}'
            if stage == 'frag' and nvn_abi:
                if gather_extents and not point_spirv:
                    folded = gather_extents_hlsl(translated, gather_extents)
                    if folded is not None:
                        variant = work / f'{target.stem}.gather.hlsl'
                        variant.write_text(folded, encoding='utf-8')
                        compile_dxil(staged / f'{target.stem}.gather.dxil', variant, 'ps', 'ps')
                        shader_rows[-1] += f'\tgather={gather_extents}'
                        variant.unlink()
                if feedback_tiles and not point_spirv:
                    tiles = feedback_tiles_hlsl(translated)
                    if tiles is not None:
                        tile_source = work / f'{target.stem}.tiles.hlsl'
                        tile_source.write_text(tiles, encoding='utf-8')
                        compile_dxil(staged / f'{target.stem}.tiles.dxil', tile_source, 'ps', 'ps')
                        tile_source.unlink()
                        plain = work / f'{target.stem}.unmarked.hlsl'
                        plain.write_text(feedback_tiles_hlsl(translated, mark=False), encoding='utf-8')
                        compile_dxil(staged / f'{target.stem}.unmarked.dxil', plain, 'ps', 'ps')
                        plain.unlink()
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
                if affine:
                    partner, *digests = affine
                    instanced = affine_instances_hlsl(translated, digests[i])
                    if instanced is not None and re.fullmatch('[0-9a-f]{16}', partner):
                        variant = work / f'{target.stem}.affine.linked-{partner}.hlsl'
                        variant.write_text(instanced, encoding='utf-8')
                        compile_dxil(staged / f'{variant.stem}.dxil', variant, 'vs', 'vs')
                        variant.unlink()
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
              read_only_storage_variants=False, feedback_tiles=(), integer_filters=(), gather_extents=(),
              affine_instances=()):
    inputs = inputs.resolve()
    output = output.resolve()
    shaders = sorted(path for path in inputs.glob('*.spv')
                     if not nvn_base_modules or re.fullmatch(r'[a-f0-9]{16}', path.stem))
    if not shaders:
        raise ValueError(f'no .spv modules in {inputs}')
    if output.exists():
        raise ValueError(f'the output directory already exists: {output}')
    output.parent.mkdir(parents=True, exist_ok=True)
    rows = ['# file\tstage\tsource_sha256\tdxil_sha256\t[texture_usage]']
    with tempfile.TemporaryDirectory(prefix='.dxil-', dir=output.parent) as temp:
        work = Path(temp)
        staged = work / 'library'
        staged.mkdir()
        filters = {key: spec for key, *spec in integer_filters}
        gathers = dict(gather_extents)
        affine = {key: spec for key, *spec in affine_instances}
        def compile_one(source):
            return compile_shader(source, work, staged, cross, dxc, model, triangle_pipelines,
                                  bool(shader_pairs), nvn_base_modules, read_only_storage_variants,
                                  source.stem in feedback_tiles, filters.get(source.stem), gathers.get(source.stem),
                                  affine.get(source.stem))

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
    parser.add_argument('--feedback-tiles', action='append', default=[], metavar='KEY',
                        help='emit an optional pixel shader for 1920x1080 feedback tiles')
    parser.add_argument('--gather-extents', action='append', nargs=2, default=[], metavar=('KEY', 'EXTENTS'),
                        help='emit a guarded variant for a comma-separated list of register x width x height')
    parser.add_argument('--affine-instances', action='append', nargs=4, default=[],
                        metavar=('VS', 'PS', 'SHA256', 'LOWER_LEFT_SHA256'),
                        help='emit optional instanced depth shaders for a certified pair')
    parser.add_argument('--integer-filter', action='append', nargs=6, default=[],
                        metavar=('KEY', 'SHA256', 'XY', 'HORIZONTAL', 'VERTICAL', 'ZERO'),
                        help='specialize a verified twelve-tap filter at integer coordinates')
    parser.add_argument('--read-only-storage-variants', action='store_true',
                        help='emit optional pixel shaders that bind load-only NVN storage as SRVs')
    args = parser.parse_args()
    try:
        count = translate(args.spirv_dir, args.output_dir, args.spirv_cross, args.dxc,
                          args.shader_model, args.triangle_pipelines, args.nvn_base_modules, args.shader_pairs,
                          args.read_only_storage_variants, args.feedback_tiles, args.integer_filter, args.gather_extents,
                          args.affine_instances)
    except (ValueError, OSError) as error:
        sys.exit(f'[RED] {error}')
    print(f'Translated {count} SPIR-V modules to DXIL in {args.output_dir}')


if __name__ == '__main__':
    main()
