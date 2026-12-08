// ---------------------------------------------------------------------------
// pdf_text_dump.cpp - dump docsy's per-page text for a real PDF, BOTH halves:
// the engine's raw letters (pdf_text.inl) and the app's final text (the
// selection core's TtLines + TtText, the same pipeline TtNativeBuild feeds).
//   g++ -std=c++20 -O1 -I src -I /tmp -o /tmp/pdf_text_dump scripts/pdf_text_dump.cpp
//   sed -n '/text selection core (verbatim-portable geometry)/,/text selection app glue/p' src/pdf_render.inl > /tmp/sel_core.inc
//   /tmp/pdf_text_dump file.pdf [first] [last]
// ---------------------------------------------------------------------------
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

template <class T> static T min(T a, T b) { return a < b ? a : b; }
template <class T> static T max(T a, T b) { return a < b ? b : a; }

#include "sel_core.inc"

static void PrintWide(const std::wstring& out) {
    for (wchar_t c : out) {
        unsigned cp = (unsigned)c;
        if (cp >= 0xFFFD) { printf("<%04X>", cp); continue; }
        if (cp < 0x80) putchar((char)cp);
        else if (cp < 0x800) { putchar(0xC0 | (cp >> 6)); putchar(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { putchar(0xE0 | (cp >> 12)); putchar(0x80 | ((cp >> 6) & 0x3F)); putchar(0x80 | (cp & 0x3F)); }
        else { putchar(0xF0 | (cp >> 18)); putchar(0x80 | ((cp >> 12) & 0x3F)); putchar(0x80 | ((cp >> 6) & 0x3F)); putchar(0x80 | (cp & 0x3F)); }
    }
}

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: pdf_text_dump file.pdf [first last]\n"); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { printf("cannot open %s\n", argv[1]); return 2; }
    std::vector<uint8_t> bytes;
    uint8_t buf[65536];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + got);
    fclose(f);
    pdftext::Session s;
    if (!s.Open(std::move(bytes))) { printf("OPEN FAILED\n"); return 1; }
    int first = argc > 2 ? atoi(argv[2]) : 0;
    int last = argc > 3 ? atoi(argv[3]) : (int)s.pages.size() - 1;
    printf("pages=%d\n", (int)s.pages.size());
    for (int p = first; p <= last && p < (int)s.pages.size(); p++) {
        const pdftext::PageText& pg = s.Page(p);
        printf("\n=== page %d letters=%zu fffd=%d ===\n", p + 1, pg.letters.size(), pg.fffd);
        printf("--- raw (engine order) ---\n");
        for (const pdftext::Letter& L : pg.letters) PrintWide(L.text);
        printf("\n--- final (TtLines + TtText, what the app reads) ---\n");
        // TtNativeBuild's cell conversion, verbatim: whitespace letters out,
        // rotation into render space, boxes kept.
        TxtPage pt; pt.w = (float)pg.boxW; pt.h = (float)pg.boxH;
        int rot = ((pg.rotation % 360) + 360) % 360;
        if (rot % 90) rot = (int)(((rot + 45) / 90) * 90) % 360;
        for (const pdftext::Letter& L : pg.letters) {
            if (L.word == 0) continue;
            double rx1, ry1, rx2, ry2;
            pdftext::RotateToRender(rot, pg.boxW, pg.boxH, L.l, L.b, rx1, ry1);
            pdftext::RotateToRender(rot, pg.boxW, pg.boxH, L.r, L.t, rx2, ry2);
            TxtCell c;
            c.text = L.text;
            c.l = (float)(std::min(rx1, rx2)); c.r = (float)(std::max(rx1, rx2));
            c.t = (float)(std::min(ry1, ry2)); c.b = (float)(std::max(ry1, ry2));
            c.word = L.word;
            pt.cells.push_back(std::move(c));
        }
        TtLines(pt);
        std::wstring text = pt.cells.empty() ? std::wstring() : TtText(pt, 0, (int)pt.cells.size(), nullptr);
        PrintWide(text);
        printf("\n");
    }
    return 0;
}
