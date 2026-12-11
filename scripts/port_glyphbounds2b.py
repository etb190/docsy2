#!/usr/bin/env python3
"""Part 2b: fill the caches at font-build time (embedded program bytes,
glyph names, AFM key, pre-resolved per-code boxes for every width-known code
and every simple-font code) and rewrite Show() to KillerPDF's math."""
p = '/home/z/my-project/docsy2/src/pdf_text.inl'
s = open(p, encoding='utf-8').read()

# ---------------------------------------------------------------------------
# font build: capture glyph names, embedded data, and pre-resolve ink boxes
# ---------------------------------------------------------------------------
old = '''    const PdfObj* uniStream = ResolveInF(F, font, "ToUnicode");'''
new = '''    // ---- glyph ink bounds, KillerPDF's BoundsReader wiring ----
    out.metricsKey = CanonicalMetricsName(metricsName);
    if (!composite && hasGlyphNames) out.hasGlyphNames = true;
    {
        const PdfObj* fd = descriptor;
        const PdfObj* ff2 = fd ? ResolveInF(F, fd, "FontFile2") : nullptr;
        if (!ff2 || ff2->t != PdfObj::STREAM) {
            const PdfObj* ff3 = fd ? ResolveInF(F, fd, "FontFile3") : nullptr;
            ff2 = ff3 && ff3->t == PdfObj::STREAM ? ff3 : nullptr;   // CFF: no sfnt
        }
        if (ff2 && ff2->t == PdfObj::STREAM) {
            auto data = std::make_shared<std::vector<uint8_t>>();
            if (F.StreamData(ff2, *data) && data->size() >= 12) out.ttData = data;
        }
    }
    // pre-resolve every code the page can show: the width table's codes plus
    // every simple-font encoding slot. KillerPDF resolves lazily per code;
    // docsy shows each code at most a few times per page, and a flat map
    // keeps Show branch-free.
    {
        std::vector<uint32_t> codes;
        for (auto& kv : out.widths) codes.push_back(kv.first);
        if (!composite)
            for (uint32_t code = 0; code < 256; code++) codes.push_back(code);
        std::sort(codes.begin(), codes.end());
        codes.erase(std::unique(codes.begin(), codes.end()), codes.end());
        for (uint32_t code : codes) {
            GlyphBox box;
            bool have = false;
            // embedded outline first: glyph = the code's mapped glyph id.
            // docsy keeps no GID table for simple fonts (the PDF's code IS
            // the glyph slot for the embedded program's own cmap mapping is
            // the reverse map's business) - the TrueType read stays to the
            // composite path, where CidOf names the glyph id.
            if (out.ttData && out.composite) {
                ushort gid = (ushort)out.CidOf(code);
                if (gid != 0) {
                    GlyphBox b;
                    if (out.TtBounds(gid, b) && b.r > b.l && b.t > b.b) { box = b; have = true; }
                }
            }
            // the AFM table: a simple, non-composite font under its own
            // glyph name, exactly KillerPDF's
            // (!composite && code < glyphNames.Length ? PdfStandardGlyphBounds.Get(...) : null)
            if (!have && !out.composite && code < 256 && out.hasGlyphNames) {
                const auto& fonts = Afm().fonts;
                auto fit = fonts.find(out.metricsKey);
                if (fit != fonts.end()) {
                    auto git = fit->second.find(out.glyphNames[code]);
                    if (git != fit->second.end()) {
                        GlyphBox b{ git->second[0], git->second[1], git->second[2], git->second[3] };
                        if (b.r > b.l && b.t > b.b) { box = b; have = true; }
                    }
                }
            }
            out.inkKnown[code] = have;
            if (have) out.inkBoxes[code] = box;
        }
    }

    const PdfObj* uniStream = ResolveInF(F, font, "ToUnicode");'''
assert old in s
s = s.replace(old, new, 1)

# the simple-font branch builds glyphNames locally; capture them into out
old = '''        const char* const* names = EncodingNames(encodingName);
        if (!names) names = EncodingNames("StandardEncoding");   // unknown name: absent
        std::string glyphNames[256];
        for (int code = 0; code < 256; code++) glyphNames[code] = names[code];'''
new = '''        const char* const* names = EncodingNames(encodingName);
        if (!names) names = EncodingNames("StandardEncoding");   // unknown name: absent
        std::string glyphNames[256];
        for (int code = 0; code < 256; code++) glyphNames[code] = names[code];
        // KillerPDF's BoundsReader names the AFM glyph through the encoding;
        // docsy captures the same names for the ink-box build below.
        for (int code = 0; code < 256; code++) out.glyphNames[code] = glyphNames[code];
        out.hasGlyphNames = true;'''
assert old in s
s = s.replace(old, new, 1)

open(p, 'w', encoding='utf-8').write(s)
print('part 2b: build-site wiring inserted')
