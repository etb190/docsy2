// ---------------- text selection core (verbatim-portable geometry) ----------------
// Everything in this block is pure std:: - the same functions are compiled by
// scripts/text_check.cpp on Linux against synthetic pages.

// KillerPDF's IsRightToLeftText, over one line's cells: every Hebrew/Arabic/
// Syriac-range code point (U+0590-08FF, the presentation forms) counts right,
// every other letter counts left, and the majority sets the line's direction.
// The engine's rule is a count, not UAX #9's first-strong - a mixed line
// follows its letters.
static bool TtBandIsRtl(const TxtPage& pt, const std::vector<int>& idx) {
    int rtl = 0, ltr = 0;
    for (int i : idx)
        for (wchar_t c : pt.cells[i].text) {
            if ((c >= 0x0590 && c <= 0x08FF) ||
                (c >= 0xFB1D && c <= 0xFDFF) ||
                (c >= 0xFE70 && c <= 0xFEFF)) rtl++;
            else if (iswalpha(c) ||
                     (c >= 0x0370 && c <= 0x1FFF) ||          // Greek, Cyrillic...
                     (c >= 0x3040 && c <= 0x9FFF) ||          // kana, ideographs
                     (c >= 0xAC00 && c <= 0xD7FF) ||          // Hangul
                     (c >= 0xF900 && c <= 0xFAFF)) ltr++;
        }
    return rtl > ltr;
}

// Group cells into visual lines: a cell joins a line when its vertical band overlaps
// the line's band by at least half the smaller height, and bands grow as members join.
// Then KillerPDF's #185 column-aware reading order: each band is split at gutter-sized
// gaps into segments; narrow segments cluster into columns by X-interval overlap and
// whole columns emit left-to-right (top-to-bottom inside each), while wide segments -
// titles and footers spanning the text width - flush the open column first. Each
// line's own direction comes from TtBandIsRtl: an RTL line's words and letters both
// stream right-to-left, so the flattened cells read in logical order.
// KillerPDF's TextRunService.Build word banding, verbatim: a WORD joins a
// line when its vertical band overlaps the line's band by at least half the
// smaller height, taking the FIRST line that takes it, in content order; the
// line's band grows as members join (union, never median). KillerPDF bands
// the engine's word boxes (GetWords), never letters: a tall glyph can only
// grow its own word's box, and a word already assigned to a line is never
// re-banded when a later tall word grows that line - which is exactly what
// letter banding could not promise, and why the user's page interleaved.
// The cells arrive with GroupWords ids (pdf_text.inl) on native pages and
// one id per recognizer box on scans, so "the words" are already decided;
// this only bands them, in content order, the way GetWords feeds Build.
struct TtWBand { std::vector<int> words; float top, bottom; };   // word START-cell indices
// (y-down page space: t < b, so "top" is the SMALLER value - the overlap
// math is KillerPDF's with the axis flipped, not a different rule)
static std::vector<TtWBand> TtWordBands(const std::vector<TxtCell>& cells,
                                        const std::vector<int>& starts) {
    std::vector<TtWBand> bands;
    for (int w0 : starts) {
        // the word's box: the union of its cells (a word IS one box in KillerPDF)
        float wTop = FLT_MAX, wBottom = -FLT_MAX;   // y-down: top = min(t), bottom = max(b)
        for (int k = w0; k < (int)cells.size() && (k == w0 || cells[k].word == cells[w0].word); k++) {
            wTop = min(wTop, cells[k].t); wBottom = max(wBottom, cells[k].b);
        }
        int found = -1;
        for (int i = 0; i < (int)bands.size() && found < 0; i++) {
            float overlap = min(bands[i].bottom, wBottom) - max(bands[i].top, wTop);
            float minH = min(bands[i].bottom - bands[i].top, wBottom - wTop);
            if (minH > 0 && overlap >= minH * 0.5f) found = i;
        }
        if (found < 0) bands.push_back({ {w0}, wTop, wBottom });
        else {
            TtWBand& b = bands[found];
            b.words.push_back(w0);                 // join the line's member list
            b.top = min(b.top, wTop);              // the band grows as members
            b.bottom = max(b.bottom, wBottom);     // join - KillerPDF's exact rule
        }
    }
    return bands;
}

static void TtLines(TxtPage& pt) {
    if (pt.cells.empty()) return;
    // the words as START-cell indices in first-appearance (content) order
    std::vector<int> starts;
    for (int i = 0; i < (int)pt.cells.size(); i++)
        if (i == 0 || pt.cells[i].word != pt.cells[i - 1].word) starts.push_back(i);
    std::vector<TtWBand> wbands = TtWordBands(pt.cells, starts);

    // Reading order: lines top-to-bottom. Docsy's page space is y-down, so
    // smaller Top first (KillerPDF's PDF space is y-up: larger Top first).
    std::sort(wbands.begin(), wbands.end(), [](const TtWBand& a, const TtWBand& b) { return a.top < b.top; });

    // #185 column-aware reading order, KillerPDF's OrderColumnAware on word
    // bands: a band spans the whole page width, so on a two-column page every
    // line mixed both columns. Split each band into segments at gutter-sized
    // gaps, cluster narrow segments into columns by X overlap, emit whole
    // columns left-to-right (top-to-bottom inside each). Wide segments -
    // titles and footers spanning the text width - close the open column
    // section, keeping a title / two columns / footer page in sane order. A
    // single-column page yields one cluster and the old order.
    float textL = FLT_MAX, textR = -FLT_MAX;
    for (const TxtCell& c : pt.cells) { textL = min(textL, c.l); textR = max(textR, c.r); }
    float wideW = (textR - textL) * 0.62f;   // spans most of the text width = not a column line

    struct Band { std::vector<int> idx; float top, bottom; };
    std::vector<Band> ordered;
    struct Seg { std::vector<int> idx; float top, bottom, l, r; };
    std::vector<Seg> pending;
    auto wordBox = [&](int w0, float& l, float& r) {
        l = FLT_MAX; r = -FLT_MAX;
        for (int k = w0; k < (int)pt.cells.size() && (k == w0 || pt.cells[k].word == pt.cells[w0].word); k++) {
            l = min(l, pt.cells[k].l); r = max(r, pt.cells[k].r);
        }
    };
    auto flush = [&]() {
        if (pending.empty()) return;
        struct Col { float l, r; std::vector<int> idx; };
        std::vector<Col> cols;
        std::vector<int> byLeft(pending.size());
        for (int i = 0; i < (int)pending.size(); i++) byLeft[i] = i;
        std::sort(byLeft.begin(), byLeft.end(), [&](int a, int b) { return pending[a].l < pending[b].l; });
        for (int i : byLeft) {
            int hit = -1;
            for (int c = 0; c < (int)cols.size() && hit < 0; c++) {
                float ov = min(cols[c].r, pending[i].r) - max(cols[c].l, pending[i].l);
                float mw = min(cols[c].r - cols[c].l, pending[i].r - pending[i].l);
                if (mw > 0 && ov >= mw * 0.5f) hit = c;
            }
            if (hit < 0) cols.push_back({ pending[i].l, pending[i].r, {i} });
            else {
                cols[hit].idx.push_back(i);
                cols[hit].l = min(cols[hit].l, pending[i].l);
                cols[hit].r = max(cols[hit].r, pending[i].r);
            }
        }
        std::sort(cols.begin(), cols.end(), [](const Col& a, const Col& b) { return a.l < b.l; });
        for (Col& col : cols) {
            std::sort(col.idx.begin(), col.idx.end(), [&](int a, int b) { return pending[a].top < pending[b].top; });
            for (int i : col.idx) ordered.push_back({ pending[i].idx, pending[i].top, pending[i].bottom });
        }
        pending.clear();
    };
    for (const TtWBand& wb : wbands) {
        // the band's words left-edge first (segment order only; the flatten
        // sorts by reading direction itself)
        std::vector<int> ws = wb.words;
        std::sort(ws.begin(), ws.end(), [&](int a, int b) { return pt.cells[a].l < pt.cells[b].l; });
        // split threshold: well past a word space (~0.25em) but below a gutter
        float tw = 0; int tn = 0;
        for (int w0 : ws)
            for (int k = w0; k < (int)pt.cells.size() && (k == w0 || pt.cells[k].word == pt.cells[w0].word); k++) {
                tw += pt.cells[k].r - pt.cells[k].l; tn += max(1, (int)pt.cells[k].text.size());
            }
        float gapT = max(10.0f, (tn > 0 ? tw / tn : 5.0f) * 3);
        // segment the band's words at gutter-sized gaps (box-edge to box-edge)
        std::vector<std::vector<int>> segs(1);
        segs[0].push_back(ws[0]);
        float pl, pr;
        wordBox(ws[0], pl, pr);
        for (size_t k = 1; k < ws.size(); k++) {
            float wl, wr;
            wordBox(ws[k], wl, wr);
            if (wl - pr > gapT) segs.push_back({});
            segs.back().push_back(ws[k]);
            pl = wl; pr = wr;
        }
        for (std::vector<int>& seg : segs) {
            float sT = -FLT_MAX, sB = FLT_MAX, sL = FLT_MAX, sR = -FLT_MAX;
            std::vector<int> idx;
            for (int w0 : seg)
                for (int q = w0; q < (int)pt.cells.size() && (q == w0 || pt.cells[q].word == pt.cells[w0].word); q++) {
                    const TxtCell& c = pt.cells[q];
                    sT = max(sT, c.t); sB = min(sB, c.b);
                    sL = min(sL, c.l); sR = max(sR, c.r);
                    idx.push_back(q);
                }
            if (sR - sL >= wideW) { flush(); ordered.push_back({ idx, sT, sB }); }
            else pending.push_back({ idx, sT, sB, sL, sR });
        }
    }
    flush();

// flatten in reading order. KillerPDF's Build: the line's WORDS sort by the
    // line's own direction - an RTL line by Right descending, an LTR line by
    // Left ascending - each word's letters sort the same way, and word ordinals
    // renumber in that order. The word groups themselves arrive from the
    // engine's GroupWords (pdf_text.inl) on native pages and from the OCR word
    // boxes on scans, so the flatten never re-decides what a word is; it only
    // orders and numbers them. (The old gap heuristic here - and the space
    // glyphs it kept as cells - is exactly what tripled the Arabic gaps and
    // swallowed the ones around parentheses.)
    std::vector<TxtCell> flat; flat.reserve(pt.cells.size());
    int lineNo = 0, wordNo = 0;
    for (const Band& band : ordered) {
        bool rtl = TtBandIsRtl(pt, band.idx);
        // the band's cells grouped by their word id, in first-appearance order
        struct Grp { std::vector<int> idx; float l = FLT_MAX, r = -FLT_MAX; };
        std::vector<Grp> groups;
        std::unordered_map<int, int> gidx;
        for (int i : band.idx) {
            auto ins = gidx.emplace(pt.cells[i].word, (int)groups.size());
            if (ins.second) groups.push_back(Grp{});
            Grp& g = groups[ins.first->second];
            g.idx.push_back(i);
            g.l = min(g.l, pt.cells[i].l); g.r = max(g.r, pt.cells[i].r);
        }
        std::vector<int> gorder(groups.size());
        for (int g = 0; g < (int)groups.size(); g++) gorder[g] = g;
        std::sort(gorder.begin(), gorder.end(), [&](int a, int b) {
            if (rtl ? groups[a].r != groups[b].r : groups[a].l != groups[b].l)
                return rtl ? groups[a].r > groups[b].r : groups[a].l < groups[b].l;
            return a < b;                      // deterministic on equal boxes
        });
        TxtLine ln; ln.start = (int)flat.size(); ln.rtl = rtl;
        float lt = FLT_MAX, lb = -FLT_MAX, ll = FLT_MAX, lr = -FLT_MAX;
        for (int g : gorder) {
            std::vector<int>& mem = groups[g].idx;
            std::sort(mem.begin(), mem.end(), [&](int a, int b) {
                if (rtl ? pt.cells[a].r != pt.cells[b].r : pt.cells[a].l != pt.cells[b].l)
                    return rtl ? pt.cells[a].r > pt.cells[b].r : pt.cells[a].l < pt.cells[b].l;
                return a < b;
            });
            int wno = wordNo++;                // KillerPDF's per-word ordinal
            for (int i : mem) {
                TxtCell f = pt.cells[i];
                f.word = wno; f.line = lineNo;
                lt = min(lt, f.t); lb = max(lb, f.b); ll = min(ll, f.l); lr = max(lr, f.r);
                flat.push_back(std::move(f));
                ln.count++;
            }
        }
        ln.top = lt; ln.bottom = lb; ln.left = ll; ln.right = lr;
        pt.lines.push_back(ln);
        lineNo++;
    }
    pt.cells = std::move(flat);
}

// KillerPDF's cells are the engine's LETTERS; ours start as OCR word boxes. Slice
// every word box into one cell per character - a uniform advance across the box,
// which is what hit-testing needs since the caret only compares mid-points - so
// drags move character by character instead of snapping whole words, exactly at
// KillerPDF's granularity. Every character keeps the word's ordinal, so the space
// between words, the double-click word range and the copied text are unchanged.
// An RTL line's word text arrives in logical order, so character j lands on the
// tile counted from the RIGHT (the logical first letter is the rightmost glyph)
// and the cells push in logical order - the line keeps streaming right-to-left.
static void TtSplitChars(TxtPage& pt) {
    if (pt.cells.empty() || pt.lines.empty()) return;
    std::vector<TxtCell> out; out.reserve(pt.cells.size() * 4);
    std::vector<TxtLine> lines; lines.reserve(pt.lines.size());
    int lineStart = 0;
    for (const TxtLine& ln : pt.lines) {
        for (int i = ln.start; i < ln.end(); i++) {
            const TxtCell& w = pt.cells[i];
            int n = max(1, (int)w.text.size());
            float wl = (w.r - w.l) / n;
            for (int j = 0; j < n; j++) {
                int tile = ln.rtl ? (n - 1 - j) : j;
                TxtCell c;
                c.text.assign(1, w.text[j]);
                c.l = w.l + wl * tile; c.r = w.l + wl * (tile + 1);
                c.t = w.t; c.b = w.b;
                c.word = w.word; c.line = (int)lines.size();
                out.push_back(std::move(c));
            }
        }
        TxtLine nl = ln;                       // the band is the word band: contiguous
        nl.start = lineStart;                  // character tiles span the same extent
        nl.count = (int)out.size() - lineStart;
        lineStart = (int)out.size();
        lines.push_back(nl);
    }
    pt.cells = std::move(out);
    pt.lines = std::move(lines);
}

// True when the point sits ON text: inside a line's vertical band and within its
// horizontal extent (small slop). This is the gate that decides flowing selection
// vs doing nothing - a press on text selects, a press anywhere else is dead.
// The band carries KillerPDF's own 12% line-height pad (SelectionBounds grows
// every quad by exactly that), because the OCR word boxes hug the glyphs: a
// press between two lines' boxes or on a tall letter's headroom is ON that text
// for the user, and the highlight must arm there - not hint "no text".
static bool TtOverText(const TxtPage& pt, float x, float y) {
    const float slop = 2.0f;   // DIPs
    for (const TxtLine& ln : pt.lines) {
        float pad = (ln.bottom - ln.top) * 0.12f;
        if (y <= ln.bottom + pad + slop && y >= ln.top - pad - slop &&
            x >= ln.left - slop && x <= ln.right + slop)
            return true;
    }
    return false;
}

// Caret (0..cells) nearest a point, browser-style clamping: above the first line
// selects from the page start, below the last to the page end, between lines snaps
// to the closer line, beyond a line's ends clamps to its ends. (KillerPDF's
// CaretFromPoint at cell granularity; y grows downward in DIP space.)
static int TtCaret(const TxtPage& pt, float x, float y) {
    if (pt.lines.empty()) return 0;
    const TxtLine* target = nullptr;
    float bestV = FLT_MAX, bestH = FLT_MAX;
    for (const TxtLine& ln : pt.lines) {
        float v = y < ln.top ? ln.top - y : y > ln.bottom ? y - ln.bottom : 0;
        float h = x < ln.left ? ln.left - x : x > ln.right ? x - ln.right : 0;
        if (v < bestV || (v == bestV && h < bestH)) { bestV = v; bestH = h; target = &ln; }
    }
    if (!target) return 0;
    const TxtLine& first = pt.lines.front();
    const TxtLine& last = pt.lines.back();
    if (y < first.top && target == &first && x < first.left) return 0;
    if (y > last.bottom && target == &last && x > last.right) return (int)pt.cells.size();
    // RTL lines stream right-to-left (their cells are already in logical
    // order), so the caret clamps mirrored: past the right edge is the line's
    // START, past the left edge its END, and the mid-point scan follows the
    // cells' right-to-left march. Missing this branch is what pinned every
    // Arabic drag to the line's first cell - the whole-word-or-nothing feel.
    if (target->rtl) {
        if (x >= target->right) return target->start;
        if (x <= target->left) return target->end();
        for (int i = target->start; i < target->end(); i++) {
            const TxtCell& c = pt.cells[i];
            if (x > (c.l + c.r) * 0.5f) return i;
        }
        return target->end();
    }
    if (x <= target->left) return target->start;
    if (x >= target->right) return target->end();
    for (int i = target->start; i < target->end(); i++) {
        const TxtCell& c = pt.cells[i];
        if (x < (c.l + c.r) * 0.5f) return i;
    }
    return target->end();
}

// Caret range of the word (cell) under a point, or false when the point is outside
// selectable text - the double-click word selection.
static bool TtWordRange(const TxtPage& pt, float x, float y, int& s, int& e) {
    if (!TtOverText(pt, x, y)) return false;
    int best = -1; float bestD = FLT_MAX;
    for (int i = 0; i < (int)pt.cells.size(); i++) {
        const TxtCell& c = pt.cells[i];
        const TxtLine& ln = pt.lines[c.line];
        if (y < ln.top - 2 || y > ln.bottom + 2 || x < ln.left - 2 || x > ln.right + 2) continue;
        float d = x < c.l ? c.l - x : x > c.r ? x - c.r : 0;
        if (d < bestD) { bestD = d; best = i; }
    }
    if (best < 0) return false;
    int word = pt.cells[best].word;
    s = best; e = best + 1;
    while (s > 0 && pt.cells[s - 1].word == word) s--;
    while (e < (int)pt.cells.size() && pt.cells[e].word == word) e++;
    return true;
}

// Per-line selection rects covering carets [start, end): one rect per line, first
// selected cell to last, padded 12% of the line height - KillerPDF's SelectionBounds.
static void TtRects(const TxtPage& pt, int start, int end, std::vector<FRect>& out) {
    int i = max(0, start);
    end = min(end, (int)pt.cells.size());
    while (i < end) {
        const TxtLine& ln = pt.lines[pt.cells[i].line];
        int segEnd = min(end, ln.end());
        float left = FLT_MAX, right = -FLT_MAX;
        for (int k = i; k < segEnd; k++) { left = min(left, pt.cells[k].l); right = max(right, pt.cells[k].r); }
        float pad = (ln.bottom - ln.top) * 0.12f;
        out.push_back({ left, ln.top - pad, right - left, (ln.bottom + pad) - (ln.top - pad) });
        i = segEnd;
    }
}

// Text for the caret range [start, end): newlines between lines, single spaces
// between words; a cell's own text (which may contain spaces) is appended verbatim.
// Also reports how many distinct words the range touches.
static std::wstring TtText(const TxtPage& pt, int start, int end, int* words) {
    if (words) *words = 0;
    std::wstring out;
    int lastWord = -1, lastLine = -1;
    for (int i = max(0, start); i < min(end, (int)pt.cells.size()); i++) {
        const TxtCell& c = pt.cells[i];
        if (lastLine >= 0 && c.line != lastLine) out += L'\n';
        else if (lastWord >= 0 && c.word != lastWord) out += L' ';
        if (c.word != lastWord && words) (*words)++;
        out += c.text;
        lastWord = c.word; lastLine = c.line;
    }
    return out;
}

// ---------------- Find Text core (pure std:: - scripts/find_check.cpp) ----------------

// KillerPDF's PdfSearchText.Fold, reduced to what our OCR cells need: 1:1
// lower-case folding (a length-changing fold would break the char->cell map).
static std::wstring FdLower(const std::wstring& s) {
    std::wstring t(s);
    for (wchar_t& c : t) c = (wchar_t)towlower(c);
    return t;
}

// SearchService over the cell stream: the page flattens to a string (cells of
// one word join with no separator, a word gap or a line break one space), every
// occurrence is folded to lower case unless Match Case, Whole Word rejects
// letter/digit/underscore neighbours (KillerPDF's \p{L}\p{Nd}_ lookarounds), and
// each match lands as ONE RECT PER TOUCHED WORD - the union of that word's
// matched cell boxes, FindExactMatchesOnPage's word split. Occurrences scan
// forward without overlap, like the engine's. Returns the match count; the
// per-word rects come back through out.
static int FdMatch(const TxtPage& pt, const std::wstring& query, bool matchCase,
                   bool wholeWord, std::vector<FRect>& out) {
    out.clear();
    if (pt.cells.empty() || query.empty()) return 0;
    std::wstring text; text.reserve(pt.cells.size() * 3);
    std::vector<int> cellOf; cellOf.reserve(pt.cells.size() * 3);
    int lastWord = -1, lastLine = -1;
    for (int i = 0; i < (int)pt.cells.size(); i++) {
        const TxtCell& c = pt.cells[i];
        if (lastLine >= 0 && c.line != lastLine) { text += L' '; cellOf.push_back(-1); }
        else if (lastWord >= 0 && c.word != lastWord) { text += L' '; cellOf.push_back(-1); }
        for (wchar_t ch : c.text) { text += ch; cellOf.push_back(i); }
        lastWord = c.word; lastLine = c.line;
    }
    std::wstring hay = matchCase ? text : FdLower(text);
    std::wstring needle = matchCase ? query : FdLower(query);
    int n = (int)needle.length(), N = (int)hay.length();
    if (n == 0 || n > N) return 0;
    auto wordy = [](wchar_t c) { return iswalnum(c) || c == L'_'; };
    int matches = 0;
    for (int p = 0; p + n <= N; p++) {
        if (hay.compare(p, n, needle) != 0) continue;
        if (wholeWord && ((p > 0 && wordy(hay[p - 1])) || (p + n < N && wordy(hay[p + n])))) continue;
        int s = p, e = p + n;
        while (s < e && cellOf[s] < 0) s++;          // a query never starts or ends on a
        while (e > s && cellOf[e - 1] < 0) e--;      // separator; trim the join spaces
        if (s >= e) continue;
        int i = s;
        while (i < e) {                              // one rect per touched word
            if (cellOf[i] < 0) { i++; continue; }    // the join space between words
            int w = pt.cells[cellOf[i]].word;
            float l = FLT_MAX, r = -FLT_MAX, t = FLT_MAX, b = -FLT_MAX;
            while (i < e && pt.cells[cellOf[i]].word == w) {
                const TxtCell& c = pt.cells[cellOf[i]];
                l = min(l, c.l); r = max(r, c.r); t = min(t, c.t); b = max(b, c.b);
                i++;
            }
            out.push_back({ l, t, r - l, b - t });
        }
        matches++;
        p += n - 1;
    }
    return matches;
}

// ---------------- text selection app glue ----------------
