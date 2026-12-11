// ---------------------------------------------------------------------------
// docsydump.cpp - dump docsy's engine words/letters in the SAME TSV format as
// the KillerPDF oracle (killerworddump), so the differential runner can diff
// them mechanically. The letter geometry is docsy's pdftext::Letter
// (cropbox-relative points, y-up): Left,Bottom,Right,Top. Words come from
// GroupWords, KillerPDF's own segmentation, grouped exactly as the port
// builds them (letters by word id, in content order).
//   g++ -std=c++20 -O1 -I src -I /tmp -o /tmp/docsydump scripts/docsydump.cpp
//   /tmp/docsydump file.pdf
// ---------------------------------------------------------------------------
#define DOCSY_PDFTEXT_TEST
#include "pdf_text.inl"

namespace crxk {
bool Inflate(const unsigned char* src, size_t n, std::vector<unsigned char>& out, size_t limit);
}
#include "inflate_impl.inc"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <algorithm>



static void PrintWideEsc(const std::wstring& out) {
    // same escaping as the oracle's Encode: \t\n\r -> backslash, other
    // control chars -> \xNN, everything else as UTF-8
    for (wchar_t c : out) {
        unsigned cp = (unsigned)c;
        if (cp == '\t' || cp == '\n' || cp == '\r') { putchar('\\'); continue; }
        if (cp < 0x20 || cp == 0x7F) { printf("\\x%02X", cp); continue; }
        if (cp >= 0xFFFD && cp <= 0xFFFD) { /* keep the replacement char verbatim */ }
        if (cp < 0x80) putchar((char)cp);
        else if (cp < 0x800) { putchar(0xC0 | (cp >> 6)); putchar(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { putchar(0xE0 | (cp >> 12)); putchar(0x80 | ((cp >> 6) & 0x3F)); putchar(0x80 | (cp & 0x3F)); }
        else { putchar(0xF0 | (cp >> 18)); putchar(0x80 | ((cp >> 12) & 0x3F)); putchar(0x80 | ((cp >> 6) & 0x3F)); putchar(0x80 | (cp & 0x3F)); }
    }
}

static void Fmt(double v) {
    printf("%.17g", v);
}

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: docsydump file.pdf\n"); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { printf("ERR\tCannotOpen\n"); return 1; }
    std::vector<uint8_t> bytes;
    uint8_t buf[65536];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + got);
    fclose(f);
    pdftext::Session s;
    if (!s.Open(std::move(bytes))) { printf("ERR\tOpenFailed\n"); return 1; }
    if (s.file.encrypted) { printf("ENCRYPTED\n"); return 1; }
    printf("PAGES\t%d\n", (int)s.pages.size());
    for (size_t p = 0; p < s.pages.size(); p++) {
        try {
            const pdftext::PageText& pg = s.Page(p);
            printf("PAGE\t%zu\t%.17g\t%.17g\n", p + 1, pg.boxW, pg.boxH);
            // words: letters grouped by word id (GroupWords), content order
            std::vector<std::vector<const pdftext::Letter*>> words;
            for (const pdftext::Letter& L : pg.letters) {
                if (L.word <= 0) continue;
                if ((size_t)L.word > words.size()) words.resize((size_t)L.word);
                words[(size_t)L.word - 1].push_back(&L);
            }
            for (const auto& w : words) {
                if (w.empty()) continue;
                double l = 1e300, b = 1e300, r = -1e300, t = -1e300;
                for (const pdftext::Letter* L : w) {
                    l = std::min(l, L->l); b = std::min(b, L->b);
                    r = std::max(r, L->r); t = std::max(t, L->t);
                }
                printf("W\t");
                for (const pdftext::Letter* L : w) PrintWideEsc(L->text);
                printf("\t"); Fmt(l); printf("\t"); Fmt(b); printf("\t"); Fmt(r); printf("\t"); Fmt(t); printf("\n");
            }
            for (const pdftext::Letter& L : pg.letters) {
                if (L.word <= 0) continue;   // KillerPDF's Words carry no whitespace letters
                printf("L\t");
                PrintWideEsc(L.text);
                printf("\t"); Fmt(L.l); printf("\t"); Fmt(L.b); printf("\t"); Fmt(L.r); printf("\t"); Fmt(L.t); printf("\n");
            }
        } catch (...) {
            printf("PAGEERR\t%zu\tPdfError\n", p + 1);
        }
    }
    return 0;
}
