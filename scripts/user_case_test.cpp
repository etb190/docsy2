// user_case_test.cpp - run the USER'S ACTUAL screenshot case through the
// REAL matcher: their answer text (OCR'd from the screenshot), units that
// carry the same quoted book passages. If the matcher chips this, the
// matcher is exonerated for this case and the fault is elsewhere (delivery,
// or the evidence list was empty). If it does NOT chip, we found the bug.
#include <cstdio>
#include <string>
#include <vector>
#include <set>
#include <atomic>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <regex>
struct AiSource { std::string id, quote; int page=0, pageIndex=-1; bool verified=false; int location=0; };
static std::string AiNextSourceId() { static std::atomic<long> g{0}; return "S"+std::to_string(++g); }
static void AiWordize(const std::string& text, std::vector<std::string>& words) {
    words.clear(); std::string cur;
    auto flush=[&](){ if(!cur.empty()){ words.push_back(cur); cur.clear(); } };
    for (size_t i=0;i<text.size();i++){
        unsigned char c=(unsigned char)text[i];
        if (c==' '||c=='\t'||c=='\n'||c=='\r'||c==','||c=='.'||c=='!'||c=='?'||c==';'||c==':'||
            c=='('||c==')'||c=='['||c==']'||c=='{'||c=='}'||c=='"') { flush(); continue; }
        cur += (char)tolower(c);
    }
    flush();
}
#include "../src/ai_inject.inc"
#include "../src/ai_cite.inc"

static int failures = 0;
static void CHECK(const char* n, bool ok) {
    printf("%s %s\n", ok?"PASS":"FAIL", n);
    if (!ok) failures++;
}

int main() {
    std::ifstream f("/home/z/my-project/scripts/user_case.txt");
    std::stringstream ss; ss << f.rdbuf();
    std::string answer = ss.str();
    std::vector<std::string> units = {
        "women are very imperfect creatures and of little or no dignity compared with men",
        "and incapable of any virtuous action of their own accord",
        "nature always aims and plans to make the more perfect things and would produce an unbroken succession of men if it could",
        "when a woman is born, it is a defect or error of nature and one contrary to her wishes",
        "people born blind, lame, or with some other failing; many fruits on trees that never ripen",
    };
    printf("answer %zu chars, %zu units\n", answer.size(), units.size());

    // 1) the matcher on the user's case
    std::vector<int> ins; std::vector<std::string> chipIds;
    std::string text = AiInjectCitations(answer, units, ins, &chipIds);
    printf("matcher: %zu chips\n", ins.size());
    CHECK("T1 the matcher chips the user's actual answer", ins.size() >= 4);

    // 2) the specialist-pass path on the same case: mappings the model would
    // realistically return (spans copied from the answer, including curly
    // quotes), verified by AiApplyCiteMaps
    std::vector<AiSource> usrc;
    for (size_t u = 0; u < units.size(); u++) { AiSource x; x.id="u"+std::to_string(u+1); x.quote=units[u]; x.page=(int)u+1; usrc.push_back(x); }
    std::vector<AiCiteMap> maps = {
        { "very imperfect creatures and of little or no dignity", 1 },
        { "incapable of any virtuous action of their own accord", 2 },
        { "always aims and plans to make the more perfect things", 3 },
        { "when a woman is born, it is a defect or error of nature", 4 },
        { "born blind, lame, or with some other failing", 5 },
    };
    AiCiteResult cr = AiApplyCiteMaps<AiSource>(answer, units, maps, usrc);
    printf("specialist: ok=%d chips=%zu\n", cr.ok?1:0, cr.ok?cr.srcs.size():0);
    CHECK("T2 the specialist pass chips the user's actual answer", cr.ok && cr.srcs.size() >= 4);

    // 3) a hostile mapping set: quotes NOT in the answer - must produce nothing
    std::vector<AiCiteMap> bad = { { "words that appear nowhere in the answer", 1 } };
    AiCiteResult cr2 = AiApplyCiteMaps<AiSource>(answer, units, bad, usrc);
    CHECK("T3 hostile mappings rejected", !cr2.ok);

    printf(failures ? "\n%d FAILURES\n" : "\nALL OK\n", failures);
    return failures ? 1 : 0;
}
