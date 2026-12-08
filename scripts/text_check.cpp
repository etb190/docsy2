// ---------------------------------------------------------------------------
// text_check.cpp - the Linux harness for docsy's flowing text selection.
//
// Compiles the pure selection core straight out of src/pdf_render.inl (the
// block between the "text selection core" and "text selection app glue"
// markers, extracted verbatim by sed - the real functions, not a copy) against
// the shared value types in src/txt_types.h, and asserts the geometry the
// user's hands actually feel: the RTL caret clamp that decides whether an
// Arabic drag tracks the letters or pins to the line's first cell, the
// direction-aware word ordering that decides what a copy reads like, the OCR
// word-box slicing, and the untouched LTR behavior.
//
//   sed -n '/text selection core (verbatim-portable geometry)/,/text selection app glue/p' src/pdf_render.inl > /tmp/sel_core.inc
//   g++ -std=c++20 -O1 -I src -I /tmp -o /tmp/text_check scripts/text_check.cpp
//   /tmp/text_check
// ---------------------------------------------------------------------------
#include <cmath>
#include "txt_types.h"

#include <cstdio>
#include <cwctype>
#include <cfloat>
#include <algorithm>
#include <string>
#include <vector>
#include <unordered_map>

// The core is written against windows.h's min/max macros; on Linux the same
// names ride in as templates (every call passes two same-type arguments).
template <class T> static T min(T a, T b) { return a < b ? a : b; }
template <class T> static T max(T a, T b) { return a < b ? b : a; }

#include "sel_core.inc"

// ------------------------------------------------------------------ tests --
static int g_failed = 0, g_total = 0;

static void Expect(bool ok, const char* what) {
    g_total++;
    if (!ok) {
        g_failed++;
        printf("  FAIL: %s\n", what);
    }
}
static void ExpectText(bool ok, const char* what, const std::wstring& got, const std::wstring& want) {
    g_total++;
    if (!ok) {
        g_failed++;
        printf("  FAIL: %s\n    got:  \"", what);
        for (wchar_t c : got) printf("%04X ", (unsigned)c);
        printf("\"\n    want: \"");
        for (wchar_t c : want) printf("%04X ", (unsigned)c);
        printf("\"\n");
    }
}

static TxtCell C(std::wstring t, float l, float r, int word) {
    TxtCell c;
    c.text = std::move(t);
    c.l = l; c.r = r; c.t = 100; c.b = 112;
    c.word = word;
    return c;
}
static TxtLine LN(int start, int count, float l, float r, bool rtl) {
    TxtLine ln;
    ln.start = start; ln.count = count;
    ln.top = 100; ln.bottom = 112; ln.left = l; ln.right = r;
    ln.rtl = rtl;
    return ln;
}

int main() {
    printf("RTL caret (the branch that decides whether an Arabic drag tracks):\n");
    {
        // one RTL line, five cells streaming right-to-left in logical order
        // (what TtLines' flatten produces): word 0 = cells 0-2 (right),
        // word 1 = cells 3-4 (left)
        TxtPage pt; pt.w = 612; pt.h = 792;
        pt.cells = { C(L"\u0627", 107, 110, 0), C(L"\u0644", 104, 107, 0),
                     C(L"\u0645", 101, 104, 0), C(L"\u0646", 98, 101, 1),
                     C(L"\u0639", 95, 98, 1) };
        pt.lines.push_back(LN(0, 5, 95, 110, true));

        Expect(TtCaret(pt, 120, 106) == 0, "past the right edge clamps to the line START");
        Expect(TtCaret(pt, 109.5, 106) == 0, "the rightmost cell's right half: caret at its start");
        Expect(TtCaret(pt, 105.6, 106) == 1, "past the first cell's midpoint the caret advances one");
        Expect(TtCaret(pt, 100, 106) == 3, "a mid-line point lands between the cells around it");
        Expect(TtCaret(pt, 96, 106) == 5, "near the left edge: caret at the line END");
        Expect(TtCaret(pt, 50, 106) == 5, "past the left edge clamps to the line END");
        // above the first line and left of it selects from the page start, below
        // the last and right of it to the page end (KillerPDF's shortcuts want the
        // point beyond the line's extent too - a point inside the line targets it)
        Expect(TtCaret(pt, 50, 90) == 0, "above the first line and left of it: page start");
        Expect(TtCaret(pt, 150, 130) == 5, "below the last line and right of it: page end");

        int words = 0;
        std::wstring t = TtText(pt, 0, 5, &words);
        ExpectText(t == L"\u0627\u0644\u0645 \u0646\u0639", "the copy reads in logical order, one space",
                   t, L"\u0627\u0644\u0645 \u0646\u0639");
        Expect(words == 2, "two distinct words");
        Expect(t.find(L"  ") == std::wstring::npos, "no doubled space anywhere");

        int s = 0, e = 0;
        Expect(TtWordRange(pt, 108.5, 106, s, e) && s == 0 && e == 3,
               "double-click on the first letter takes its whole word");
        Expect(TtWordRange(pt, 99, 106, s, e) && s == 3 && e == 5,
               "double-click on the left word takes that word");

        std::vector<FRect> rs;
        TtRects(pt, 1, 3, rs);
        Expect(rs.size() == 1 && rs[0].x == 101 && rs[0].w == 6,
               "a highlight quad spans min..max regardless of direction");
    }

    printf("TtLines flatten (words and letters sort by the line's direction):\n");
    {
        // a real visual-RTL file: letters advance +x, content order = draw
        // order, so each word's LOGICAL first letter is its RIGHTMOST glyph.
        // Word ids come from the engine's GroupWords.
        // left word  "سلام": drawn left-to-right as م ا ل س, logical س ل ا م
        // right word "علي":  drawn left-to-right as ي ل ع,  logical ع ل ي
        TxtPage pt; pt.w = 612; pt.h = 792;
        pt.cells = { C(L"\u0645", 100, 103, 1), C(L"\u0627", 103, 106, 1),
                     C(L"\u0644", 106, 109, 1), C(L"\u0633", 109, 112, 1),
                     C(L"\u064A", 116, 119, 2), C(L"\u0644", 119, 122, 2),
                     C(L"\u0639", 122, 125, 2) };
        TtLines(pt);
        Expect(pt.lines.size() == 1, "one visual line");
        Expect(!pt.lines.empty() && pt.lines[0].rtl, "the line reads right-to-left");
        std::wstring t = TtText(pt, 0, (int)pt.cells.size(), nullptr);
        ExpectText(t == L"\u0639\u0644\u064A \u0633\u0644\u0627\u0645",
                   "the copy reads logically: right word first, letters right-to-left",
                   t, L"\u0639\u0644\u064A \u0633\u0644\u0627\u0645");
        // a search for the logical word finds it in the flattened stream
        std::vector<FRect> rs;
        Expect(FdMatch(pt, L"\u0639\u0644\u064A", false, false, rs) == 1,
               "the logical Arabic word is findable");
        Expect(rs.size() == 1, "one word box highlights the match");
    }

    printf("digits and parentheses in an RTL line (the single-space shape):\n");
    {
        // content (draw) order left to right: '(' then the date digits '1442'
        // stored visually, ')' then an Arabic word. Every piece is its own
        // GroupWords word - exactly the shapes real Moroccan legal files carry.
        TxtPage pt; pt.w = 612; pt.h = 792;
        pt.cells = { C(L"(", 20, 23, 3),
                     C(L"1", 23, 26, 1), C(L"4", 26, 29, 1),
                     C(L"4", 29, 32, 1), C(L"2", 32, 35, 1),
                     C(L")", 35, 38, 2),
                     C(L"\u064A", 38, 41, 4), C(L"\u0644", 41, 44, 4),
                     C(L"\u0639", 44, 47, 4) };
        TtLines(pt);
        Expect(!pt.lines.empty() && pt.lines[0].rtl, "Arabic letters make the line RTL");
        std::wstring t = TtText(pt, 0, (int)pt.cells.size(), nullptr);
        ExpectText(t == L"\u0639\u0644\u064A ) 2441 (",
                   "digits copy as KillerPDF's, parens are separate words, one space each",
                   t, L"\u0639\u0644\u064A ) 2441 (");
        Expect(t.find(L"  ") == std::wstring::npos, "no doubled space around the parens");
    }

    printf("LTR behavior (regression):\n");
    {
        TxtPage pt; pt.w = 612; pt.h = 792;
        pt.cells = { C(L"H", 10, 15, 1), C(L"e", 15, 20, 1), C(L"l", 20, 25, 1),
                     C(L"l", 25, 30, 1), C(L"o", 30, 35, 1),
                     C(L"W", 40, 45, 2), C(L"o", 45, 50, 2), C(L"r", 50, 55, 2),
                     C(L"l", 55, 60, 2), C(L"d", 60, 65, 2) };
        TtLines(pt);
        Expect(pt.lines.size() == 1 && !pt.lines[0].rtl, "an English line stays LTR");
        std::wstring t = TtText(pt, 0, (int)pt.cells.size(), nullptr);
        ExpectText(t == L"Hello World", "the copy is unchanged", t, L"Hello World");
        Expect(TtCaret(pt, 17, 106) == 1, "a click between two letters splits there");
        Expect(TtCaret(pt, 8, 106) == 0, "past the left edge: line start");
        Expect(TtCaret(pt, 70, 106) == 10, "past the right edge: line end");
    }

    printf("TtLines keeps physical lines apart under tall glyphs (the user's page):\n");
    {
        // the paste's shape: body lines at a tight pitch where parens,
        // quotes and hyphens run a full line pitch tall. The old banding
        // tested each cell against the band's ACCUMULATED extent, so the
        // tall glyphs stretched their band, the stretched extent swallowed
        // the line below, and the flatten's x-sort interleaved two and
        // three physical lines into the garbage the user copied ("is
        // elsewhere) used by 'biblical there are archaeology'..." and "the
        // the construction construction of of" - identical x-positions on
        // justified lines reading as doubled words once one band held both)
        auto cell = [](const std::wstring& t, float l, float r, float top, float bottom, int word) {
            TxtCell c; c.text = t; c.l = l; c.r = r; c.t = top; c.b = bottom;
            c.word = word; return c;
        };
        const float PITCH = 14.0f, BODY = 9.0f, TALL = 13.5f;   // parens span a pitch
        auto lineTop = [&](int ln) { return 80 + ln * PITCH; };
        // two full-width justified lines with the SAME word x-positions on
        // both (the shape that doubles words once one band holds both), the
        // first line carrying tall glyphs (parens, quotes) on some words
        const wchar_t* A[2] = { L"is", L"used" };
        const wchar_t* B[2] = { L"elsewhere)", L"there" };
        std::vector<TxtCell> cs;
        int wid = 0;
        for (int ln = 0; ln < 2; ln++) {
            const wchar_t** ws = ln == 0 ? A : B;
            for (int w = 0; w < 2; w++) {
                float h = (ln == 0) ? BODY : TALL;   // line 1 carries the tall glyphs
                float t = lineTop(ln) - (h - BODY) / 2;
                int letters = (int)wcslen(ws[w]);
                float x = 60 + w * 30;
                for (int k = 0; k < letters; k++)
                    cs.push_back(cell(std::wstring(1, ws[w][k]), x + k * 6, x + k * 6 + 6,
                                      t, t + h, wid));
                wid++;
            }
            // fill the rest of the line's width at body-text spacing (a
            // real line has no 8-em gutters) so the segment splitter sees
            // ONE full-width run, not two columns; each filler keeps its own
            // word id (the flatten groups by id - one id would fuse them)
            for (int k = 0; k < 20; k++) {
                cs.push_back(cell(L"x", 118 + k * 16, 118 + k * 16 + 8,
                                  lineTop(ln), lineTop(ln) + BODY, wid));
                wid++;
            }
        }
        TxtPage pt; pt.w = 612; pt.h = 792; pt.cells = std::move(cs);
        TtLines(pt);
        Expect(pt.lines.size() == 2, "tall glyphs do not chain the band open: two lines stay two");
        std::wstring fill;
        for (int k = 0; k < 20; k++) { if (k) fill += L' '; fill += L'x'; }
        std::wstring want0 = std::wstring(L"is used ") + fill;
        std::wstring want1 = std::wstring(L"elsewhere) there ") + fill;
        std::wstring t0 = TtText(pt, pt.lines[0].start, pt.lines[0].end(), nullptr);
        std::wstring t1 = TtText(pt, pt.lines[1].start, pt.lines[1].end(), nullptr);
        ExpectText(t0 == want0, "line 0 reads its own words in order", t0, want0);
        ExpectText(t1 == want1, "line 1 reads its own words in order, no interleave, no doubling",
                   t1, want1);
    }

    printf("OCR word boxes slice right-to-left on an RTL line:\n");
    {
        // one OCR box, whole-word text in logical order - TtSplitChars tiles
        // the letters evenly, the logical first letter on the RIGHTMOST tile
        TxtPage pt; pt.w = 612; pt.h = 792;
        pt.cells = { C(L"\u0643\u0644\u0645\u0629", 50, 70, 0) };
        pt.lines.push_back(LN(0, 1, 50, 70, true));
        TtSplitChars(pt);
        Expect(pt.cells.size() == 4, "four letter cells");
        Expect(!pt.cells.empty() && pt.cells[0].text == L"\u0643" && pt.cells[0].l == 65.0f,
               "the logical first letter lands on the rightmost tile");
        std::wstring t = TtText(pt, 0, 4, nullptr);
        ExpectText(t == L"\u0643\u0644\u0645\u0629", "the word still reads logically",
                   t, L"\u0643\u0644\u0645\u0629");
        Expect(TtCaret(pt, 65, 106) == 1,
               "a click in the first letter's left half puts the caret after it");
        // and an OCR English box tiles left-to-right as before
        TxtPage en; en.w = 612; en.h = 792;
        en.cells = { C(L"cat", 50, 65, 0) };
        en.lines.push_back(LN(0, 1, 50, 65, false));
        TtSplitChars(en);
        Expect(en.cells.size() == 3 && en.cells[0].text == L"c" && en.cells[0].l == 50,
               "LTR tiles stay left-to-right");
    }

    printf("TtLayerHoled (the partial-hidden-layer detector):\n");
    {
        // 6 lines x 6 words x 4 letters, uniform pitch - the layer's own
        // granularity (one cell per letter, word ordinals from GroupWords)
        auto letter = [](float l, float top, int word) {
            TxtCell c; c.text = L"x"; c.l = l; c.r = l + 5;
            c.t = top; c.b = top + 9; c.word = word; return c;
        };
        const float LH = 14.0f;                          // the line pitch
        auto lineTop = [&](int ln) { return 80 + ln * LH; };
        auto addLine = [&](std::vector<TxtCell>& v, int ln, int wFrom, int wTo, int& wid) {
            for (int w = wFrom; w < wTo; w++)
                for (int k = 0; k < 4; k++)
                    v.push_back(letter(60 + w * 30 + k * 6, lineTop(ln), wid));
            wid++;
        };
        int wid = 0;
        std::vector<TxtCell> full;
        for (int ln = 0; ln < 6; ln++) addLine(full, ln, 0, 6, wid);
        TxtPage pf; pf.cells = full;
        Expect(!TtLayerHoled(pf), "a fully mapped page is clean");

        // the user's page: line 0 keeps only its first two words' letters,
        // line 1 is fully dead, lines 2-5 map whole
        std::vector<TxtCell> holed;
        wid = 0;
        for (int ln = 0; ln < 6; ln++) {
            if (ln == 1) continue;
            addLine(holed, ln, ln == 0 ? 0 : 0, ln == 0 ? 2 : 6, wid);
        }
        TxtPage ph; ph.cells = holed;
        Expect(TtLayerHoled(ph), "a dead line between mapped ones convicts the layer");

        // paragraph double-spacing stays under the bar (no conviction):
        // every line maps whole, the extra leading never reaches a missing
        // line's height
        std::vector<TxtCell> spaced;
        wid = 0;
        for (int ln = 0; ln < 6; ln++)
            for (int w = 0; w < 6; w++)
                for (int k = 0; k < 4; k++)
                    spaced.push_back(letter(60 + w * 30 + k * 6,
                                            80 + ln * (LH + 6), wid));
        wid = 0;
        for (int ln = 0; ln < 6; ln++)
            for (int w = 0; w < 6; w++) {
                for (int k = 0; k < 4; k++)
                    spaced[(ln * 6 + w) * 4 + k].word = wid;
                wid++;
            }
        TxtPage ps; ps.cells = spaced;
        Expect(!TtLayerHoled(ps), "double-spaced paragraphs are not holes");
    }

    printf("TtMergeLayer (the layer keeps its lines, OCR fills the voids):\n");
    {
        auto letter = [](float l, float top, int word) {
            TxtCell c; c.text = L"x"; c.l = l; c.r = l + 5;
            c.t = top; c.b = top + 9; c.word = word; return c;
        };
        auto wordBox = [](const std::wstring& w, float l, float r, float top, int word, int line) {
            TxtCell c; c.text = w; c.l = l; c.r = r; c.t = top; c.b = top + 9;
            c.word = word; c.line = line; return c;
        };
        const float LH = 14.0f, BH = 9.0f;
        auto lineTop = [&](int ln) { return 80 + ln * LH; };

        // native: line 0 = words 0-1 only, line 1 = nothing, lines 2-3 = whole
        std::vector<TxtCell> nat;
        int wid = 0;
        for (int w = 0; w < 2; w++) {
            for (int k = 0; k < 4; k++) nat.push_back(letter(60 + w * 30 + k * 6, lineTop(0), wid));
            wid++;                                    // one id per word, like GroupWords
        }
        for (int ln = 2; ln < 4; ln++)
            for (int w = 0; w < 6; w++) {
                for (int k = 0; k < 4; k++) nat.push_back(letter(60 + w * 30 + k * 6, lineTop(ln), wid));
                wid++;
            }

        // the recognizer read the WHOLE page: one word box per word, exactly
        // the shape Windows.Media.Ocr hands TtFor, with its own line ordinals
        std::vector<TxtCell> words;
        for (int ln = 0; ln < 4; ln++)
            for (int w = 0; w < 6; w++) {
                float l = 60 + w * 30;
                words.push_back(wordBox(L"word", l, l + 23, lineTop(ln), (int)words.size(), ln));
            }
        std::vector<TxtCell> out;
        TtMergeLayer(nat, words, out);
        // native = 56 letters; the voids took line 0's words 2-5 (16) and all
        // of line 1 (24): 96 letters total, every shared letter deduped
        Expect(out.size() == 56 + 16 + 24, "the merge fills exactly the void letters");

        int kept = 0;
        for (const TxtCell& nc : nat)
            for (const TxtCell& mc : out)
                if (mc.text == nc.text && mc.l > nc.l - 1.0f && mc.l < nc.l + 1.0f &&
                    mc.t > nc.t - 1.0f && mc.t < nc.t + 1.0f) { kept++; break; }
        Expect(kept == (int)nat.size(), "every layer letter keeps its place");

        TxtPage mg; mg.w = 612; mg.h = 792;
        mg.cells = out;
        TtLines(mg);
        Expect(mg.lines.size() == 4, "four lines again");
        std::wstring t0 = TtText(mg, mg.lines[0].start, mg.lines[0].end(), nullptr);
        ExpectText(t0 == L"xxxx xxxx word word word word",
                   "the half-mapped first line reads whole: the layer's two words"
                   " keep their letters, the OCR fills the rest, no doubles",
                   t0, L"xxxx xxxx word word word word");
        std::wstring t1 = TtText(mg, mg.lines[1].start, mg.lines[1].end(), nullptr);
        ExpectText(t1 == L"word word word word word word",
                   "the dead line reads whole",
                   t1, L"word word word word word word");
        int wordsN = 0;
        TtText(mg, 0, (int)mg.cells.size(), &wordsN);
        Expect(wordsN == 24, "24 distinct words across the merged page");

        std::vector<TxtCell> out2;
        TtMergeLayer({}, words, out2);
        Expect(out2.size() == words.size(), "no layer: the OCR words stand alone");
    }

    printf("TtMergeLayer against the recognizer's real boxes (padded, drifted, tall):\n");
    {
        // the shape that doubled and interleaved the user's page: OCR boxes
        // padded for ascenders and diacritics, drifted a couple of DIPs off the
        // glyphs, one word merged across a native word and a void, one box
        // tall enough to smear two lines if it were trusted raw
        auto letter = [](float l, float top, int word) {
            TxtCell c; c.text = L"x"; c.l = l; c.r = l + 5;
            c.t = top; c.b = top + 9; c.word = word; return c;
        };
        auto ocrBox = [](const std::wstring& w, float l, float r, float t, float b,
                         int word, int line) {
            TxtCell c; c.text = w; c.l = l; c.r = r; c.t = t; c.b = b;
            c.word = word; c.line = line; return c;
        };
        const float LH = 14.0f;
        auto lineTop = [&](int ln) { return 80 + ln * LH; };

        // four fully mapped lines except: line 1 is dead, line 2 lacks words 3-5
        std::vector<TxtCell> nat;
        int wid = 0;
        for (int ln = 0; ln < 4; ln++)
            for (int w = 0; w < 6; w++) {
                if (ln == 1) continue;
                if (ln == 2 && w >= 3) continue;
                for (int k = 0; k < 4; k++)
                    nat.push_back(letter(60 + w * 30 + k * 6, lineTop(ln), wid));
                wid++;
            }
        const int natN = (int)nat.size();      // 4 lines minus line 1, minus 3 words
        // the recognizer read the whole page with padded, drifted boxes
        std::vector<TxtCell> words;
        for (int ln = 0; ln < 4; ln++)
            for (int w = 0; w < 6; w++) {
                float l = 60 + w * 30 - 2;     // drifted two DIPs left
                if (ln == 1 && w == 0)         // one tall outlier on the dead line
                    words.push_back(ocrBox(L"word", l, l + 27,
                                           lineTop(ln) - 1.5f, lineTop(ln) + 30,
                                           (int)words.size(), ln));
                else
                    words.push_back(ocrBox(L"word", l, l + 27,
                                           lineTop(ln) - 1.5f, lineTop(ln) + 11,
                                           (int)words.size(), ln));
            }
        std::vector<TxtCell> out;
        TtMergeLayer(nat, words, out);
        // the void letters: the dead line whole (24) + line 2's words 3-5 (12)
        // = 36; everything over mapped stretches dropped, nothing doubled
        Expect(out.size() == natN + 36, "padded boxes dedupe whole: layer letters + void letters only");

        int kept = 0;
        for (const TxtCell& nc : nat)
            for (const TxtCell& mc : out)
                if (mc.text == nc.text && mc.l > nc.l - 1.0f && mc.l < nc.l + 1.0f &&
                    mc.t > nc.t - 1.0f && mc.t < nc.t + 1.0f) { kept++; break; }
        Expect(kept == natN, "every layer letter keeps its place under drifted boxes");

        TxtPage mg; mg.w = 612; mg.h = 792;
        mg.cells = out;
        TtLines(mg);
        Expect(mg.lines.size() == 4, "no band smear: four physical lines, no interleave");
        for (int ln = 0; ln < 4; ln++) {
            const TxtLine& L = mg.lines[ln];
            std::wstring t = TtText(mg, L.start, L.end(), nullptr);
            std::wstring want;
            if (ln == 0) want = L"xxxx xxxx xxxx xxxx xxxx xxxx";   // fully mapped
            if (ln == 1) want = L"word word word word word word";   // the dead line, filled
            if (ln == 2) want = L"xxxx xxxx xxxx word word word";   // the void half, filled
            if (ln == 3) want = L"xxxx xxxx xxxx xxxx xxxx xxxx";   // fully mapped
            ExpectText(t == want, "each line reads whole in order, no doubled words",
                       t, want);
        }
    }

    printf("%d checks, %d failed\n", g_total, g_failed);
    return g_failed ? 1 : 0;
}
