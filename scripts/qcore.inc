// ---- the citation's word-accurate highlight ----
// (pure core: scripts/quote_rect_check.cpp compiles the block between this
// marker and the Windows wrapper below on Linux)
//
// The old cite highlight laid ONE rectangle: the cited chunk's page-span union
// box - every word the chunk carries on that page, not the words the quote
// carries. A chunk is a ~1200-character stretch, so the box could cover half a
// page, sit on the wrong column, and still miss a passage that wraps: "a
// square, some not even on words where there is relevant stuff but not all of
// it". This road highlights the QUOTE's own words. The quote tokenizes with
// the index's wordizer (AiWordize - the exact normalization the chunk match
// ran), the page's cells ride grouped into words in reading order (both the
// native road's letter cells and the OCR road's sliced letter cells renumber
// into word ordinals under TtLines), and AiLocateWords - the chunk locator's
// own matcher, byte run then Arabic skeleton then the tight guarded
// subsequence - finds the quoted words. The skeleton is what carries Arabic:
// the model quotes the chunk plain while the page's words ride decorated
// (harakat, tatweel, hamza carriers, alef maqsura), and byte equality missed
// every one. The locator's guards are what keep it word-accurate: a needle of
// common words that scatters across the page fails the gap and span checks
// instead of lighting everything between its farthest two matches - the old
// hand-rolled pass B had no span guard and painted a wider blob than the
// chunk box it replaced. TtRects turns the matched cell span into one slim
// rect per line, first quoted word to last: the passage itself, line by line,
// not its neighborhood.
struct AiPageToks {
    std::vector<std::string> toks;   // one wordizer token per page word
    std::vector<int> a, b;           // the token's first/last cell, inclusive
};
static void AiPageTokenize(const TxtPage& pt, AiPageToks& t) {
    t.toks.clear(); t.a.clear(); t.b.clear();
    if (pt.cells.empty()) return;
    t.toks.reserve(pt.cells.size());
    t.a.reserve(pt.cells.size());
    t.b.reserve(pt.cells.size());
    // words in reading order: consecutive cells of one word ordinal join with
    // no separator, and every token the wordizer cuts out of the joined text
    // keeps the word's whole cell span, so a match names complete words (a
    // quote word that hits the fragment before a glued Arabic comma still
    // lights the word it lives on)
    for (int i = 0; i < (int)pt.cells.size(); ) {
        int w = pt.cells[i].word;
        std::string joined;
        int j = i;
        for (; j < (int)pt.cells.size() && pt.cells[j].word == w; j++)
            joined += WxU(pt.cells[j].text);
        std::vector<std::string> cw;
        AiWordize(joined, cw);
        for (auto& x : cw) {
            t.toks.push_back(std::move(x));
            t.a.push_back(i);
            t.b.push_back(j - 1);
        }
        i = j;
    }
}
static bool AiQuoteRects(const TxtPage& pt, const std::string& quote,
                         std::vector<FRect>& out) {
    out.clear();
    if (quote.empty() || pt.cells.empty() || pt.lines.empty()) return false;
    std::vector<std::string> needle;
    AiWordize(quote, needle);
    if (needle.empty()) return false;
    AiPageToks t;
    AiPageTokenize(pt, t);
    if (t.toks.empty()) return false;
    size_t ws = 0, we = 0;
    if (AiLocateWords(t.toks, needle, ws, we) == AQH_NONE) return false;
    int s = t.a[ws], e = t.b[we - 1] + 1;
    if (e <= s || e > (int)pt.cells.size()) return false;
    TtRects(pt, s, e, out);
    return !out.empty();
}
// The geometric floor under the quote roads: the cited chunk's own words on
// the cited page, as the chunk's saved span box intersected with the page's
// live cells - one slim rect per cited line, clipped to the cited words where
// a line only partly belongs to the chunk. No text matching at all: the span
// box rides the source (recorded at answer time from the same pipeline that
// builds the cells), so a quote the model reshaped past every matcher still
// lights the passage it came from, word-anchored - and the chunk's page-span
// union box (the reported blob) stays dead on every page a text layer carries.
static void AiSpanLineRects(const TxtPage& pt, const FRect& span,
                            std::vector<FRect>& out) {
    out.clear();
    if (pt.cells.empty() || pt.lines.empty()) return;
    if (span.w <= 0 || span.h <= 0) return;
    // a cell belongs to the cited passage when its vertical center sits inside
    // the span's band (three quarters of the cell's own height of slack: the
    // union box of a chunk's words can ride a hair above the line boxes) and
    // its box actually overlaps the span horizontally - the neighbor column's
    // words stay out on a two-column page
    auto inSpan = [&span](const TxtCell& c) {
        float cy = (c.t + c.b) * 0.5f;
        float padY = (c.b - c.t) * 0.75f;
        return cy >= span.y - padY && cy <= span.y + span.h + padY &&
               min(c.r, span.x + span.w) - max(c.l, span.x) > 0;
    };
    std::map<int, std::pair<int, int>> perLine;   // line -> [first,last] cell
    for (int i = 0; i < (int)pt.cells.size(); i++) {
        if (!inSpan(pt.cells[i])) continue;
        int ln = pt.cells[i].line;
        // explicit insert: operator[] would default the pair to (0,0) and a
        // line's recorded range would start at cell 0 - the range scan below
        // would then sweep earlier cited lines into this line's rect
        auto it = perLine.find(ln);
        if (it == perLine.end()) perLine.emplace(ln, std::make_pair(i, i));
        else {
            it->second.first = min(it->second.first, i);
            it->second.second = max(it->second.second, i);
        }
    }
    for (auto& kv : perLine) {
        if (kv.first < 0 || kv.first >= (int)pt.lines.size()) continue;
        const TxtLine& ln = pt.lines[kv.first];
        float left = FLT_MAX, right = -FLT_MAX;
        bool any = false;
        // the line's own included cells: a partially cited line clips to the
        // cited words instead of stretching across the whole line
        for (int i = kv.second.first; i <= kv.second.second; i++) {
            if (!inSpan(pt.cells[i])) continue;
            left = min(left, pt.cells[i].l); right = max(right, pt.cells[i].r);
            any = true;
        }
        if (!any) continue;
        float pad = (ln.bottom - ln.top) * 0.12f;    // TtRects' own line pad
        out.push_back({ left, ln.top - pad, right - left, (ln.bottom + pad) - (ln.top - pad) });
    }
}
// the Windows half: the page's live text layer (TtFor - a parked shell rebuilds
