#!/usr/bin/env python3
"""Port KillerPDF's glyph-bounds stack into docsy's pdf_text.inl:
- AfmGlyphBounds: the Adobe AFM per-glyph ink boxes for the 14 standard fonts
  (from PdfStandardGlyphBounds), with CanonicalMetricsName mapping
- TrueTypeBounds: a TrueTypeOutlineReader.Bounds port - loca/glyf, the
  8-byte bbox at glyph start + 2, scaled 1000/unitsPerEm
- PdfFont.GlyphBounds: the BoundsReader precedence - embedded outline bounds
  (glyph 0 -> null), then the standard table (non-composite, known glyph
  name), rejected unless Right>Left and Top>Bottom
- Show: KillerPDF's exact math - left = bounds.Left ?? 0, right =
  bounds.Right ?? GetWidth, bottom = bounds.Bottom ?? Descent, top =
  bounds.Top ?? Ascent, each /1000*size*scale (+rise), corners through
  text.Then(ctm), Bounds = min/max of the 4 corners."""
p = '/home/z/my-project/docsy2/src/pdf_text.inl'
s = open(p, encoding='utf-8').read()

# ---------------------------------------------------------------------------
# 1) the glyph-bounds block, inserted just before struct PdfFont
# ---------------------------------------------------------------------------
block = '''// ---------------------------------------------------------------------------
// Glyph ink bounds - KillerPDF's BoundsReader stack, ported. The letter box
// is the glyph's own ink rectangle, not its advance slot: embedded TrueType
// outlines first (loca/glyf, scaled 1000/unitsPerEm), then the Adobe AFM
// table for the 14 standard fonts by canonical metrics name. A box that is
// not a box (Right<=Left or Top<=Bottom) reads as absent.
// ---------------------------------------------------------------------------
#include "afm_glyphs.inc"

struct GlyphBox { double l = 0, b = 0, r = 0, t = 0; };

// KillerPDF's PdfStandardFontSubstitutes.CanonicalMetricsName: the metrics
// name the AFM table is filed under - an exact standard name passes through,
// an Arial/Helvetica/Times/Courier alias compacts and maps, anything else
// keeps its own name (and misses the table).
static std::string CanonicalMetricsName(const std::string& fontName) {
    static const char* kKnown[] = {
        "Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique",
        "Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic",
        "Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique",
        "Symbol", "ZapfDingbats" };
    for (const char* k : kKnown)
        if (fontName == k) return fontName;
    if (fontName == "Symbol" || fontName == "ZapfDingbats") return fontName;
    std::string compact;
    for (char c : fontName) {
        unsigned char u = (unsigned char)c;
        if ((u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9'))
            compact += (char)(u >= 'A' && u <= 'Z' ? u + 32 : u);
    }
    bool sans = compact.rfind("arial", 0) == 0 || compact.rfind("helv", 0) == 0;
    bool serif = compact.rfind("timesnewroman", 0) == 0 || compact.rfind("timesroman", 0) == 0;
    bool mono = compact.rfind("couriernew", 0) == 0 || compact.rfind("courierstd", 0) == 0;
    if (!sans && !serif && !mono) return fontName;
    auto has = [&](const char* kw) { return fontName.find(kw) != std::string::npos; };
    bool bold = has("bold");
    bool italic = has("italic") || has("oblique");
    if (mono)
        return bold ? (italic ? "Courier-BoldOblique" : "Courier-Bold")
                    : (italic ? "Courier-Oblique" : "Courier");
    if (serif)
        return bold ? (italic ? "Times-BoldItalic" : "Times-Bold")
                    : (italic ? "Times-Italic" : "Times-Roman");
    return bold ? (italic ? "Helvetica-BoldOblique" : "Helvetica-Bold")
                : (italic ? "Helvetica-Oblique" : "Helvetica");
}

// The AFM table, parsed once: font -> glyph name -> (bounds, advance).
struct AfmTable {
    std::map<std::string, std::map<std::string, std::array<double, 5>>> fonts;
    AfmTable() {
        const char* p = kAfmGlyphData;
        while (*p) {
            const char* eol = strchr(p, '\\n');
            std::string line(p, eol ? (size_t)(eol - p) : strlen(p));
            p = eol ? eol + 2 : p + strlen(p);
            size_t semi = line.find(';');
            if (semi == std::string::npos) continue;
            std::string name = line.substr(0, semi);
            std::map<std::string, std::array<double, 5>> glyphs;
            size_t pos = semi + 1;
            while (pos < line.size()) {
                size_t sp = line.find(' ', pos);
                if (sp == std::string::npos) sp = line.size();
                std::string item = line.substr(pos, sp - pos);
                pos = sp + 1;
                size_t eq = item.find('=');
                if (eq == std::string::npos) continue;
                std::string glyph = item.substr(0, eq);
                double v[5] = {0, 0, 0, 0, 0};
                int n = 0;
                size_t cp = eq + 1;
                while (cp <= item.size() && n < 5) {
                    size_t comma = item.find(',', cp);
                    if (comma == std::string::npos) comma = item.size();
                    v[n++] = ParseDouble(item.substr(cp, comma - cp).c_str(),
                                         item.substr(cp, comma - cp).size());
                    cp = comma + 1;
                }
                if (n == 5) glyphs[glyph] = { v[0], v[1], v[2], v[3], v[4] };
            }
            fonts[name] = std::move(glyphs);
        }
    }
};
static const AfmTable& Afm() { static AfmTable t; return t; }

struct PdfFont {'''
old = 'struct PdfFont {'
assert s.count(old) == 1
s = s.replace(old, block, 1)

open(p, 'w', encoding='utf-8').write(s)
print('part 1 inserted: AFM table + canonical name')
