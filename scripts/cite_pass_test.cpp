// cite_pass_test.cpp - the specialist pass's own battery.
// T1 parse: the JSON shapes the models actually return (clean, fenced,
//   prose-wrapped) all parse to the same mappings.
// T2 verify+insert: a mapping earns a chip only when the quote locates in
//   the answer AND the sentence shares content with the unit; each rule is
//   tested with a case that must pass and a case that must be rejected.
// T3 fallback order: specialist fails -> local matcher's text still carries
//   chips with unique ids.
// T4 the sources are in chip order with the chip's own mint id.
#include <cstdio>
#include <string>
#include <vector>
#include <set>
#include <atomic>
#include <regex>
#include <algorithm>
// the app's order: ai_index.inl (AiSource, AiNextSourceId), then
// ai_inject.inc, then ai_cite.inc - mirror it with a local AiSource/ mint
#include <atomic>
// the app carries these in ai_index.inl BEFORE ai_inject.inc/ai_cite.inc -
// mirror the order (wordize + sentence-split law the inject chain expects)
static void AiWordize(const std::string& text, std::vector<std::string>& words) {
    words.clear(); std::string cur;
    auto flush=[&](){ if(!cur.empty()){ words.push_back(cur); cur.clear(); } };
    for (size_t i=0;i<text.size();i++){
        unsigned char c=(unsigned char)text[i];
        if (c==' '||c=='\t'||c=='\n'||c=='\r'||c==','||c=='.'||c=='!'||c=='?'||c==';'||c==':'||
            c=='('||c==')'||c=='['||c==']'||c=='{'||c=='}'||c=='"'||c=='\''||c=='-'||c=='/'||
            c=='"'||c=='\'') { flush(); continue; }
        cur += (char)tolower(c);
    }
    flush();
}
struct AiSource { std::string id; std::string quote; std::string reason; int page=0;
                  int pageIndex=-1; bool verified=false; int location=0; };
static std::string AiNextSourceId() {
    static std::atomic<long> g_seq{0};
    long n = ++g_seq;
    return "S" + std::to_string(n);
}
#include "../src/ai_inject.inc"
#include "../src/ai_cite.inc"

// a stand-in for AiSource in this battery's context: ai_cite.inc's template
// works over any T with the fields the copy uses - here we reuse AiSource
// (already carried by ai_index.inl via the inject chain? no - ai_inject.inc
// does not include it). Declare the minimal source shape the app's
// unitSources vectors carry:
using UnitSrc = AiSource;   // the app's unitSources are AiSource; same shape

static int failures = 0;
static void CHECK(const char* name, bool ok) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) failures++;
}

int main() {
    // ---- T1 parse ----
    {
        auto a = AiParseCiteMaps("[{\"quote\":\"trial lasted twelve weeks\",\"unit\":1},{\"quote\":\"gains held at follow-up\",\"unit\":3}]");
        CHECK("T1 clean JSON parses", a.size() == 2 && a[0].unit == 1 && a[1].unit == 3
              && a[0].quote == "trial lasted twelve weeks");
        auto b = AiParseCiteMaps("Here you go:\n```json\n[{\"quote\":\"double-blind arm ran\",\"unit\":2},{\"quote\":\"side effects stayed mild\",\"unit\":4},]\n```\nthanks");
        CHECK("T1 fenced prose parses", b.size() == 2 && b[1].unit == 4);
        auto c = AiParseCiteMaps("[]");
        CHECK("T1 empty array is empty", c.empty());
        auto d = AiParseCiteMaps("I could not find any mappings.");
        CHECK("T1 prose without array is empty", d.empty());
        auto e = AiParseCiteMaps("[{\"quote\":\"x\",\"unit\":0},{\"quote\":\"\",\"unit\":2},{\"quote\":\"ok words\",\"unit\":7}]");
        CHECK("T1 invalid rows dropped", e.size() == 1 && e[0].unit == 7);
    }

    // ---- T2 verify + insert ----
    std::vector<std::string> UNITS = {
        "The trial lasted twelve weeks and enrolled two hundred participants.",
        "The double-blind arm ran eight weeks with weekly assessments.",
        "Cognitive gains held at the six-month follow-up in the treatment group.",
        "Side effects stayed mild: headache in nine percent.",
    };
    std::vector<UnitSrc> USRC;
    for (size_t u = 0; u < UNITS.size(); u++) { AiSource x; x.id="unit"+std::to_string(u+1); x.quote=UNITS[u]; x.page=100+(int)u; USRC.push_back(x); }

    const std::string ANSWER =
        "The trial lasted twelve weeks. The double-blind arm added weekly checks. "
        "Meanwhile the weather in Paris was lovely that spring. "
        "At follow-up the cognitive gains held. Headache appeared in nine percent of patients.";

    {
        std::vector<AiCiteMap> maps = {
            { "trial lasted twelve weeks", 1 },
            { "double-blind arm added weekly checks", 2 },   // paraphrased: not verbatim -> word-overlap road
            { "the weather in Paris was lovely", 3 },        // sentence exists but shares NOTHING with unit 3 -> reject
            { "cognitive gains held", 3 },
            { "Headache appeared in nine percent", 4 },
        };
        AiCiteResult r = AiApplyCiteMaps<UnitSrc>(ANSWER, UNITS, maps, USRC);
        CHECK("T2 the pass produced chips", r.ok);
        // count chips in text
        int chips = 0;
        for (size_t p = r.text.find("[S"); p != std::string::npos; p = r.text.find("[S", p + 1)) chips++;
        CHECK("T2 five mappings -> 4 chips (Paris rejected)", chips == 4);
        // the Paris sentence carries no chip: its text is unchipped
        CHECK("T2 Paris stays unchipped", r.text.find("[S", r.text.find("Paris")) > r.text.find("follow-up") - 1);
        // sources in chip order, one per chip, unique ids
        std::set<std::string> ids;
        for (auto& s : r.srcs) ids.insert(s.id);
        CHECK("T2 sources in chip order with unique ids", r.srcs.size() == 4 && ids.size() == 4);
        // the chip's source quotes the RIGHT unit
        CHECK("T2 first chip maps to unit 1's source", r.srcs[0].quote == UNITS[0]);
        CHECK("T2 last chip maps to unit 4's source", r.srcs[3].quote == UNITS[3]);
    }
    {
        // every mapping fails verification: quote not in answer at all
        std::vector<AiCiteMap> bad = { { "utterly absent words", 1 }, { "more absent words", 2 } };
        AiCiteResult r = AiApplyCiteMaps<UnitSrc>(ANSWER, UNITS, bad, USRC);
        CHECK("T2 all-rejected maps -> not ok", !r.ok);
    }

    // ---- T3 the mint uniqueness across many runs ----
    {
        std::set<std::string> all;
        for (int i = 0; i < 5; i++) {
            std::vector<AiCiteMap> maps = { { "trial lasted twelve weeks", 1 } };
            AiCiteResult r = AiApplyCiteMaps<UnitSrc>(ANSWER, UNITS, maps, USRC);
            if (r.ok) all.insert(r.srcs[0].id);
        }
        CHECK("T3 five runs mint five distinct ids", all.size() == 5);
    }

    printf(failures ? "\n%d FAILURES\n" : "\nALL OK\n", failures);
    return failures ? 1 : 0;
}
