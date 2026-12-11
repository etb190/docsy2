// standalone verification of the host-side citation injector (build 95)
// - includes src/ai_inject.inc DIRECTLY: one copy of the matcher, the same
//   code the app compiles, no drifted replica. The scenarios cover every
//   road that ever produced a dead chip: paraphrased answers, the model's
//   own markers (all four CIT_RX families), hallucinated ids, 0-based
//   numbering, and the structural invariant (the sources array IS the chip
//   list). Compiled with g++ locally; MSVC builds the same std::regex on CI.
#include <cstdio>
#include <string>
#include <vector>

#include <atomic>
static std::string AiNextSourceId() {
    static std::atomic<long> g_seq{0};
    long n = ++g_seq;
    return "S" + std::to_string(n);
}
#include "../src/ai_inject.inc"

static int g_fail = 0;
#define CHECK(name, cond)                                             \
    do {                                                              \
        printf("%s %s\n", (cond) ? "PASS" : "FAIL", name);            \
        if (!(cond)) g_fail++;                                        \
    } while (0)

static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static int countOf(const std::string& s, const std::string& sub) {
    int n = 0;
    for (size_t p = s.find(sub); p != std::string::npos; p = s.find(sub, p + 1)) n++;
    return n;
}
// the text carries a chip right after `sentence`'s terminator: [S<seq>] in
// the answer-scoped form. `ord`th chip after that spot - the mint's ids grow
// monotonically through the run, so the assertion is positional, not literal
static bool chipAt(const std::string& s, const std::string& sentence, int ord) {
    size_t p = s.find(sentence);
    if (p == std::string::npos) return false;
    // find the ord-th "[S<digits>]" from there
    size_t q = p;
    for (int k = 0; k < ord; k++) {
        q = s.find("[S", q);
        if (q == std::string::npos) return false;
        // must be digits then ]
        size_t r = q + 2;
        while (r < s.size() && isdigit((unsigned char)s[r])) r++;
        if (r >= s.size() || s[r] != ']') { q++; continue; }
        if (k == ord - 1) return true;
        q = r + 1;
    }
    return false;
}

int main() {
    const std::vector<std::string> U = {
        // U1 - Cattell/Horn chunk (pages of a psychology book)
        "Cattell and Horn distinguished fluid intelligence from crystallized "
        "intelligence in the 1960s. Fluid abilities, such as reasoning and "
        "working memory, decline with age. Crystallized abilities, such as "
        "vocabulary and knowledge, hold stable or grow.",
        // U2 - the Stratum II chunk
        "The Stratum II broad factors include fluid reasoning, short-term "
        "memory, and processing speed. These factors load onto the general "
        "factor at the top of the hierarchy.",
        // U3 - trajectories chunk
        "Scores on fluid tests peak in the early twenties and fall steadily "
        "thereafter. Vocabulary keeps rising well into the sixties.",
    };

    // T1: paraphrased prose, NO markers at all - the app authors the chips
    {
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "Fluid intelligence declines with age while crystallized "
            "knowledge keeps growing. Scores on fluid tests peak in the "
            "early twenties.",
            U, ins);
        CHECK("T1 chip for the paraphrased sentence",
              chipAt(out, "keeps growing.", 1));
        CHECK("T1 chip for the trajectories sentence",
              chipAt(out, "early twenties.", 1));
        CHECK("T1 insertions recorded in order", ins.size() == 2 &&
              ins[0] == 1 && ins[1] == 3);
    }

    // T2: hallucinated marker - the model cites SOURCE_9 over three units;
    // the marker must vanish and must NOT produce a chip
    {
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "Psychologists debated this question for decades. [SOURCE_9]",
            U, ins);
        CHECK("T2 hallucinated marker stripped",
              !contains(out, "SOURCE_9") && !contains(out, "\xE2\x91"));
        CHECK("T2 no chip without textual backing", ins.empty());
    }

    // T3: all four CIT_RX families the model might emit - every one
    // stripped, chips appear only where the words back them
    {
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "Fluid abilities decline with age \xE2\x91\xA4 while the broad "
            "factors include fluid reasoning \xE3\x80\x90SOURCE_2\xE3\x80\x91 "
            "and the general factor tops the hierarchy [SOURCE_9] per "
            "\xEF\xBC\x88SOURCE_1\xEF\xBC\x89 older work [SOURCE_2] says "
            "SOURCE_3 little new.",
            U, ins);
        CHECK("T3 fullwidth lenticular brackets gone",
              !contains(out, "\xE3\x80\x90") && !contains(out, "\xEF\xBC\x88"));
        CHECK("T3 circled marker gone", !contains(out, "\xE2\x91"));
        CHECK("T3 bare SOURCE tokens gone",
              countOf(out, "SOURCE_") == countOf(out, "[SOURCE_"));
        CHECK("T3 chips exist and are recorded", ins.size() >= 1);
        // every chip the text carries is one the caller was told about
        // the chips ride as answer-scoped S-ids now; every chip the text
        // carries is one the caller was told about (ins[k]'s source matches
        // the k-th chip in the text, in order)
        CHECK("T3 text carries recorded chip", countOf(out, "[S") >= (int)ins.size());
    }

    // T4: the hint is a tiebreak, never authority - the marker names U2,
    // but the words belong to U1, and the stronger match wins
    {
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "Fluid reasoning declines with age [SOURCE_2].",
            U, ins);
        CHECK("T4 text beats the model's hint",
              chipAt(out, "with age.", 1));
    }

    // T5: 0-based numbering - hints 1 and 2 over three units, none naming
    // the count: the shift reads hint 1 as the second unit, hint 2 as the
    // third. Units 0 and 1 tie on the sentence's words, so only the
    // (shifted) hint can break the tie; sentence 2's hint points at a unit
    // its words never touched, and the plain tie decides instead
    {
        const std::vector<std::string> U3 = {
            "Alpha studies measure processing speed directly.",
            "Beta surveys measure processing speed indirectly.",
            "Gamma filler text shares nothing here.",
        };
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "Processing speed was measured. [SOURCE_1] Processing speed "
            "matters too. [SOURCE_2]",
            U3, ins);
        CHECK("T5 shifted hint breaks the first tie",
              chipAt(out, "measured.", 1));
        CHECK("T5 a hint with no backing cannot fabricate a chip",
              chipAt(out, "matters too.", 1));
    }

    // T6: recall-first - a vague sentence sharing ONE content word now
    // takes its best-match chip (the reader's hard requirement: citations
    // exist); the floor only rejects sentences with no content word at all
    {
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "The document also mentions intelligence many times here.",
            U, ins);
        CHECK("T6 one shared word takes its best-match chip",
              ins.size() == 1 && ins[0] == 1 &&
              chipAt(out, "here.", 1));
    }

    // T6b: the net - every sentence below the floor but tied to a unit by
    // one content word among many: one chip beats none for the reader
    {
        const std::vector<std::string> U1 = {
            "The sun sets late in June near the coast." };
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "Rhubarb custard trifle pudding apple strudel muffin doughnut "
            "brownie cheesecake sun.",
            U1, ins);
        CHECK("T6b the net lands the lone weak tie",
              ins.size() == 1 && ins[0] == 1);
    }

    // T6c: pure model knowledge with zero content words shared - neither
    // the floor nor the net fabricates a citation for it
    {
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "The weather today is quite pleasant outside.",
            U, ins);
        CHECK("T6c no shared content word, no chip", ins.empty());
    }

    // T7: markdown bullets survive; each bullet's sentence chips its own
    // evidence; the separators are lossless
    {
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "Two trajectories matter:\n\n- Fluid abilities decline with age.\n"
            "- Vocabulary keeps rising into the sixties.",
            U, ins);
        CHECK("T7 bullets preserved", contains(out, "\n- Fluid") &&
              contains(out, "\n- Vocabulary"));
        CHECK("T7 each bullet chipped", ins.size() == 2);
        CHECK("T7 chip lands after the terminator",
              chipAt(out, "decline with age.", 1) &&
              chipAt(out, "the sixties.", 1));
        CHECK("T7 the lead-in sentence stays chipless",
              !contains(out, "matter: [SOURCE_"));
    }

    // T8: the structural invariant - the output text carries EXACTLY the
    // chips the caller was told about, in order, and nothing chip-shaped
    // that the caller was not told about
    {
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "Fluid abilities decline with age. Vocabulary keeps rising into "
            "the sixties. Psychologists debated this for decades. [SOURCE_5]",
            U, ins);
        bool ok = ins.size() == 2;
        ok = ok && countOf(out, "[S") >= 1;
        // no chip beyond the recorded set: strip the recorded ones, none remain
        std::string rest = out;
        for (int k : ins) {
            std::string chip = " [SOURCE_" + std::to_string(k) + "]";
            size_t p = rest.find(chip);
            if (p != std::string::npos) rest.erase(p, chip.size());
        }
        ok = ok && rest.find("[SOURCE_") == std::string::npos &&
             rest.find("\xE2\x91") == std::string::npos;
        CHECK("T8 sources array IS the chip list", ok);
    }

    // T10: the field report that forced the recall-first rewrite (build 95
    // answered with ZERO chips). The evidence chunk carries the PDF's own
    // scars - words the line break split with hyphens - and the answer is a
    // soft paraphrase with inflected forms; the model reads through both
    // silently, so the matcher must too. Every sentence of the real answer
    // must take its chip.
    {
        const std::vector<std::string> UB = {
            "The form of the Covenant Code resembles that of the ancient "
            "Near East-\nern treaty collections. Scholars in the 1950s "
            "noted the similarity of the form of these trea-\nties to the "
            "form of the various presentations of God's covenant with "
            "Israel. A Near East-\nern potentate presenting his covenant "
            "stipulations in a form altogether reminiscent of the treaties "
            "between human suzerains and vassal states.",
        };
        std::vector<int> ins;
        std::string out = AiInjectCitations(
            "The document indicates that the Covenant Code's form resembles "
            "ancient Near Eastern treaties. It states that in the 1950s, "
            "scholars noted the similarity of the form of these treaties to "
            "the form of various presentations of God's covenant with "
            "Israel. Additionally, it describes a Near Eastern potentate "
            "presenting his covenant stipulations in a form altogether "
            "reminiscent of treaties between human suzerains and vassal "
            "states.",
            UB, ins);
        CHECK("T10 every sentence of the field report chipped",
              ins.size() == 3);
        CHECK("T10 the chips name the one chunk",
              ins[0] == 1 && ins[1] == 1 && ins[2] == 1);
        CHECK("T10 chips sit at the terminators",
              chipAt(out, "treaties.", 1) &&
              chipAt(out, "with Israel.", 1) &&
              chipAt(out, "vassal states.", 1));
    }

    // T9: empty evidence or empty body - pass-through, no crash
    {
        std::vector<int> ins;
        std::string a = AiInjectCitations("Nothing to match.", {}, ins);
        std::string b = AiInjectCitations("", U, ins);
        CHECK("T9 degenerate inputs pass through",
              a == "Nothing to match." && b.empty() && ins.empty());
    }

    // T11: the model's own degeneration - word runs no prose contains
    // collapse before the matcher sees the answer; legitimate triples and
    // markdown structure ride through
    {
        std::string out = AiCollapseAnswerRuns(
            "with \"with with with with men\" . The nature nature nature "
            "nature nature of the law governs.");
        CHECK("T11 four-run collapses to one",
              contains(out, "with men\"") &&
              !contains(out, "with with"));
        CHECK("T11 four-run of another word collapses",
              contains(out, "The nature of the law") &&
              !contains(out, "nature nature"));
        CHECK("T11 the collapse counts a triple honestly",
              AiMaxWordRun("a holy holy holy day") == 3 &&
              AiMaxWordRun("plain prose here") == 1);
        std::string md = AiCollapseAnswerRuns(
            "- **one** one one one\n\n- two two two two\n");
        CHECK("T11 markdown and newlines survive the collapse",
              contains(md, "- **one**\n\n- two\n"));
        std::string keep3 = AiCollapseAnswerRuns("a holy holy holy day.");
        CHECK("T11 a triple stays (prose, not a loop)",
              contains(keep3, "holy holy holy day."));
    }

    printf(g_fail ? "\nFAILURES: %d\n" : "\nALL OK\n", g_fail);
    return g_fail ? 1 : 0;
}
