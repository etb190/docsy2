// Trace build: same as pdf_text_dump but Interp::Run prints every op and
// where it throws. Compiled against the REAL src/pdf_text.inl.
#define DOCSY_PDFTEXT_TEST
#define PDFTEXT_TRACE 1
#include "pdf_text.inl"
#include "txt_types.h"
#include <cstdio>
#include <cstring>

// the harness inflate (same as pdf_text_dump)
namespace crxk {
bool Inflate(const unsigned char* src, size_t n, std::vector<unsigned char>& out, size_t limit);
}
#include "inflate_impl.inc"

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: trace_run file.pdf\n"); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { printf("cannot open\n"); return 2; }
    std::vector<uint8_t> bytes;
    uint8_t buf[65536]; size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + got);
    fclose(f);
    pdftext::Session s;
    if (!s.Open(std::move(bytes))) { printf("OPEN FAILED\n"); return 1; }
    printf("pages=%d\n", (int)s.pages.size());
    const pdftext::PageText& pg = s.Page(0);
    printf("letters=%zu fffd=%d truncated=%d\n", pg.letters.size(), pg.fffd, (int)pg.truncated);
    return 0;
}
