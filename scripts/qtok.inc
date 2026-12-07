// ---- word normalization (QuoteLocator: lowercase letters+digits) ----
// A byte >= 0x80 is a UTF-8 multibyte sequence's interior - Arabic, accented
// Latin, CJK. The old isalnum test read those bytes as punctuation and every
// non-ASCII word vanished from the tokens: an Arabic document's chunks
// tokenized down to their digits and article numbers, and an Arabic question
// produced no terms at all - the sidechat's lexical pool went empty (or
// matched only "numbers and codes") while the summarizer, which rides the raw
// text, read the same document fine. Non-ASCII now rides as its own bytes (no
// tolower on them: folding a UTF-8 lead byte corrupts it); both sides of a
// match run through this same rule, so byte-exact words still meet. ASCII
// behavior is untouched: only whitespace splits, other ASCII punctuation is
// absorbed into the word, exactly as the byte-drop era matched Latin text.
static unsigned AiUtf8Cp(const std::string& s, size_t i, int& len) {
    unsigned char u = (unsigned char)s[i];
    if (u < 0x80) { len = 1; return u; }
    if ((u & 0xE0) == 0xC0 && i + 1 < s.size()) {
        len = 2; return ((u & 31u) << 6) | ((unsigned char)s[i + 1] & 63u);
    }
    if ((u & 0xF0) == 0xE0 && i + 2 < s.size()) {
        len = 3; return ((u & 15u) << 12) | (((unsigned char)s[i + 1] & 63u) << 6) |
                        ((unsigned char)s[i + 2] & 63u);
    }
    if ((u & 0xF8) == 0xF0 && i + 3 < s.size()) {
        len = 4; return ((u & 7u) << 18) | (((unsigned char)s[i + 1] & 63u) << 12) |
                        (((unsigned char)s[i + 2] & 63u) << 6) | ((unsigned char)s[i + 3] & 63u);
    }
    len = 1; return u;   // a broken sequence rides as one byte, like the old code
}
// The non-ASCII codepoints that still SPLIT a word: the punctuation Arabic
// writes inside a sentence - comma \xD8\x8C U+060C, semicolon \xD8\x9B U+061B, question mark
// \xD8\x9F U+061F, full stop \xD9\x94 U+06D4 - the invisible direction marks U+200E/U+200F/U+061C,
// the quote and dash marks that wrap titles, and the multibyte spaces (NBSP
// and friends). Without the split, "الوثيقة؟" glued the question mark onto the
// word and an exact match for the word itself missed. Everything else
// non-ASCII is a letter and rides whole.
static bool AiCpSplits(unsigned cp) {
    if (cp == 0x60C || cp == 0x61B || cp == 0x61F || cp == 0x6D4 || cp == 0x61C) return true;
    if (cp == 0x200E || cp == 0x200F || cp == 0x200B || cp == 0xFEFF) return true;
    if (cp == 0xAB || cp == 0xBB || cp == 0x201C || cp == 0x201D ||
        cp == 0x2018 || cp == 0x2019 || cp == 0x2026 || cp == 0x2013 || cp == 0x2014) return true;
    if (cp == 0xA0 || cp == 0x202F || cp == 0x3000 || (cp >= 0x2000 && cp <= 0x200A)) return true;
    return false;
}
static void AiWordize(const std::string& text, std::vector<std::string>& words) {
    words.clear();
    std::string cur;
    auto flush = [&]() { if (!cur.empty()) { words.push_back(cur); cur.clear(); } };
    for (size_t i = 0; i < text.size(); ) {
        unsigned char u = (unsigned char)text[i];
        int len = 0;
        unsigned cp = AiUtf8Cp(text, i, len);
        if (u < 0x80) {
            if (isspace(u)) flush();
            else if (isalnum(u)) cur += (char)tolower(u);
            i++;
            continue;
        }
        if (AiCpSplits(cp)) flush();
        else cur.append(text, i, (size_t)len);
        i += (size_t)len;
    }
    flush();
}
// The quote match's Arabic skeleton. Models quote Arabic without the marks
// the text layer carries - a legal PDF writes fatha, kasra, shadda, tatweel
// inside its words and writes alef as hamza/madda carriers and final ya as
// alef maqsura, while the model's copy rides plain - so byte-exact word
// equality missed every decorated word and the highlight fell to the chunk's
// page-span box. One rule now rides BOTH sides of every quote match: strip
// the marks that live inside a word (harakat through Quranic annotation,
// tatweel, the direction chameleons) and fold the letters Arabic spells
// several ways onto one (alef family onto alef, alef maqsura and Farsi yeh
// onto yeh). ASCII and the other scripts ride untouched.
static void AiArSkeleton(const std::string& w, std::string& out) {
    out.clear(); out.reserve(w.size());
    for (size_t i = 0; i < w.size(); ) {
        unsigned char u = (unsigned char)w[i];
        int len = 0;
        unsigned cp = AiUtf8Cp(w, i, len);
        if (u < 0x80) { out.append(w, i, 1); i++; continue; }
        bool strip = (cp >= 0x610 && cp <= 0x61A) ||   // Quranic annotation signs
                     cp == 0x640 ||                    // tatweel
                     (cp >= 0x64B && cp <= 0x65F) ||   // harakat through small ya
                     cp == 0x670 ||                    // superscript alef
                     (cp >= 0x6D6 && cp <= 0x6ED) ||   // Quranic marginal marks
                     cp == 0x6DD || cp == 0xFEFF;
        if (strip) { i += (size_t)len; continue; }
        if (cp == 0x622 || cp == 0x623 || cp == 0x625 || cp == 0x671)
            cp = 0x627;                                // madda/hamza alefs -> alef
        else if (cp == 0x649 || cp == 0x6CC)
            cp = 0x64A;                                // alef maqsura / Farsi yeh -> ya
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 63));
        } else {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 63));
            out += (char)(0x80 | (cp & 63));
        }
        i += (size_t)len;
    }
}
// LocateInChunk: Pass A the quote's consecutive run - byte-equal first, then
// the Arabic skeleton (the model's plain copy against the page's decorated
// words); Pass B the tight in-order subsequence: the needle's own words fill
// the window, a reshaped needle word is skipped only within a small budget,
// the stream words between matches stay within a few, and the whole window
// stays quote-sized - a needle of common words that scatters across a page
// must NOT be trusted to light the page (the span guard is what kept the old
// pass B's wide walk from painting a bigger blob than the chunk box it
// replaced). The window's end is the LAST matched word - the old pass B wrote
// first+1, stranding every geometric reader of the window on the first word's
// page. The same matcher rides both sides of the citation: the chunk locator
// here and the highlight's page matcher in ai_ui2.inl.
enum AiQuoteHit { AQH_NONE = 0, AQH_EXACT, AQH_APPROX };
static AiQuoteHit AiLocateWords(const std::vector<std::string>& chunk,
                                const std::vector<std::string>& needle,
                                size_t& startOut, size_t& endOut) {
    startOut = endOut = 0;
    if (needle.empty() || chunk.empty() || needle.size() > chunk.size())
        return AQH_NONE;
    // the skeletons once per stream (byte equality stays the fast path)
    std::vector<std::string> skC(chunk.size()), skN(needle.size());
    for (size_t i = 0; i < chunk.size(); i++) AiArSkeleton(chunk[i], skC[i]);
    for (size_t i = 0; i < needle.size(); i++) AiArSkeleton(needle[i], skN[i]);
    // Pass A: the exact consecutive run - byte-equal first, skeleton-equal
    // next; the first home wins
    for (int wantSk = 0; wantSk < 2; wantSk++) {
        for (size_t i = 0; i + needle.size() <= chunk.size(); i++) {
            bool eq = true;
            for (size_t j = 0; j < needle.size(); j++) {
                const std::string& a = wantSk ? skC[i + j] : chunk[i + j];
                const std::string& b = wantSk ? skN[j] : needle[j];
                if (a != b) { eq = false; break; }
            }
            if (eq) { startOut = i; endOut = i + needle.size(); return AQH_EXACT; }
        }
    }
    // Pass B: the tight in-order subsequence (the needle carries >= 3 words)
    if (needle.size() < 3) return AQH_NONE;
    const size_t maxSkip = needle.size() / 5;        // the model reshaped a few words
    const size_t maxGap = 3;                         // stream words a wrap may interleave
    const size_t minMatch = max<size_t>(3, (size_t)ceil(0.75 * (double)needle.size()));
    const size_t maxSpan = needle.size() * 2 + 4;    // the window stays quote-sized
    bool bestSet = false;
    size_t bFirst = 0, bLast = 0, bMatched = 0, bSpan = 0;
    for (size_t s = 0; s + minMatch <= chunk.size(); s++) {
        size_t k = 0, matched = 0, skipped = 0;
        size_t first = (size_t)-1, last = (size_t)-1;
        for (size_t i = s; i < chunk.size() && k < needle.size(); i++) {
            // the walk dies where a quote does not reach: before the first
            // match the window cannot grow past its own length; after it the
            // gap between matched words stays a wrap's width
            if (first == (size_t)-1) { if (i - s > maxSpan) break; }
            else if (i - last > maxGap + 1) break;
            size_t kk = k, use = 0;
            while (kk < needle.size() &&
                   !(chunk[i] == needle[kk] || skC[i] == skN[kk])) {
                kk++; use++;
                if (use > maxSkip) break;
            }
            if (kk < needle.size() &&
                (chunk[i] == needle[kk] || skC[i] == skN[kk])) {
                if (first == (size_t)-1) first = i;
                matched++; skipped += use; k = kk + 1; last = i;
            }
        }
        if (k == needle.size() && matched >= minMatch) {
            size_t span = last - first + 1;
            if (span <= maxSpan &&
                (!bestSet || matched > bMatched ||
                 (matched == bMatched &&
                  (span < bSpan || (span == bSpan && first < bFirst))))) {
                bestSet = true; bFirst = first; bLast = last;
                bMatched = matched; bSpan = span;
            }
        }
    }
    if (bestSet) { startOut = bFirst; endOut = bLast + 1; return AQH_APPROX; }
    return AQH_NONE;
}
static AiQuoteHit AiLocateInText(const std::string& chunkText, const std::string& quote,
                                 size_t& startOut, size_t& endOut) {
    std::vector<std::string> cw, nw;
    AiWordize(chunkText, cw);
    AiWordize(quote, nw);
    return AiLocateWords(cw, nw, startOut, endOut);
}
// The cited chunk's own words on one page. The chunk's text is its words
// joined with single spaces (the chunker's Flush) and a page word never
// carries a space, so the split below walks the chunker's own word sequence
// one for one. Each word rides the wordizer on its own - re-wordizing the
// joined text would drift the indices wherever a word's punctuation vanishes
// (AiWordize sheds ASCII punctuation and the Arabic split marks: a "-" word
// yields nothing, "12:30" yields "1230") - and empty tokens drop out of the
// needle while the chunker's indices stay exact. The join rebuilds a
// quote-shaped needle the page matcher (AiLocateWords over the page's live
// cells) reads like any other quote - the WHOLE passage the answer drew from,
// not the 120-byte head the quote field carries.
static std::string AiSliceWords(const std::string& chunkText, long long wordStart, long long wordEnd) {
    if (wordEnd <= 0 || chunkText.empty()) return "";
    std::string out;
    long long idx = 0;
    size_t i = 0, n = chunkText.size();
    while (i < n && idx < wordEnd) {
        size_t j = chunkText.find(' ', i);
        if (j == std::string::npos) j = n;
        if (idx >= wordStart && j > i) {
            std::vector<std::string> w;
            AiWordize(chunkText.substr(i, j - i), w);
            for (auto& t : w) { if (!out.empty()) out += ' '; out += t; }
        }
        idx++;
        i = j + 1;
    }
    return out;
}
// PassageQuoteValidator: >= 8 normalized letters, else unverified. The join
// rides the Arabic skeleton - a decorated chunk against the model's plain
// quote still reads as the same letters (the byte join failed every harakat
// and the quote landed unverified, which sent the highlight to the span box).
static bool AiQuotePlausible(const std::string& quote, const std::string& chunkText) {
    std::string qj, cj, sk;
    {
        std::vector<std::string> w;
        AiWordize(quote, w);
        for (auto& x : w) { AiArSkeleton(x, sk); qj += sk; }
        AiWordize(chunkText, w);
        for (auto& x : w) { AiArSkeleton(x, sk); cj += sk; }
    }
    if (qj.size() < 8) return false;
    return cj.find(qj) != std::string::npos;
}

// ---- web page segmentation (WebChat.SplitPageSegments) ----
static const char* AI_WEB_TRUNC_MARKER =
    "\n\n[The page's text was cut here to fit the context window: the beginning and the end are shown, the middle left out.]\n\n";
static std::string AiClampPageText(const std::string& text, bool& truncated) {
    truncated = false;
    const size_t maxChars = 160000, headChars = 140000, tailChars = 20000;
    if (text.size() <= maxChars) return text;
    truncated = true;
    return text.substr(0, headChars) + AI_WEB_TRUNC_MARKER + text.substr(text.size() - tailChars);
}
static size_t AiSentenceCut(const std::string& t, size_t start, size_t preferred, size_t limit) {
    size_t hard = min(preferred, t.size() - 1);
    if (hard <= start) return min(start + 1, t.size());
    for (size_t i = hard; i > start; i--) {
        char c = t[i - 1];
        if (c == '.' || c == '!' || c == '?' || c == '.') return i;
    }
    return hard;
}
static std::vector<std::string> AiSplitPageSegments(const std::string& pageText) {
    const size_t target = 1200, splitMax = 2400, minSeg = 80;
    const size_t maxSegs = 160;
    std::vector<std::string> segments, pieces;
    std::string marker = std::string(AI_WEB_TRUNC_MARKER);
    while (!marker.empty() && (marker.front() == '\n' || marker.front() == ' ')) marker.erase(0, 1);
    while (!marker.empty() && (marker.back() == '\n' || marker.back() == ' ')) marker.pop_back();
    // paragraphs: blank-line separated
    size_t p = 0;
    while (p < pageText.size()) {
        size_t e = pageText.find("\n\n", p);
        std::string para = pageText.substr(p, e == std::string::npos ? std::string::npos : e - p);
        while (!para.empty() && (para.front() == '\r' || para.front() == '\n')) para.erase(0, 1);
        while (!para.empty() && (para.back() == '\r' || para.back() == '\n' || para.back() == ' ')) para.pop_back();
        p = e == std::string::npos ? pageText.size() : e + 2;
        if (para.empty() || para == marker) continue;
        if (para.size() <= splitMax) { pieces.push_back(para); continue; }
        size_t start = 0;
        while (start < para.size()) {
            size_t remain = para.size() - start;
            if (remain <= splitMax) { pieces.push_back(para.substr(start)); break; }
            size_t cut = AiSentenceCut(para, start, start + target, start + splitMax);
            std::string piece = para.substr(start, cut - start);
            while (!piece.empty() && isspace((unsigned char)piece.back())) piece.pop_back();
            if (!piece.empty()) pieces.push_back(piece);
            start = cut;
            while (start < para.size() && isspace((unsigned char)para[start])) start++;
        }
    }
    for (auto& piece : pieces) {
        if (!segments.empty() && segments.back().size() < minSeg)
            segments.back() += "\n\n" + piece;
        else segments.push_back(piece);
    }
    if (segments.size() > 1 && segments.back().size() < minSeg) {
        segments[segments.size() - 2] += "\n\n" + segments.back();
        segments.pop_back();
    }
    while (segments.size() > maxSegs) {
        std::vector<std::string> merged;
        for (size_t i = 0; i < segments.size(); i += 2) {
            if (i + 1 < segments.size()) merged.push_back(segments[i] + "\n\n" + segments[i + 1]);
            else merged.push_back(segments[i]);
        }
        segments = std::move(merged);
    }
    return segments;
}
static std::string AiNormalizeForMatch(const std::string& text) {
    std::string out;
    bool ws = false;
    for (char c : text) {
        if (isspace((unsigned char)c)) { ws = true; continue; }
        if (ws && !out.empty()) out += ' ';
        ws = false;
        out += c;
    }
    return out;
}
// SegmentHead: the first <= 120 bytes of the normalized segment, word-bounded.
// The cut walks back to a UTF-8 lead byte first - a 120-byte resize mid-
// codepoint snapped an Arabic letter in half and the fragment rode into the
// quote as a token no page word could ever equal (the backfilled citation's
// highlight fell to the span box on a byte that belongs to no word).
static std::string AiSegmentHead(const std::string& seg) {
    std::string n = AiNormalizeForMatch(seg);
    if (n.size() <= 120) return n;
    size_t cut = 120;
    while (cut > 0 && ((unsigned char)n[cut] & 0xC0) == 0x80) cut--;   // not a lead byte
    n.resize(cut);
    size_t sp = n.find_last_of(' ');
    if (sp != std::string::npos && sp > 40) n.resize(sp);
    return n;
}

// ---- the chunk model ----
