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
// content tokens: lowercased alnum runs (UTF-8 bytes ride along), the
// function words dropped - overlap is measured on what carries meaning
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
    std::string w;
    auto flush = [&]() {
        if (w.size() >= 2) {
            std::string lw;
            lw.reserve(w.size());
            for (char c : w) lw += (char)tolower((unsigned char)c);
            bool stop = false;
            for (const char* st : STOP)
                if (lw == st) { stop = true; break; }
            if (!stop) out.insert(std::move(lw));
        }
        w.clear();
    };
    for (char c : s) {
        if (isalnum((unsigned char)c) || (unsigned char)c >= 0x80) w += c;
        else flush();
    }
    flush();
}
struct AiSent { size_t start; std::string text; int hint; };   // hint: 0 none, else the model's raw marker number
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
                                     std::vector<int>& inserted) {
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
    // unit token sets once
    std::vector<std::set<std::string>> unitTok(units.size());
    for (size_t u = 0; u < units.size(); u++) AiContentTokens(units[u], unitTok[u]);
    // score every sentence, insert the chips, rebuild losslessly
    std::string out2;
    size_t prevEnd = 0;
    for (size_t k = 0; k < sents.size(); k++) {
        out2 += body.substr(prevEnd, sents[k].start - prevEnd);
        prevEnd = sents[k].start + sents[k].text.size();
        const std::string& st = stripped[k];
        std::set<std::string> sentTok;
        AiContentTokens(st, sentTok);
        int best = -1;
        double bestScore = 0;
        if (sentTok.size() >= 3) {
            for (size_t u = 0; u < unitTok.size(); u++) {
                size_t sh = 0;
                for (auto& tk : sentTok)
                    if (unitTok[u].count(tk)) sh++;
                if (sh < 2) continue;
                double sc = (double)sh / (double)sentTok.size();
                int hinted = sents[k].hint > 0 ? sents[k].hint - 1 + shift : -1;
                if (hinted == (int)u) sc += 0.15;
                if (sc > bestScore) { bestScore = sc; best = (int)u; }
            }
        }
        if (best >= 0 && bestScore >= 0.30) {
            std::string chunk = st;
            size_t t = chunk.find_last_of(".!?");
            size_t pos = (t == std::string::npos) ? chunk.size() : t + 1;
            while (pos < chunk.size() &&
                   (chunk[pos] == '*' || chunk[pos] == '_' || chunk[pos] == '"' ||
                    chunk[pos] == '\'' || chunk[pos] == ')' || chunk[pos] == ']')) pos++;
            chunk.insert(pos, " [SOURCE_" + std::to_string(best + 1) + "]");
            out2 += chunk;
            inserted.push_back(best + 1);
        } else {
            out2 += st;
        }
    }
    out2 += body.substr(prevEnd);
    return out2;
}
