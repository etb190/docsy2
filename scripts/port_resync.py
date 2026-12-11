# Port KillerPDF's content-stream token resynchronization into docsy's
# Lexer/InstReader: a malformed token mid-stream must skip to the next
# delimiter and keep reading the page, not stop it.
p = 'src/pdf_text.inl'
s = open(p, encoding='utf-8').read()

# ---------------------------------------------------------------------------
# 1) Lexer::Token - the two "damaged" exits get a recovery flag instead of a
#    bare false. KillerPDF's tokenizer throws on these (unterminated string,
#    non-name dict key, array/dict closer out of place) and its content
#    reader catches + resynchronizes; the file reader (strict there too)
#    simply fails the object. So: `false` still means "stop" for the file
#    reader, while a new `recovered` out-param tells the caller it may skip
#    to the next delimiter and continue.
# ---------------------------------------------------------------------------
old = '''                while (true) {
                    SkipWhite();
                    if (p + 1 < end && p[0] == '>' && p[1] == '>') { p += 2; return true; }
                    if (p >= end) return true;   // damaged: take what parsed
                    if (*p != '/') return false; // not a name: caller resyncs
                    PdfObj key, value;
                    if (!Token(key)) return false;
                    if (!ParseValue(value)) value = PdfObj();
                    out.dict.push_back({ std::move(key.name), std::move(value) });
                }'''
new = '''                while (true) {
                    SkipWhite();
                    if (p + 1 < end && p[0] == '>' && p[1] == '>') { p += 2; return true; }
                    if (p >= end) return true;   // damaged: take what parsed
                    if (*p != '/') { *recovered = true; return false; } // not a name: caller resyncs
                    PdfObj key, value;
                    if (!Token(key, recovered)) return false;
                    if (!ParseValue(value, recovered)) value = PdfObj();
                    out.dict.push_back({ std::move(key.name), std::move(value) });
                }'''
assert old in s, "dict loop not found"
s = s.replace(old, new)

old = '''        if (c == ']' || c == '>' || c == '}' || c == ')') { p++; return false; }'''
new = '''        if (c == ']' || c == '>' || c == '}' || c == ')') { p++; *recovered = true; return false; }'''
assert old in s, "closer line not found"
s = s.replace(old, new)

# the unterminated-literal exit: ReadLiteral runs to `end` without a closing
# paren - KillerPDF throws "Unterminated literal string" and resyncs; docsy
# returned a string of the remainder and STOPPED the caller only if... it
# actually returned true with the tail as the string, eating the rest of the
# page as one string. That is not what the renderer shows either: mark it
# recovered so the content reader resyncs at the next delimiter instead of
# trusting a string that swallowed the operators.
old = '''        if (c == '(') {
            out = PdfObj(); out.t = PdfObj::STR;
            p++;
            ReadLiteral(out.bytes);
            return true;
        }'''
new = '''        if (c == '(') {
            out = PdfObj(); out.t = PdfObj::STR;
            p++;
            const uint8_t* before = p;
            ReadLiteral(out.bytes);
            // an unterminated literal ran to the end of input: the string is
            // whatever sat there, but the caller must know it never closed
            // (KillerPDF throws "Unterminated literal string" and its content
            // reader resynchronizes)
            if (p >= end && before < end) *recovered = true;
            return true;
        }'''
assert old in s, "literal branch not found"
s = s.replace(old, new)

# signature: Token/ParseValue take the recovered flag
old = '''    // One PDF token: object syntax (numbers, names, strings, arrays, dicts,
    // references) or a bare keyword. Returns false at end of input; on an
    // unbalanced delimiter it skips the byte so no caller can spin in place.
    bool Token(PdfObj& out) {'''
new = '''    // One PDF token: object syntax (numbers, names, strings, arrays, dicts,
    // references) or a bare keyword. Returns false at end of input; on an
    // unbalanced delimiter it skips the byte so no caller can spin in place.
    // *recovered marks the false of a DAMAGED token (not end of input): the
    // content reader skips to the next delimiter and continues - KillerPDF's
    // Resynchronize - while the file reader still stops.
    bool Token(PdfObj& out, bool* recovered = nullptr) {
        bool dummy = false;
        if (!recovered) recovered = &dummy;'''
assert old in s, "Token signature not found"
s = s.replace(old, new)

old = '''    // A complete value: keyword true/false/null, or a reference "n g R".
    bool ParseValue(PdfObj& out) {
        if (!Token(out)) return false;'''
new = '''    // A complete value: keyword true/false/null, or a reference "n g R".
    bool ParseValue(PdfObj& out, bool* recovered = nullptr) {
        bool dummy = false;
        if (!recovered) recovered = &dummy;
        if (!Token(out, recovered)) return false;'''
assert old in s, "ParseValue signature not found"
s = s.replace(old, new)

# inside ParseValue, the recursive Token calls pass the flag through
old = '''        PdfObj first = out;
        const uint8_t* save = p;
        PdfObj gen, r;
        if (!Token(gen) || gen.t != PdfObj::INT) { p = save; out = first; return true; }
        if (Token(r) && r.t == PdfObj::KEYWORD && r.name == "R") {'''
new = '''        PdfObj first = out;
        const uint8_t* save = p;
        PdfObj gen, r;
        if (!Token(gen, recovered) || gen.t != PdfObj::INT) { p = save; out = first; return true; }
        if (Token(r, recovered) && r.t == PdfObj::KEYWORD && r.name == "R") {'''
assert old in s, "ParseValue body not found"
s = s.replace(old, new)

# array loop passes the flag
old = '''            while (true) {
                SkipWhite();
                if (p >= end) return true;
                if (*p == ']') { p++; return true; }
                PdfObj item;
                if (!ParseValue(item)) return false;
                out.arr.push_back(std::move(item));
            }'''
new = '''            while (true) {
                SkipWhite();
                if (p >= end) return true;
                if (*p == ']') { p++; return true; }
                PdfObj item;
                if (!ParseValue(item, recovered)) return false;
                out.arr.push_back(std::move(item));
            }'''
assert old in s, "array loop not found"
s = s.replace(old, new)

# ---------------------------------------------------------------------------
# 2) InstReader - KillerPDF's ReadCore loop: on a damaged token, drop the
#    pending operands, skip to the next delimiter (or whitespace), and keep
#    reading. Bounded by a budget of 10,000 recoveries per stream, the same
#    number KillerPDF's RecoveryBudget caps at.
# ---------------------------------------------------------------------------
old = '''struct InstReader {
    Lexer lx;
    bool Next(std::string& op, std::vector<PdfObj>& operands) {
        operands.clear();
        while (true) {
            PdfObj tok;
            if (!lx.Token(tok)) return false;
            if (tok.t != PdfObj::KEYWORD) {
if ((int)operands.size() >= MaximumOperands) throw PdfError();
                operands.push_back(std::move(tok));
                continue;
            }
            op = std::move(tok.name);
            return true;
        }
    }
};'''
new = '''struct InstReader {
    Lexer lx;
    int recoveries = 0;             // KillerPDF's RecoveryBudget (10,000)
    // A damaged token (unbalanced string, dict garbage, a closer out of
    // place) must not end the page: KillerPDF's content reader catches the
    // tokenizer's throw, drops the pending operands, and skips to the next
    // delimiter before reading on. The budget stops a damaged stream from
    // resynchronizing forever.
    bool Next(std::string& op, std::vector<PdfObj>& operands) {
        operands.clear();
        while (true) {
            PdfObj tok;
            bool recovered = false;
            if (!lx.Token(tok, &recovered)) {
                if (!recovered) return false;          // end of input
                if (++recoveries > 10000) return false;
                Resync();
                continue;
            }
            if (tok.t == PdfObj::KEYWORD) {
                op = std::move(tok.name);
                return true;
            }
if ((int)operands.size() >= MaximumOperands) throw PdfError();
            operands.push_back(std::move(tok));
            // an unterminated string swallowed the rest: resync point is
            // where it ended, and the next token read continues from there
            if (recovered) {
                if (++recoveries > 10000) return false;
                operands.clear();
                continue;
            }
        }
    }
    void Resync() {
        // KillerPDF's Resynchronize: one byte past the failure, then to the
        // next delimiter or whitespace
        if (lx.p < lx.end) lx.p++;
        while (lx.p < lx.end) {
            uint8_t c = *lx.p;
            if (IsWhite(c) || c == '(' || c == ')' || c == '<' || c == '>' ||
                c == '[' || c == ']' || c == '{' || c == '}' || c == '/' || c == '%')
                break;
            lx.p++;
        }
    }
};'''
assert old in s, "InstReader not found"
s = s.replace(old, new)

# number lexer: PDF numbers have no exponent; a stray minus inside a number
# (plotting tools write 0.00-96880406) splits into a real and an integer the
# way KillerPDF's ClassifyNumber + WithoutStrayMinus do under ContentNumbers.
old = '''        if (IsDigit(c) || c == '+' || c == '-') {
            const uint8_t* s = p;
            p++;
            bool real = false;
            while (p < end && (IsDigit(*p) || *p == '.' || *p == 'e' || *p == 'E' ||
                               ((*p == '+' || *p == '-') && (p[-1] == 'e' || p[-1] == 'E')))) {
                if (*p == '.') real = true;
                p++;
            }
            std::string num((const char*)s, p - s);
            out = PdfObj();
            if (!real) { out.t = PdfObj::INT; out.i = strtoll(num.c_str(), nullptr, 10); }
            else { out.t = PdfObj::REAL; out.d = ParseDouble(num.c_str(), num.size()); }
            return true;
        }'''
new = '''        if (IsDigit(c) || c == '+' || c == '-') {
            const uint8_t* s = p;
            p++;
            bool real = false, strayMinus = false;
            while (p < end && (IsDigit(*p) || *p == '.' ||
                               (*p == '-' && p > s && IsDigit(p[-1])))) {
                if (*p == '.') real = true;
                if (*p == '-') strayMinus = true;      // 0.00-96: the sign
                p++;                                    // splits the token
            }
            std::string num((const char*)s, p - s);
            if (strayMinus) {                           // drop the inner sign
                std::string clean;
                for (size_t k = 0; k < num.size(); k++)
                    if (!(num[k] == '-' && k > 0)) clean += num[k];
                num = std::move(clean);
                real = true;
            }
            out = PdfObj();
            if (!real) { out.t = PdfObj::INT; out.i = strtoll(num.c_str(), nullptr, 10); }
            else { out.t = PdfObj::REAL; out.d = ParseDouble(num.c_str(), num.size()); }
            return true;
        }'''
assert old in s, "number lexer not found"
s = s.replace(old, new)

# hex strings: under recovery KillerPDF skips non-hex bytes; docsy's ReadHex
# already skips them (nib reset) - keep as is, only the '>' ender differs, no
# change needed.

open(p, 'w', encoding='utf-8').write(s)
print('resync port complete')
