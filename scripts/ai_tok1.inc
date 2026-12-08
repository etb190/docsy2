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
