// wordbox_dump.cpp: page-range word dump with boxes - the differential for
// the TtLines banding. Prints one W line per word (post-GroupWords):
//   W <text> <x1> <y1> <x2> <y2> <wordId>
// Same conventions as pdf_text_dump: pdftext::Session on the file.
//   g++ -std=c++20 -O1 -I src -I /tmp -o /tmp/wordbox_dump scripts/wordbox_dump.cpp
//   /tmp/wordbox_dump file.pdf [first last]   (1-based, inclusive)
#define DOCSY_PDFTEXT_TEST
#include "pdf_text.inl"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace crxk {
bool Inflate(const unsigned char* src, size_t n, std::vector<unsigned char>& out, size_t limit);
bool InflateKeep(const unsigned char* src, size_t n, std::vector<unsigned char>& out, size_t limit);
}
#include "inflate_impl.inc"

#include "txt_types.h"
#include <cwctype>
#include <cfloat>
#include <algorithm>
#include <unordered_map>

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: wordbox_dump file.pdf [first last] [--contents out.txt]\n"); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { printf("cannot open %s\n", argv[1]); return 2; }
    std::vector<uint8_t> b;
    uint8_t buf[65536];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) b.insert(b.end(), buf, buf + got);
    fclose(f);
    pdftext::Session s;
    if (!s.Open(std::move(b))) { printf("open failed\n"); return 1; }
    int first = argc > 2 ? atoi(argv[2]) : 1;
    int last = argc > 3 ? atoi(argv[3]) : first;
    if (first < 1) first = 1;
    if (last > (int)s.pages.size()) last = (int)s.pages.size();
    const char* cout = nullptr;
    for (int a = 2; a < argc; a++)
        if (strcmp(argv[a], "--contents") == 0 && a + 1 < argc) cout = argv[a + 1];
    if (cout) {
        FILE* o = fopen(cout, "wb");
        for (int p = first; p <= last; p++) {
            const pdftext::PdfObj* c = pdftext::ResolveInF(s.file, s.pages[p - 1].dict, "Contents");
            fprintf(o, "\n%% ===== page %d contents =====\n", p);
            if (c && c->t == pdftext::PdfObj::ARR)
                for (const pdftext::PdfObj& item : c->arr) {
                    const pdftext::PdfObj* st = s.file.Resolve(&item);
                    std::vector<uint8_t> out;
                    if (st && s.file.StreamData(st, out)) fwrite(out.data(), 1, out.size(), o);
                    else fprintf(o, "%% <stream decode failed>\n");
                }
            else if (c) {
                const pdftext::PdfObj* st = s.file.Resolve(c);
                std::vector<uint8_t> out;
                if (st && s.file.StreamData(st, out)) fwrite(out.data(), 1, out.size(), o);
            }
        }
        fclose(o);
        printf("contents written to %s\n", cout);
        return 0;
    }
    for (int p = first; p <= last; p++) {
        const pdftext::PageText& pg = s.Page(p - 1);
        printf("=== page %d letters=%zu\n", p, pg.letters.size());
        // GroupWords tags each letter with its 1-based word id; 0 = whitespace
        std::string text;
        int cur = 0;
        double l = 0, b = 0, r = 0, t = 0;
        auto flush = [&]() {
            if (cur > 0)
                printf("W\t%s\t%.4f\t%.4f\t%.4f\t%.4f\t%d\n", text.c_str(), l, b, r, t, cur);
            text.clear(); cur = 0;
        };
        for (const pdftext::Letter& L : pg.letters) {
            if (L.word == 0) { flush(); continue; }
            if (L.word != cur) flush();
            if (cur == 0) { cur = L.word; l = L.l; b = L.b; r = L.r; t = L.t; }
            else { r = L.r; b = L.b < b ? L.b : b; t = L.t > t ? L.t : t; }
            for (wchar_t c : L.text) {
                if (c >= 32 && c < 0xFFFD) text += (char)(c < 128 ? c : '?');
                else text += "<FFFD>";
            }
        }
        flush();
    }
    return 0;
}
