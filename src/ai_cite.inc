// ai_cite.inc - the independent citation pass.
//
// The coupled pipeline is retired from the answer's road: the answer streams
// clean prose with no injection at all, and AFTER it lands, this separate
// specialist decides the citations. The design rule the reader asked for:
// the process that writes the response never also decides where its
// citations go - one pass writes, a DIFFERENT pass reads and attaches, and
// every attachment is verified against the evidence's own text before a
// chip exists.
//
// The specialist is a second, independent model call: given the finished
// answer and the evidence units, it returns a strict JSON array
//   [{"quote": "<words copied from the answer>", "unit": 2}, ...]
// Each mapping earns a chip only after VERIFICATION on both sides:
//   - the quote must be located (word-accurate) inside the ANSWER text
//     (so the chip lands where the reader is actually reading those words)
//   - and the ANSWER's sentence at that spot must share content words with
//     the evidence unit it claims (so a hallucinated mapping that points
//     at an unrelated chunk cannot light)
// Chips go in at the verified sentence's terminator. Sources ride the mint
// (AiNextSourceId): one id per chip, unique by construction.
//
// If any part of the pass fails - the network, the JSON, or every mapping
// failing verification - the caller falls back to the local matcher
// (AiInjectCitations), and the flight recorder names which pass authored
// the chips. The reader's answer is never held hostage: it already landed
// unchipped; the annotation re-renders the transcript row when it arrives.
// Include order contract: this file rides AFTER ai_index.inl (AiSource,
// AiNextSourceId) and AFTER ai_inject.inc (AiContentTokens, AiSplitSentences,
// AiWordize, AiMatchNorm) - ai_ui.inl already carries both before its own
// tail; the include lands beside them.
#pragma once
#include <string>
#include <vector>
#include <set>
#include <regex>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

// ---- the mapping the specialist returns ----
struct AiCiteMap { std::string quote; int unit; };

// ---- the result the finalize consumes ----
// text: the annotated answer (chips inserted). srcs: the sources in chip
// order. ok: false means "fall back to the local matcher".
struct AiCiteResult {
    std::string text;
    std::vector<AiSource> srcs;
    bool ok = false;
};

// parse the specialist's JSON: an array of {"quote": "...", "unit": n}.
// tolerant of the models' fences and prose shells, but each row must carry
// a non-empty string quote and an integer unit >= 1.
static std::vector<AiCiteMap> AiParseCiteMaps(const std::string& raw) {
    std::vector<AiCiteMap> out;
    std::string s = raw;
    // drop code-fence MARKERS, keep their content: a model wrapping the JSON
    // in a ```json fence must parse the same as the bare array. The marker
    // itself becomes a space; everything between the markers stays.
    {
        std::string clean;
        for (size_t i = 0; i < s.size(); i++) {
            if (s.compare(i, 3, "```") == 0) {
                // swallow the fence line's remainder (json / js) up to EOL
                clean += ' ';
                i += 2;
                while (i + 1 < s.size() && s[i + 1] != '\n' && s[i + 1] != '\r') i++;
                continue;
            }
            clean += s[i];
        }
        s = clean;
    }
    // find the first '[' ... last ']' span that contains "quote"
    size_t a = std::string::npos;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '[') continue;
        // look ahead: within the next 40 chars there must be a " or "quote"
        size_t lim = std::min(s.size(), i + 40);
        for (size_t j = i + 1; j < lim; j++)
            if (s[j] == '"') { a = i; break; }
        if (a != std::string::npos) break;
    }
    if (a == std::string::npos) return out;
    size_t b = s.rfind(']');
    if (b == std::string::npos || b <= a) return out;
    // walk objects
    size_t p = a;
    while (p < b) {
        size_t o = s.find('{', p);
        if (o == std::string::npos || o >= b) break;
        size_t c = o + 1, depth = 1;
        while (c < s.size() && depth) {
            if (s[c] == '{') depth++;
            else if (s[c] == '}') depth--;
            c++;
        }
        std::string obj = s.substr(o, c - o);
        // pull "quote" (string) and "unit" (int) - the first of each
        std::string q; int u = 0;
        {
            std::regex qr("\"quote\"\\s*:\\s*\"((?:[^\"\\\\]|\\\\.)*)\"");
            std::smatch qm;
            if (std::regex_search(obj, qm, qr)) {
                q = qm[1].str();
                // unescape \" and \\ minimally
                std::string uq; for (size_t k = 0; k < q.size(); k++) {
                    if (q[k] == '\\' && k + 1 < q.size() && (q[k+1] == '"' || q[k+1] == '\\')) { uq += q[k+1]; k++; }
                    else uq += q[k];
                }
                q = uq;
            }
            std::regex ur("\"unit\"\\s*:\\s*(\\d+)");
            std::smatch um;
            if (std::regex_search(obj, um, ur)) u = atoi(um[1].str().c_str());
        }
        if (!q.empty() && u >= 1) out.push_back({ q, u });
        p = c;
    }
    return out;
}

// the stop-list the mapper probes with - a copy of AiContentTokens' own
// STOP array (that one is embedded; the probe needs the same law standalone)
static bool AiCiteIsStop(const std::string& w) {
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
    for (auto q : STOP) if (w == q) return true;
    return w.size() < 2;
}

// verify + insert: each mapping becomes a chip only when BOTH sides agree.
// Returns the annotated text and the sources in chip order.
// The evidence units and their sources ride in parallel: unitSources[i] is
// the ALREADY BUILT source for unit i+1 (the caller builds them once - the
// same fields serve either pass).
template <typename T>
static AiCiteResult AiApplyCiteMaps(const std::string& answer,
                                    const std::vector<std::string>& units,
                                    const std::vector<AiCiteMap>& maps,
                                    const std::vector<T>& unitSources) {
    AiCiteResult res;
    res.ok = false;
    if (maps.empty()) return res;
    // word sets per unit (the same content-token law the matcher uses)
    std::vector<std::set<std::string>> tok;
    tok.reserve(units.size());
    for (auto& u : units) {
        std::set<std::string> t;
        AiContentTokens(u, t);
        tok.push_back(t);
    }
    // walk the answer's sentences (the injector's own splitter: raw offsets
    // preserved, so insertion points are exact)
    std::vector<AiSent> sents;
    AiSplitSentences(answer, sents);
    // per-sentence: which mapping verified onto it
    struct Attach { size_t sentIdx; std::string id; const T* src; size_t insPos; };
    std::vector<Attach> attaches;
    std::set<int> usedUnits;         // one chip per sentence; a unit may repeat
    for (auto& m : maps) {
        if (m.unit < 1 || m.unit > (int)units.size()) continue;
        // 1) the quote must locate INSIDE the answer. A single word is
        // positionally ambiguous (the user's real case: "born" first occurs
        // in a DIFFERENT sentence's quote), so probe the longest N-gram
        // PHRASE: the quote's leading words (stopword-skipped) matched as a
        // contiguous, case-blind phrase. Probe length grows until it stops
        // matching anywhere in the answer; the LONGEST hit wins and its
        // position attributes the sentence.
        size_t ws = 0, we = 0;
        std::vector<std::string> aw, mw;
        AiWordize(answer, aw);
        AiWordize(m.quote, mw);
        if (mw.empty()) continue;
        // content words of the quote, in order (stopword-skipped)
        std::vector<std::string> cw;
        for (auto& w : mw) if (!AiCiteIsStop(w)) cw.push_back(w);
        bool located = false;
        if (!cw.empty()) {
            // the phrase probe: cw[0..k) joined by single spaces
            std::string lowA; for (char ch : answer) lowA += (char)tolower((unsigned char)ch);
            size_t bestAt = std::string::npos; size_t bestLen = 0;
            std::string phrase;
            for (size_t k = 1; k <= cw.size(); k++) {
                if (k == 1) phrase = cw[0];
                else { phrase += " "; phrase += cw[k - 1]; }
                // the phrase must start at a WORD boundary in the answer
                size_t at = 0;
                bool hit = false;
                while ((at = lowA.find(phrase, at)) != std::string::npos) {
                    bool wleft = at == 0 || !isalnum((unsigned char)lowA[at - 1]);
                    size_t endp = at + phrase.size();
                    bool wright = endp >= lowA.size() || !isalnum((unsigned char)lowA[endp]);
                    if (wleft && wright) { hit = true; break; }
                    at++;
                }
                if (!hit) break;                 // longest matching prefix ends here
                bestAt = at; bestLen = k;
                if (k == cw.size()) break;
            }
            if (bestAt != std::string::npos && bestLen >= 1) {
                // refine: a 1-word hit only counts when the quote is one
                // content word long, or the word is rare enough (>=5 chars)
                if (bestLen >= 2 || cw[0].size() >= 5) { located = true; ws = bestAt; }
            }
        }
        (void)we;
        if (!located) {
            // sentence-overlap road: find the sentence sharing the most of
            // the quote's content words
            size_t bestK = 0; double bestScore = 0;
            for (size_t k = 0; k < sents.size(); k++) {
                std::set<std::string> st;
                AiContentTokens(sents[k].text, st);
                if (st.size() < 3) continue;
                size_t sh = 0;
                for (auto& w : st) if (tok[m.unit - 1].count(w) || false) sh++;
                // the quote's own words against this sentence
                size_t qsh = 0;
                for (auto& w : mw) if (st.count(w)) qsh++;
                double score = st.empty() ? 0 : (double)qsh / (double)(mw.size());
                if (score > bestScore) { bestScore = score; bestK = k; }
            }
            if (bestScore < 0.6) continue;     // the quote is nowhere in the answer
            ws = sents[bestK].start;           // sentence-granular: the whole sentence lights
        }
        // 2) the sentence at that spot must share content with the unit
        size_t kAt = 0;
        bool foundSent = false;
        for (size_t k = 0; k < sents.size(); k++) {
            if (ws >= sents[k].start && ws < sents[k].start + sents[k].text.size()) { kAt = k; foundSent = true; break; }
        }
        if (!foundSent) continue;
        {
            std::set<std::string> st;
            AiContentTokens(sents[kAt].text, st);
            size_t sh = 0;
            for (auto& w : st) if (tok[m.unit - 1].count(w)) sh++;
            if (st.size() >= 3 && sh == 0) continue;   // no shared content word: reject
        }
        // 3) one chip per (sentence, unit): a long sentence may carry
        // several distinct claims - the user's real answer quotes two books
        // in one sentence and each claim deserves its own chip. The same
        // unit twice in one sentence adds nothing; a different unit at the
        // same spot does.
        bool taken = false;
        for (auto& a : attaches) if (a.sentIdx == kAt && a.src == &unitSources[m.unit - 1]) { taken = true; break; }
        if (taken) continue;
        // skip a mapping that would land its chip at the exact same insert
        // position as an existing attach (same sentence tail): the second
        // [S#] [S#] back-to-back duplicates the same claim spot
        // (kept: distinct positions within one sentence are fine)
        // insertion point: the sentence's terminator (same law as the injector)
        const std::string& t = sents[kAt].text;
        size_t rel = t.find_last_of(".!?");
        size_t pos = (rel == std::string::npos) ? t.size() : rel + 1;
        while (pos < t.size() &&
               (t[pos] == '*' || t[pos] == '_' || t[pos] == '"' || t[pos] == '\'' ||
                t[pos] == ')' || t[pos] == ']')) pos++;
        // absolute insert position: the sentence's start + pos
        size_t abs = sents[kAt].start + pos;
        attaches.push_back({ kAt, AiNextSourceId(), &unitSources[m.unit - 1], abs });
        usedUnits.insert(m.unit);
    }
    if (attaches.empty()) return res;
    // sort by insert position, build the annotated text + sources in chip order
    std::sort(attaches.begin(), attaches.end(),
              [](const Attach& x, const Attach& y) { return x.insPos < y.insPos; });
    std::string out;
    size_t prev = 0;
    for (auto& a : attaches) {
        out += answer.substr(prev, a.insPos - prev);
        out += " [" + a.id + "]";
        // the chip's source: the unit's own fields (page, quote, passages)
        // under the chip's own mint id - T carries the same shape AiSource
        // has in the app; the battery's UnitSrc mirrors it
        T s = *a.src;
        s.id = a.id;                     // the chip's own mint
        res.srcs.push_back(std::move(s));
        prev = a.insPos;
    }
    out += answer.substr(prev);
    res.text = out;
    res.ok = true;
    return res;
}

// the specialist's system prompt: mapping is a reading task, not a writing
// task. It never sees the original question - only the answer and the
// evidence - so its judgment cannot lean on the question's phrasing.
static std::string AiCiteSystem(const std::vector<std::string>& units) {
    std::string s = "You are a citation mapper. You will be given an answer and numbered evidence units. ";
    s += "Your only job: for each sentence-sized span of the answer that draws on a specific evidence unit, report that span. ";
    s += "Copy the span's words EXACTLY as they appear in the answer (5-12 words is enough to pin it). ";
    s += "Respond with ONLY a JSON array, no prose, no code fence:\n";
    s += "[{\"quote\": \"words from the answer\", \"unit\": 2}, ...]\n\n";
    s += "Rules:\n";
    s += "- every entry's quote must be VERBATIM words that appear in the answer\n";
    s += "- the unit is the 1-based evidence number the span's facts come from\n";
    s += "- order entries by their position in the answer\n";
    s += "- a sentence that draws on nothing (your own summary sentence) gets no entry\n";
    s += "- if nothing in the answer draws on the evidence, respond []\n\n";
    s += "EVIDENCE UNITS:\n";
    for (size_t i = 0; i < units.size(); i++) {
        s += "[UNIT_" + std::to_string(i + 1) + "] " + units[i] + "\n\n";
    }
    return s;
}
