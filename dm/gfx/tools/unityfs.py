#!/usr/bin/env python3
# Unity asset bundle reader (enough for shaders): UnityFS bundle → serialized files → objects decoded by their type trees → each platform's subprograms of a Shader.
#   · UnityFS ('UnityFS\0', format 6..8): big-endian header + block info (LZMA / LZ4 / LZ4HC or stored) + data blocks; the block info lists the file nodes (offset, size, path).
#   · Serialized file (format 17..22): metadata (type table with type trees, object table) + object data. A type tree string offset with the high bit set refers to Unity's built-in common string table,
#     which is not shipped with the assets; it is taken from the game's own main ('AABB\0AnimationClip\0…', see common_strings). A type tree node is 32 bytes from format 19 (Unity 2019.1, the trailing
#     refTypeHash u64) and 24 bytes before it (format 17: Unity 5.5 to 2018.4).
#   · Shader (class 48): the compressedBlob of platform platforms[i] is LZ4-compressed in segments offsets[i][s] / compressedLengths[i][s] / decompressedLengths[i][s] (2019.3 and later);
#     inside a decompressed segment: u32 subprogram count, then 12-byte entries {offset, length, segment}. Before 2019.3 each platform has one segment (offsets[i] is a number) and the entries are
#     8 bytes {offset, length}. A subprogram = version, program type, stats, keywords, program code bytes, ...
#     From Unity 2021.2 (subprogram version 202012090) the local keyword list is gone; Unity 2022 also keeps each program's parameters in the blob as entries of their own (the parsed form's
#     m_ParameterBlobIndices), and the code entries are the m_BlobIndex of m_PlayerSubPrograms (Ace Attorney Investigations Collection, Unity 2022.3.17f1)
#   · TextAsset (class 49): name and bytes (text_assets), for games that keep whole GLSLC outputs of their own in one (FINAL FANTASY CRYSTAL CHRONICLES Remastered Edition, Unity 2018.4)
#   The pre-2019.3 layouts were found by armyja on Cuphead (Unity 2017.4.9f1, serialized format 17), GitHub pull request #2
# Only depends on lz4 (the same package shader_split uses for NSOs)
import bisect, io, lzma, struct

CLASS_SHADER = 48

def _lz4(raw, size):
    import lz4.block
    return lz4.block.decompress(raw, uncompressed_size=size)

def _decomp(raw, size, kind):
    if kind == 0: return raw
    if kind == 1:   # Unity's LZMA: 5 property bytes + raw stream
        props = raw[0]; dict_size = struct.unpack_from('<I', raw, 1)[0]
        lc, lp, pb = props % 9, (props // 9) % 5, props // 45
        f = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[{'id': lzma.FILTER_LZMA1, 'dict_size': dict_size, 'lc': lc, 'lp': lp, 'pb': pb}])
        return f.decompress(raw[5:], size)[:size]
    if kind in (2, 3): return _lz4(raw, size)
    raise ValueError(f'UnityFS: unknown compression {kind}')

def _cstr(d, p):
    e = d.index(b'\0', p); return d[p:e].decode('utf-8', 'replace'), e + 1

def _read_exact(f, n):
    if n == 0: return b''
    d = f.read(n)
    if len(d) < n:
        buf = bytearray(d)
        while len(buf) < n:
            chunk = f.read(n - len(buf))
            if not chunk: break
            buf += chunk
        d = bytes(buf)
    if len(d) != n: raise ValueError(f'UnityFS: truncated read ({len(d)} of {n} bytes)')
    return d

def _parse_bundle_header(f):
    """Seekable binary stream → (data_start, blocks, nodes)"""
    f.seek(0, 2); fsize = f.tell()
    f.seek(0)
    hdr = f.read(4096)
    if hdr[:8] != b'UnityFS\0': raise ValueError('not UnityFS')
    fmt = struct.unpack_from('>I', hdr, 8)[0]
    while True:
        try:
            _, p = _cstr(hdr, 12); _, p = _cstr(hdr, p)
            if p + 20 <= len(hdr): break
        except ValueError:
            pass
        more = f.read(4096)
        if not more: raise ValueError('UnityFS: truncated header')
        hdr += more
    size, csz, usz, flags = struct.unpack_from('>qIII', hdr, p); p += 20
    if fmt >= 7: p = (p + 15) & ~15
    if flags & 0x80:
        f.seek(fsize - csz)
        info_raw = _read_exact(f, csz)
    else:
        f.seek(p)
        info_raw = _read_exact(f, csz); p += csz
    info = _decomp(info_raw, usz, flags & 0x3f)
    q = 16; nb = struct.unpack_from('>i', info, q)[0]; q += 4
    blocks = []
    for _ in range(nb):
        u, c, fl = struct.unpack_from('>IIH', info, q); q += 10; blocks.append((u, c, fl))
    nn = struct.unpack_from('>i', info, q)[0]; q += 4
    nodes = []
    for _ in range(nn):
        off, sz, fl = struct.unpack_from('>qqI', info, q); q += 20
        name, q = _cstr(info, q); nodes.append((off, sz, name))
    if flags & 0x200: p = (p + 15) & ~15   # BlockInfoNeedPaddingAtStart
    return p, blocks, nodes

def _stream_blocks(f, blocks, c_starts):
    """Yield decompressed chunks across blocks sequentially without holding an entire LZMA block in memory."""
    for (u, c, fl), c_off in zip(blocks, c_starts):
        kind = fl & 0x3f
        f.seek(c_off)
        if kind != 1:
            yield _decomp(_read_exact(f, c), u, kind)
            continue
        hdr = _read_exact(f, 5)
        props = hdr[0]; dict_size = struct.unpack_from('<I', hdr, 1)[0]
        lc, lp, pb = props % 9, (props // 9) % 5, props // 45
        dec = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[{'id': lzma.FILTER_LZMA1, 'dict_size': dict_size, 'lc': lc, 'lp': lp, 'pb': pb}])
        rem_in, rem_out = c - 5, u
        while rem_out > 0 and not dec.eof:
            if dec.needs_input:
                if rem_in <= 0: break
                take = min(rem_in, 65536)
                inp = _read_exact(f, take); rem_in -= take
            else:
                inp = b''
            out = dec.decompress(inp, min(rem_out, 262144))
            if out:
                rem_out -= len(out)
                yield out
            elif not dec.needs_input:
                break

def _iter_bundle_stream(f, blocks, c_starts, nodes, only_serialized):
    """Single forward streaming pass for ordered non-overlapping nodes (used when the bundle contains LZMA blocks)."""
    ni, n_nodes = 0, len(nodes)
    stream_pos = 0
    buf = bytearray()
    skip = False
    while ni < n_nodes and nodes[ni][1] == 0:
        if not only_serialized: yield nodes[ni][2], b''
        ni += 1
    if ni >= n_nodes: return
    for chunk in _stream_blocks(f, blocks, c_starts):
        mv = memoryview(chunk)
        cp, clen = 0, len(chunk)
        while cp < clen and ni < n_nodes:
            off, sz, name = nodes[ni]
            end = off + sz
            if stream_pos < off:
                adv = min(clen - cp, off - stream_pos)
                cp += adv; stream_pos += adv
                continue
            if not skip:
                if only_serialized and sz < 48:
                    skip = True
                else:
                    take = min(clen - cp, end - stream_pos)
                    buf += mv[cp:cp + take]
                    cp += take; stream_pos += take
                    if only_serialized and len(buf) >= 48 and not _is_serialized_head(buf, sz):
                        skip = True; buf.clear()
            else:
                adv = min(clen - cp, end - stream_pos)
                cp += adv; stream_pos += adv
            if stream_pos == end:
                if not skip:
                    yield name, bytes(buf)
                    buf.clear()
                skip = False
                ni += 1
                while ni < n_nodes and nodes[ni][1] == 0:
                    if not only_serialized: yield nodes[ni][2], b''
                    ni += 1
        if ni >= n_nodes: break

def iter_bundle_files(f, only_serialized=False):
    """Stream UnityFS nodes from a seekable binary file → yields (path, bytes) in node order.
    With only_serialized=True, probes each node's 48-byte header first and skips non-serialized blobs (.resS/.resource)
    without decompressing their remaining blocks."""
    data_start, blocks, nodes = _parse_bundle_header(f)
    if not nodes: return
    u_starts, u_ends, c_starts = [], [], []
    u_pos, c_pos = 0, data_start
    for u, c, fl in blocks:
        u_starts.append(u_pos); u_pos += u; u_ends.append(u_pos)
        c_starts.append(c_pos); c_pos += c
    ordered = all(off >= 0 and sz >= 0 for off, sz, _ in nodes) and all(
        nodes[i][0] + nodes[i][1] <= nodes[i + 1][0] for i in range(len(nodes) - 1))
    if any((fl & 0x3f) == 1 for _, _, fl in blocks) and ordered:
        yield from _iter_bundle_stream(f, blocks, c_starts, nodes, only_serialized)
        return
    cache_bi, cache_data = -1, b''
    def get_block(bi):
        nonlocal cache_bi, cache_data
        if bi == cache_bi: return cache_data
        u, c, fl = blocks[bi]
        f.seek(c_starts[bi])
        cache_data = _decomp(_read_exact(f, c), u, fl & 0x3f)
        cache_bi = bi
        return cache_data
    def read_range(off, sz):
        if sz <= 0: return b''
        bi = bisect.bisect_right(u_ends, off)
        end = off + sz
        if bi < len(blocks) and end <= u_ends[bi]:
            b = get_block(bi)
            s = off - u_starts[bi]
            return b[s:s + sz]
        out = bytearray()
        pos = off
        while pos < end and bi < len(blocks):
            b = get_block(bi)
            s = pos - u_starts[bi]
            take = min(end - pos, u_ends[bi] - pos)
            out += b[s:s + take]
            pos += take; bi += 1
        return bytes(out)
    for off, sz, name in nodes:
        if only_serialized:
            if sz < 48 or not _is_serialized_head(read_range(off, 48), sz): continue
        yield name, read_range(off, sz)

def bundle_files(d):
    """UnityFS bundle → [(path, bytes)]"""
    return list(iter_bundle_files(io.BytesIO(d), only_serialized=False))

def common_strings(image):
    """Unity's common string table in the game's main → {offset: string}"""
    a = image.find(b'AABB\0AnimationClip\0AnimationCurve\0')
    if a < 0: raise ValueError('no Unity common string table in main (AABB\\0AnimationClip...)')
    tab, p = {}, a
    while True:
        e = image.index(b'\0', p)
        if e == p: break
        s = image[p:e]
        if not all(0x20 <= ch < 0x7f for ch in s): break
        tab[p - a] = s.decode(); p = e + 1
    return tab

class Node:
    __slots__ = ('type', 'name', 'size', 'flags', 'kids')
    def __init__(s, t, n, z, f): s.type, s.name, s.size, s.flags, s.kids = t, n, z, f, []

class Reader:
    def __init__(s, d, le): s.d, s.p, s.e = d, 0, '<' if le else '>'
    def u(s, fmt):
        v = struct.unpack_from(s.e + fmt, s.d, s.p); s.p += struct.calcsize(s.e + fmt); return v[0] if len(v) == 1 else v
    def align(s): s.p = (s.p + 3) & ~3

PRIM = {'SInt8': 'b', 'UInt8': 'B', 'char': 'B', 'bool': '?', 'SInt16': 'h', 'short': 'h', 'UInt16': 'H', 'unsigned short': 'H',
        'SInt32': 'i', 'int': 'i', 'UInt32': 'I', 'unsigned int': 'I', 'Type*': 'i', 'SInt64': 'q', 'long long': 'q', 'UInt64': 'Q',
        'unsigned long long': 'Q', 'FileSize': 'Q', 'float': 'f', 'double': 'd'}

def _read(r, n):
    if n.type in PRIM and not n.kids:
        v = r.u(PRIM[n.type])
    elif n.type == 'string':
        ln = r.u('i'); v = r.d[r.p:r.p + ln]; r.p += ln
        try: v = v.decode('utf-8')
        except UnicodeDecodeError: pass
        if n.kids and n.kids[0].flags & 0x4000: r.align()
    elif n.kids and n.kids[0].type == 'Array':
        arr = n.kids[0]; cnt = r.u('i'); el = arr.kids[1]
        if el.type in ('UInt8', 'char', 'SInt8') and not el.kids: v = r.d[r.p:r.p + cnt]; r.p += cnt
        elif el.type in PRIM and not el.kids:
            f = PRIM[el.type]; w = struct.calcsize(f); v = list(struct.unpack_from(r.e + f * cnt, r.d, r.p)); r.p += w * cnt
        else: v = [_read(r, el) for _ in range(cnt)]
        if arr.flags & 0x4000: r.align()
    elif n.type == 'TypelessData':
        cnt = r.u('i'); v = r.d[r.p:r.p + cnt]; r.p += cnt
    else:
        v = {k.name: _read(r, k) for k in n.kids}
    if n.flags & 0x4000: r.align()
    return v

class NoTree(ValueError):
    """the serialized file has no type tree and no tree of the same class and hash to borrow"""

# Type trees written out for players whose serialized files carry none and that ship no bundle to borrow one from (Brain Memory Training Academy, Unity 2022.3.5f1: only Data/*.assets;
# Patrick's Parabox, Unity 2020.3.30f1: only the built-in shaders in Data/Resources).
# {(class ID, type hash): (root type, layout)}. The layout is one struct per line, "Name: type field; type field; …", in serialization order. A type is a primitive, a struct of the layout,
# string, vector<element name:type>, map<data:pair(key type,value type)>; a trailing ~ = the container's Array is not aligned after it, ! = the field itself is aligned after it (the 0x4000 flags).
# The structs up to SerializedProgramParameters are the same in both layouts below
_SHADER_COMMON = '''
SerializedTextureProperty: string m_DefaultName; int m_TexDim
SerializedProperty: string m_Name; string m_Description; vector<data:string> m_Attributes; int m_Type; unsigned int m_Flags; float m_DefValue[0]; float m_DefValue[1]; float m_DefValue[2]; float m_DefValue[3]; SerializedTextureProperty m_DefTexture
SerializedProperties: vector<data:SerializedProperty> m_Props
Hash128: ''' + '; '.join(f'UInt8 bytes[{i}]' for i in range(16)) + '''
SerializedShaderFloatValue: float val; string name
SerializedShaderRTBlendState: SerializedShaderFloatValue srcBlend; SerializedShaderFloatValue destBlend; SerializedShaderFloatValue srcBlendAlpha; SerializedShaderFloatValue destBlendAlpha; SerializedShaderFloatValue blendOp; SerializedShaderFloatValue blendOpAlpha; SerializedShaderFloatValue colMask
SerializedStencilOp: SerializedShaderFloatValue pass; SerializedShaderFloatValue fail; SerializedShaderFloatValue zFail; SerializedShaderFloatValue comp
SerializedShaderVectorValue: SerializedShaderFloatValue x; SerializedShaderFloatValue y; SerializedShaderFloatValue z; SerializedShaderFloatValue w; string name
SerializedTagMap: map<data:pair(string,string)>~ tags
SerializedShaderState: string m_Name; ''' + '; '.join(f'SerializedShaderRTBlendState rtBlend{i}' for i in range(8)) + '''; bool! rtSeparateBlend; SerializedShaderFloatValue zClip; SerializedShaderFloatValue zTest; SerializedShaderFloatValue zWrite; SerializedShaderFloatValue culling; SerializedShaderFloatValue conservative; SerializedShaderFloatValue offsetFactor; SerializedShaderFloatValue offsetUnits; SerializedShaderFloatValue alphaToMask; SerializedStencilOp stencilOp; SerializedStencilOp stencilOpFront; SerializedStencilOp stencilOpBack; SerializedShaderFloatValue stencilReadMask; SerializedShaderFloatValue stencilWriteMask; SerializedShaderFloatValue stencilRef; SerializedShaderFloatValue fogStart; SerializedShaderFloatValue fogEnd; SerializedShaderFloatValue fogDensity; SerializedShaderVectorValue fogColor; int fogMode; int gpuProgramID; SerializedTagMap m_Tags; int m_LOD; bool! lighting
ShaderBindChannel: SInt8 source; SInt8 target
ParserBindChannels: vector<data:ShaderBindChannel>! m_Channels; int m_SourceMap
VectorParameter: int m_NameIndex; int m_Index; int m_ArraySize; SInt8 m_Type; SInt8! m_Dim
MatrixParameter: int m_NameIndex; int m_Index; int m_ArraySize; SInt8 m_Type; SInt8! m_RowCount
TextureParameter: int m_NameIndex; int m_Index; int m_SamplerIndex; bool m_MultiSampled; SInt8! m_Dim
BufferBinding: int m_NameIndex; int m_Index; int m_ArraySize
StructParameter: int m_NameIndex; int m_Index; int m_ArraySize; int m_StructSize; vector<data:VectorParameter> m_VectorMembers; vector<data:MatrixParameter> m_MatrixMembers
ConstantBuffer: int m_NameIndex; vector<data:MatrixParameter> m_MatrixParams; vector<data:VectorParameter> m_VectorParams; vector<data:StructParameter> m_StructParams; int m_Size; bool! m_IsPartialCB
UAVParameter: int m_NameIndex; int m_Index; int m_OriginalIndex
SamplerParameter: unsigned int sampler; int bindPoint
SerializedProgramParameters: vector<data:VectorParameter> m_VectorParams; vector<data:MatrixParameter> m_MatrixParams; vector<data:TextureParameter> m_TextureParams; vector<data:BufferBinding> m_BufferParams; vector<data:ConstantBuffer> m_ConstantBuffers; vector<data:BufferBinding> m_ConstantBufferBindings; vector<data:UAVParameter> m_UAVParams; vector<data:SamplerParameter> m_Samplers
'''
# The Unity 2022.3 Shader matches, node for node with those flags, the type tree in Ace Attorney Investigations Collection's bundles (Unity 2022.3.17f1), whose hash is the same
SHADER_2022_3 = _SHADER_COMMON + '''SerializedSubProgram: unsigned int m_BlobIndex; ParserBindChannels m_Channels; vector<data:UInt16> m_KeywordIndices; SInt8 m_ShaderHardwareTier; SInt8! m_GpuProgramType; SerializedProgramParameters m_Parameters; SInt64 m_ShaderRequirements
SerializedPlayerSubProgram: unsigned int m_BlobIndex; vector<data:UInt16> m_KeywordIndices; SInt64 m_ShaderRequirements; SInt8! m_GpuProgramType
SerializedProgram: vector<data:SerializedSubProgram> m_SubPrograms; vector<data:vector<data:SerializedPlayerSubProgram>> m_PlayerSubPrograms; vector<data:vector<data:unsigned int>> m_ParameterBlobIndices; SerializedProgramParameters m_CommonParameters; vector<data:UInt16> m_SerializedKeywordStateMask
SerializedPass: vector<data:Hash128> m_EditorDataHash; vector<data:UInt8> m_Platforms; map<data:pair(string,int)>~ m_NameIndices; int m_Type; SerializedShaderState m_State; unsigned int m_ProgramMask; SerializedProgram progVertex; SerializedProgram progFragment; SerializedProgram progGeometry; SerializedProgram progHull; SerializedProgram progDomain; SerializedProgram progRayTracing; bool m_HasInstancingVariant; bool! m_HasProceduralInstancingVariant; string m_UseName; string m_Name; string m_TextureName; SerializedTagMap m_Tags
SerializedSubShader: vector<data:SerializedPass> m_Passes; SerializedTagMap m_Tags; int m_LOD
SerializedShaderDependency: string from; string to
SerializedCustomEditorForRenderPipeline: string customEditorName; string renderPipelineType
SerializedShader: SerializedProperties m_PropInfo; vector<data:SerializedSubShader> m_SubShaders; vector<data:string> m_KeywordNames; vector<data:UInt8> m_KeywordFlags; string m_Name; string m_CustomEditorName; string m_FallbackName; vector<data:SerializedShaderDependency> m_Dependencies; vector<data:SerializedCustomEditorForRenderPipeline> m_CustomEditorForRenderPipelines; bool! m_DisableNoSubshadersMessage
PPtr<Shader>: int m_FileID; SInt64 m_PathID
PPtr<Texture>: int m_FileID; SInt64 m_PathID
Shader: string m_Name; SerializedShader m_ParsedForm; vector<data:unsigned int> platforms; vector<data:vector<data:unsigned int>> offsets; vector<data:vector<data:unsigned int>> compressedLengths; vector<data:vector<data:unsigned int>> decompressedLengths; vector<data:UInt8> compressedBlob; vector<data:unsigned int> stageCounts; vector<data:PPtr<Shader>> m_Dependencies; map<data:pair(string,PPtr<Texture>)>~ m_NonModifiableTextures; bool! m_ShaderIsBaked
'''
# Unity 6000.0.28f1 (Donkey Kong Country Returns HD) strips every tree and ships no bundles. Its Shader hash is the one BALL x PIT's 6000.0.62f1 bundles carry:
# the 2022.3 layout without the pass's editor hashes / platforms, with a final asset GUID. Checked against that bundle's nodes, order and alignment flags,
# and all 214 stripped Shader objects read to their exact ends. Keep the older layout intact: its pass headers still contain those two arrays.
SHADER_6000_0 = SHADER_2022_3.replace('vector<data:Hash128> m_EditorDataHash; vector<data:UInt8> m_Platforms; ', '').replace(
    'bool! m_ShaderIsBaked\n', 'bool! m_ShaderIsBaked; GUID m_AssetGUID\n') + 'GUID: unsigned int data[0]; unsigned int data[1]; unsigned int data[2]; unsigned int data[3]\n'
# The Unity 2020.3 Shader (Patrick's Parabox, Unity 2020.3.30f1: only Data/*.assets, its shaders the built-in ones in Data/Resources) matches the type tree in Fire Emblem Engage's bundles
# (Unity 2020.3.18f1), whose hash is the same: global and local keyword indices per subprogram, every subprogram in m_SubPrograms, no parameter blobs, keyword names or stage counts
SHADER_2020_3 = _SHADER_COMMON + '''SerializedSubProgram: unsigned int m_BlobIndex; ParserBindChannels m_Channels; vector<data:UInt16> m_GlobalKeywordIndices; vector<data:UInt16> m_LocalKeywordIndices; SInt8 m_ShaderHardwareTier; SInt8! m_GpuProgramType; SerializedProgramParameters m_Parameters; int m_ShaderRequirements
SerializedProgram: vector<data:SerializedSubProgram> m_SubPrograms; SerializedProgramParameters m_CommonParameters
SerializedPass: vector<data:Hash128> m_EditorDataHash; vector<data:UInt8> m_Platforms; vector<data:UInt16> m_LocalKeywordMask; vector<data:UInt16> m_GlobalKeywordMask; map<data:pair(string,int)>~ m_NameIndices; int m_Type; SerializedShaderState m_State; unsigned int m_ProgramMask; SerializedProgram progVertex; SerializedProgram progFragment; SerializedProgram progGeometry; SerializedProgram progHull; SerializedProgram progDomain; SerializedProgram progRayTracing; bool m_HasInstancingVariant; bool! m_HasProceduralInstancingVariant; string m_UseName; string m_Name; string m_TextureName; SerializedTagMap m_Tags
SerializedSubShader: vector<data:SerializedPass> m_Passes; SerializedTagMap m_Tags; int m_LOD
SerializedShaderDependency: string from; string to
SerializedShader: SerializedProperties m_PropInfo; vector<data:SerializedSubShader> m_SubShaders; string m_Name; string m_CustomEditorName; string m_FallbackName; vector<data:SerializedShaderDependency> m_Dependencies; bool! m_DisableNoSubshadersMessage
PPtr<Shader>: int m_FileID; SInt64 m_PathID
PPtr<Texture>: int m_FileID; SInt64 m_PathID
Shader: string m_Name; SerializedShader m_ParsedForm; vector<data:unsigned int> platforms; vector<data:vector<data:unsigned int>> offsets; vector<data:vector<data:unsigned int>> compressedLengths; vector<data:vector<data:unsigned int>> decompressedLengths; vector<data:UInt8> compressedBlob; vector<data:PPtr<Shader>> m_Dependencies; map<data:pair(string,PPtr<Texture>)>~ m_NonModifiableTextures; bool! m_ShaderIsBaked
'''
# The Unity 2021.2 Shader (LEGO Builder's Journey, Unity 2021.2.13f1: every serialized file is stripped and no bundle carries a tree), from Unity 2021.2.13f1's type tree as
# AssetRipper's TypeTreeDumps records it (StructsDump/release/2021.2.13f1.dump): 2021.2's subprograms drop the local keyword list (as Unity 2022 does), keep their parameters,
# and the pass carries the serialized keyword state mask. Checked node for node with the flags (2,174 nodes); all 195 Shader objects in the game's files read to their exact ends.
SHADER_2021_2 = _SHADER_COMMON + '''SerializedSubProgram: unsigned int m_BlobIndex; ParserBindChannels m_Channels; vector<data:UInt16> m_KeywordIndices; SInt8 m_ShaderHardwareTier; SInt8! m_GpuProgramType; SerializedProgramParameters m_Parameters; SInt64 m_ShaderRequirements
SerializedProgram: vector<data:SerializedSubProgram> m_SubPrograms; SerializedProgramParameters m_CommonParameters
SerializedPass: vector<data:Hash128> m_EditorDataHash; vector<data:UInt8> m_Platforms; map<data:pair(string,int)>~ m_NameIndices; int m_Type; SerializedShaderState m_State; unsigned int m_ProgramMask; SerializedProgram progVertex; SerializedProgram progFragment; SerializedProgram progGeometry; SerializedProgram progHull; SerializedProgram progDomain; SerializedProgram progRayTracing; bool m_HasInstancingVariant; bool! m_HasProceduralInstancingVariant; string m_UseName; string m_Name; string m_TextureName; SerializedTagMap m_Tags; vector<data:UInt16> m_SerializedKeywordStateMask
SerializedSubShader: vector<data:SerializedPass> m_Passes; SerializedTagMap m_Tags; int m_LOD
SerializedShaderDependency: string from; string to
SerializedCustomEditorForRenderPipeline: string customEditorName; string renderPipelineType
SerializedShader: SerializedProperties m_PropInfo; vector<data:SerializedSubShader> m_SubShaders; vector<data:string> m_KeywordNames; vector<data:UInt8> m_KeywordFlags; string m_Name; string m_CustomEditorName; string m_FallbackName; vector<data:SerializedShaderDependency> m_Dependencies; vector<data:SerializedCustomEditorForRenderPipeline> m_CustomEditorForRenderPipelines; bool! m_DisableNoSubshadersMessage
PPtr<Shader>: int m_FileID; SInt64 m_PathID
PPtr<Texture>: int m_FileID; SInt64 m_PathID
Shader: string m_Name; SerializedShader m_ParsedForm; vector<data:unsigned int> platforms; vector<data:vector<data:unsigned int>> offsets; vector<data:vector<data:unsigned int>> compressedLengths; vector<data:vector<data:unsigned int>> decompressedLengths; vector<data:UInt8> compressedBlob; vector<data:PPtr<Shader>> m_Dependencies; map<data:pair(string,PPtr<Texture>)>~ m_NonModifiableTextures; bool! m_ShaderIsBaked
'''
# PEANUTS(upstream-candidate): the Unity 2021.3.26f1 Shader (My Time at Sandrock: every serialized file is stripped, its asset bundles too, 3,000 of the 34,325 looked
# at, so no bundle lends a tree), from Unity 2021.3.26f1's type tree as AssetRipper's TypeTreeDumps records it (StructsDump/release/2021.3.26f1.dump). It is the 2021.2
# layout with a program's player subprograms and parameter blob indices and the Shader's stage counts, each as the 2022.3 layout has it; the pass keeps 2021.2's
# serialized keyword state mask. Checked node for node with the alignment flags (2,304 nodes), and the dump's tree gives the hash below (Unity's type hash: MD4 over each
# node's type, name, byte size, array flag, version and alignment flag; the same sum over the dump's ComputeShader gives COMPUTE_2021_3's key). All 287 Shader objects of
# the game's Data/ files and of its `shader` bundle read to their exact ends, and their 8,075 blob entries are exactly the player subprograms' 6,145 code entries and the
# 1,930 parameter entries. The name says 2021.3 as COMPUTE_2021_3 does: an earlier 2021.3 release without the stage counts has another hash and is not read by this one;
# which releases besides 2021.3.26f1 share the hash was not looked up.
SHADER_2021_3 = SHADER_2021_2.replace(
    'SerializedProgram: vector<data:SerializedSubProgram> m_SubPrograms; SerializedProgramParameters m_CommonParameters\n',
    'SerializedPlayerSubProgram: unsigned int m_BlobIndex; vector<data:UInt16> m_KeywordIndices; SInt64 m_ShaderRequirements; SInt8! m_GpuProgramType\n'
    'SerializedProgram: vector<data:SerializedSubProgram> m_SubPrograms; vector<data:vector<data:SerializedPlayerSubProgram>> m_PlayerSubPrograms; '
    'vector<data:vector<data:unsigned int>> m_ParameterBlobIndices; SerializedProgramParameters m_CommonParameters\n').replace(
    'vector<data:UInt8> compressedBlob; vector<data:PPtr<Shader>> m_Dependencies', 'vector<data:UInt8> compressedBlob; vector<data:unsigned int> stageCounts; vector<data:PPtr<Shader>> m_Dependencies')
# The Unity 2018.3 Shader (Raging Loop, Unity 2018.3.10f1: no bundles, its 48 shaders in Data/*.assets and Data/Resources), from Unity 2018.3.10f1's type tree as AssetRipper's TypeTreeDumps
# records it (StructsDump/release/2018.3.10f1.dump), checked node for node with the flags: older than the common structs above (no conservative raster state, no buffer array sizes, no partial
# constant buffers), the parameters in each subprogram, one segment per platform (offsets, compressedLengths and decompressedLengths are plain numbers per platform), no local keywords
SHADER_2018_3 = '''SerializedTextureProperty: string m_DefaultName; int m_TexDim
SerializedProperty: string m_Name; string m_Description; vector<data:string> m_Attributes; int m_Type; unsigned int m_Flags; float m_DefValue[0]; float m_DefValue[1]; float m_DefValue[2]; float m_DefValue[3]; SerializedTextureProperty m_DefTexture
SerializedProperties: vector<data:SerializedProperty> m_Props
SerializedShaderFloatValue: float val; string name
SerializedShaderRTBlendState: SerializedShaderFloatValue srcBlend; SerializedShaderFloatValue destBlend; SerializedShaderFloatValue srcBlendAlpha; SerializedShaderFloatValue destBlendAlpha; SerializedShaderFloatValue blendOp; SerializedShaderFloatValue blendOpAlpha; SerializedShaderFloatValue colMask
SerializedStencilOp: SerializedShaderFloatValue pass; SerializedShaderFloatValue fail; SerializedShaderFloatValue zFail; SerializedShaderFloatValue comp
SerializedShaderVectorValue: SerializedShaderFloatValue x; SerializedShaderFloatValue y; SerializedShaderFloatValue z; SerializedShaderFloatValue w; string name
SerializedTagMap: map<data:pair(string,string)>~ tags
SerializedShaderState: string m_Name; ''' + '; '.join(f'SerializedShaderRTBlendState rtBlend{i}' for i in range(8)) + '''; bool! rtSeparateBlend; SerializedShaderFloatValue zClip; SerializedShaderFloatValue zTest; SerializedShaderFloatValue zWrite; SerializedShaderFloatValue culling; SerializedShaderFloatValue offsetFactor; SerializedShaderFloatValue offsetUnits; SerializedShaderFloatValue alphaToMask; SerializedStencilOp stencilOp; SerializedStencilOp stencilOpFront; SerializedStencilOp stencilOpBack; SerializedShaderFloatValue stencilReadMask; SerializedShaderFloatValue stencilWriteMask; SerializedShaderFloatValue stencilRef; SerializedShaderFloatValue fogStart; SerializedShaderFloatValue fogEnd; SerializedShaderFloatValue fogDensity; SerializedShaderVectorValue fogColor; int fogMode; int gpuProgramID; SerializedTagMap m_Tags; int m_LOD; bool! lighting
ShaderBindChannel: SInt8 source; SInt8 target
ParserBindChannels: vector<data:ShaderBindChannel>! m_Channels; int m_SourceMap
VectorParameter: int m_NameIndex; int m_Index; int m_ArraySize; SInt8 m_Type; SInt8! m_Dim
MatrixParameter: int m_NameIndex; int m_Index; int m_ArraySize; SInt8 m_Type; SInt8! m_RowCount
TextureParameter: int m_NameIndex; int m_Index; int m_SamplerIndex; bool m_MultiSampled; SInt8! m_Dim
BufferBinding: int m_NameIndex; int m_Index
StructParameter: int m_NameIndex; int m_Index; int m_ArraySize; int m_StructSize; vector<data:VectorParameter> m_VectorMembers; vector<data:MatrixParameter> m_MatrixMembers
ConstantBuffer: int m_NameIndex; vector<data:MatrixParameter> m_MatrixParams; vector<data:VectorParameter> m_VectorParams; vector<data:StructParameter> m_StructParams; int m_Size
UAVParameter: int m_NameIndex; int m_Index; int m_OriginalIndex
SamplerParameter: unsigned int sampler; int bindPoint
SerializedSubProgram: unsigned int m_BlobIndex; ParserBindChannels m_Channels; vector<data:UInt16> m_KeywordIndices; SInt8 m_ShaderHardwareTier; SInt8! m_GpuProgramType; vector<data:VectorParameter> m_VectorParams; vector<data:MatrixParameter> m_MatrixParams; vector<data:TextureParameter> m_TextureParams; vector<data:BufferBinding> m_BufferParams; vector<data:ConstantBuffer> m_ConstantBuffers; vector<data:BufferBinding> m_ConstantBufferBindings; vector<data:UAVParameter> m_UAVParams; vector<data:SamplerParameter> m_Samplers; int m_ShaderRequirements
SerializedProgram: vector<data:SerializedSubProgram> m_SubPrograms
SerializedPass: map<data:pair(string,int)>~ m_NameIndices; int m_Type; SerializedShaderState m_State; unsigned int m_ProgramMask; SerializedProgram progVertex; SerializedProgram progFragment; SerializedProgram progGeometry; SerializedProgram progHull; SerializedProgram progDomain; bool m_HasInstancingVariant; bool! m_HasProceduralInstancingVariant; string m_UseName; string m_Name; string m_TextureName; SerializedTagMap m_Tags
SerializedSubShader: vector<data:SerializedPass> m_Passes; SerializedTagMap m_Tags; int m_LOD
SerializedShaderDependency: string from; string to
SerializedShader: SerializedProperties m_PropInfo; vector<data:SerializedSubShader> m_SubShaders; string m_Name; string m_CustomEditorName; string m_FallbackName; vector<data:SerializedShaderDependency> m_Dependencies; bool! m_DisableNoSubshadersMessage
PPtr<Shader>: int m_FileID; SInt64 m_PathID
PPtr<Texture>: int m_FileID; SInt64 m_PathID
Shader: string m_Name; SerializedShader m_ParsedForm; vector<data:unsigned int> platforms; vector<data:unsigned int> offsets; vector<data:unsigned int> compressedLengths; vector<data:unsigned int> decompressedLengths; vector<data:UInt8> compressedBlob; vector<data:PPtr<Shader>> m_Dependencies; map<data:pair(string,PPtr<Texture>)>~ m_NonModifiableTextures; bool! m_ShaderIsBaked
'''
# The Unity 5.6 Shader (INSIDE: its serialized files carry no type trees, and no bundle carries a tree), equal to AssetRipper's TypeTreeDumps
# StructsDump/release/5.6.4f1.dump node for node (1,137 nodes, the alignment flags included). It is a layout of its own, older than the common structs.
SHADER_5_6 = '''SerializedTextureProperty: string m_DefaultName; int m_TexDim
SerializedProperty: string m_Name; string m_Description; vector<data:string>~ m_Attributes; int m_Type; unsigned int m_Flags; float m_DefValue[0]; float m_DefValue[1]; float m_DefValue[2]; float m_DefValue[3]; SerializedTextureProperty m_DefTexture
SerializedProperties: vector<data:SerializedProperty>~ m_Props
SerializedShaderFloatValue: float val; string name
SerializedShaderRTBlendState: SerializedShaderFloatValue srcBlend; SerializedShaderFloatValue destBlend; SerializedShaderFloatValue srcBlendAlpha; SerializedShaderFloatValue destBlendAlpha; SerializedShaderFloatValue blendOp; SerializedShaderFloatValue blendOpAlpha; SerializedShaderFloatValue colMask
SerializedStencilOp: SerializedShaderFloatValue pass; SerializedShaderFloatValue fail; SerializedShaderFloatValue zFail; SerializedShaderFloatValue comp
SerializedShaderVectorValue: SerializedShaderFloatValue x; SerializedShaderFloatValue y; SerializedShaderFloatValue z; SerializedShaderFloatValue w; string name
SerializedTagMap: map<data:pair(string,string)>~ tags
SerializedShaderState: string m_Name; SerializedShaderRTBlendState rtBlend0; SerializedShaderRTBlendState rtBlend1; SerializedShaderRTBlendState rtBlend2; SerializedShaderRTBlendState rtBlend3; SerializedShaderRTBlendState rtBlend4; SerializedShaderRTBlendState rtBlend5; SerializedShaderRTBlendState rtBlend6; SerializedShaderRTBlendState rtBlend7; bool! rtSeparateBlend; SerializedShaderFloatValue zTest; SerializedShaderFloatValue zWrite; SerializedShaderFloatValue culling; SerializedShaderFloatValue offsetFactor; SerializedShaderFloatValue offsetUnits; SerializedShaderFloatValue alphaToMask; SerializedStencilOp stencilOp; SerializedStencilOp stencilOpFront; SerializedStencilOp stencilOpBack; SerializedShaderFloatValue stencilReadMask; SerializedShaderFloatValue stencilWriteMask; SerializedShaderFloatValue stencilRef; SerializedShaderFloatValue fogStart; SerializedShaderFloatValue fogEnd; SerializedShaderFloatValue fogDensity; SerializedShaderVectorValue fogColor; int fogMode; int gpuProgramID; SerializedTagMap m_Tags; int m_LOD; bool! lighting
ShaderBindChannel: SInt8 source; SInt8 target
ParserBindChannels: vector<data:ShaderBindChannel>~! m_Channels; int m_SourceMap
VectorParameter: int m_NameIndex; int m_Index; int m_ArraySize; SInt8 m_Type; SInt8! m_Dim
MatrixParameter: int m_NameIndex; int m_Index; int m_ArraySize; SInt8 m_Type; SInt8! m_RowCount
TextureParameter: int m_NameIndex; int m_Index; int m_SamplerIndex; SInt8! m_Dim
BufferBinding: int m_NameIndex; int m_Index
ConstantBuffer: int m_NameIndex; vector<data:MatrixParameter>~ m_MatrixParams; vector<data:VectorParameter>~ m_VectorParams; int m_Size
UAVParameter: int m_NameIndex; int m_Index; int m_OriginalIndex
SerializedSubProgram: unsigned int m_BlobIndex; ParserBindChannels m_Channels; vector<data:UInt16>~ m_KeywordIndices; SInt8 m_ShaderHardwareTier; SInt8! m_GpuProgramType; vector<data:VectorParameter>~ m_VectorParams; vector<data:MatrixParameter>~ m_MatrixParams; vector<data:TextureParameter>~ m_TextureParams; vector<data:BufferBinding>~ m_BufferParams; vector<data:ConstantBuffer>~ m_ConstantBuffers; vector<data:BufferBinding>~ m_ConstantBufferBindings; vector<data:UAVParameter>~ m_UAVParams
SerializedProgram: vector<data:SerializedSubProgram>~ m_SubPrograms
SerializedPass: map<data:pair(string,int)>~ m_NameIndices; int m_Type; SerializedShaderState m_State; unsigned int m_ProgramMask; SerializedProgram progVertex; SerializedProgram progFragment; SerializedProgram progGeometry; SerializedProgram progHull; SerializedProgram progDomain; bool! m_HasInstancingVariant; string m_UseName; string m_Name; string m_TextureName; SerializedTagMap m_Tags
SerializedSubShader: vector<data:SerializedPass>~ m_Passes; SerializedTagMap m_Tags; int m_LOD
SerializedShaderDependency: string from; string to
SerializedShader: SerializedProperties m_PropInfo; vector<data:SerializedSubShader>~ m_SubShaders; string m_Name; string m_CustomEditorName; string m_FallbackName; vector<data:SerializedShaderDependency>~ m_Dependencies; bool! m_DisableNoSubshadersMessage
PPtr<Shader>: int m_FileID; SInt64 m_PathID
Shader: string m_Name; SerializedShader m_ParsedForm; vector<data:unsigned int>~ platforms; vector<data:unsigned int>~ offsets; vector<data:unsigned int>~ compressedLengths; vector<data:unsigned int>~ decompressedLengths; vector<data:UInt8> compressedBlob; vector<data:PPtr<Shader>>~ m_Dependencies; bool! m_ShaderIsBaked'''

# Unity 2017.4.28f1 (Return of the Obra Dinn): the same layout except for these two absent fields, checked against
# AssetRipper's TypeTreeDumps StructsDump/release/2017.4.28f1.dump. The built-in resources strip their trees and no bundle
# supplies this hash. The instancing flag itself takes the alignment formerly carried by the following flag.
SHADER_2017_4 = SHADER_2018_3.replace('bool m_HasInstancingVariant; bool! m_HasProceduralInstancingVariant',
                                      'bool! m_HasInstancingVariant').replace(
    '; map<data:pair(string,PPtr<Texture>)>~ m_NonModifiableTextures', '')
# The Unity 2019.4 Shader (Dodgeball Academia, Unity 2019.4.21f1: every serialized file is stripped and no bundle carries a tree), from Unity 2019.4.21f1's type tree as AssetRipper's
# TypeTreeDumps records it (StructsDump/release/2019.4.21f1.dump): the 2018.3 layout with global and local keyword indices per subprogram, a ray tracing program in each pass, and 2019.3's
# segments (offsets, compressedLengths and decompressedLengths hold one list per platform). Checked node for node with the flags (1,481 nodes), and equal to the tree Subnautica's 2019.4.36f1
# bundles carry under the same hash; all 62 of Dodgeball Academia's Shader objects read to their exact ends.
SHADER_2019_4 = SHADER_2018_3.replace('vector<data:UInt16> m_KeywordIndices', 'vector<data:UInt16> m_GlobalKeywordIndices; vector<data:UInt16> m_LocalKeywordIndices').replace(
    'SerializedProgram progDomain; bool', 'SerializedProgram progDomain; SerializedProgram progRayTracing; bool').replace(
    'vector<data:unsigned int> offsets; vector<data:unsigned int> compressedLengths; vector<data:unsigned int> decompressedLengths',
    'vector<data:vector<data:unsigned int>> offsets; vector<data:vector<data:unsigned int>> compressedLengths; vector<data:vector<data:unsigned int>> decompressedLengths')
# The Unity 2019.2 Shader (Unity 2019.2.5f1: every serialized file is stripped and no bundle carries a tree), from Unity 2019.2.5f1's type tree as AssetRipper's
# TypeTreeDumps records it (StructsDump/release/2019.2.5f1.dump): the 2019.4 layout without the ray tracing program (2019.3) and with 2018.3's single list of offsets,
# compressedLengths and decompressedLengths (2019.3's segments). Checked node for node with the alignment flags (1,345 nodes); every Shader object of a stripped
# 2019.2 player's serialized files read to its exact end.
SHADER_2019_2 = SHADER_2019_4.replace('SerializedProgram progDomain; SerializedProgram progRayTracing; bool', 'SerializedProgram progDomain; bool').replace(
    'vector<data:vector<data:unsigned int>> offsets; vector<data:vector<data:unsigned int>> compressedLengths; vector<data:vector<data:unsigned int>> decompressedLengths',
    'vector<data:unsigned int> offsets; vector<data:unsigned int> compressedLengths; vector<data:unsigned int> decompressedLengths')
# Unity 2020.1.17f1 adds conservative raster state and a buffer binding array size to the 2019.4 Shader layout.
# The release tree in AssetRipper's TypeTreeDumps has 1,499 nodes with these alignment flags.
SHADER_2020_1 = SHADER_2019_4.replace(
    'SerializedShaderFloatValue culling; ', 'SerializedShaderFloatValue culling; SerializedShaderFloatValue conservative; ').replace(
    'BufferBinding: int m_NameIndex; int m_Index\n', 'BufferBinding: int m_NameIndex; int m_Index; int m_ArraySize\n')
# The Unity 2022.3 ComputeShader (Monster Train 2, Unity 2022.3.54f1: 12 in Data/sharedassets2.assets, which carries no type trees, and no bundle has one), from Unity 2022.3.54f1's type tree
# as AssetRipper's TypeTreeDumps records it (StructsDump/release/2022.3.54f1.dump). Each kernel variant's code is a program code of one stage, compute (the layout of a Shader's subprogram code)
COMPUTE_2022_3 = '''ComputeShaderResource: string name; string generatedName; int bindPoint; int samplerBindPoint; int texDimension
ComputeShaderBuiltinSampler: unsigned int sampler; int bindPoint
ComputeShaderKernel: vector<data:unsigned int> cbVariantIndices; vector<data:ComputeShaderResource> cbs; vector<data:ComputeShaderResource> textures; vector<data:ComputeShaderBuiltinSampler> builtinSamplers; vector<data:ComputeShaderResource> inBuffers; vector<data:ComputeShaderResource> outBuffers; vector<data:UInt8> code; vector<data:unsigned int>~ threadGroupSize; SInt64 requirements
ComputeShaderKernelParent: string name; vector<data:ComputeShaderKernel> uniqueVariants; vector<data:pair(string,unsigned int)> variantIndices; vector<data:string> globalKeywords; vector<data:string> localKeywords; vector<data:string> dynamicKeywords
ComputeShaderParam: string name; int type; unsigned int offset; unsigned int arraySize; unsigned int rowCount; unsigned int colCount
ComputeShaderCB: string name; int byteSize; vector<data:ComputeShaderParam> params
ComputeShaderPlatformVariant: int targetRenderer; int targetLevel; vector<data:ComputeShaderKernelParent> kernels; vector<data:ComputeShaderCB> constantBuffers; bool! resourcesResolved
ComputeShader: string m_Name; vector<data:ComputeShaderPlatformVariant> variants
'''
# Unity 2021.3.18f1 (Shin chan: Shiro and the Coal Town, PR #440): checked against all 144 nodes and alignment flags
# of AssetRipper's StructsDump/release/2021.3.18f1.dump. Code is bytes in both layouts; 2021.3 stores keyword variants
# in a map and uses a staticvector for threadGroupSize. Keep resourcesResolved aligned between platform variants.
COMPUTE_2021_3 = COMPUTE_2022_3.replace(
    'vector<data:ComputeShaderKernel> uniqueVariants; vector<data:pair(string,unsigned int)> variantIndices',
    'map<data:pair(string,ComputeShaderKernel)>~ variantMap').replace(
    '; vector<data:string> dynamicKeywords', '').replace(
    'vector<data:unsigned int>~ threadGroupSize', 'staticvector<data:unsigned int>~ threadGroupSize')
# Unity 2020.3 (type hash d0171b849bb064b2424893e7d4809be5; found on MADiSON, 2020.3.27f1): AssetRipper's StructsDump/release/2020.3.27f1.dump, class 72.
# The hash is not MADiSON's alone: the release dumps of 2020.3.0f1, 18f1, 27f1, 30f1 and 48f1 all give it.
# The 2021.3 layout (variantMap, unaligned staticvector threadGroupSize) without the kernel's trailing SInt64 requirements.
COMPUTE_2020_3 = COMPUTE_2021_3.replace('; SInt64 requirements', '')
# Unity 2020.1.17f1 has one validKeywords list per kernel parent.
COMPUTE_2020_1 = COMPUTE_2020_3.replace('vector<data:string> globalKeywords; vector<data:string> localKeywords',
                                      'vector<data:string> validKeywords')
# Unity 2019.4.27f1's release tree (AssetRipper TypeTreeDumps, StructsDump/release/2019.4.27f1.dump): kernels hold code directly, without keyword variants or requirements.
# Pokemon Brilliant Diamond's stripped built-ins use this hash; their GPU skinning dispatch needs these kernels. Checked against the dump's nodes and alignment flags.
COMPUTE_2019_4 = '''ComputeShaderResource: string name; string generatedName; int bindPoint; int samplerBindPoint; int texDimension
ComputeShaderBuiltinSampler: unsigned int sampler; int bindPoint
ComputeShaderKernel: string name; vector<data:ComputeShaderResource> cbs; vector<data:ComputeShaderResource> textures; vector<data:ComputeShaderBuiltinSampler> builtinSamplers; vector<data:ComputeShaderResource> inBuffers; vector<data:ComputeShaderResource> outBuffers; vector<data:UInt8> code; staticvector<data:unsigned int>~ threadGroupSize
ComputeShaderParam: string name; int type; int offset; int arraySize; int rowCount; int colCount
ComputeShaderCB: string name; int byteSize; vector<data:ComputeShaderParam> params
ComputeShaderVariant: int targetRenderer; int targetLevel; vector<data:ComputeShaderKernel> kernels; vector<data:ComputeShaderCB> constantBuffers; bool! resourcesResolved
ComputeShader: string m_Name; vector<data:ComputeShaderVariant> variants
'''
# Unity 2017.4.28f1's release tree (AssetRipper TypeTreeDumps, StructsDump/release/2017.4.28f1.dump, class 72):
# resources hold a ComputeBufferCounter instead of the later sampler / dimension fields; kernels already hold code directly.
# Return of the Obra Dinn's stripped built-ins use this hash; its internalskinning object (12 kernels) reads to its exact end.
COMPUTE_2017_4 = COMPUTE_2019_4.replace('int samplerBindPoint; int texDimension', 'ComputeBufferCounter counter') + \
    'ComputeBufferCounter: int bindpoint; int offset\n'
# Unity 6000.3 (Hello Kitty Party Land, 6000.3.11f1: its stripped built-ins, GPU skinning among them, in Data/Resources/unity default resources, and Data/globalgamemanagers.assets carry no type trees):
# 2022.3's layout with a resource type after each resource's texture dimension and threadGroupSize a staticvector again. All 159 nodes and alignment flags match AssetRipper's
# StructsDump/release dumps of 6000.3.0b4, 6000.3.0f1, 6000.3.11f1 and 6000.3.20f1.
COMPUTE_6000_3 = COMPUTE_2022_3.replace('int texDimension', 'int texDimension; int resType').replace(
    'vector<data:unsigned int>~ threadGroupSize', 'staticvector<data:unsigned int>~ threadGroupSize')
CLASS_COMPUTE_SHADER = 72
KNOWN_TREES = {(CLASS_SHADER, bytes.fromhex('a70f7abc6586fb35b3a0641aa81e9375')): ('Shader', SHADER_5_6),
               (CLASS_SHADER, bytes.fromhex('4496e93f2179252104401c8dda0a1751')): ('Shader', SHADER_5_6),   # PEANUTS(upstream-candidate): Unity 5.5.0p1 (Ben 10): the 5.6 layout reads its 112 Shader objects to their last byte
               (CLASS_SHADER, bytes.fromhex('ea424a5fc1e48db62144df956f9e1005')): ('Shader', SHADER_2022_3),
               (CLASS_SHADER, bytes.fromhex('d8236c9bd87d85edb203acf352348124')): ('Shader', SHADER_2021_2),
               (CLASS_SHADER, bytes.fromhex('f0c184272a05e54447e36366ec4876a6')): ('Shader', SHADER_2021_3),   # PEANUTS(upstream-candidate): Unity 2021.3.26f1 (above)
               (CLASS_SHADER, bytes.fromhex('2ec7223dce3af4232b14ae1441bd7999')): ('Shader', SHADER_6000_0),
               (CLASS_SHADER, bytes.fromhex('a30e3dcf6c6d25153d6f64e5e41caf4e')): ('Shader', SHADER_2020_3),
               (CLASS_SHADER, bytes.fromhex('31c1d774d30883c78dfe966a3fc76e7e')): ('Shader', SHADER_2020_1),
               (CLASS_SHADER, bytes.fromhex('ed2a06ce7fb8203f6efb5ab5e0ce20d5')): ('Shader', SHADER_2019_4),
               (CLASS_SHADER, bytes.fromhex('ba38e7fa8c2561e09fad219bd4b98f3b')): ('Shader', SHADER_2019_2),
               (CLASS_SHADER, bytes.fromhex('8db760073e1392061e4a36995f0735af')): ('Shader', SHADER_2018_3),
               (CLASS_SHADER, bytes.fromhex('266d53113fa30d2b858f2768f92eaa14')): ('Shader', SHADER_2017_4),
               (CLASS_COMPUTE_SHADER, bytes.fromhex('43a0948a3f403068c0b31bff90ba0c9a')): ('ComputeShader', COMPUTE_6000_3),
               (CLASS_COMPUTE_SHADER, bytes.fromhex('bfdf63ab0ce84d5a2c765ee560d90fe7')): ('ComputeShader', COMPUTE_2022_3),
               (CLASS_COMPUTE_SHADER, bytes.fromhex('abd9135b8ce83d043fef4e9ec7f53366')): ('ComputeShader', COMPUTE_2021_3),
               (CLASS_COMPUTE_SHADER, bytes.fromhex('d0171b849bb064b2424893e7d4809be5')): ('ComputeShader', COMPUTE_2020_3),
               (CLASS_COMPUTE_SHADER, bytes.fromhex('3560e48193e55f4b8f8a36657cb38b7f')): ('ComputeShader', COMPUTE_2020_1),
               (CLASS_COMPUTE_SHADER, bytes.fromhex('1a95529ac2eb1a97cd9d2a4356bd722f')): ('ComputeShader', COMPUTE_2019_4),
               (CLASS_COMPUTE_SHADER, bytes.fromhex('781bfaa64a7e305b5de35905f0292fca')): ('ComputeShader', COMPUTE_2017_4),   # PEANUTS(upstream-candidate): Unity 5.5.0p1 (Ben 10): its one ComputeShader reads to its last byte
               (CLASS_COMPUTE_SHADER, bytes.fromhex('20291e020d10074c35d8286f5191593f')): ('ComputeShader', COMPUTE_2017_4)}

def _split_top(s, sep):   # s split at sep outside <> and ()
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch in '<(': depth += 1
        elif ch in '>)': depth -= 1
        if ch == sep and not depth: out.append(cur); cur = ''
        else: cur += ch
    return out + [cur]

def tree_from_layout(root, layout):
    """a KNOWN_TREES entry → the type tree's root Node, as a serialized file with type trees would give it (types, names and alignment flags; byte sizes are not kept)"""
    structs = {}
    for line in layout.strip().split('\n'):
        name, body = line.split(': ', 1)
        structs[name] = [f.rsplit(' ', 1) for f in body.split('; ')]
    def node(t, name):
        flags = 0
        if t.endswith('!'): t, flags = t[:-1], 0x4000
        arr_align = 0x4000
        if t.endswith('~'): t, arr_align = t[:-1], 0
        def array(el):
            a = Node('Array', 'Array', -1, arr_align); a.kids = [Node('int', 'size', 4, 0), el]; return a
        if t == 'string':
            n = Node('string', name, -1, flags); n.kids = [array(Node('char', 'data', 1, 0))]
        elif t.startswith(('vector<', 'map<', 'staticvector<')):
            kind, inner = t[:-1].split('<', 1); el_name, el_type = inner.split(':', 1)
            n = Node(kind, name, -1, flags); n.kids = [array(node(el_type, el_name))]
        elif t.startswith('pair('):
            first, second = _split_top(t[5:-1], ',')
            n = Node('pair', name, -1, flags); n.kids = [node(first, 'first'), node(second, 'second')]
        elif t in structs:
            n = Node(t, name, -1, flags); n.kids = [node(ft, fn) for ft, fn in structs[t]]
        elif t in PRIM: n = Node(t, name, struct.calcsize(PRIM[t]), flags)
        else: raise ValueError(f'type tree layout: unknown type {t}')
        return n
    return node(root, 'Base')

_KNOWN = {}
def known_tree(cid, h):
    if (cid, h) not in _KNOWN: _KNOWN[cid, h] = tree_from_layout(*KNOWN_TREES[cid, h])
    return _KNOWN[cid, h]

def serialized_objects(d, common, want=None, trees=None):
    """serialized file → yields (class ID, path ID, object dict); want = only decode these class IDs.
    trees = {(class ID, type hash): type tree}: files with type trees record theirs, files without (the game's own data.unity3d and so on) borrow one of the same class and hash -- the same hash means the same layout"""
    le, doff, tlist, objs = _tables(d, common, want, trees)
    for pid, start, size, ti in objs:
        cid, h, root = tlist[ti]
        if want and cid not in want: continue
        if root is None: raise NoTree(f'class {cid} (type hash {h.hex()}) has no type tree available')
        o = Reader(d, le); o.d = d[doff + start:doff + start + size]
        yield cid, pid, _read(o, root)

CLASS_TEXT_ASSET = 49

def text_assets(d, common):
    """serialized file → yields (path ID, name, script bytes) of its TextAsset objects (class 49). The object starts with the same two fields in every Unity version these tools read
    (m_Name, then m_Script: an aligned string each), so it is read without a type tree, also from files that carry none"""
    le, doff, tlist, objs = _tables(d, common, {CLASS_TEXT_ASSET}, None)
    for pid, start, size, ti in objs:
        if tlist[ti][0] != CLASS_TEXT_ASSET: continue
        r = Reader(d, le); r.d = d[doff + start:doff + start + size]
        if len(r.d) < 8: continue
        ln = r.u('i')
        # A TextAsset is m_Name then m_Script, two aligned strings. The first 4 bytes are the name's length (already read), so the name must leave 4 more
        # for the script's length field after it: the -8 is those two 4-byte length fields. Anything else is not this layout, so leave it out.
        if not 0 <= ln <= len(r.d) - 8: continue
        name = r.d[r.p:r.p + ln].decode('utf-8', 'replace'); r.p += ln; r.align()
        if r.p + 4 > len(r.d): continue   # the name's padding left no room for the script's length
        ln = r.u('i')
        if not 0 <= ln <= len(r.d) - r.p: continue
        yield pid, name, r.d[r.p:r.p + ln]

def _tables(d, common, want, trees):
    """serialized file → (little-endian, data offset, [(class ID, type hash, type tree or None)], [(path ID, start, size, type index)]): its type table and object table"""
    msz, fsz, ver, doff = struct.unpack_from('>IIII', d, 0)
    if not 17 <= ver <= 22: raise ValueError(f'serialized file format {ver} is not supported')
    p = 16; le = d[p] == 0; p += 4
    if ver >= 22: msz, fsz, doff, _ = struct.unpack_from('>Iqqq', d, p); p += 28
    r = Reader(d, le); r.p = p
    _, r.p = _cstr(d, r.p); r.u('i'); tt = r.u('?')
    tlist = []
    for _ in range(r.u('i')):
        cid = r.u('i'); r.u('B'); r.u('h')
        if cid == 114: r.p += 16   # script ID
        h = d[r.p:r.p + 16]; r.p += 16
        root = None
        if tt:
            nn, sb = r.u('i'), r.u('i'); raw = [r.u('HBBIIiiiQ' if ver >= 19 else 'HBBIIiii') for _ in range(nn)]   # refTypeHash from format 19
            buf = d[r.p:r.p + sb]; r.p += sb
            def st(o):
                if o & 0x80000000: return common.get(o & 0x7fffffff, f'?{o & 0x7fffffff}')
                return buf[o:buf.index(b'\0', o)].decode('utf-8', 'replace')
            stack = []
            for _v, lv, _tf, to, no, bs, _ix, mf, *_ in raw:
                nd = Node(st(to), st(no), bs, mf)
                del stack[lv:]
                if stack: stack[-1].kids.append(nd)
                else: root = nd
                stack.append(nd)
            if ver >= 21: n = r.u('i'); r.p += 4 * n   # type dependencies
            if trees is not None and (want is None or cid in want): trees.setdefault((cid, h), root)
        elif trees is not None: root = trees.get((cid, h))
        tlist.append((cid, h, root))
    objs = []
    for _ in range(r.u('i')):
        r.align(); pid = r.u('q'); start = r.u('q') if ver >= 22 else r.u('I'); size = r.u('I'); ti = r.u('i')
        objs.append((pid, start, size, ti))
    return le, doff, tlist, objs

def _is_serialized_head(head, total_size):
    if total_size < 48 or len(head) < 40: return False
    ver = struct.unpack_from('>I', head, 8)[0]
    if not 17 <= ver <= 22 or head[16] not in (0, 1): return False
    if ver >= 22: msz, fsz, doff = struct.unpack_from('>Iqq', head, 20)
    else: msz, fsz, _, doff = struct.unpack_from('>IIII', head, 0)
    return fsz == total_size and 0 < msz < fsz and doff <= fsz

def is_serialized(d):
    """does it look like a serialized file (big-endian header: format 17..22; from 22 the sizes follow +0x14)"""
    return _is_serialized_head(d, len(d))

def shader_programs(sh, only=None):
    """Shader object → yields (platform, subprogram index, subprogram bytes); only = the subprogram indices to yield (None: all)"""
    blob = sh['compressedBlob']
    for i, plat in enumerate(sh['platforms']):
        offs, clen, dlen = sh['offsets'][i], sh['compressedLengths'][i], sh['decompressedLengths'][i]
        if not isinstance(offs, list):   # before 2019.3: one segment per platform, 8-byte entries {offset, length}
            s0 = _lz4(blob[offs:offs + clen], dlen); n = struct.unpack_from('<I', s0, 0)[0]
            for k in range(n):
                off, ln = struct.unpack_from('<II', s0, 4 + 8 * k)
                if only is None or k in only: yield plat, k, s0[off:off + ln]
            continue
        segs = [_lz4(blob[o:o + c], u) for o, c, u in zip(offs, clen, dlen)]
        if not segs: continue
        s0 = segs[0]; n = struct.unpack_from('<I', s0, 0)[0]
        for k in range(n):
            off, ln, seg = struct.unpack_from('<III', s0, 4 + 12 * k)
            if only is None or k in only: yield plat, k, segs[seg][off:off + ln]

def subprogram(b):
    """subprogram header → (version, program type, keywords, local keywords, program code, offset after the code)"""
    r = Reader(b, True)
    ver, ptype = r.u('i'), r.u('i'); r.p += 12
    if ver >= 201608170: r.p += 4
    def strs():
        out = []
        for _ in range(r.u('i')):
            ln = r.u('i'); out.append(b[r.p:r.p + ln].decode('utf-8', 'replace')); r.p += ln; r.align()
        return out
    kw = strs(); lkw = strs() if 201806140 <= ver < 202012090 else []   # subprogram version 202012090 (Unity 2021.2 on) has no local keyword list (Ace Attorney Investigations Collection, Unity 2022.3)
    ln = r.u('i'); code = b[r.p:r.p + ln]; r.p += ln; r.align()
    return ver, ptype, kw, lkw, code, r.p
