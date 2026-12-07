// ---------------------------------------------------------------------------
// pdf_fuzz.cpp - the ASan fuzz driver for docsy's PDF text layer.
//
// Feeds real-world PDFs (and their mutations) to the parser exactly the way
// TtPdfPage does: open a session, walk every page. Any OOB the publisher-grade
// files or their corrupted variants trip lands in ASan instead of the user's
// heap - build 49's crash log showed 85 heap-corruption detections with the
// stacks landing in D3D/D2D/USER32 alloc sites, i.e. the corruptor was
// elsewhere; the parser eats untrusted files on every page turn and CI only
// ever fed it synthetic ones.
//
//   g++ -std=c++20 -O1 -g -fsanitize=address -I src -o /tmp/pdf_fuzz scripts/pdf_fuzz.cpp
//   /tmp/pdf_fuzz file.pdf [file2.pdf ...]        full parse
//   /tmp/pdf_fuzz --mut file.pdf N seed           N random mutations
// ---------------------------------------------------------------------------
#define DOCSY_PDFTEXT_TEST
#include "pdf_text.inl"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <random>

namespace crxk {

// ---- raw DEFLATE (RFC 1951): canonical-Huffman decoder in the puff.c shape --
struct BitIn { const unsigned char* p; size_t n, pos = 0; unsigned long long buf = 0; int cnt = 0; bool err = false;
    int Bits(int k) {
        while (cnt < k) { if (pos >= n) { err = true; return 0; } buf |= (unsigned long long)p[pos++] << cnt; cnt += 8; }
        int v = (int)(buf & ((1ull << k) - 1)); buf >>= k; cnt -= k; return v; } };
struct Huff { short count[16], symbol[288]; };
static int HuffBuild(Huff& h, const short* len, int n) {
    for (int i = 0; i < 16; i++) h.count[i] = 0;
    for (int i = 0; i < n; i++) h.count[len[i]]++;
    if (h.count[0] == n) return 0;
    int left = 1;
    for (int l = 1; l < 16; l++) { left <<= 1; left -= h.count[l]; if (left < 0) return left; }
    short offs[16]; offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h.count[l];
    for (int i = 0; i < n; i++) if (len[i]) h.symbol[offs[len[i]]++] = (short)i;
    return left;
}
static int HuffDecode(BitIn& b, const Huff& h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= b.Bits(1); if (b.err) return -1;
        int c = h.count[l];
        if (code - c < first) return h.symbol[index + (code - first)];
        index += c; first += c; first <<= 1; code <<= 1;
    }
    return -1;
}
bool Inflate(const unsigned char* src, size_t n, std::vector<unsigned char>& out, size_t limit) {
    static const short lb[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const short le[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const short db[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const short de[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    BitIn b{ src, n };
    int last;
    do {
        last = b.Bits(1); int type = b.Bits(2);
        if (b.err) return false;
        if (type == 0) {
            b.buf = 0; b.cnt = 0;
            if (b.pos + 4 > n) return false;
            unsigned len = src[b.pos] | src[b.pos + 1] << 8; b.pos += 4;
            if (b.pos + len > n || out.size() + len > limit) return false;
            out.insert(out.end(), src + b.pos, src + b.pos + len); b.pos += len;
        } else if (type == 1 || type == 2) {
            Huff lit, dist; short len[320];
            if (type == 1) {
                int i = 0;
                for (; i < 144; i++) len[i] = 8;
                for (; i < 256; i++) len[i] = 9;
                for (; i < 280; i++) len[i] = 7;
                for (; i < 288; i++) len[i] = 8;
                HuffBuild(lit, len, 288);
                for (i = 0; i < 30; i++) len[i] = 5;
                HuffBuild(dist, len, 30);
            } else {
                int nlen = b.Bits(5) + 257, ndist = b.Bits(5) + 1, ncode = b.Bits(4) + 4;
                if (b.err || nlen > 286 || ndist > 30) return false;
                static const short order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
                int i = 0;
                for (; i < ncode; i++) len[order[i]] = (short)b.Bits(3);
                for (; i < 19; i++) len[order[i]] = 0;
                Huff cl; if (HuffBuild(cl, len, 19) != 0) return false;
                i = 0;
                while (i < nlen + ndist) {
                    int sym = HuffDecode(b, cl); if (sym < 0) return false;
                    if (sym < 16) len[i++] = (short)sym;
                    else {
                        int rep, v = 0;
                        if (sym == 16) { if (i == 0) return false; v = len[i - 1]; rep = 3 + b.Bits(2); }
                        else if (sym == 17) rep = 3 + b.Bits(3); else rep = 11 + b.Bits(7);
                        if (i + rep > nlen + ndist) return false;
                        while (rep--) len[i++] = (short)v;
                    }
                }
                if (len[256] == 0) return false;
                int e1 = HuffBuild(lit, len, nlen); if (e1 < 0 || (e1 > 0 && nlen - lit.count[0] != 1)) return false;
                int e2 = HuffBuild(dist, len + nlen, ndist); if (e2 < 0 || (e2 > 0 && ndist - dist.count[0] != 1)) return false;
            }
            for (;;) {
                int sym = HuffDecode(b, lit); if (sym < 0) return false;
                if (sym < 256) { if (out.size() >= limit) return false; out.push_back((unsigned char)sym); }
                else if (sym == 256) break;
                else {
                    sym -= 257; if (sym >= 29) return false;
                    int l = lb[sym] + b.Bits(le[sym]);
                    int ds = HuffDecode(b, dist); if (ds < 0 || ds >= 30) return false;
                    size_t dd = (size_t)db[ds] + b.Bits(de[ds]);
                    if (b.err || dd > out.size() || out.size() + l > limit) return false;
                    for (int k = 0; k < l; k++) out.push_back(out[out.size() - dd]);
                }
            }
        } else return false;
        if (last) break;
    } while (true);
    return true;
}

} // namespace crxk


static void ParseAll(const std::vector<unsigned char>& bytes) {
    pdftext::Session s;
    std::vector<uint8_t> b(bytes);
    if (!s.Open(std::move(b))) return;
    for (int i = 0; i < 65536; i++) {
        try { pdftext::PageText& pg = s.Page(i); (void)pg; }
        catch (...) { break; }              // past the last page (or a hard parse error)
    }
}

static unsigned long long g_seed = 88172645463325252ULL;
static unsigned long long Xorshift() {
    g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17;
    return g_seed;
}

int main(int argc, char** argv) {
    bool mutate = argc > 1 && std::strcmp(argv[1], "--mut") == 0;
    if (!mutate) {
        for (int a = 1; a < argc; a++) {
            FILE* f = fopen(argv[a], "rb");
            if (!f) { fprintf(stderr, "no %s\n", argv[a]); continue; }
            std::vector<unsigned char> b;
            int c;
            while ((c = fgetc(f)) != EOF) b.push_back((unsigned char)c);
            fclose(f);
            fprintf(stderr, "parse %s (%zu bytes)\n", argv[a], b.size());
            ParseAll(b);
            fprintf(stderr, "  ok\n");
        }
        fprintf(stderr, "ALL CLEAN\n");
        return 0;
    }
    const char* path = argv[2];
    int iters = atoi(argv[3]);
    if (argc > 4) g_seed = strtoull(argv[4], nullptr, 10) * 2654435761ULL + 12345;
    FILE* f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "no %s\n", path); return 1; }
    std::vector<unsigned char> base;
    int c;
    while ((c = fgetc(f)) != EOF) base.push_back((unsigned char)c);
    fclose(f);
    for (int it = 0; it < iters; it++) {
        std::vector<unsigned char> b = base;
        int nmut = 1 + (int)(Xorshift() % 24);
        for (int m = 0; m < nmut; m++) {
            unsigned long long r = Xorshift();
            int kind = (int)(r % 10);
            if (b.empty()) break;
            if (kind < 5) {                       // byte flips, bias to structured bytes
                size_t p = (size_t)(Xorshift() % b.size());
                unsigned char v = b[p];
                v ^= (unsigned char)(1u << (Xorshift() % 8));
                if (Xorshift() & 1) v = (unsigned char)(Xorshift() % 256);
                b[p] = v;
            } else if (kind < 7 && b.size() > 16) {  // truncation
                b.resize(1 + (size_t)(Xorshift() % b.size()));
            } else if (kind < 8 && b.size() > 32) {  // a chunk duplicated somewhere
                size_t p = (size_t)(Xorshift() % (b.size() - 16));
                size_t q = (size_t)(Xorshift() % (b.size() - 16));
                size_t len = 4 + (size_t)(Xorshift() % 64);
                if (p + len > b.size()) len = b.size() - p;
                b.insert(b.begin() + (long)q, b.begin() + (long)p, b.begin() + (long)p + (long)len);
            } else if (kind < 9 && b.size() > 8) {   // a length/count field bumped
                size_t p = (size_t)(Xorshift() % (b.size() - 4));
                b[p] = 0x7f; b[p + 1] = 0xff; b[p + 2] = 0xff; b[p + 3] = 0x7f;
            } else if (b.size() > 8) {               // insert junk bytes
                size_t p = (size_t)(Xorshift() % b.size());
                unsigned char junk[8];
                for (auto& j : junk) j = (unsigned char)(Xorshift() % 256);
                b.insert(b.begin() + (long)p, junk, junk + 8);
            }
        }
        ParseAll(b);
        if ((it & 63) == 0) fprintf(stderr, "iter %d/%d\n", it, iters);
    }
    fprintf(stderr, "MUTATION RUN DONE (%d iters)\n", iters);
    return 0;
}
