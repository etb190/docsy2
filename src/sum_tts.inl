// ============================================================
//  Piper text-to-speech for the summary popups. The engine is
//  rhasspy's piper.exe run as our own child: text rides stdin one
//  sentence per line, raw 16-bit mono PCM rides stdout, waveOut
//  plays the stream as it lands. The engine and the three voices
//  (Arabic clartts, French siwis, English norman - the language
//  the summary was written in picks the voice) live on the
//  MACHINE, never in the repo: %LocalAppData%\Docsy2\Voices is
//  their home, the user's Downloads\voices folder is scanned and
//  its files copied home, and anything still missing is fetched
//  once (the piper release zip, the Hugging Face voice files) and
//  cached there forever. One worker thread owns every session
//  road - process, pipes, audio buffers - so the UI thread only
//  flips command flags and never blocks behind a download or a
//  kill. Stop keeps the resume point (the WORD the played position sat in -
//  found by the session's own measured speaking rate wherever the voice had
//  not finished its sentence), a new Play takes the reader to the new word at
//  the speed the card's picker wears (0.5x-2.5x, storage keeps the pick), a
//  speed picked while the voice is on the air re-arms the read the moment the
//  wheel turns (the ear's word is kept, the comeback wears the new pace - no
//  F asked), and a resume with nothing behind it tells the user so in the
//  card's own toast.
// ============================================================

#define TTS_BUFSZ 6144                                   // one audio buffer ≈ 139ms

static std::atomic<bool> g_ttsPlaying{false};            // a session's audio is on the air

// the toast and the state ride the AI event queue: the worker
// thread cannot touch a webview, the UI-thread landing can
static void TtsPostToast(const std::string& msg) {
    AiEv* e = AiEvMake(AIEV_TTS_TOAST);
    e->a = msg;
    AiPost(e);
}
// the state event carries the text session's epoch and the done flag - both
// read off g_tts, so the body waits until the session's own state exists; a
// resume road rides its fullText along so a page that lost its map rebuilds it
static void TtsPostState(bool playing, bool done = false,
                         const std::string& text = "");
// the read's own "not playing" word: a speed change waiting behind the beat
// keeps the page's ear on the air - the comeback speaks the fresh state
static void TtsStateDown(bool done);
static void TtsPollPlayed();               // the device's own played position, in
                                           // samples - the resume point and the
                                           // walking light both read it through

// ---- the session's own state -------------------------------------------
struct TtsSentGen { size_t a = 0, b = 0; };              // this sentence's span in
                                                         // the generated PCM stream
                                                         // (b lands when the voice
                                                         // finishes the sentence)
struct TtsSentSpan { size_t a = 0, b = 0; };             // this sentence's raw span
                                                         // in the full text (utf-8
                                                         // bytes) - the bridge the
                                                         // played PCM walks back to
                                                         // the words on the screen
struct TtsBuf { WAVEHDR h{}; unsigned char* d = nullptr; bool prepared = false; };

static struct TtsState {
    std::mutex mx;
    int cmd = 0;                                   // 1 play, 2 stop, 3 resume
    std::string playText, playLang;                // the pending play's payload
    bool thUp = false;                             // the worker exists

    std::atomic<bool> stopReq{false};

    // session memory (guard: mx)
    bool started = false;                          // any session ever began (the
                                                   // F-resume gate's memory)
    std::vector<std::string> sents;                // the session's sentences
    std::vector<TtsSentGen> gen;                   // per-sentence generated span
    std::vector<unsigned char> genC;               // per-sentence complete flag: 1
                                                   // once the voice finished that
                                                   // sentence's audio - an unfinish-
                                                   // ed span maps by the session's
                                                   // measured rate, never by its
                                                   // own unground extent
    std::vector<TtsSentSpan> stxt;                 // per-sentence raw span in
                                                   // fullText - the position map
                                                   // the walking light reads
    std::string fullText;                          // the session's exact text
                                                   // (utf-8, the page's own words)
    int curStart = 0;                              // the running session's first
                                                   // sentence (a resume begins
                                                   // mid-text)
    int epoch = 0;                                 // the TEXT session's id - bumped
                                                   // by a new Play only, never a
                                                   // resume: the page's green light
                                                   // follows its own read and drops
                                                   // another seat's
    int resumeIdx = -1;                            // sentence to resume from;
                                                   // -1 = nothing (finished or none)
    size_t resumePos = 0;                          // the paused WORD's byte seat in
                                                   // fullText - the comeback speaks
                                                   // from it, not from the sentence's
                                                   // own start
    std::string lang;                              // the session's own language
    double speed = 1.0;                            // the picker's own pace: the
                                                   // page ships it with every play
                                                   // and every F-resume, storage
                                                   // keeps it between sessions
    bool spdPend = false;                          // a speed picked ON THE AIR: the
                                                   // live read winds down at the
                                                   // ear's word and the comeback
                                                   // wears the new pace - one flag,
                                                   // cleared by a play, a stop or
                                                   // the comeback itself

    // engine roads (the worker thread's own ground, no lock held)
    std::wstring exe, model;
    unsigned rate = 22050;
    HANDLE proc = nullptr, inWr = nullptr, outRd = nullptr;
    HWAVEOUT hwo = nullptr;
    TtsBuf buf[12];
    int nbuf = 12, curBuf = 0;
    TtsBuf* fill = nullptr;                        // the buffer being filled
    std::atomic<long long> playedBytes{0};         // waveOut's played position
    std::atomic<long long> generated{0};           // bytes emitted so far
} g_tts;

static const wchar_t* TtsVoiceBase(int v) {        // the user's chosen voices:
    switch (v) {                                   // clartts reads Arabic, siwis
    case 0: return L"ar_JO-clartts-medium";        // French, norman English -
    case 1: return L"fr_FR-siwis-medium";          // everything else wears the
    default: return L"en_US-norman-medium";        // English voice
    }
}
static int TtsVoiceForLang(const std::string& lang) {
    std::wstring l = WxW(lang);
    for (wchar_t& c : l) c = (wchar_t)towlower(c);
    if (l.find(L"arab") != std::wstring::npos) return 0;
    if (l.find(L"fran") != std::wstring::npos || l.find(L"french") != std::wstring::npos) return 1;
    return 2;
}

static std::wstring TtsDownloadsDir() {            // where the user's own voice
    PWSTR p = nullptr;                             // files landed first
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &p))) {
        r = std::wstring(p) + L"\\Downloads\\voices";
        CoTaskMemFree(p);
    }
    return r;
}
static bool TtsFetch(const std::wstring& url, std::vector<unsigned char>& out) {
    std::wstring err;
    if (!WxHttpGet(url, L"Docsy2/1.0 (+https://github.com/etb190/docsy2)", out, err)) {
        WxLogf(L"tts: download failed %s - %s", url.c_str(), err.c_str());
        return false;
    }
    return true;
}
static bool TtsWriteEntry(const std::wstring& dest, const std::string& name,
                          const std::vector<unsigned char>& data) {
    if (name.empty() || name.back() == '/') return true;   // a folder seat only
    std::wstring w = dest + L"\\" + WxW(name);
    for (wchar_t& c : w) if (c == L'/') c = L'\\';
    std::wstring dir = w.substr(0, w.find_last_of(L'\\'));
    WxMkdirs(dir);
    return WxWriteFile(w, data.data(), data.size());
}
// the piper release zip: every entry lands under Voices keeping the zip's own
// piper\ layout, so the exe keeps its espeak-ng-data and its dlls beside it
static bool TtsUnzipEngine(const std::vector<unsigned char>& z, const std::wstring& dest) {
    std::vector<crxk::ZipEnt> ents;
    if (!crxk::ZipList(z.data(), z.size(), ents)) {
        WxLogf(L"tts: the engine zip would not open");
        return false;
    }
    for (const crxk::ZipEnt& e : ents) {
        if (e.name.empty() || e.name.back() == '/') continue;
        std::vector<unsigned char> d;
        if (!crxk::ZipRead(z.data(), z.size(), e, d)) {
            WxLogf(L"tts: engine entry %S would not extract", e.name.c_str());
            return false;
        }
        TtsWriteEntry(dest, e.name, d);
    }
    return true;
}
static bool TtsFileExists(const std::wstring& p) {
    return p.size() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}
// the engine: wherever the user already put it, else one download and one
// unzip into Voices\piper - and the machine keeps it from then on
static bool TtsEnsureEngine() {
    std::wstring home = WxAppDataDir(L"Voices"), dl = TtsDownloadsDir();
    const wchar_t* cand[] = { L"\\piper\\piper.exe", L"\\piper.exe" };
    for (const std::wstring& root : { home, dl })
        for (const wchar_t* c : cand)
            if (TtsFileExists(root + c)) { g_tts.exe = root + c; return true; }
    WxLogf(L"tts: no piper engine on the machine - fetching the release zip");
    std::vector<unsigned char> z;
    if (!TtsFetch(L"https://github.com/rhasspy/piper/releases/latest/download/"
                  L"piper_windows_amd64.zip", z) || z.size() < 64) return false;
    if (!TtsUnzipEngine(z, home)) return false;
    g_tts.exe = home + L"\\piper\\piper.exe";
    return TtsFileExists(g_tts.exe);
}
// one voice file, by the summary's language: the user's Downloads\voices is
// scanned first (and its match copied home - "move them to an appropriate
// folder"), the cache in Voices answers after, Hugging Face fills any gap
static bool TtsEnsureVoice(int v) {
    std::wstring home = WxAppDataDir(L"Voices"), dl = TtsDownloadsDir();
    const wchar_t* base = TtsVoiceBase(v);
    std::wstring model = home + L"\\" + base + L".onnx";
    if (TtsFileExists(model)) { g_tts.model = model; return true; }
    WxMkdirs(home);
    for (const std::wstring& root : { dl, home }) {
        if (root.empty()) continue;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((root + L"\\*.onnx").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            std::wstring f = fd.cFileName;
            for (wchar_t& c : f) c = (wchar_t)towlower(c);
            std::wstring bl = base;                        // the exact name, lowercased:
            for (wchar_t& c : bl) c = (wchar_t)towlower(c);
            bool hit = f.find(bl) != std::wstring::npos;
            if (!hit) {                                // any voice the folder holds:
                const wchar_t* keys[] = { L"ar_jo", L"clartt", L"fr_fr", L"siwis",
                                          L"en_us", L"norman" };
                int want = (v == 0) ? 0 : (v == 1) ? 2 : 4;
                for (int k = 0; k < 6 && !hit; k++)
                    if (f.find(keys[k]) != std::wstring::npos)
                        hit = (k == want || k == want + 1);
            }
            if (!hit) continue;
            std::wstring src = root + L"\\" + fd.cFileName;
            std::wstring srcJson = src.substr(0, src.size() - 5) + L".onnx.json";
            CopyFileW(src.c_str(), model.c_str(), FALSE);
            if (TtsFileExists(srcJson))
                CopyFileW(srcJson.c_str(),
                          (home + L"\\" + base + L".onnx.json").c_str(), FALSE);
            if (TtsFileExists(model)) {
                WxLogf(L"tts: voice copied home from %s", src.c_str());
                g_tts.model = model;
                return true;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    // nothing on the machine: the voice files come down once and stay
    const wchar_t* sub = (v == 0) ? L"ar/ar_JO/clartts/medium/ar_JO-clartts-medium"
                       : (v == 1) ? L"fr/fr_FR/siwis/medium/fr_FR-siwis-medium"
                                  : L"en/en_US/norman/medium/en_US-norman-medium";
    std::wstring u = L"https://huggingface.co/rhasspy/piper-voices/resolve/main/";
    u += sub;
    WxLogf(L"tts: fetching voice %s", base);
    std::vector<unsigned char> b;
    if (!TtsFetch(u + L".onnx", b) || b.size() < 4096) return false;
    WxWriteFile(model, b.data(), b.size());
    b.clear();
    if (TtsFetch(u + L".onnx.json", b) && b.size() > 16)
        WxWriteFile(home + L"\\" + base + L".onnx.json", b.data(), b.size());
    if (!TtsFileExists(model)) return false;
    g_tts.model = model;
    return true;
}
static unsigned TtsRateOf(const std::wstring& model) {   // the voice's own rate
    unsigned r = 22050;                                  // (medium = 22050; the
    std::string raw;                                     // json is the ground truth)
    if (WxReadFile(model + L".json", raw)) {
        size_t p = raw.find("\"sample_rate\"");
        if (p != std::string::npos) r = (unsigned)atoi(raw.c_str() + p + 13);
        if (r < 8000 || r > 96000) r = 22050;
    }
    return r;
}

// ---- the summary's sentences --------------------------------------------
// Sentence-per-line is the whole resume story: each line the worker writes is
// one utterance, each utterance's audio span is remembered in the generated
// stream, and the played position's span names the sentence F comes back to.
// The cut refuses a period that is not a sentence's end - an initial ("J."),
// an abbreviation ("Dr.", "e.g.", "etc.", "vs."), a bare number ("1.", the
// digest's list markers) - each false cut made the voice stop mid-flow with
// a full stop the text never wrote. A newline is always a cut: the digest's
// own paragraphs breathe there.
static bool TtsAbbrevDot(const std::string& t, size_t dot, size_t lo) {
    size_t s0 = dot;                             // the word the period closes,
    while (s0 > lo) {                            // utf-8 words ride whole
        unsigned char pc = (unsigned char)t[s0 - 1];
        if ((pc & 0x80) || pc == '_' || isalnum(pc)) s0--;
        else break;
    }
    size_t len = dot - s0;
    if (len == 0) return false;
    if (len == 1) {                              // one byte: a bare number ("1.",
        unsigned char tc = (unsigned char)t[s0]; // the digest's markers) or an
        if (isdigit(tc)) return true;            // initial ("J. K. Rowling", "U.S.")
        return (tc & 0x80) || isalpha(tc);
    }
    if (len <= 3) {                              // a short bare number: "12." "196." -
        bool digits = true;                      // never a sentence's end
        for (size_t q = s0; q < dot; q++)
            if (!isdigit((unsigned char)t[q])) { digits = false; break; }
        if (digits) return true;
    }
    bool alpha = true;                           // a known abbreviation, case-free:
    std::string tok;                             // "dr" "vs" "etc" "e.g"... a period
    for (size_t q = s0; q < dot; q++) {          // after one is mid-sentence air
        unsigned char tc = (unsigned char)t[q];
        if (!isalpha(tc) && tc != '.') { alpha = false; break; }
        tok.push_back((char)tolower(tc));
    }
    if (!alpha) return false;
    static const char* ab[] = {
        "mr", "mrs", "ms", "dr", "prof", "sr", "jr", "st", "vs", "etc",
        "eg", "ie", "al", "ed", "pp", "fig", "no", "vol", "ch", "sec",
        "approx", "dept", "est", "min", "max", "inc", "ltd", "co", "corp",
        "ave", "blvd", "jan", "feb", "mar", "apr", "jun", "jul", "aug",
        "sep", "sept", "oct", "nov", "dec", "us", "uk", "eu", "un", "usa",
        "ny", "dc", "la", "tv", "am", "pm", "bc", "ad", "ph", "phd", "md",
        "mba", "ceo", "cfo", "nasa"
    };
    for (const char* w : ab) if (tok == w) return true;
    return false;
}
static void TtsSplitSentences(const std::string& text, std::vector<std::string>& out,
                              std::vector<TtsSentSpan>* spans = nullptr) {
    size_t n = text.size();
    size_t a = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];
        bool cut = false;
        if (c == '\n') cut = true;
        else if (c == '.' || c == '!' || c == '?') {
            size_t k = i + 1;
            while (k < n && (text[k] == '"' || text[k] == '\'' || text[k] == ')'
                             || text[k] == '\r')) k++;
            cut = (k >= n || (unsigned char)text[k] <= ' ');   // "3.14" holds
            if (cut && c == '.' && !(k < n && text[k] == '\n')) {
                // a period with air after it may still be mid-sentence air:
                // an initial, an abbreviation, the digest's "1." markers. A
                // paragraph break cuts regardless - the voice breathes there.
                if (TtsAbbrevDot(text, i, a)) cut = false;
            }
        } else if (c == 0xe2 && i + 2 < n &&                   // U+2026, the …
                   (unsigned char)text[i + 1] == 0x80 &&       // ellipsis in utf-8
                   (unsigned char)text[i + 2] == 0xa6) {
            i += 2; cut = true;
        }
        if (!cut) continue;
        size_t e = i + 1;
        while (a < e && (unsigned char)text[a] <= ' ') a++;
        std::string s = text.substr(a, e - a);
        while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
        if (!s.empty()) {
            out.push_back(s);
            if (spans) spans->push_back({ a, a + s.size() });   // the raw seat the
        }                                // played audio walks back to the words by
        a = i + 1;
    }
    if (a < n) {
        while (a < n && (unsigned char)text[a] <= ' ') a++;
        std::string s = text.substr(a);
        while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
        if (!s.empty()) {
            out.push_back(s);
            if (spans) spans->push_back({ a, a + s.size() });
        }
    }
}
// a line whose middle hides ". X" may be split by piper itself - an abbrevi-
// ation the sentence kept, a list marker it rides: between its own pieces the
// pipe goes quiet just like a line's end, so those lines wait longer before
// the quiet is believed (a false end only bends the map, never the audio)
static bool TtsRiskyLine(const std::string& s) {
    for (size_t i = 0; i + 2 < s.size(); i++)
        if (s[i] == '.' && (s[i + 1] == ' ' || s[i + 1] == '\t')
            && (unsigned char)s[i + 2] >= 0x41) return true;
    return false;
}
// the session's own speaking rate: complete sentences' text chars over their
// audio bytes. The generating sentence's seat and the pause's seat both walk
// by it - a sentence's own span is unground until its last byte lands, and
// mapping a partial stream across its full extent was exactly the leap that
// carried the pause from the word the ear sat on to somewhere else entirely.
static double TtsCharsPerByteSnap(const std::vector<unsigned char>& genC,
                                  const std::vector<TtsSentGen>& gen,
                                  const std::vector<TtsSentSpan>& stxt) {
    long long bytes = 0;
    size_t chars = 0;
    for (size_t k = 0; k < gen.size() && k < stxt.size() && k < genC.size(); k++) {
        if (!genC[k] || gen[k].b <= gen[k].a) continue;
        bytes += (long long)(gen[k].b - gen[k].a);
        chars += (stxt[k].b - stxt[k].a);
    }
    if (bytes < 30000) return 0.0;    // under ~0.7s of audio: too little to trust
    return (double)chars / (double)bytes;
}
static double TtsFallbackCpb(unsigned rate) {   // ~14 spoken chars a second -
    return (rate >= 8000) ? 14.0 / ((double)rate * 2.0) : 14.0 / 44100.0;
}

// ---- the audio queue ------------------------------------------------------
static void TtsQueuePush(const unsigned char* p, size_t n) {
    while (n) {
        if (!g_tts.fill) {                              // a free buffer, or the
            TtsBuf* got = nullptr;                      // device itself paces us
            for (int k = 0; k < g_tts.nbuf && !got; k++) {
                TtsBuf& b = g_tts.buf[(g_tts.curBuf + k) % g_tts.nbuf];
                if (b.h.dwFlags & WHDR_INQUEUE) continue;
                if (b.prepared && (b.h.dwFlags & WHDR_DONE)) {
                    waveOutUnprepareHeader(g_tts.hwo, &b.h, sizeof b.h);
                    b.prepared = false;
                }
                if (!(b.h.dwFlags & WHDR_INQUEUE) && !b.prepared) {
                    ZeroMemory(&b.h, sizeof b.h);
                    b.h.lpData = (LPSTR)b.d;
                    b.h.dwBufferLength = 0;
                    waveOutPrepareHeader(g_tts.hwo, &b.h, sizeof b.h);
                    b.prepared = true;
                    g_tts.curBuf = (int)((&b - g_tts.buf) + 1) % g_tts.nbuf;
                    got = &b;
                }
            }
            if (!got) {                                 // every buffer is on the
                Sleep(20);                              // air: the playback rate
                TtsPollPlayed();                        // is the pacing valve - and
                if (g_tts.stopReq) return;              // the light's position
                continue;                               // keeps breathing here too
            }
            g_tts.fill = got;
        }
        size_t room = (size_t)TTS_BUFSZ - g_tts.fill->h.dwBufferLength;
        size_t c = min(room, n);
        if (!c) {                                       // this one is full:
            waveOutWrite(g_tts.hwo, &g_tts.fill->h, sizeof g_tts.fill->h);
            g_tts.fill = nullptr;
            continue;
        }
        memcpy(g_tts.fill->d + g_tts.fill->h.dwBufferLength, p, c);
        g_tts.fill->h.dwBufferLength += (DWORD)c;
        p += c; n -= c;
        if (g_tts.fill->h.dwBufferLength >= (DWORD)TTS_BUFSZ) {
            waveOutWrite(g_tts.hwo, &g_tts.fill->h, sizeof g_tts.fill->h);
            g_tts.fill = nullptr;
        }
    }
}
static void TtsQueueFlush() {                           // the partial buffer goes
    if (g_tts.fill && g_tts.fill->h.dwBufferLength) {   // to the air as it stands
        waveOutWrite(g_tts.hwo, &g_tts.fill->h, sizeof g_tts.fill->h);
    } else if (g_tts.fill) {
        waveOutUnprepareHeader(g_tts.hwo, &g_tts.fill->h, sizeof g_tts.fill->h);
        g_tts.fill->prepared = false;
    }
    g_tts.fill = nullptr;
}
static void TtsPollPlayed() {
    if (!g_tts.hwo) return;
    MMTIME mm{};
    mm.wType = TIME_SAMPLES;
    if (waveOutGetPosition(g_tts.hwo, &mm, sizeof mm) != MMSYSERR_NOERROR) return;
    // the driver answers in the format IT keeps: most answer samples, some
    // answer bytes, a few milliseconds - and the position MUST walk, or the
    // light freezes on the first word and every stop thinks nothing played
    if (mm.wType == TIME_SAMPLES)
        g_tts.playedBytes = (long long)mm.u.sample * 2;
    else if (mm.wType == TIME_BYTES)
        g_tts.playedBytes = (long long)mm.u.cb;
    else if (mm.wType == TIME_MS)
        g_tts.playedBytes = (long long)mm.u.ms * (long long)g_tts.rate * 2 / 1000;
}
// the definition the top promised: playing, plus the epoch the page's light
// rebases on and the done that takes the light out at the read's own end; a
// resume road rides its fullText along - a page whose map died (a rebuild, a
// reopen) rebuilds the light's ground from the very words the voice wears
static void TtsPostState(bool playing, bool done, const std::string& text) {
    AiEv* e = AiEvMake(AIEV_TTS_STATE);
    e->flag = playing;
    e->d = done ? 1.0 : 0.0;                 // the read finished to the end -
                                             // the page's walking light goes out
    e->a = text;
    {
        std::lock_guard<std::mutex> lk(g_tts.mx);
        e->gen = (unsigned long long)g_tts.epoch;   // the text session's id: the
    }                                         // page only follows its own read
    AiPost(e);
}
// the read's silence, one law for every road out (a fetch that failed, a
// device that refused, the natural end): a speed change waiting behind the
// beat hushes the "not playing" - the page's ear never leaves the air and its
// light never dies, because the comeback posts the fresh state one beat later
static void TtsStateDown(bool done) {
    bool hush = false;
    {
        std::lock_guard<std::mutex> lk(g_tts.mx);
        hush = g_tts.spdPend && !done;         // a comeback is already waiting
        if (done) g_tts.spdPend = false;       // the read is over: no comeback
    }                                          // can follow - the wheel's wish
    if (!hush) TtsPostState(false, done);      // dies with it
}
static void TtsAudioDown() {                            // the session's whole
    if (g_tts.fill) TtsQueueFlush();                    // audio road, torn down
    if (g_tts.hwo) {
        waveOutReset(g_tts.hwo);
        for (int k = 0; k < g_tts.nbuf; k++) {
            if (g_tts.buf[k].prepared)
                waveOutUnprepareHeader(g_tts.hwo, &g_tts.buf[k].h, sizeof g_tts.buf[k].h);
            g_tts.buf[k].prepared = false;
            if (g_tts.buf[k].d) { free(g_tts.buf[k].d); g_tts.buf[k].d = nullptr; }
        }
        waveOutClose(g_tts.hwo);
        g_tts.hwo = nullptr;
    }
    g_tts.fill = nullptr;
}
static void TtsProcDown() {
    if (g_tts.proc) {
        TerminateProcess(g_tts.proc, 0);
        WaitForSingleObject(g_tts.proc, 2000);
        CloseHandle(g_tts.proc); g_tts.proc = nullptr;
    }
    if (g_tts.inWr) { CloseHandle(g_tts.inWr); g_tts.inWr = nullptr; }
    if (g_tts.outRd) { CloseHandle(g_tts.outRd); g_tts.outRd = nullptr; }
}

// the paused word's own start: a seat INSIDE a word walks back to that word's
// own first character - the comeback replays the word the ear was sitting in,
// it does not skip it - and a seat on the gap between words walks forward to
// the next one. Either way piper re-speaks from a clean word, never a syllable.
static size_t TtsSnapWordStart(const std::string& s, size_t pos, size_t end) {
    auto cont = [](unsigned char c) { return (c & 0xC0) == 0x80; };
    auto word = [](unsigned char c) { return (c & 0x80) || c == '_' || isalnum(c); };
    size_t p = pos;
    if (p >= end) return end;
    while (p < end && cont((unsigned char)s[p])) p++;      // land on a lead byte
    if (p >= end) return end;
    unsigned char c0 = (unsigned char)s[p];
    unsigned char prev = p ? (unsigned char)s[p - 1] : (unsigned char)' ';
    if (word(c0) && word(prev)) {                          // inside a word: back to
        while (p > 0) {                                    // its own start
            size_t q = p - 1;
            while (q > 0 && cont((unsigned char)s[q])) q--;   // the char's lead byte
            if (!word((unsigned char)s[q])) break;
            p = q;
        }
        return p;
    }
    if (word(c0)) return p;                                // already a word's start
    while (p < end) {                                      // on a gap: the next word
        unsigned char c = (unsigned char)s[p];
        unsigned char prv = p ? (unsigned char)s[p - 1] : (unsigned char)' ';
        if (word(c) && !word(prv)) return p;               // a word's own start
        p++;
        while (p < end && cont((unsigned char)s[p])) p++;  // skip the char's tail
    }
    return end;                                            // no word ahead
}

// one session: from the first sentence still unheard to the last, or until
// stopReq. Everything here lives on the worker thread. The stop flag is NOT
// reset here - the callers clear it BEFORE they arm g_ttsPlaying, so a stop
// pressed from that moment on belongs to THIS session and breaks it. withText
// (a comeback's road) rides the read's own words on the state post, so a page
// that lost its map can rebuild the light's ground from them.
static void TtsSession(const std::vector<std::string>& sents, int startIdx,
                       bool withText = false) {
    g_tts.generated = 0;
    g_tts.playedBytes = 0;
    double spd;
    {
        std::lock_guard<std::mutex> lk(g_tts.mx);
        spd = g_tts.speed;                     // the picker's own pace, snapshot
        if (!(spd >= 0.5 && spd <= 2.5)) spd = 1.0;   // NaN and out-laws both 1x
        g_tts.gen.assign(sents.size(), TtsSentGen{});
        g_tts.genC.assign(sents.size(), 0);
        g_tts.resumeIdx = -1;
        g_tts.started = true;
        g_tts.curStart = startIdx;           // the position map's own ground: a
    }                                        // resume walks the same full text

    // the engine and the voice: the machine's own, or the one-time fetch
    bool ok = TtsEnsureEngine();
    if (ok) ok = TtsEnsureVoice(TtsVoiceForLang(g_tts.lang));
    if (ok) g_tts.rate = TtsRateOf(g_tts.model);
    if (g_tts.stopReq) ok = false;
    if (!ok) {
        if (!g_tts.stopReq)                    // a stop that broke the fetch is
            TtsPostToast("The Piper voice engine could not be prepared - check the "   // silence, not an error
                         "connection and press Play again. (The files download once "
                         "and stay in Docsy2\\Voices.)");
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            g_tts.resumeIdx = startIdx;
        }
        TtsStateDown(false);
        g_ttsPlaying = false;
        g_tts.stopReq = false;
        return;
    }

    // the audio device: one open per session, the voice's own rate
    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 1;
    wf.nSamplesPerSec = g_tts.rate;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 2;
    wf.nAvgBytesPerSec = g_tts.rate * 2;
    if (waveOutOpen(&g_tts.hwo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        TtsPostToast("The audio device would not open - nothing else is holding it?");
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            g_tts.resumeIdx = startIdx;
        }
        TtsStateDown(false);
        g_ttsPlaying = false;
        g_tts.stopReq = false;
        return;
    }
    for (int k = 0; k < g_tts.nbuf; k++) {
        g_tts.buf[k].d = (unsigned char*)malloc(TTS_BUFSZ);
        g_tts.buf[k].prepared = false;
    }

    // the engine process: text rides stdin, raw PCM rides stdout
    SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
    HANDLE outWr = nullptr, inRd = nullptr;
    if (!CreatePipe(&g_tts.outRd, &outWr, &sa, 0) ||
        !CreatePipe(&inRd, &g_tts.inWr, &sa, 0)) {
        TtsPostToast("The voice engine's pipes would not open.");
        TtsAudioDown();
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            g_tts.resumeIdx = startIdx;
        }
        TtsStateDown(false);
        g_ttsPlaying = false;
        g_tts.stopReq = false;
        return;
    }
    SetHandleInformation(g_tts.outRd, HANDLE_FLAG_INHERIT, 0);   // our ends stay ours
    SetHandleInformation(g_tts.inWr, HANDLE_FLAG_INHERIT, 0);
    // stderr gets its own file, never the audio pipe: the runtime's warnings
    // would land in the PCM stream as noise the ear hears
    HANDLE errF = CreateFileW((WxAppDataDir(L"Voices") + L"\\piper-stderr.log").c_str(),
                              FILE_APPEND_DATA, FILE_SHARE_READ, &sa, OPEN_ALWAYS, 0, nullptr);
    if (errF == INVALID_HANDLE_VALUE)
        errF = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa,
                           OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inRd; si.hStdOutput = outWr; si.hStdError = errF;
    std::wstring cl = L"\"" + g_tts.exe + L"\" --model \"" + g_tts.model +
                      L"\" --output-raw";
    if (spd > 1.005 || spd < 0.995) {              // 1x keeps the voice json's own
        wchar_t ls[40];                            // length_scale; the picker only
        swprintf(ls, 40, L"%.3f", 1.0 / spd);      // bends it off its ground
        cl += L" --length-scale ";
        cl += ls;
    }
    std::vector<wchar_t> clm(cl.begin(), cl.end());
    clm.push_back(0);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, clm.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        TtsPostToast("The Piper engine would not start (is the antivirus holding it?).");
        CloseHandle(outWr); CloseHandle(inRd);
        if (errF != INVALID_HANDLE_VALUE) CloseHandle(errF);
        g_tts.inWr = nullptr; g_tts.outRd = nullptr;
        TtsProcDown(); TtsAudioDown();
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            g_tts.resumeIdx = startIdx;
        }
        TtsStateDown(false);
        g_ttsPlaying = false;
        g_tts.stopReq = false;
        return;
    }
    CloseHandle(outWr); CloseHandle(inRd);
    if (errF != INVALID_HANDLE_VALUE) CloseHandle(errF);
    g_tts.proc = pi.hProcess;                          // the thread handle rides
    CloseHandle(pi.hThread);                           // with the process object

    // the "on the air" word goes out HERE - the engine, the voice and the
    // device all stand, so the first tick the page reads already has sound
    // behind it: a first-ever play's fetch (the engine and the voice come
    // down once) no longer parks the light on the first word while the
    // machine downloads, and the state, the light and the ear start together
    std::string announce;
    if (withText) {
        std::lock_guard<std::mutex> lk(g_tts.mx);
        announce = g_tts.fullText;             // the comeback's own words: a
    }                                          // page that lost its map rebuilds
    TtsPostState(true, false, announce);

    // the pump: sentence by sentence, the stream's own pace pacing the queue.
    // A sentence is done when the pipe has gone quiet after speaking - piper
    // then sits blocked on its stdin, so the quiet IS the sentence's end.
    int sentIdx = startIdx;
    const DWORD idle = 150;
    bool died = false;
    for (; sentIdx < (int)sents.size(); sentIdx++) {
        if (g_tts.stopReq) break;
        // a line piper may split itself ("1. First...", a kept abbreviation)
        // goes quiet between its own pieces: believe the quiet only after a
        // longer wait there, and pipeline early if the device runs dry - a
        // short idle bends the map a little, a dry device stutters out loud
        const DWORD lineIdle = TtsRiskyLine(sents[sentIdx]) ? 500 : idle;
        bool wasQuiet = false;                     // the stop landed after the
                                                   // line's own audio was done
        bool pumped = false;                       // the floor made us pipeline
        size_t genA = (size_t)g_tts.generated;
        std::string line = sents[sentIdx] + "\n";
        DWORD wrote = 0;
        if (!WriteFile(g_tts.inWr, line.data(), (DWORD)line.size(), &wrote, nullptr)
            || wrote != (DWORD)line.size()) {          // the engine died under us
            died = true;
            {
                std::lock_guard<std::mutex> lk(g_tts.mx);
                g_tts.gen[sentIdx].a = genA;
                g_tts.gen[sentIdx].b = (size_t)g_tts.generated;
                if (g_tts.resumeIdx < 0) g_tts.resumeIdx = sentIdx;
            }
            break;
        }
        long long since = 0;
        unsigned long long lastData = GetTickCount64();
        for (;;) {                                      // this sentence's audio,
            if (g_tts.stopReq) {                        // until the pipe goes quiet
                wasQuiet = (since > 0 && GetTickCount64() - lastData > lineIdle);
                break;
            }
            DWORD avail = 0;
            if (PeekNamedPipe(g_tts.outRd, nullptr, 0, nullptr, &avail, nullptr) && avail) {
                unsigned char chunk[16384];
                DWORD got = 0;
                if (ReadFile(g_tts.outRd, chunk, min(avail, (DWORD)sizeof chunk),
                             &got, nullptr) && got) {
                    TtsQueuePush(chunk, got);
                    g_tts.generated += got;
                    since += got;
                    TtsPollPlayed();               // fresh position even mid-burst:
                    lastData = GetTickCount64();   // the light walks while piper works
                }
            } else {
                TtsPollPlayed();
                if (g_tts.proc) {                       // an early exit is a death:
                    DWORD code = 0;                     // a live piper stays blocked
                    if (GetExitCodeProcess(g_tts.proc, &code)           // on stdin
                        && code != STILL_ACTIVE) {
                        DWORD avail2 = 0;
                        if (!PeekNamedPipe(g_tts.outRd, nullptr, 0, nullptr,
                                           &avail2, nullptr) || !avail2) {
                            died = true;
                            break;
                        }
                    }
                }
                if (since > 0 && GetTickCount64() - lastData > lineIdle) break;
                if (since > 0 && lineIdle > idle                       // the device's
                    && (long long)g_tts.generated - (long long)g_tts.playedBytes
                        < (long long)g_tts.rate * 3 / 5) {   // headroom fell under
                    pumped = true; break;                    // ~300ms of audio
                }
                Sleep(15);
            }
        }
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            g_tts.gen[sentIdx].a = genA;
            g_tts.gen[sentIdx].b = (size_t)g_tts.generated;
            // the sentence's audio is fully its own only when the voice said
            // its last byte: a stop, a death or an early pipeline leave the
            // span unground - the mapping walks those by the measured rate
            if (sentIdx < (int)g_tts.genC.size())
                g_tts.genC[sentIdx] =
                    (!died && !pumped && (!g_tts.stopReq || wasQuiet)) ? 1 : 0;
            if (died && g_tts.resumeIdx < 0)
                g_tts.resumeIdx = sentIdx;              // the sentence it died inside
        }
        if (g_tts.stopReq || died) break;
    }
    TtsQueueFlush();

    // why the pump stopped: a stop keeps its resume point - the first sentence
    // whose audio the played position has not walked past, NOT yet generated
    // counting as unheard (piper pauses between sentences, and in that gap
    // every generated second can already be on the air - F in that window
    // used to find no unheard sentence and take the whole read down). The
    // point is the paused WORD's byte seat, not the sentence's start: F comes
    // back to where it left, it does not replay the sentence. A sentence the
    // voice had not finished maps its seat by the session's measured rate -
    // its own unground span once stretched a partial stream across the whole
    // sentence and carried the pause far past the word the ear sat on.
    if (g_tts.stopReq) {
        TtsPollPlayed();
        long long pb = g_tts.playedBytes;
        int resume = -1;
        size_t rpos = 0;
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            double cpb = TtsCharsPerByteSnap(g_tts.genC, g_tts.gen, g_tts.stxt);
            if (cpb <= 0.0) cpb = TtsFallbackCpb(g_tts.rate);
            for (int j = startIdx; j < (int)sents.size(); j++) {
                bool ungen = (j >= (int)g_tts.gen.size()) || g_tts.gen[j].b == 0;
                bool partial = (j >= (int)g_tts.genC.size()) || !g_tts.genC[j];
                if (ungen || g_tts.gen[j].b > (size_t)pb) {
                    resume = j;                         // unheard: it is the point
                    size_t sa = (j < (int)g_tts.stxt.size()) ? g_tts.stxt[j].a : 0;
                    size_t sb = (j < (int)g_tts.stxt.size()) ? g_tts.stxt[j].b : sa;
                    if (ungen) {
                        rpos = sa;                      // nothing of it was spoken
                    } else if (partial) {
                        double into = (double)pb - (double)g_tts.gen[j].a;
                        if (into < 0) into = 0;
                        size_t bp = sa + (size_t)(into * cpb);   // rate-ground
                        if (bp >= sb) bp = sb > sa ? sb - 1 : sa;
                        rpos = bp;                      // the pause's own seat
                    } else {
                        size_t a = g_tts.gen[j].a, b = g_tts.gen[j].b;
                        double f = (b > a) ? ((double)pb - (double)a)
                                             / (double)(b - a) : 0.0;
                        if (f < 0) f = 0;
                        if (f > 1) f = 1;
                        size_t bp = sa + (size_t)(f * (double)(sb - sa));
                        if (bp >= sb) bp = sb > sa ? sb - 1 : sa;
                        rpos = bp;                      // the pause's own seat
                    }
                    break;
                }
            }
            g_tts.resumeIdx = (resume >= 0 && resume < (int)sents.size()) ? resume : -1;
            g_tts.resumePos = (g_tts.resumeIdx >= 0) ? rpos : 0;
            if (g_tts.resumeIdx < 0) g_tts.started = false;   // the tail was the end
        }
    } else if (!died) {
        // natural finish: let the last buffers play out, then the session is
        // over - F has nothing to come back to
        for (int k = 0; k < 400; k++) {
            bool anyIn = false;
            for (int b = 0; b < g_tts.nbuf; b++)
                if (g_tts.buf[b].h.dwFlags & WHDR_INQUEUE) anyIn = true;
            if (!anyIn) break;
            TtsPollPlayed();
            if (g_tts.stopReq) break;
            Sleep(30);
        }
        std::lock_guard<std::mutex> lk(g_tts.mx);
        g_tts.resumeIdx = -1;
        g_tts.started = false;
    } else {
        // a dead engine: the voice's files may be incomplete - say so, the
        // machine keeps the resume point and the next F retries the sentence
        TtsPostToast("The voice engine stopped early - its files in "
                     "Docsy2\\Voices may be incomplete.");
    }

    TtsProcDown();
    TtsAudioDown();
    {
        bool done = false;
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            done = (g_tts.resumeIdx < 0);          // nothing to come back to: the
        }                                          // read reached the digest's end
        TtsStateDown(done);                        // a waiting speed change hushes
    }                                              // the pause - the comeback speaks
    g_ttsPlaying = false;
    g_tts.stopReq = false;                             // the stop has landed: the
                                                       // next F is a fresh resume
}

// the comeback: from the session's own resume point (the paused word, snapped
// back into its own start), at the picker's pace. userAsk speaks the toasts -
// an AUTOMATIC comeback (a speed picked on the air) stays silent and just
// plays. All spans stay in the full text's own coordinates, so the page's
// light keeps its map and walks on from the very word it froze on.
static void TtsResumeFromPause(bool userAsk) {
    bool landing = false;
    {
        std::lock_guard<std::mutex> lk(g_tts.mx);
        landing = g_tts.stopReq;                // a stop is still winding down:
    }                                           // this resume waits for the next
    if (landing || g_ttsPlaying) return;
    std::vector<std::string> olds;
    std::vector<TtsSentSpan> ostxt;
    std::string full;
    int from = -1;
    size_t rpos = 0;
    bool ever = false;
    {
        std::lock_guard<std::mutex> lk(g_tts.mx);
        olds = g_tts.sents;
        ostxt = g_tts.stxt;
        full = g_tts.fullText;
        from = g_tts.resumeIdx;
        rpos = g_tts.resumePos;
        ever = g_tts.started;
    }
    if (!ever || olds.empty()) {
        if (userAsk)
            TtsPostToast("You have no point to resume from because you "
                         "didn't start it - click a word in the summary "
                         "and press Play.");
        return;
    }
    if (from < 0 || from >= (int)olds.size()) {
        if (userAsk)
            TtsPostToast("Nothing to play - the reading already finished "
                         "to the end.");
        return;
    }
    // the comeback continues at the PAUSED WORD: the sentence it stopped
    // inside is re-spoken from the snapped word - its remainder only - and
    // every later sentence rides whole. Without a usable map the whole
    // sentence list rides again, the old law.
    std::vector<std::string> rs;
    std::vector<TtsSentSpan> rsp;
    if (from < (int)ostxt.size() && ostxt[from].b > ostxt[from].a
        && full.size()) {
        size_t cap = ostxt[from].b;
        size_t snap = (rpos < ostxt[from].a || rpos >= cap)
                    ? ostxt[from].a : rpos;
        snap = TtsSnapWordStart(full, snap, cap);
        if (snap < cap) {
            rs.push_back(full.substr(snap, cap - snap));
            rsp.push_back({ snap, cap });
        }
        for (int j = from + 1;
             j < (int)olds.size() && j < (int)ostxt.size(); j++) {
            rs.push_back(olds[j]);
            rsp.push_back(ostxt[j]);
        }
    } else {
        for (int j = from; j < (int)olds.size(); j++) {
            rs.push_back(olds[j]);
            rsp.push_back(j < (int)ostxt.size()
                          ? ostxt[j] : TtsSentSpan{ 0, 0 });
        }
    }
    if (rs.empty()) {
        // the pause sat on the read's last word: nothing is left unheard -
        // the read is over. A user ask says so; an automatic comeback (the
        // speed's own wind-down hushed the pause) must end the read OUT LOUD,
        // or the page's ear and light never learn the voice went home
        bool over = false;
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            g_tts.resumeIdx = -1;
            g_tts.started = false;
            over = !userAsk;
        }
        if (over) TtsPostState(false, true);
        else
            TtsPostToast("Nothing to play - the reading already "
                         "finished to the end.");
        return;
    }
    {
        std::lock_guard<std::mutex> lk(g_tts.mx);
        g_tts.sents = rs;
        g_tts.stxt = rsp;               // the comeback's own list -
                                        // fullText never moves, so
                                        // the spans stay true
    }
    g_tts.stopReq = false;              // the same law the play speaks:
    g_ttsPlaying = true;                // a stop from here breaks THIS
    TtsSession(rs, 0, true);            // comeback, not the next one - and
}                                       // the words ride the state post

// the worker: one thread for the app's lifetime, commands off the flag, the
// UI never blocking behind a download or a kill
static void TtsWorker() {
    for (;;) {
        int cmd = 0;
        std::string text, lang;
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            cmd = g_tts.cmd;
            if (cmd == 1) {
                text = g_tts.playText; lang = g_tts.playLang;
                g_tts.playText.clear(); g_tts.playLang.clear();
            }
            g_tts.cmd = 0;
        }
        if (cmd == 1) {                                 // play: a brand-new session
            std::vector<std::string> sents;
            std::vector<TtsSentSpan> spans;
            TtsSplitSentences(text, sents, &spans);
            if (sents.empty()) {
                TtsPostToast("There is no text to read - generate a summary first.");
            } else {
                {
                    std::lock_guard<std::mutex> lk(g_tts.mx);
                    g_tts.sents = sents;
                    g_tts.stxt = spans;                 // the position map rides with
                    g_tts.fullText = text;              // the words it maps
                    g_tts.lang = lang;
                    // the epoch was born at the ASK: SumTtsPlay bumped it and
                    // the ack named it to the page before any state or tick
                    // could race the bind - a resume keeps the old one
                }
                g_tts.stopReq = false;                  // cleared BEFORE the air flag:
                                                        // a stop from this moment on
                                                        // belongs to the read that is
                                                        // about to start and breaks it
                g_ttsPlaying = true;
                TtsSession(sents, 0);
            }
        } else if (cmd == 2) {                          // stop: F's silence - and
            if (g_ttsPlaying) g_tts.stopReq = true;     // only a live session takes
                                                        // it (a stale flag here would
                                                        // eat every later resume)
        } else if (cmd == 3) {                          // resume: F's comeback
            TtsResumeFromPause(true);
        }
        // the speed wheel's own comeback: a pick that landed ON THE AIR wound
        // the session down at the ear's word - the next beat carries the read
        // on at the new pace without a user F, and the page's light never
        // heard the beat of silence between them
        bool pend = false;
        {
            std::lock_guard<std::mutex> lk(g_tts.mx);
            pend = g_tts.spdPend && !g_ttsPlaying;
            g_tts.spdPend = false;
        }
        if (pend) TtsResumeFromPause(false);
        Sleep(40);
    }
}
static void TtsEnsureWorker() {
    std::lock_guard<std::mutex> lk(g_tts.mx);
    if (!g_tts.thUp) {
        g_tts.thUp = true;
        std::thread([]() { TtsWorker(); }).detach();
    }
}

// ---- the UI thread's own roads --------------------------------------------
// The worker lives INSIDE a session while a read is on the air - a command
// queued on the flag would wait out the whole read. Every road therefore sets
// stopReq straight onto the live session: the pump sees it inside 150ms, the
// audio tears down, and the worker's own loop picks the queued command up on
// the very next beat. That is why F answers instantly and a second Play
// replaces the running read instead of queueing behind it - and a speed pick
// re-arms the read the same way, with the comeback behind it.
static void SumTtsPlay(const std::string& text, const std::string& lang, double speed) {
    TtsEnsureWorker();
    std::lock_guard<std::mutex> lk(g_tts.mx);
    if (!(speed >= 0.5 && speed <= 2.5)) speed = 1.0;   // NaN and out-laws both 1x
    if (g_ttsPlaying) g_tts.stopReq = true;    // the running read yields NOW;
                                               // the queued play takes the beat
    g_tts.spdPend = false;                     // a fresh play beats a pending
                                               // speed: the ask names its own
                                               // start, its own pace
    g_tts.cmd = 1;
    g_tts.playText = text;
    g_tts.playLang = lang;
    g_tts.speed = speed;
    g_tts.epoch++;                             // the session's id is born HERE,
                                               // at the ask: the ack names it
                                               // and the page's map binds before
                                               // any state or tick can race it
}
static void SumTtsStop() {
    TtsEnsureWorker();
    std::lock_guard<std::mutex> lk(g_tts.mx);
    g_tts.spdPend = false;                     // the hand outranks the wheel: a
                                               // stop lands even inside a speed
                                               // change's own beat of silence
    if (g_ttsPlaying) g_tts.stopReq = true;    // straight onto the live pump -
                                               // a queued stop would wait out
                                               // the whole read (F's dead key)
    else g_tts.cmd = 2;                        // nothing on the air: the next
}                                              // beat answers it anyway
static void SumTtsResume(double speed) {
    TtsEnsureWorker();
    std::lock_guard<std::mutex> lk(g_tts.mx);
    if (!(speed >= 0.5 && speed <= 2.5)) speed = 1.0;
    if (g_ttsPlaying) g_tts.stopReq = true;    // the page's state went stale:
                                               // an F meant to stop still takes
                                               // the voice down
    else { g_tts.cmd = 3; g_tts.speed = speed; }
}
// the wheel turning under a live read: the pace files away, the ear's word is
// kept, and the read re-arms itself at the new pace on the worker's next beat
// - no F, no re-play asked. On silence the pick just files (the next play or
// F-resume wears it, as it always has)
static void SumTtsSpeed(double speed) {
    TtsEnsureWorker();
    std::lock_guard<std::mutex> lk(g_tts.mx);
    if (!(speed >= 0.5 && speed <= 2.5)) speed = 1.0;   // NaN and out-laws both 1x
    g_tts.speed = speed;
    if (g_ttsPlaying && !g_tts.stopReq) {      // a stop already winding down (an
        g_tts.spdPend = true;                  // F's pause, a replacing play)
        g_tts.stopReq = true;                  // owns this beat: the pick files
    }                                          // for the next road - no surprise
}                                              // resume on top of the user's hand
static bool SumTtsPlaying() { return g_ttsPlaying; }

// ---- the walking light's own ground ---------------------------------------
// The played PCM names the sentence, the sentence's raw span names the place
// in the text, and the utf-8 seat becomes the utf-16 offset the page's DOM map
// reads. A sentence the voice finished maps by its own span; the one piper is
// still speaking maps by the session's measured rate - its bytes cover only a
// prefix of its text, and the old full-span map raced the light through the
// whole sentence while the ear sat near its start. One snapshot per UI tick.
static int TtsUtf16Units(const std::string& s, size_t bytePos) {
    int u = 0;
    size_t i = 0;
    while (i < bytePos && i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        int n = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0) ? 2
              : ((c & 0xF0) == 0xE0) ? 3 : 4;
        if (i + n > s.size()) n = 1;
        i += (size_t)n;
        u += (n == 4) ? 2 : 1;                 // astral planes ride as surrogates
    }
    return u;
}
static bool SumTtsPosSnap(int& epochOut, int& posOut) {
    if (!g_ttsPlaying) return false;
    long long pb;
    std::vector<TtsSentGen> gen;
    std::vector<TtsSentSpan> stxt;
    std::vector<unsigned char> genC;
    std::string text;
    int start, epoch, rate;
    {
        std::lock_guard<std::mutex> lk(g_tts.mx);
        pb = (long long)g_tts.playedBytes;
        gen = g_tts.gen;
        stxt = g_tts.stxt;
        genC = g_tts.genC;
        text = g_tts.fullText;
        start = g_tts.curStart;
        epoch = g_tts.epoch;
        rate = (int)g_tts.rate;
    }
    epochOut = epoch;
    double cpb = TtsCharsPerByteSnap(genC, gen, stxt);
    if (cpb <= 0.0) cpb = TtsFallbackCpb((unsigned)rate);
    int j = -1;                                 // the sentence the ear sits in
    double frac = 0.0;
    for (int k = 0; k < (int)gen.size(); k++)   // a finished sentence: its own
        if (gen[k].b > (size_t)pb && gen[k].b > gen[k].a
            && k < (int)genC.size() && genC[k]) { j = k; break; }
    if (j < 0) {
        // the generating region: the sentence whose bytes the device is
        // walking through (its span unground), or the first one piper has not
        // spoken yet. The measured rate carries the light through it - the
        // old map found nothing here and parked the light on the last
        // finished word for as long as the voice kept working.
        int n = -1;
        for (int k = 0; k < (int)gen.size(); k++) {
            if (gen[k].b > (size_t)pb && gen[k].b > gen[k].a) { n = k; break; }
            if (gen[k].b == 0) { n = k; break; }
        }
        if (n >= 0) {
            j = n;
            long long prevEnd = (n > 0) ? (long long)gen[n - 1].b : 0;
            double into = (double)pb - (double)prevEnd;
            if (into < 0) into = 0;
            if (n < (int)stxt.size() && stxt[n].b > stxt[n].a)
                frac = into * cpb / (double)(stxt[n].b - stxt[n].a);
        } else {
            for (int k = (int)gen.size() - 1; k >= 0; k--)   // played past everything
                if (gen[k].b > gen[k].a) { j = k; frac = 1.0; break; }   // generated
            if (j < 0) j = (start >= 0 && start < (int)gen.size()) ? start : 0;
        }
    }
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    int pos = 0;
    if (j >= 0 && j < (int)stxt.size() && stxt[j].b > stxt[j].a) {
        size_t sa = stxt[j].a, sb = stxt[j].b;
        size_t bp = sa + (size_t)(frac * (double)(sb - sa));   // chars walk with
        if (bp >= text.size() && text.size()) bp = text.size() - 1;   // the voice
        pos = TtsUtf16Units(text, bp);
    }
    posOut = pos;
    return true;
}
static int SumTtsEpoch() {
    std::lock_guard<std::mutex> lk(g_tts.mx);
    return g_tts.epoch;
}
