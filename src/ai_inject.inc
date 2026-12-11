// ai_inject.inc - the host-side citation injector (pure text machinery)
// Included by ai_ui.inl (the app) and by scripts/inject_test.cpp (the
// standalone verification) - ONE copy of the matcher, no drift. Needs only
// the standard library; the evidence-unit sources (AiDocSourceForChunk /
// AiWebSourceForSeg) stay beside the resolvers in ai_ui.inl.
#include <regex>
#include <set>
#include <string>
#include <vector>

// ---- host-side citation injection: the app is the single author ----
// The old contract asked the model to author its own citations - markers
// the resolvers then had to salvage. Four builds of salvage (marker-family
// backfills, id canonicalization, mandate conditioning) and the reader
// STILL pressed chips that did nothing, because every hop between the
// model's imagination and the source map could disagree: invented ids,
// 0-based counts, overshoot past the evidence, empty evidence behind a
// mandate. The contract flips now. The model writes PLAIN PROSE; whatever
// markers it emitted anyway are stripped (every family the page's CIT_RX
// chips, byte-for-byte, so nothing chip-shaped survives without a source);
// each sentence of the answer is then matched against the very evidence
// the prompt fed, and where the words overlap enough to say the sentence
// came from there, the app inserts [SOURCE_k] itself. The sources array
// is built from exactly those insertions, so a chip without a backing
// source is impossible by construction and a marker past the last piece
// of evidence cannot exist. The model's own markers survive only as a
// scoring hint (+0.15 toward the chunk they name), never as authority.

// the strip/scan regex mirrors the page's CIT_RX family-for-family:
// bracketed SOURCE with any bracket pair (ASCII, fullwidth, CJK lenticular),
// bare [n] (not a markdown link), bare SOURCE_n, circled 1-20
static const std::regex& AiMarkerRx() {
    static const std::regex rx(
        std::string("(?:\\[|") +
        "\xEF\xBC\xBB|\xE3\x80\x90|\xEF\xBC\x88|\\("
        ")\\s*SOURCE[\\s_\\-]*(\\d{1,3})\\s*"
        "(?:\\]|" +
        "\xEF\xBC\xBD|\xE3\x80\x91|\xEF\xBC\x89|\\)"
        ")|\\[(\\d{1,3})\\](?!\\s*\\()|SOURCE[\\s_\\-]*(\\d{1,3})(?!\\w)|" +
        "\xE2\x91" "[\xA0-\xB3]",
        std::regex_constants::icase);
    return rx;
}
static int AiMarkerNumber(const std::string& m0, const std::smatch& m) {
    if (m0.size() == 3 && (unsigned char)m0[0] == 0xE2)
        return (unsigned char)m0[2] - 0xA0 + 1;      // circled, one-based
    if (m[1].matched) return atoi(m[1].str().c_str());
    if (m[2].matched) return atoi(m[2].str().c_str());
    if (m[3].matched) return atoi(m[3].str().c_str());
    return -1;
}
// match-side text normalization: PDF extraction breaks words at line ends
// ("cov-\nenant" -> "cov- enant" once the newline collapses) and some fonts
// leave soft hyphens behind. The model reads through those silently, so the
// matcher must too - the join runs before any token or trigram is cut, on
// BOTH sides (answer and evidence), and only fires on a true syllable break
// (a letter directly before the hyphen and another letter two back), never
// on spaced dashes ("treaties - the" stays two words).
static std::string AiMatchNorm(const std::string& s) {
    std::string t;
    t.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if ((unsigned char)s[i] == 0xC2 && i + 1 < s.size() &&
            (unsigned char)s[i + 1] == 0xAD) { i++; continue; }   // soft hyphen
        t += s[i];
    }
    std::string u;
    u.reserve(t.size());
    for (size_t i = 0; i < t.size(); i++) {
        char c = t[i];
        if (c == '-' && i >= 2 && i + 1 < t.size() &&
            isalnum((unsigned char)t[i - 2]) &&
            (isalpha((unsigned char)t[i - 1]) || (unsigned char)t[i - 1] >= 0x80)) {
            size_t q = i + 1;
            while (q < t.size() && isspace((unsigned char)t[q])) q++;
            if (q < t.size() &&
                (isalpha((unsigned char)t[q]) || (unsigned char)t[q] >= 0x80)) {
                i = q - 1;                     // swallow hyphen + the break's
                continue;                      // whitespace; glue the halves
            }
        }
        u += c;
    }
    return u;
}
// light English suffix folding, the same rules both sides: inflection is
// the cheapest way a paraphrase hides its own source ("treaties" vs
// "treaty", "indicates" vs "indicate", "declined" vs "decline"). Very
// conservative on purpose - a wrong fold can only merge unrelated words,
// while a missing fold hides a real one.
static void AiStem(std::string& w) {
    size_t n = w.size();
    if (n >= 5 && w.compare(n - 3, 3, "ies") == 0) { w.replace(n - 3, 3, "y"); return; }
    if (n >= 6 && w.compare(n - 3, 3, "ing") == 0) w.resize(n - 3);
    else if (n >= 5 && w.compare(n - 2, 2, "ed") == 0) w.resize(n - 2);
    else if (n >= 4 && w.compare(n - 1, 1, "s") == 0 &&
             w.compare(n - 2, 2, "ss") != 0) w.resize(n - 1);
    if (w.size() >= 4 && w.back() == 'e') w.pop_back();
}
// character trigrams over the normalized text: robust to paraphrase,
// inflection and word-order swaps the exact tokens miss, and language
// agnostic. Containment is measured against the sentence's own trigrams,
// so a long chunk cannot drown a short sentence.
static void AiTriGrams(const std::string& s, std::set<std::string>& out) {
    std::string t = AiMatchNorm(s);
    for (size_t i = 0; i < t.size(); i++) {
        if (isalnum((unsigned char)t[i]) || (unsigned char)t[i] >= 0x80)
            t[i] = (char)tolower((unsigned char)t[i]);
        else t[i] = ' ';
    }
    std::string n2;
    for (char c : t) {
        if (c == ' ' && !n2.empty() && n2.back() == ' ') continue;
        if (c == ' ' && n2.empty()) continue;
        n2 += c;
    }
    if (n2.size() < 3) return;
    for (size_t i = 0; i + 3 <= n2.size(); i++)
        out.insert(n2.substr(i, 3));
}
// content tokens: lowercased alnum runs (UTF-8 bytes ride along), the
// function words dropped, suffixes folded - overlap is measured on what
// carries meaning
static void AiContentTokens(const std::string& s, std::set<std::string>& out) {
    static const char* STOP[] = {
        "a","an","the","and","or","but","if","then","of","to","in","on","at","by","for","with","from",
        "as","is","are","was","were","be","been","being","it","its","this","that","these","those",
        "they","them","their","he","she","his","her","we","us","our","you","your","i","me","my",
        "not","no","nor","do","does","did","has","have","had","will","would","can","could","should",
        "may","might","must","shall","than","so","such","also","more","most","very","much","many",
        "some","any","all","both","each","other","into","over","under","about","after","before",
        "between","during","through","when","where","which","who","whom","whose","why","how","what",
        "there","here","while","because","however","thus","hence","therefore","upon","among","across",
        "per","via","etc","only","own","same","just","even","still" };
    std::string ns = AiMatchNorm(s);
    std::string w;
    auto flush = [&]() {
        if (w.size() >= 2) {
            std::string lw;
            lw.reserve(w.size());
            for (char c : w) lw += (char)tolower((unsigned char)c);
            bool stop = false;
            for (const char* st : STOP)
                if (lw == st) { stop = true; break; }
            if (!stop) {
                AiStem(lw);
                out.insert(std::move(lw));
            }
        }
        w.clear();
    };
    for (char c : ns) {
        if (isalnum((unsigned char)c) || (unsigned char)c >= 0x80) w += c;
        else flush();
    }
    flush();
}
struct AiSent { size_t start; std::string text; int hint; };   // hint: 0 none, else the model's raw marker number

// ---- the model's own degeneration guard ----
// The evidence-side stutter guard (the index's AiCollapseWordRuns) cleans
// what the model READS; a weak model that copied stuttered evidence - or
// that loops on its own - can still WRITE word runs no prose contains
// ("with with with with men"). A run of four or more identical words
// collapses to one before the matcher sees the answer. Four, not two: a
// quoted "holy, holy, holy" is prose; "very very very very" is a loop.
static size_t AiMaxWordRun(const std::string& s) {
    size_t best = 0, run = 0;
    std::string cur, norm, last;
    auto flush = [&]() {
        if (cur.empty()) return;
        norm.clear();
        for (char c : cur)
            if (isalnum((unsigned char)c) || (unsigned char)c >= 0x80)
                norm += (char)tolower((unsigned char)c);
        if (!norm.empty() && norm == last) run++;
        else { run = 1; last = norm; }
        if (run > best) best = run;
        cur.clear();
    };
    for (char c : s) {
        if (isspace((unsigned char)c)) flush();
        else cur += c;
    }
    flush();
    return best;
}
static std::string AiCollapseAnswerRuns(const std::string& body) {
    struct Tok { std::string gap, raw, norm; };
    std::vector<Tok> toks;
    std::string gap, cur;
    auto flush = [&]() {
        if (cur.empty()) return;
        std::string n;
        for (char c : cur)
            if (isalnum((unsigned char)c) || (unsigned char)c >= 0x80)
                n += (char)tolower((unsigned char)c);
        toks.push_back({gap, cur, n});
        gap.clear();
        cur.clear();
    };
    for (char c : body) {
        if (isspace((unsigned char)c)) { flush(); gap += c; }
        else cur += c;
    }
    flush();
    std::string out;
    for (size_t i = 0; i < toks.size(); ) {
        if (toks[i].norm.empty()) {
            // a punctuation-only token belongs to no run - emit it and
            // move on (the loop that reads runs assumes a real word)
            out += toks[i].gap + toks[i].raw;
            i++;
            continue;
        }
        size_t j = i;
        while (j < toks.size() && toks[j].norm == toks[i].norm) j++;
        size_t keep = (j - i >= 4) ? 1 : j - i;
        for (size_t k = 0; k < keep; k++)
            out += toks[i + k].gap + toks[i + k].raw;
        i = j;
    }
    return out + gap;                     // the body's trailing whitespace
}

static void AiSplitSentences(const std::string& s, std::vector<AiSent>& out) {
    size_t n = s.size(), start = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c != '.' && c != '!' && c != '?') continue;
        size_t j = i + 1;
        // markdown closers ride the terminator: "**ends.**" still closes
        while (j < n && (s[j] == '*' || s[j] == '_' || s[j] == '"' || s[j] == '\'' ||
                         s[j] == ')' || s[j] == ']')) j++;
        if (j < n && !isspace((unsigned char)s[j])) continue;
        out.push_back({ start, s.substr(start, i + 1 - start), 0 });
        while (j < n && isspace((unsigned char)s[j])) j++;
        start = j;
        i = j - 1;
    }
    if (start < n) out.push_back({ start, s.substr(start), 0 });
}
// the one function the finalize calls. Returns the rewritten answer; fills
// `inserted` with the 1-based evidence unit behind every chip it added, in
// sentence order - the caller builds the sources array from it, which is
// what makes a dead chip impossible: the array IS the chip list.
static std::string AiInjectCitations(const std::string& body,
                                     const std::vector<std::string>& units,
                                     std::vector<int>& inserted,
                                     std::vector<std::string>* chipIds = nullptr) {
    inserted.clear();
    if (units.empty() || body.empty()) return body;
    // split, strip, hint: markers inside a sentence hint it; a marker at a
    // sentence's head (before any word - the mandate's own placement, right
    // after the previous period) hints the PREVIOUS sentence
    std::vector<AiSent> sents;
    AiSplitSentences(body, sents);
    std::vector<int> carryBack(sents.size(), 0);
    std::vector<std::string> stripped(sents.size());
    for (size_t k = 0; k < sents.size(); k++) {
        const std::string& t = sents[k].text;
        std::string st;
        size_t last = 0;
        bool sawHead = false;
        for (auto it = std::sregex_iterator(t.begin(), t.end(), AiMarkerRx());
             it != std::sregex_iterator(); ++it) {
            size_t pos = (size_t)it->position();
            int n = AiMarkerNumber(it->str(), *it);
            if (n > 0) {
                bool head = true;
                for (size_t q = 0; q < pos; q++)
                    if (isalnum((unsigned char)t[q]) || (unsigned char)t[q] >= 0x80) { head = false; break; }
                if (head && !sawHead) { carryBack[k] = n; sawHead = true; }
                else if (sents[k].hint == 0) sents[k].hint = n;
            }
            std::string gap = t.substr(last, pos - last);
            size_t after = pos + it->str().size();
            // a stripped mid-sentence marker leaves "age ." - the space it
            // rode in on goes too, but only when punctuation follows (a
            // following word keeps its separator)
            if (!gap.empty() && gap.back() == ' ' && after < t.size() &&
                (t[after] == '.' || t[after] == ',' || t[after] == '!' ||
                 t[after] == '?' || t[after] == ';' || t[after] == ':'))
                gap.pop_back();
            st += gap;
            last = after;
        }
        st += t.substr(last);
        while (!st.empty() && st.back() == ' ') st.pop_back();
        // collapse the double spaces a stripped mid-sentence marker leaves;
        // leading whitespace goes too - the rebuild walks the raw gaps
        std::string clean2;
        for (size_t q = 0; q < st.size(); q++) {
            char c = st[q];
            if (c == ' ' && (!clean2.empty() && clean2.back() == ' ')) continue;
            if (c == ' ' && clean2.empty()) continue;
            clean2 += c;
        }
        stripped[k] = clean2;
    }
    for (size_t k = 0; k < sents.size(); k++)
        if (k && carryBack[k] && sents[k - 1].hint == 0) sents[k - 1].hint = carryBack[k];
        else if (!k && carryBack[k]) sents[k].hint = carryBack[k];
    // the model's 0-based habit: when every hint names an in-range unit,
    // one names the first AND another names the second, while nothing names
    // the last, a 0-based numbering is likelier than 1-based-with-overshoot
    // (the resolvers' sawZero rule reads literal SOURCE_0, which this regex
    // never sees - the digit run after SOURCE_0 is what parses)
    int shift = 0;
    {
        bool all = true;
        for (auto& sn : sents)
            if (sn.hint > 0 && sn.hint - 1 >= (int)units.size()) all = false;
        if (all) {
            bool namedCount = false, namedFirst = false, namedSecond = false;
            for (auto& sn : sents) {
                if (sn.hint <= 0) continue;
                if (sn.hint == (int)units.size()) namedCount = true;
                if (sn.hint == 1) namedFirst = true;
                if (sn.hint == 2) namedSecond = true;
            }
            if (namedFirst && !namedCount && namedSecond) shift = 1;
        }
    }
    // unit token and trigram sets once (through the same normalization the
    // sentence side uses, so a PDF's broken words meet their whole selves)
    std::vector<std::set<std::string>> unitTok(units.size()), unitTri(units.size());
    for (size_t u = 0; u < units.size(); u++) {
        AiContentTokens(units[u], unitTok[u]);
        AiTriGrams(units[u], unitTri[u]);
    }
    // recall-first floors. The reader's hard requirement is that citations
    // EXIST: the answer was written against this very evidence, so every
    // sentence sharing a content word with a unit takes the best unit's
    // chip - the floor only keeps out sentences with no textual relation at
    // all (pure model knowledge, pleasantries). The net catches the answer
    // whose every sentence scores below the floor but whose best sentence
    // still ties to a unit weakly: one chip beats none for the reader.
    static const double AI_CHIP_FLOOR = 0.10;
    static const double AI_NET_FLOOR = 0.04;
    // phase A: best unit per sentence
    std::vector<int> bestUnit(sents.size(), -1);
    std::vector<double> bestSc(sents.size(), 0);
    for (size_t k = 0; k < sents.size(); k++) {
        std::set<std::string> sentTok, sentTri;
        AiContentTokens(stripped[k], sentTok);
        AiTriGrams(stripped[k], sentTri);
        if (sentTok.size() < 3) continue;
        int hinted = sents[k].hint > 0 ? sents[k].hint - 1 + shift : -1;
        for (size_t u = 0; u < unitTok.size(); u++) {
            size_t sh = 0;
            for (auto& tk : sentTok)
                if (unitTok[u].count(tk)) sh++;
            if (sh == 0) continue;             // no content word shared: the
                                               // trigram layer cannot rescue
                                               // it from pure function words
            double tok = (double)sh / (double)sentTok.size();
            size_t tg = 0;
            for (auto& g : sentTri)
                if (unitTri[u].count(g)) tg++;
            double tsc = sentTri.empty() ? 0 : (double)tg / (double)sentTri.size();
            double sc = tok > tsc ? tok : tsc;
            if (hinted == (int)u) sc += 0.15;
            if (sc > bestSc[k]) { bestSc[k] = sc; bestUnit[k] = (int)u; }
        }
    }
    // phase B: the net - one chip when every sentence fell below the floor
    int netK = -1;
    bool anyChip = false;
    for (size_t k = 0; k < sents.size() && !anyChip; k++)
        if (bestUnit[k] >= 0 && bestSc[k] >= AI_CHIP_FLOOR) anyChip = true;
    if (!anyChip) {
        double nbSc = 0;
        for (size_t k = 0; k < sents.size(); k++)
            if (bestSc[k] > nbSc) { nbSc = bestSc[k]; netK = (int)k; }
        if (netK >= 0 && nbSc < AI_NET_FLOOR) netK = -1;
    }
    // phase C: rebuild losslessly, chips at the terminators
    std::string out2;
    size_t prevEnd = 0;
    for (size_t k = 0; k < sents.size(); k++) {
        out2 += body.substr(prevEnd, sents[k].start - prevEnd);
        prevEnd = sents[k].start + sents[k].text.size();
        const std::string& st = stripped[k];
        bool chip = bestUnit[k] >= 0 &&
                    (bestSc[k] >= AI_CHIP_FLOOR || (int)k == netK);
        if (chip) {
            std::string chunk = st;
            size_t t = chunk.find_last_of(".!?");
            size_t pos = (t == std::string::npos) ? chunk.size() : t + 1;
            while (pos < chunk.size() &&
                   (chunk[pos] == '*' || chunk[pos] == '_' || chunk[pos] == '"' ||
                    chunk[pos] == '\'' || chunk[pos] == ')' || chunk[pos] == ']')) pos++;
            // the chip's id is the answer-scoped mint, not the flat unit
            // number: a second answer in the same conversation mints its own
            // SOURCE_1 and the page's flat map keeps the oldest owner - the
            // wrong chunk's quote rides the newer answer's chip. The mint is
            // process-wide monotone and can never collide; the display number
            // stays the per-message ordinal the page's numberer assigns.
            std::string cid = AiNextSourceId();
            chunk.insert(pos, " [" + cid + "]");
            out2 += chunk;
            inserted.push_back(bestUnit[k] + 1);
            if (chipIds) chipIds->push_back(cid);
        } else {
            out2 += st;
        }
    }
    out2 += body.substr(prevEnd);
    return out2;
}
