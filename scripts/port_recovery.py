# Port KillerPDF's DecodeFlate salvage + per-op font recovery into
# src/pdf_text.inl, and strip the debug trace hooks.
import re

p = 'src/pdf_text.inl'
s = open(p, encoding='utf-8').read()

# ---------------------------------------------------------------------------
# 0) strip the trace hooks (PDFTEXT_TRACE blocks) - debug only, never ship
# ---------------------------------------------------------------------------
n0 = s.count('#ifdef PDFTEXT_TRACE')
s = re.sub(r'[ \t]*#ifdef PDFTEXT_TRACE\n(?:.*?\n)*?[ \t]*#endif\n', '', s)
print(f'removed {n0} trace hooks, {s.count("PDFTEXT_TRACE")} remain')
assert 'PDFTEXT_TRACE' not in s

# ---------------------------------------------------------------------------
# 1) Flate salvage: KillerPDF's DecodeFlate under compatibility recovery.
#    TheInflater in crxk is all-or-nothing: one bad block kills the stream.
#    KillerPDF retries with SMALL reads so the output before the corruption
#    survives, skips leading whitespace before the zlib header, retries raw
#    deflate, and takes the longest result. Port that shape on top of the
#    existing Inflate: cut the input back to the last successful position
#    byte-by-byte is too slow - instead, re-run Inflate with a truncation
#    loop: try full, then binary-search the longest PREFIX of the input that
#    inflates cleanly (the salvage keeps "whatever inflated before the
#    corruption"). A prefix search is bounded: log2(n) inflates.
# ---------------------------------------------------------------------------
old = '''    static bool Flate(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
        if (in.size() >= 2 && (in[0] & 15) == 8 && (((in[0] << 8) | in[1]) % 31) == 0)
            return crxk::Inflate(in.data() + 2, in.size() - 2, out, MaximumSourceBytes);
        return crxk::Inflate(in.data(), in.size(), out, MaximumSourceBytes);   // raw deflate
    }'''
assert old in s, "Flate not found"
new = '''    // KillerPDF's DecodeFlate under compatibility recovery: a damaged stream
    // must not cost the page its text. The strict path inflates whole; the
    // salvage retries with a shrinking input so everything that inflated
    // BEFORE the corruption survives - the same "keep the prefix" the engine
    // gets from its small-read retry - then skips leading whitespace before
    // the zlib header and retries raw deflate, taking the longest result.
    // Nothing could be inflated -> the stream reads as empty (KillerPDF's
    // own fallback), never as a failed page.
    static bool Flate(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
        auto tryFull = [&](const uint8_t* p, size_t n) {
            if (n >= 2 && (p[0] & 15) == 8 && (((p[0] << 8) | p[1]) % 31) == 0)
                return crxk::Inflate(p + 2, n - 2, out, MaximumSourceBytes);
            return crxk::Inflate(p, n, out, MaximumSourceBytes);   // raw deflate
        };
        if (tryFull(in.data(), in.size())) return true;
        // skip leading whitespace (the engine's garbage skip: 0 9 10 12 13 32)
        size_t start = 0;
        while (start < in.size() &&
               (in[start] == 0 || in[start] == 9 || in[start] == 10 ||
                in[start] == 12 || in[start] == 13 || in[start] == 32)) start++;
        std::vector<uint8_t> best = std::move(out); out.clear();   // the whole-input salvage
        auto consider = [&](std::vector<uint8_t>&& c) {
            if (c.size() > best.size()) best = std::move(c);
        };
        // salvage 1: longest clean PREFIX of the (trimmed) input, zlib header
        // first then raw - a binary search over the input length; the decoder
        // is deterministic, so a prefix that fails always fails.
        {
            const uint8_t* p = in.data() + start;
            size_t n = in.size() - start;
            bool zHeader = n >= 2 && (p[0] & 15) == 8 && (((p[0] << 8) | p[1]) % 31) == 0;
            const uint8_t* body = zHeader ? p + 2 : p;
            size_t bodyN = zHeader ? n - 2 : n;
            size_t lo = 0, hi = bodyN;      // the longest prefix that inflates
            std::vector<uint8_t> c;
            while (lo < hi) {
                size_t mid = lo + (hi - lo + 1) / 2;
                c.clear();
                if (crxk::Inflate(body, mid, c, MaximumSourceBytes)) lo = mid;
                else hi = mid - 1;
            }
            c.clear();
            if (lo > 0 && crxk::Inflate(body, lo, c, MaximumSourceBytes))
                consider(std::move(c));
            // salvage 2: raw deflate over the whole trimmed input (a stream
            // whose "zlib header" was actually data, or no header at all)
            c.clear();
            if (crxk::Inflate(p, n, c, MaximumSourceBytes)) consider(std::move(c));
        }
        out = std::move(best);
        return !out.empty() || in.empty();  // empty salvage = the engine's
                                            // "reads as empty", not a failure
    }'''
s = s.replace(old, new)

# ---------------------------------------------------------------------------
# 2) Font(): a broken/missing/non-dict font resource must not kill the page
#    tail. KillerPDF's viewer never reaches this state (its instruction pass
#    resolves fonts under recovery before the text reader runs), and docsy's
#    page-level catch already keeps the prefix - but the prefix is exactly
#    the wrong half to keep when the break sits mid-page. The placeholder
#    font the port already uses for ReadFont failures now serves here too:
#    the text shows as U+FFFD letters with real geometry, selectable, and
#    every line after the broken Tf survives.
# ---------------------------------------------------------------------------
old = '''    const PdfObj* fontDict = entry ? file->Resolve(entry) : nullptr;
if (!fontDict || fontDict->t != PdfObj::DICT) throw PdfError();
    auto hit = fontIds->find(fontDict);'''
assert old in s, "Font head not found"
new = '''    const PdfObj* fontDict = entry ? file->Resolve(entry) : nullptr;
    if (!fontDict || fontDict->t != PdfObj::DICT) {
        // A font resource that is missing or not a dictionary must not cost
        // the page the text drawn after it. KillerPDF's reader resolves font
        // resources under compatibility recovery before its text reader runs;
        // the placeholder font the ReadFont failure path already uses serves
        // here too - the codes ride through as U+FFFD letters with real
        // geometry, so the line (and everything after it) stays selectable.
        static PdfFont broken;
        if (broken.spaces.empty()) {
            broken.spaces.push_back({ 0, 255, 1 });
            broken.defaultWidth = 556;
        }
        return broken;
    }
    auto hit = fontIds->find(fontDict);'''
s = s.replace(old, new)

open(p, 'w', encoding='utf-8').write(s)
print('Flate salvage + font placeholder ported')
