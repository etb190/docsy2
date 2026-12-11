// e2e_chip_ids.cpp - the whole id chain in one test, the exact path a chip
// rides in the app: the injector mints [S<n>] ids and emits them in the text,
// the finalize builds the sources array with the SAME ids in the SAME order,
// the DONE event serializes them into a JSON blob, the handler parses them
// back into a transcript, and the click handler searches the transcript.
//
// What it pins down (the dead-chip class): every chip in the text must find
// EXACTLY one source with the identical id string (the search's exact road),
// no source may go unclaimed, and no two sources may share an id. It also
// emits the answers+sources as a JSON file for the PAGE-side harness
// (chip_lifecycle_test.js T9): the page must render every one of them live.
#include <cstdio>
#include <string>
#include <vector>
#include <set>
#include <map>
#include <regex>
#include <fstream>
#include <cstdlib>
#include <sstream>
#include <algorithm>

// the app's mint lives in ai_index.inl; standalone copy for this battery
// (the app's include order already declares it before ai_inject.inc rides in)
#include <atomic>
static std::string AiNextSourceId() {
    static std::atomic<long> g_seq{0};
    long n = ++g_seq;
    return "S" + std::to_string(n);
}
#include "../src/ai_inject.inc"

// ---- the click-path search, the same law ai_ui3.inl's cite handler walks ----
// exact match FIRST, numeric parse only as the legacy fallback
struct TestSource { std::string id; std::string quote; int page; };
static TestSource* FindByChipId(std::vector<TestSource>& srcs, const std::string& chipId) {
    for (auto& s : srcs) if (s.id == chipId) return &s;      // exact road
    // legacy fallback: numeric parse (restored transcripts' flat ids)
    std::string low; for (char c : chipId) low += (char)tolower((unsigned char)c);
    size_t p = low.find("source");
    int n = -1;
    if (p != std::string::npos) {
        size_t d = low.find_first_of("0123456789", p);
        if (d != std::string::npos) n = atoi(low.c_str() + d);
    }
    if (n < 0) {
        size_t d0 = low.find_first_of("0123456789");
        if (d0 != std::string::npos) n = atoi(low.c_str() + d0);
    }
    if (n < 0) return nullptr;
    for (auto& s : srcs) {
        std::string low2; for (char c : s.id) low2 += (char)tolower((unsigned char)c);
        size_t p2 = low2.find("source");
        int n2 = -1;
        if (p2 != std::string::npos) {
            size_t d2 = low2.find_first_of("0123456789", p2);
            if (d2 != std::string::npos) n2 = atoi(low2.c_str() + d2);
        }
        if (n2 < 0) {
            size_t d02 = low2.find_first_of("0123456789");
            if (d02 != std::string::npos) n2 = atoi(low2.c_str() + d02);
        }
        if (n2 == n) return &s;
    }
    return nullptr;
}

// ---- the blob round-trip, the shape AIEV_DONE carries ----
// (string escape only - the ids and quotes here carry no quotes/backslashes)
static std::string JStr(const std::string& s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o + "\"";
}

static int failures = 0;
static void CHECK(const char* name, bool ok) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) failures++;
}

struct CaseOut { std::string text; std::vector<TestSource> srcs; };

static CaseOut RunOne(const std::string& label, const std::string& body,
                      const std::vector<std::string>& units) {
    std::vector<int> ins;
    std::vector<std::string> chipIds;
    std::string text = AiInjectCitations(body, units, ins, &chipIds);
    // the finalize contract: source k gets chipIds[k], in chip order
    std::vector<TestSource> srcs;
    for (size_t k = 0; k < ins.size(); k++) {
        TestSource ts;
        ts.id = k < chipIds.size() ? chipIds[k] : "S_MISSING";
        ts.quote = "quote for unit " + std::to_string(ins[k]) + " of " + label;
        ts.page = 10 + (int)k;
        srcs.push_back(ts);
    }
    return { text, srcs };
}

// parse [S<n>] chips out of the text the way the page's CIT_RX does
static std::vector<std::string> ChipsInText(const std::string& text) {
    std::vector<std::string> out;
    static std::regex rx("\\[S(\\d{1,9})\\]", std::regex_constants::icase);
    for (auto it = std::sregex_iterator(text.begin(), text.end(), rx);
         it != std::sregex_iterator(); ++it)
        out.push_back("S" + (*it)[1].str());
    return out;
}

int main() {
    const std::vector<std::string> BOOK = {
        "The trial lasted twelve weeks and enrolled two hundred participants across four sites.",
        "The double-blind arm ran eight weeks with weekly cognitive assessments.",
        "Cognitive gains held at the six-month follow-up in the treatment group.",
        "Side effects stayed mild: headache in nine percent, nausea in four.",
        "Fluid reasoning declines with age while vocabulary stays stable.",
        "The study was preregistered and the analysis plan published in advance.",
    };
    std::vector<CaseOut> cases;

    // case 1: a multi-paragraph answer, several chips
    cases.push_back(RunOne("multi", 
        "The trial ran twelve weeks and enrolled two hundred participants. "
        "The double-blind arm added weekly cognitive assessments for eight weeks. "
        "At follow-up the gains held. Headache appeared in nine percent of cases.",
        BOOK));
    // case 2: two answers in a row (the collision class) - second run mints
    // fresh ids even though it cites the same units
    cases.push_back(RunOne("second",
        "Vocabulary stays stable while fluid reasoning declines with age. "
        "The analysis plan was published in advance.",
        BOOK));
    // case 3: nothing matches (no chips) - the sources array must be empty
    cases.push_back(RunOne("nomatch",
        "Entirely unrelated prose about weather and knitting.",
        BOOK));
    // case 4: empty body
    cases.push_back(RunOne("empty", "", BOOK));

    // T-A: every chip in every text resolves to exactly one source, by id
    int chipTotal = 0;
    for (size_t c = 0; c < cases.size(); c++) {
        auto chips = ChipsInText(cases[c].text);
        chipTotal += (int)chips.size();
        bool allFound = true;
        for (auto& ch : chips) {
            TestSource* hit = FindByChipId(cases[c].srcs, ch);
            if (!hit || hit->id != ch) { allFound = false; break; }
        }
        std::string nm = "T-A case " + std::to_string(c) + ": every chip resolves by exact id";
        CHECK(nm.c_str(), allFound);
    }
    CHECK("T-A the run produced chips to test", chipTotal >= 6);

    // T-B: no two sources across ALL cases share an id (the collision class)
    std::set<std::string> seen; bool unique = true;
    for (auto& c : cases) for (auto& s : c.srcs) {
        if (seen.count(s.id)) unique = false;
        seen.insert(s.id);
    }
    CHECK("T-B no two sources share an id across answers", unique);

    // T-C: no source goes unclaimed (every source backs a chip in its text)
    bool allClaimed = true;
    for (size_t c = 0; c < cases.size(); c++) {
        auto chips = ChipsInText(cases[c].text);
        std::set<std::string> chipSet(chips.begin(), chips.end());
        for (auto& s : cases[c].srcs)
            if (!chipSet.count(s.id)) { allClaimed = false; }
    }
    CHECK("T-C every source backs a chip in its answer", allClaimed);

    // T-D: the blob round-trip: serialize e->b, parse it back, the click
    // search on the PARSED transcript still resolves every chip
    {
        std::string blob = "[";
        for (size_t c = 0; c < cases.size(); c++) {
            for (size_t i = 0; i < cases[c].srcs.size(); i++) {
                if (c || i) blob += ",";
                blob += "{\"id\":" + JStr(cases[c].srcs[i].id) +
                        ",\"page\":" + std::to_string(cases[c].srcs[i].page) +
                        ",\"quote\":" + JStr(cases[c].srcs[i].quote) + "}";
            }
        }
        blob += "]";
        // parse back (minimal object walk)
        std::vector<TestSource> parsed;
        {
            std::regex obj("\\{\\s*\"id\"\\s*:\\s*\"([^\"]*)\"\\s*,\\s*\"page\"\\s*:\\s*(\\d+)\\s*,\\s*\"quote\"\\s*:\\s*\"([^\"]*)\"");
            for (auto it = std::sregex_iterator(blob.begin(), blob.end(), obj);
                 it != std::sregex_iterator(); ++it)
                parsed.push_back({ (*it)[1].str(), (*it)[3].str(), atoi((*it)[2].str().c_str()) });
        }
        CHECK("T-D blob parses to the same count", parsed.size() == seen.size());
        bool roundTrip = true;
        for (auto& c : cases) {
            for (auto& ch : ChipsInText(c.text)) {
                TestSource* hit = FindByChipId(parsed, ch);
                if (!hit) { roundTrip = false; break; }
            }
        }
        CHECK("T-D click search over the parsed transcript resolves every chip", roundTrip);
        // write the JSON for the page-side harness (T9 in chip_lifecycle_test.js)
        {
            std::ofstream f("/tmp/render/e2e_cases.json");
            f << "{\"cases\":[";
            for (size_t c = 0; c < cases.size(); c++) {
                if (c) f << ",";
                f << "{\"text\":" << JStr(cases[c].text) << ",\"sources\":[";
                for (size_t i = 0; i < cases[c].srcs.size(); i++) {
                    if (i) f << ",";
                    f << "{\"id\":" << JStr(cases[c].srcs[i].id)
                      << ",\"page\":" << std::to_string(cases[c].srcs[i].page)
                      << ",\"pageIndex\":" << std::to_string(cases[c].srcs[i].page - 1)
                      << ",\"quote\":" << JStr(cases[c].srcs[i].quote)
                      << ",\"verified\":true,\"location\":2}";
                }
                f << "]}";
            }
            f << "]}";
        }
    }

    printf(failures ? "\n%d FAILURES\n" : "\nALL OK\n", failures);
    return failures ? 1 : 0;
}
