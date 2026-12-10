// Shared packed NVN state functions and entry names.
NVN_STATE(nvnBlendStateSetDefaults, void, NVNblendState *s)
NVN_BODY({ *ST(blend_st, s) = (blend_st){0, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO, NVN_BLEND_EQUATION_ADD, NVN_BLEND_EQUATION_ADD, 0, 0, 0}; })
NVN_STATE(nvnBlendStateSetBlendTarget, void, NVNblendState *s, int t)
NVN_BODY({ ST(blend_st, s)->target = t; })
NVN_STATE(nvnBlendStateSetBlendFunc, void, NVNblendState *s, NVNblendFunc sr, NVNblendFunc dr, NVNblendFunc sa, NVNblendFunc da)
NVN_BODY({
    blend_st *o = ST(blend_st, s); o->src_rgb = sr; o->dst_rgb = dr; o->src_a = sa; o->dst_a = da;
})
NVN_STATE(nvnBlendStateSetBlendEquation, void, NVNblendState *s, NVNblendEquation er, NVNblendEquation ea)
NVN_BODY({ ST(blend_st, s)->eq_rgb = er; ST(blend_st, s)->eq_a = ea; })
// Advanced blend modes (NV_blend_equation_advanced): kept in the state, and while one is set the hardware ignores the blend functions. The replay blends the Porter-Duff modes with
// the fixed-function factors they amount to (adv_blend in nvn_mtl.m); multiply, screen, overlay and the rest have no Metal blend state. Mode 0 (none, which Luigi's Mansion 3 sets
// on every blend state) is the default; Mario vs. Donkey Kong 1.0.1 sets SRC_OVER (8) on one state in its levels
NVN_STATE(nvnBlendStateSetAdvancedMode, void, NVNblendState *s, NVNblendAdvancedMode mode)
NVN_BODY({ ST(blend_st, s)->adv = (unsigned)mode <= NVN_BLEND_ADVANCED_MODE_HSL_LUMINOSITY ? mode : 0; })
NVN_STATE(nvnBlendStateSetAdvancedPremultipliedSrc, void, NVNblendState *s, uint32_t pm)
NVN_BODY({ ST(blend_st, s)->adv_npm = !B(pm); })
NVN_STATE(nvnBlendStateSetAdvancedOverlap, void, NVNblendState *s, NVNblendAdvancedOverlap o)
NVN_BODY({ ST(blend_st, s)->adv_ovl = (unsigned)o & 3; })
NVN_STATE(nvnColorStateSetDefaults, void, NVNcolorState *s)
NVN_BODY({ *ST(color_st, s) = (color_st){0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; })
NVN_STATE(nvnColorStateSetBlendEnable, void, NVNcolorState *s, int i, uint32_t en)
NVN_BODY({
    color_st *o = ST(color_st, s); if (i < 0 || i > 7) return;
    o->blend_en = B(en) ? (o->blend_en | 1u << i) : (o->blend_en & ~(1u << i));
})
NVN_STATE(nvnChannelMaskStateSetDefaults, void, NVNchannelMaskState *s)
NVN_BODY({ ST(chmask_st, s)->mask = 0xffffffffu; })
NVN_STATE(nvnChannelMaskStateSetChannelMask, void, NVNchannelMaskState *s, int i, uint32_t r, uint32_t g, uint32_t b, uint32_t a)
NVN_BODY({
    if (i < 0 || i > 7) return;
    uint32_t m = (B(r) ? 1 : 0) | (B(g) ? 2 : 0) | (B(b) ? 4 : 0) | (B(a) ? 8 : 0);
    chmask_st *o = ST(chmask_st, s); o->mask = (o->mask & ~(0xfu << (4 * i))) | m << (4 * i);
})
NVN_STATE(nvnMultisampleStateSetDefaults, void, NVNmultisampleState *s)
NVN_BODY({ memset(s, 0, sizeof(ms_st)); ST(ms_st, s)->enable = 1; })
NVN_STATE(nvnMultisampleStateSetMultisampleEnable, void, NVNmultisampleState *s, uint32_t e)
NVN_BODY({ ST(ms_st, s)->enable = B(e) != 0; })
NVN_STATE(nvnMultisampleStateSetSamples, void, NVNmultisampleState *s, int n)
NVN_BODY({ ST(ms_st, s)->samples = (uint8_t)n; })
NVN_STATE(nvnMultisampleStateSetAlphaToCoverageEnable, void, NVNmultisampleState *s, uint32_t e)
NVN_BODY({ ST(ms_st, s)->a2c = B(e) != 0; })
NVN_STATE(nvnMultisampleStateSetSampleLocationsEnable, void, NVNmultisampleState *s, uint32_t e)
NVN_BODY({ ST(ms_st, s)->sl_en = B(e) != 0; })
#ifndef _WIN32
NVN_STATE(nvnMultisampleStateSetSampleLocations, void, NVNmultisampleState *s, int start, int n, const float *v)
NVN_BODY({ (void)s; (void)start; (void)n; (void)v; })
#endif
NVN_STATE(nvnMultisampleStateGetSamples, int, const NVNmultisampleState *s)
NVN_BODY({ return ((const ms_st *)s)->samples; })
NVN_STATE(nvnMultisampleStateGetMultisampleEnable, NVNboolean, const NVNmultisampleState *s)
NVN_BODY({ return ((const ms_st *)s)->enable; })
NVN_STATE(nvnPolygonStateSetDefaults, void, NVNpolygonState *s)
NVN_BODY({ *ST(poly_st, s) = (poly_st){NVN_FACE_NONE, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0}; })
NVN_STATE(nvnPolygonStateSetCullFace, void, NVNpolygonState *s, NVNface f)
NVN_BODY({ ST(poly_st, s)->cull = f; })
NVN_STATE(nvnPolygonStateSetFrontFace, void, NVNpolygonState *s, NVNfrontFace f)
NVN_BODY({ ST(poly_st, s)->front = f; })
NVN_STATE(nvnPolygonStateSetPolygonMode, void, NVNpolygonState *s, NVNpolygonMode m)
NVN_BODY({ ST(poly_st, s)->mode = m; })
NVN_STATE(nvnPolygonStateSetPolygonOffsetEnables, void, NVNpolygonState *s, int e)
NVN_BODY({ ST(poly_st, s)->offset_en = e; })
NVN_STATE(nvnDepthStencilStateSetDefaults, void, NVNdepthStencilState *s)
NVN_BODY({
    *ST(ds_st, s) = (ds_st){0, 1, NVN_DEPTH_FUNC_LESS, 0, NVN_STENCIL_FUNC_ALWAYS, NVN_STENCIL_FUNC_ALWAYS,
                            NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP, NVN_STENCIL_OP_KEEP};
})
NVN_STATE(nvnDepthStencilStateSetDepthTestEnable, void, NVNdepthStencilState *s, uint32_t e)
NVN_BODY({ ST(ds_st, s)->dt = B(e) != 0; })
NVN_STATE(nvnDepthStencilStateSetDepthWriteEnable, void, NVNdepthStencilState *s, uint32_t e)
NVN_BODY({ ST(ds_st, s)->dw = B(e) != 0; })
NVN_STATE(nvnDepthStencilStateSetDepthFunc, void, NVNdepthStencilState *s, NVNdepthFunc f)
NVN_BODY({ ST(ds_st, s)->df = f; })
NVN_STATE(nvnDepthStencilStateSetStencilTestEnable, void, NVNdepthStencilState *s, uint32_t e)
NVN_BODY({ ST(ds_st, s)->st = B(e) != 0; })
NVN_STATE(nvnDepthStencilStateSetStencilFunc, void, NVNdepthStencilState *s, NVNface f, NVNstencilFunc fn)
NVN_BODY({
    ds_st *o = ST(ds_st, s); if (f & NVN_FACE_FRONT) o->sf_f = fn; if (f & NVN_FACE_BACK) o->sf_b = fn;
})
NVN_STATE(nvnDepthStencilStateSetStencilOp, void, NVNdepthStencilState *s, NVNface f, NVNstencilOp fail, NVNstencilOp zfail, NVNstencilOp zpass)
NVN_BODY({
    ds_st *o = ST(ds_st, s);
    if (f & NVN_FACE_FRONT) { o->fail_f = fail; o->zfail_f = zfail; o->zpass_f = zpass; }
    if (f & NVN_FACE_BACK) { o->fail_b = fail; o->zfail_b = zfail; o->zpass_b = zpass; }
})
NVN_STATE(nvnVertexAttribStateSetDefaults, void, NVNvertexAttribState *s)
NVN_BODY({ *ST(va_st, s) = (va_st){0, 0, 0}; })
NVN_STATE(nvnVertexAttribStateSetFormat, void, NVNvertexAttribState *s, NVNformat f, ptrdiff_t off)
NVN_BODY({
    if (off < 0 || off >= (1 << 19)) LOG("[RED] vertex attribute offset %td exceeds the packed range", off);
    ST(va_st, s)->fmt = f; ST(va_st, s)->offset = (uint32_t)off;
})
NVN_STATE(nvnVertexAttribStateSetStreamIndex, void, NVNvertexAttribState *s, int i)
NVN_BODY({ ST(va_st, s)->stream = i; })
NVN_STATE(nvnVertexStreamStateSetDefaults, void, NVNvertexStreamState *s)
NVN_BODY({ *ST(vs_st, s) = (vs_st){0, 0}; })
NVN_STATE(nvnVertexStreamStateSetStride, void, NVNvertexStreamState *s, ptrdiff_t st)
NVN_BODY({ ST(vs_st, s)->stride = (uint32_t)st; })
NVN_STATE(nvnVertexStreamStateSetDivisor, void, NVNvertexStreamState *s, int d)
NVN_BODY({ ST(vs_st, s)->divisor = d; })
// Getters: Monster Hunter Rise reads its stream states back when it builds a draw (about 24,000 calls in its character creation)
NVN_STATE(nvnVertexStreamStateGetStride, ptrdiff_t, const NVNvertexStreamState *s)
NVN_BODY({ return (ptrdiff_t)((const vs_st *)s)->stride; })
NVN_STATE(nvnVertexStreamStateGetDivisor, int, const NVNvertexStreamState *s)
NVN_BODY({ return ((const vs_st *)s)->divisor; })
NVN_STATE(nvnVertexAttribStateGetFormat, void, const NVNvertexAttribState *s, NVNformat *f, ptrdiff_t *off)
NVN_BODY({ const va_st *o = (const va_st *)s; if (f) *f = (NVNformat)o->fmt; if (off) *off = (ptrdiff_t)o->offset; })
NVN_STATE(nvnVertexAttribStateGetStreamIndex, int, const NVNvertexAttribState *s)
NVN_BODY({ return ((const va_st *)s)->stream; })

// Color state: alpha test function, logic op (the fields already exist in color_st)
NVN_STATE(nvnColorStateSetAlphaTest, void, NVNcolorState *s, NVNalphaFunc f)
NVN_BODY({ ST(color_st, s)->alpha_func = (uint32_t)f; })
NVN_STATE(nvnColorStateSetLogicOp, void, NVNcolorState *s, NVNlogicOp op)
NVN_BODY({ ST(color_st, s)->logic_op = (uint32_t)op; })
// Getters and the rest of the multisample state: Pokémon Legends: Z-A (Trinity, SDK 19) reads its state objects and builders back when it builds its pipeline states; the stub returned
// whatever was left in x0 (the object's address), so a blend enable or depth test read back as true, a texture builder's width as an address
NVN_STATE(nvnColorStateGetBlendEnable, NVNboolean, const NVNcolorState *s, int i)
NVN_BODY({ return i >= 0 && i < 8 && (((const color_st *)s)->blend_en >> i & 1); })
NVN_STATE(nvnColorStateGetAlphaTest, NVNalphaFunc, const NVNcolorState *s)
NVN_BODY({ return (NVNalphaFunc)((const color_st *)s)->alpha_func; })
NVN_STATE(nvnColorStateGetLogicOp, NVNlogicOp, const NVNcolorState *s)
NVN_BODY({ return (NVNlogicOp)((const color_st *)s)->logic_op; })
NVN_STATE(nvnChannelMaskStateGetChannelMask, void, const NVNchannelMaskState *s, int i, NVNboolean *r, NVNboolean *g, NVNboolean *b, NVNboolean *a)
NVN_BODY({
    uint32_t m = i >= 0 && i < 8 ? ((const chmask_st *)s)->mask >> (4 * i) & 0xf : 0;
    if (r) *r = (m & 1) != 0; if (g) *g = (m & 2) != 0; if (b) *b = (m & 4) != 0; if (a) *a = (m & 8) != 0;
})
NVN_STATE(nvnBlendStateGetBlendTarget, int, const NVNblendState *s)
NVN_BODY({ return (int)((const blend_st *)s)->target; })
NVN_STATE(nvnBlendStateGetBlendFunc, void, const NVNblendState *s, NVNblendFunc *sr, NVNblendFunc *dr, NVNblendFunc *sa, NVNblendFunc *da)
NVN_BODY({
    const blend_st *o = (const blend_st *)s;
    if (sr) *sr = (NVNblendFunc)o->src_rgb; if (dr) *dr = (NVNblendFunc)o->dst_rgb; if (sa) *sa = (NVNblendFunc)o->src_a; if (da) *da = (NVNblendFunc)o->dst_a;
})
NVN_STATE(nvnBlendStateGetBlendEquation, void, const NVNblendState *s, NVNblendEquation *er, NVNblendEquation *ea)
NVN_BODY({
    const blend_st *o = (const blend_st *)s; if (er) *er = (NVNblendEquation)o->eq_rgb; if (ea) *ea = (NVNblendEquation)o->eq_a;
})
NVN_STATE(nvnBlendStateGetAdvancedMode, NVNblendAdvancedMode, const NVNblendState *s)
NVN_BODY({ return (NVNblendAdvancedMode)((const blend_st *)s)->adv; })
NVN_STATE(nvnBlendStateGetAdvancedPremultipliedSrc, NVNboolean, const NVNblendState *s)
NVN_BODY({ return !((const blend_st *)s)->adv_npm; })
NVN_STATE(nvnBlendStateGetAdvancedOverlap, NVNblendAdvancedOverlap, const NVNblendState *s)
NVN_BODY({ return (NVNblendAdvancedOverlap)((const blend_st *)s)->adv_ovl; })
NVN_STATE(nvnPolygonStateGetCullFace, NVNface, const NVNpolygonState *s)
NVN_BODY({ return (NVNface)((const poly_st *)s)->cull; })
NVN_STATE(nvnPolygonStateGetFrontFace, NVNfrontFace, const NVNpolygonState *s)
NVN_BODY({ return (NVNfrontFace)((const poly_st *)s)->front; })
NVN_STATE(nvnPolygonStateGetPolygonMode, NVNpolygonMode, const NVNpolygonState *s)
NVN_BODY({ return (NVNpolygonMode)((const poly_st *)s)->mode; })
NVN_STATE(nvnPolygonStateGetPolygonOffsetEnables, NVNpolygonOffsetEnable, const NVNpolygonState *s)
NVN_BODY({ return (NVNpolygonOffsetEnable)((const poly_st *)s)->offset_en; })
NVN_STATE(nvnDepthStencilStateGetDepthTestEnable, NVNboolean, const NVNdepthStencilState *s)
NVN_BODY({ return ((const ds_st *)s)->dt; })
NVN_STATE(nvnDepthStencilStateGetDepthWriteEnable, NVNboolean, const NVNdepthStencilState *s)
NVN_BODY({ return ((const ds_st *)s)->dw; })
NVN_STATE(nvnDepthStencilStateGetDepthFunc, NVNdepthFunc, const NVNdepthStencilState *s)
NVN_BODY({ return (NVNdepthFunc)((const ds_st *)s)->df; })
NVN_STATE(nvnDepthStencilStateGetStencilTestEnable, NVNboolean, const NVNdepthStencilState *s)
NVN_BODY({ return ((const ds_st *)s)->st; })
NVN_STATE(nvnDepthStencilStateGetStencilFunc, NVNstencilFunc, const NVNdepthStencilState *s, NVNface f)
NVN_BODY({ const ds_st *o = (const ds_st *)s; return (NVNstencilFunc)(f == NVN_FACE_BACK ? o->sf_b : o->sf_f); })
NVN_STATE(nvnDepthStencilStateGetStencilOp, void, const NVNdepthStencilState *s, NVNface f, NVNstencilOp *fail, NVNstencilOp *zfail, NVNstencilOp *zpass)
NVN_BODY({
    const ds_st *o = (const ds_st *)s; int b = f == NVN_FACE_BACK;
    if (fail) *fail = (NVNstencilOp)(b ? o->fail_b : o->fail_f); if (zfail) *zfail = (NVNstencilOp)(b ? o->zfail_b : o->zfail_f); if (zpass) *zpass = (NVNstencilOp)(b ? o->zpass_b : o->zpass_f);
})
// Multisample state: recorded only (the replay uses the sample count, multisample enable and alpha to coverage)
NVN_STATE(nvnMultisampleStateSetAlphaToCoverageDither, void, NVNmultisampleState *s, uint32_t e)
NVN_BODY({ ST(ms_st, s)->a2c_dither = B(e) != 0; })
NVN_STATE(nvnMultisampleStateSetRasterSamples, void, NVNmultisampleState *s, int n)
NVN_BODY({ ST(ms_st, s)->raster_samples = (uint8_t)n; })
NVN_STATE(nvnMultisampleStateSetCoverageModulationMode, void, NVNmultisampleState *s, NVNcoverageModulationMode m)
NVN_BODY({ ST(ms_st, s)->cov_mod = (uint8_t)m; })
NVN_STATE(nvnMultisampleStateSetCoverageToColorEnable, void, NVNmultisampleState *s, uint32_t e)
NVN_BODY({ ST(ms_st, s)->cov2color_en = B(e) != 0; })
NVN_STATE(nvnMultisampleStateSetCoverageToColorOutput, void, NVNmultisampleState *s, int i)
NVN_BODY({ ST(ms_st, s)->cov2color_out = (uint8_t)i; })
NVN_STATE(nvnMultisampleStateSetSampleLocationsGridEnable, void, NVNmultisampleState *s, uint32_t e)
NVN_BODY({ ST(ms_st, s)->sl_grid = B(e) != 0; })
NVN_STATE(nvnMultisampleStateGetAlphaToCoverageEnable, NVNboolean, const NVNmultisampleState *s)
NVN_BODY({ return ((const ms_st *)s)->a2c; })
NVN_STATE(nvnMultisampleStateGetAlphaToCoverageDither, NVNboolean, const NVNmultisampleState *s)
NVN_BODY({ return ((const ms_st *)s)->a2c_dither; })
NVN_STATE(nvnMultisampleStateGetRasterSamples, int, NVNmultisampleState *s)
NVN_BODY({ return ((const ms_st *)s)->raster_samples; })
NVN_STATE(nvnMultisampleStateGetCoverageModulationMode, NVNcoverageModulationMode, const NVNmultisampleState *s)
NVN_BODY({ return (NVNcoverageModulationMode)((const ms_st *)s)->cov_mod; })
NVN_STATE(nvnMultisampleStateGetCoverageToColorEnable, NVNboolean, const NVNmultisampleState *s)
NVN_BODY({ return ((const ms_st *)s)->cov2color_en; })
NVN_STATE(nvnMultisampleStateGetCoverageToColorOutput, int, const NVNmultisampleState *s)
NVN_BODY({ return ((const ms_st *)s)->cov2color_out; })
NVN_STATE(nvnMultisampleStateGetSampleLocationsEnable, NVNboolean, const NVNmultisampleState *s)
NVN_BODY({ return ((const ms_st *)s)->sl_en; })
NVN_STATE(nvnMultisampleStateGetSampleLocationsGridEnable, NVNboolean, const NVNmultisampleState *s)
NVN_BODY({ return ((const ms_st *)s)->sl_grid; })
