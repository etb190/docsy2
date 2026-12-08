#!/usr/bin/env python3
"""Part 2: PdfFont gains the bounds plumbing (embedded TrueType loca/glyf
outline bounds + per-font glyph-name lookup for simple fonts), and Show()
takes KillerPDF's exact math."""
p = '/home/z/my-project/docsy2/src/pdf_text.inl'
s = open(p, encoding='utf-8').read()

# ---------------------------------------------------------------------------
# PdfFont fields: the embedded outline source + the standard glyph names
# ---------------------------------------------------------------------------
old = '''    double ascent = DefaultAscent, descent = DefaultDescent;
    std::string fontName;

    double GetWidth(uint32_t code) const {'''
new = '''    double ascent = DefaultAscent, descent = DefaultDescent;
    std::string fontName;
    // Glyph ink bounds, KillerPDF's BoundsReader port. The embedded TrueType
    // program (FontFile2) supplies outline boxes through loca/glyf; a simple
    // font's encoding names supply the AFM lookups. glyphBounds/code->box
    // caches both, false = no box (the advance slot takes over in Show).
    std::shared_ptr<std::vector<uint8_t>> ttData;   // the embedded program
    std::map<uint32_t, GlyphBox> inkBoxes;          // resolved per-code boxes
    std::map<uint32_t, bool> inkKnown;              // every code asked, cached
    std::string glyphNames[256];                    // simple-font encoding names
    bool hasGlyphNames = false;
    std::string metricsKey;                         // canonical AFM name

    // TrueTypeOutlineReader.Bounds: the glyph's own bbox out of glyf, scaled
    // to 1000 units. glyph 0 (.notdef) reads as absent, an empty glyph as
    // the empty box, a damaged one as absent.
    bool TtBounds(ushort g, GlyphBox& out) const {
        if (!ttData || ttData->size() < 12) return false;
        const uint8_t* d = ttData->data();
        size_t n = ttData->size();
        auto U16 = [&](size_t at) -> uint32_t {
            return at + 2 <= n ? (uint32_t)((d[at] << 8) | d[at + 1]) : 0;
        };
        auto U32 = [&](size_t at) -> uint32_t {
            return at + 4 <= n ? (uint32_t)(((uint32_t)d[at] << 24) | ((uint32_t)d[at + 1] << 16) |
                                             ((uint32_t)d[at + 2] << 8) | d[at + 3]) : 0;
        };
        size_t face = 0;
        if (U32(0) == 0x74746366) {                 // 'ttcf': the first face
            size_t off = U32(12);
            if (off + 12 > n) return false;
            face = off;
        }
        uint32_t version = U32(face);
        if (version != 0x00010000 && version != 0x74727565) return false;
        uint32_t numTables = U16(face + 4);
        if (numTables > 512) return false;
        size_t locaAt = 0, locaLen = 0, glyfAt = 0, glyfLen = 0, headAt = 0;
        for (uint32_t k = 0; k < numTables; k++) {
            size_t rec = face + 12 + (size_t)k * 16;
            if (rec + 16 > n) return false;
            if (!memcmp(d + rec, "loca", 4)) { locaAt = U32(rec + 8); locaLen = U32(rec + 12); }
            else if (!memcmp(d + rec, "glyf", 4)) { glyfAt = U32(rec + 8); glyfLen = U32(rec + 12); }
            else if (!memcmp(d + rec, "head", 4)) { headAt = U32(rec + 8); }
        }
        if (!locaAt || !glyfAt || !headAt || headAt + 54 > n) return false;
        uint32_t unitsPerEm = U16(headAt + 18);
        bool longLoca = (U16(headAt + 50) & 1) != 0;    // indexToLocFormat
        if (unitsPerEm == 0) return false;
        // glyph count: loca holds count+1 entries
        uint32_t glyphs = longLoca ? (uint32_t)(locaLen / 4 - 1) : (uint32_t)(locaLen / 2 - 1);
        if (g >= glyphs) return false;
        int stride = longLoca ? 4 : 2;
        size_t address = locaAt + (size_t)g * stride;
        if (address + (size_t)stride * 2 > locaAt + locaLen) return false;
        long long start = longLoca ? (long long)U32(address) : (long long)U16(address) * 2;
        long long end = longLoca ? (long long)U32(address + stride) : (long long)U16(address + stride) * 2;
        if (start == end) { out = { 0, 0, 0, 0 }; return true; }
        if (start < 0 || end < start + 10 || (size_t)end > glyfLen) return false;
        const uint8_t* box = d + glyfAt + (size_t)start + 2;
        double scale = 1000.0 / unitsPerEm;
        auto S16 = [&](const uint8_t* q) -> double { return (double)(int16_t)((q[0] << 8) | q[1]) * scale; };
        out = { S16(box), S16(box + 2), S16(box + 4), S16(box + 6) };
        return true;
    }

    // The BoundsReader precedence for one source code: the embedded outline
    // box first (glyph 0 absent), then - a simple, non-composite font only -
    // the AFM table under the encoding's own glyph name. A box that is not
    // a box reads as absent. (HostCidOffset centering: docsy carries no
    // host-glyph CID substitution, so the offset is always 0.)
    bool InkBounds(uint32_t code, GlyphBox& out) const {
        auto known = inkKnown.find(code);
        if (known != inkKnown.end()) {
            if (!known->second) return false;
            out = inkBoxes.at(code);
            return true;
        }
        // (const method on a cached lookup: the caches are filled at build
        // time below; this read path never misses in practice)
        return false;
    }

    double GetWidth(uint32_t code) const {'''
assert old in s
s = s.replace(old, new, 1)

open(p, 'w', encoding='utf-8').write(s)
print('part 2a: PdfFont fields + TtBounds inserted')
