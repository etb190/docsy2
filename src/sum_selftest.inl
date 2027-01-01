// ---------------------------------------------------------------------------
// Headless summarizer self-test: docsy --sumtest [out=path]
//
// Drives the summary popup's REAL road end to end on a real machine - the
// one road every local battery stubs. The batteries inject the host's JSON
// by hand, so they are structurally blind to a break in the host's own
// serialization: build 113 shipped a recapSeat assembled as four bare
// numbers - "recapSeat":{8,8,240,140}, an object with no member names -
// invalid JSON. PostWebMessageAsJson dropped the WHOLE init: the page got
// no digest restore, no settings, S.full stayed empty and g did nothing.
// "The summary popup no longer functions, could not test anything" was
// the user's exact report, and every local battery stayed green because
// none of them ever crossed the host's serialization boundary.
//
// This test crosses it. It builds the real window, the real sum webview
// (SumEnsureSeat), the real embedded page, plants the user's exact state
// through the app's own settings road (a saved digest + the 112 artifact
// recap seat), lets the real SumSendInitSeat carry it across, opens the
// recap with g through the page's own keydown road, and lets the recap's
// own pass run through the real host handler and the real AiChatBuffered
// network call. The verdict is read from the live DOM: the init must
// arrive whole (the digest restored, the artifact seat healed), and the
// recap must render real prose.
//
// exit 0 = pass, 1 = fail, 2 = timeout
// ---------------------------------------------------------------------------
int g_stAsks = 0;    // recap-make posts the host handler has run (ai_ui2's
                     // handler bumps it; the report uses it to prove the ask
                     // crossed the boundary even when the pass comes back sad)
bool g_stCtlOk = false;   // the per-doc controls verdict: the live DOM wore
                          // THIS document's own stretch, ceiling, tongue and
                          // persona (and no custom pair), never the app-wide
                          // row another document left - read once, the moment
                          // the init lands, and the final verdict rides it
std::wstring g_stPassLog;   // the recap worker's own timing/verdict, appended
                            // to the report so a slow or failed pass names itself

static struct {
    HWND w = nullptr;
    std::wstring outPath, report;
    bool fin = false;
    int exitCode = 2;
    int phase = 0;             // 0 = building, 1 = g sent, 2 = pass running, 3 = verdict
    int probes = 0;            // phase-1 probes with S.full still empty
} g_st;

static void WxSumTick();       // the timer's poll - defined below the proc

static void WxSumRep(const wchar_t* fmt, ...) {
    wchar_t msg[900]; va_list ap; va_start(ap, fmt);
    _vsnwprintf_s(msg, _TRUNCATE, fmt, ap); va_end(ap);
    g_st.report += msg; g_st.report += L"\r\n";
    WxLogf(L"sumtest: %s", msg);
}
static void WxSumFinish(int code) {
    if (g_st.fin) return;
    g_st.fin = true;
    g_st.exitCode = code;
    {   wchar_t n[64]; swprintf_s(n, L"exit code: %d\r\n", g_st.exitCode); g_st.report += n; }
    if (!g_stPassLog.empty()) { g_st.report += L"\r\n---- the pass's own log ----\r\n" + g_stPassLog + L"\r\n"; }
    std::wstring p = g_st.outPath.empty() ? (WxAppDataDir() + L"\\sumtest.txt") : g_st.outPath;
    size_t sl = p.find_last_of(L'\\');
    if (sl != std::wstring::npos) WxMkdirs(p.substr(0, sl));
    std::string u8 = WxU(g_st.report);
    std::vector<unsigned char> d; const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
    d.insert(d.end(), bom, bom + 3); d.insert(d.end(), u8.begin(), u8.end());
    WxWriteFile(p, d.data(), d.size());
    if (g_st.w) PostMessageW(g_st.w, WM_CLOSE, 0, 0);
}

// the final verdict probe, run inside the live page once prose has landed
static const wchar_t* ST_PROBE =
    L"(function(){"
    L"var el=document.getElementById('recapPop');"
    L"var rb=document.getElementById('recapBody');"
    L"var r=el.getBoundingClientRect();"
    L"var dw=document.getElementById('digestWrap').getBoundingClientRect();"
    L"return JSON.stringify({"
    L"full:(typeof S!=='undefined'&&S.full)?String(S.full).length:0,"
    L"range:(typeof S!=='undefined'&&S.rangePages)||0,"
    L"words:(function(){var w=document.getElementById('words');return w?(parseInt(w.value,10)||0):0;})(),"
    L"lang:((document.getElementById('lang')||{}).value||''),"
    L"genre:((document.getElementById('genre')||{}).value||''),"
    L"custom:(typeof S!=='undefined'&&S.customMode)?1:0,"
    L"shown:el.style.display,"
    L"seat:{x:Math.round(r.left-dw.left),y:Math.round(r.top-dw.top),"
    L"w:Math.round(r.width),h:Math.round(r.height)},"
    L"loading:rb.textContent.indexOf('Writing the recap')>=0,"
    L"body:rb.textContent.trim().slice(0,120)"
    L"});})()";

static void WxSumVerdict(const std::string& j) {
    crxk::J v;
    if (!crxk::JParse(j, v) || v.t != 'o') { WxSumFinish(1); return; }
    const crxk::J* full = v.get("full");
    const crxk::J* shown = v.get("shown");
    const crxk::J* seat = v.get("seat");
    const crxk::J* loading = v.get("loading");
    const crxk::J* body = v.get("body");
    long long f = full && full->t == 'd' ? (long long)full->d : 0;
    bool isShown = shown && shown->t == 's' && shown->s == "flex";
    bool isLoading = loading && loading->t == 'b' && loading->b;   // t=='b' for booleans
    std::string b = body && body->t == 's' ? body->s : "";
    WxSumRep(L"verdict probe: full=%lld shown=%S loading=%S body='%.80S'",
             f, isShown ? L"flex" : L"none", isLoading ? L"yes" : L"no", b.c_str());
    if (seat && seat->t == 'o') {
        const crxk::J* sx = seat->get("x"); const crxk::J* sy = seat->get("y");
        const crxk::J* sw = seat->get("w"); const crxk::J* sh = seat->get("h");
        if (sx && sy && sw && sh)
            WxSumRep(L"healed seat: x=%lld y=%lld w=%lld h=%lld",
                     (long long)sx->d, (long long)sy->d, (long long)sw->d, (long long)sh->d);
    }
    bool ok = f > 100 && isShown && !isLoading && b.size() > 40
              && g_stCtlOk      // the popup's controls wear the document's own
                               // row, not another document's (the leak this
                               // build buries)
              && !(seat && seat->t == 'o'    // never the two-line box the user lived with
                   && seat->get("w") && seat->get("w")->d == 240
                   && seat->get("h") && seat->get("h")->d == 140);
    WxSumRep(L"host handler ran the pass: %s", g_stAsks > 0 ? L"yes" : L"NO - the ask never crossed");
    WxSumRep(L"per-doc controls row: %s", g_stCtlOk ? L"the document's own" : L"FAILED - the app-wide row rode in");
    WxSumRep(ok ? L"VERDICT: PASS - the whole road runs: init whole, digest restored, seat healed, recap rendered"
                : L"VERDICT: FAIL");
    WxSumFinish(ok ? 0 : 1);
}

static LRESULT CALLBACK WxSumTestProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_TIMER:
        if (wp == 1 && !g_st.fin) {
            WxSumRep(L"TIMEOUT after 540s - the pass never came home within its own 8-minute "
                     L"budget (the host handler ran %d ask(s); the pass's own log follows)",
                     g_stAsks);
            WxSumFinish(2);
        }
        if (wp == 3 && !g_st.fin) WxSumTick();
        return 0;
    case WM_APP + 71:   // the AI workers' event pump - the real frame owns it
                        // (main_window.inl); this window IS g.main for the
                        // test's life, so the recap answer's last leg lands
                        // HERE. Build 120's report proved the pass itself
                        // ran (4109ms, ok) and the answer died on this floor:
                        // the case was missing, DefWindowProcW swallowed it,
                        // and the page held the loading line for 540s over an
                        // answer that had already come home.
        AiHandleEvent((AiEv*)lp);
        return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(g_st.exitCode); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// the poll's state machine, every 500ms
static void WxSumTick() {
    if (g_st.fin) return;
    if (!g_sumWeb[SUM_DOC]) return;              // the seat is still building
    if (g_st.phase == 0 && g_sumReady[SUM_DOC]) {
        g_st.phase = 1;   // SumSendInitSeat already ran on "ready"
        WxSumRep(L"phase 1: the page posted ready, init sent - sending g, polling state");
        g_sumWeb[SUM_DOC]->ExecuteScript(
            L"window.dispatchEvent(new KeyboardEvent('keydown',{key:'g',bubbles:true}));",
            nullptr);
        return;
    }
    if (g_st.phase < 1) return;
    // one poll for every state after g: the init's landing, the ask's firing,
    // the pass's landing. Build 115's lesson: a real pass on a short digest
    // can finish between two 500ms probes - the loading line comes and goes
    // unobserved, and a state machine that waits to SEE loading waits forever
    // in silence. So this poll handles every state it finds, and logs a
    // one-liner per probe: silence is impossible.
    g_sumWeb[SUM_DOC]->ExecuteScript(ST_PROBE,
        Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [](HRESULT hr, LPCWSTR res) -> HRESULT {
                if (g_st.fin) return S_OK;
                if (FAILED(hr) || !res) {
                    WxSumRep(L"probe: ExecuteScript refused 0x%08lX", (unsigned long)hr);
                    return S_OK;
                }
                std::string j = WxU(res);
                if (!j.empty() && j.front() == '"') {   // the SDK hands back a JSON string
                    crxk::J s;
                    if (crxk::JParse(j, s) && s.t == 's') j = s.s;
                }
                crxk::J v;
                if (!crxk::JParse(j, v) || v.t != 'o') {
                    WxSumRep(L"probe: unparseable result");
                    return S_OK;
                }
                const crxk::J* fu = v.get("full");
                const crxk::J* ld = v.get("loading");
                const crxk::J* bd = v.get("body");
                long long full = fu && fu->t == 'd' ? (long long)fu->d : 0;
                bool loading = ld && ld->t == 'b' && ld->b;   // crxk::J: booleans are t=='b', not 'd'
                std::string b = bd && bd->t == 's' ? bd->s : "";
                g_st.probes++;
                if (g_st.probes <= 10 || (g_st.probes % 20) == 0)
                    WxSumRep(L"probe #%d: full=%lld loading=%s body='%.60S'",
                             g_st.probes, full, loading ? L"yes" : L"no", b.c_str());
                // the 113 signature: the init never landed - S.full stays empty
                if (full == 0) {
                    if (g_st.probes >= 12) {
                        WxSumRep(L"VERDICT: FAIL - S.full is empty after 12 probes: the init "
                                 L"never crossed the serialization boundary");
                        WxSumFinish(1);
                    }
                    return S_OK;
                }
                // the digest landed: the ask fires now (or already finished -
                // a short digest's pass can beat the next probe; both roads
                // lead to the same verdict below)
                if (g_st.phase == 1) {
                    g_st.phase = 2;
                    WxSumRep(L"phase 2: the init landed (full=%lld) and g opened the recap "
                             L"(host handler has run %d ask(s))", full, g_stAsks);
                    // the per-doc road's own verdict, read off the live DOM
                    // the moment the init lands: the stretch, the word
                    // ceiling, the language, the genre persona and the custom
                    // pair must be THIS document's (40 / 1500 / French / law /
                    // none), never the app-wide row another document left
                    // (60 / 2000 / German / history / 1-40)
                    const crxk::J* pr = v.get("range"), * pw = v.get("words"),
                        * pl = v.get("lang"), * pg = v.get("genre"), * pc = v.get("custom");
                    int rr = pr && pr->t == 'd' ? (int)pr->d : -1;
                    int ww = pw && pw->t == 'd' ? (int)pw->d : -1;
                    int cc = pc && pc->t == 'd' ? (int)pc->d : -1;
                    std::string ll = pl && pl->t == 's' ? pl->s : "";
                    std::string gg = pg && pg->t == 's' ? pg->s : "";
                    g_stCtlOk = (rr == 40 && ww == 1500 && cc == 0 &&
                                 ll == "French" && gg == "law");
                    WxSumRep(L"per-doc controls: range=%d words=%d lang=%S genre=%S custom=%d - %s",
                             rr, ww, ll.c_str(), gg.c_str(), cc,
                             g_stCtlOk ? L"the document's own seat"
                                       : L"LEAKED - another document's row rode in");
                }
                if (loading) return S_OK;   // the pass is running - poll again
                if (b.size() > 40) { WxSumVerdict(j); return S_OK; }   // prose (or a long error)
                if (!b.empty()) {           // a short body: an error the pass wrote
                    WxSumRep(L"VERDICT: FAIL - the body is not prose: '%.80S'", b.c_str());
                    WxSumFinish(1);
                }
                // empty body, not loading: either the ask has not fired yet
                // (openRecap races the probe) or g never opened the recap.
                // Ten quiet probes (~5s) past the init's landing is the line:
                // the host handler counter says which of the two it was.
                if (g_st.probes > 10 && g_st.phase == 2) {
                    WxSumRep(g_stAsks > 0
                        ? L"VERDICT: FAIL - the ask fired but the page shows no loading line"
                        : L"VERDICT: FAIL - g never opened the recap (or the ask never fired)");
                    WxSumFinish(1);
                }
                return S_OK;
            }).Get());
}

static int WxSumTestMain(const std::wstring& out) {
    g_st.outPath = out;
    WNDCLASSEXW wc{ sizeof wc };
    wc.lpfnWndProc = WxSumTestProc; wc.hInstance = g.hinst; wc.lpszClassName = L"DocsySumTest";
    RegisterClassExW(&wc);
    g_st.w = CreateWindowExW(WS_EX_TOOLWINDOW, L"DocsySumTest", L"", WS_POPUP,
                             0, 0, 1000, 700, nullptr, nullptr, g.hinst, nullptr);
    g.main = g_st.w;                     // the overlay seats ride the main frame
    SetTimer(g_st.w, 1, 540000, nullptr);   // the pass itself budgets 8 minutes; the leash covers it
    SetTimer(g_st.w, 3, 500, nullptr);
    SYSTEMTIME st; GetLocalTime(&st);
    WxSumRep(L"Docsy summarizer self-test  %04u-%02u-%02u %02u:%02u:%02u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    WxCleanWebViewEnvVars();
    // plant the user's exact state through the app's own settings road: a
    // saved digest for this run's doc, plus the 112 artifact recap seat.
    // The settings road - not a hand-built JSON - carries it across, so a
    // serialization break in SumSendInitSeat fails this test honestly.
    {
        g.d.n = 3; g.d.path = L"C:\\sumtest-doc.pdf"; g.d.name = L"sumtest-doc.pdf";
        std::string docId = AiDocSessionKey(g.d.path);
        AiSetSetting("summary.digest." + docId,
            "The mill dominates the town. The river turns its wheel, and the arc closes with the flood. "
            "Three sentences so the recap pass has a real digest to distill, long enough to count as a "
            "digest for every gate the page runs on S.full.");
        AiSetSetting("summary.digest." + docId + ".model", "test-model");
        // the 112 artifact, exactly as 112 persisted it: the heal must turn
        // this into the centered default at the first open
        AiSetSetting("summary.recap.x", "8");
        AiSetSetting("summary.recap.y", "8");
        AiSetSetting("summary.recap.w", "240");
        AiSetSetting("summary.recap.h", "140");
        AiSetSetting("summary.recap.enabled", "1");
        // the per-document controls, planted through the same road: this
        // document's own 40-page stretch, 1500 words, French tongue and law
        // persona, and NO custom pair - while the app-wide keys hold another
        // document's row (60 pages, 2000 words, German, history, the custom
        // 1-40 whose length matches this doc's own 40, so a fallback leak
        // would re-arm the C seat on top of it). The phase-2 probe asserts
        // the live DOM wears the document's own row, not the app-wide one.
        AiSetSetting("summary.range." + docId, "40");
        AiSetSetting("summary.words." + docId, "1500");
        AiSetSetting("summary.lang." + docId, "French");
        AiSetSetting("summary.default_genre." + docId, "law");
        AiSetSetting("summary.custom.range." + docId, "-");
        AiSetSetting("summary.range", "60");
        AiSetSetting("summary.words", "2000");
        AiSetSetting("summary.lang", "German");
        AiSetSetting("summary.default_genre", "history");
        AiSetSetting("summary.custom.range", "1-40");
        WxSumRep(L"planted: digest + 112 artifact seat (8,8,240,140) via the settings road");
        WxSumRep(L"planted: the document's own controls (40/1500/French/law/no custom) "
                 L"against the app-wide row (60/2000/German/history/custom 1-40)");
    }
    // the real chain: the seat builds, the page loads from the embedded
    // resource, "ready" fires, SumSendInitSeat runs, g opens, the recap's
    // own pass runs through the real host handler
    SumEnsureSeat(SUM_DOC);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return g_st.exitCode;
}
