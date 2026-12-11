// wordrun_test.cpp - the stutter guard's standalone verification (no
// Windows, no extraction engine: the collapse lives in txt_types.h and is
// pure). Build: g++ -std=c++17 -o wordrun_test scripts/wordrun_test.cpp
#include "../src/txt_types.h"
#include <cstdio>
#include <string>
#include <vector>

static int g_fail = 0;
static void CHECK(const char* what, bool ok) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) g_fail++;
}

struct W {
    std::wstring text;
    int flag = 0;
    bool operator==(const W& o) const { return text == o.text && flag == o.flag; }
};

static std::vector<std::wstring> words(const std::vector<W>& ws) {
    std::vector<std::wstring> r;
    for (auto& w : ws) r.push_back(w.text);
    return r;
}
static bool eq(const std::vector<std::wstring>& a,
               const std::vector<std::wstring>& b) { return a == b; }

int main() {
    // the field report's shape: runs of two through eight collapse to one
    {
        std::vector<W> in = {
            {L"very"}, {L"very"}, {L"very"}, {L"very"}, {L"imperfect"},
            {L"imperfect"}, {L"imperfect"}, {L"imperfect"},
            {L"creatures,"}, {L"creatures,"}, {L"creatures,"},
            {L"creatures,"}, {L"creatures,"}, {L"creatures,"},
            {L"creatures,"}, {L"and"}, {L"incapable"} };
        std::vector<W> out = in;
        AiCollapseWordRuns(out);
        CHECK("T1 the field report's runs collapse to one",
              eq(words(out), {L"very", L"imperfect", L"creatures,",
                              L"and", L"incapable"}));
    }
    // prose without doubles passes through untouched, order and flags kept
    {
        std::vector<W> in = {
            {L"The", 1}, {L"covenant"}, {L"code"}, {L"resembles"},
            {L"ancient"}, {L"Near"}, {L"Eastern"}, {L"treaties."} };
        std::vector<W> out = in;
        AiCollapseWordRuns(out);
        CHECK("T2 clean prose is untouched", out == in);
    }
    // case folding: "Very very" is still a run; the kept copy keeps its
    // original text (and a flag on the run's head survives the drops)
    {
        std::vector<W> in = { {L"Very", 7}, {L"very"}, {L"imperfect"} };
        std::vector<W> out = in;
        AiCollapseWordRuns(out);
        CHECK("T3 case-folded pair collapses, head kept with its flag",
              out.size() == 2 && out[0].text == L"Very" && out[0].flag == 7 &&
              out[1].text == L"imperfect");
    }
    // punctuation does not hide a run: "holy, holy. holy" is a stutter to
    // the evidence stream (the quote-fidelity cost is accepted and written
    // down at the guard)
    {
        std::vector<W> in = { {L"holy,"}, {L"holy"}, {L"holy."}, {L"lord"} };
        std::vector<W> out = in;
        AiCollapseWordRuns(out);
        CHECK("T4 punctuation-veiled runs collapse",
              eq(words(out), {L"holy,", L"lord"}));
    }
    // a pair of different words never collapses; an empty/punct-only word
    // never matches anything
    {
        std::vector<W> in = {
            {L"had"}, {L"had"}, {L"no"}, {L"---"}, {L"---"}, {L"words"} };
        std::vector<W> out = in;
        AiCollapseWordRuns(out);
        CHECK("T5 only true letter-runs collapse",
              eq(words(out), {L"had", L"no", L"---", L"---", L"words"}));
    }
    printf(g_fail ? "\nFAILURES: %d\n" : "\nALL OK\n", g_fail);
    return g_fail ? 1 : 0;
}
