// ---------------------------------------------------------------------------
// Headless extension self-test: docsy --exttest <id|store-url> [out=path]
//                            docsy --extdiag
// Runs the exact road a store install runs in the GUI - engine options with
// extensions on, a live profile, the CRX download, the unpack, then
// AddBrowserExtension, then a listing that proves the extension is really
// there - with no window and no user, writes a report, and exits 0 (pass) /
// 1 (failed) / 2 (timed out). CI runs it on a real machine, so "extensions
// always fail" stops being one person's desktop and becomes a fact with an
// HRESULT; a user who can only say "fails" gets one command that says all.
// ---------------------------------------------------------------------------
static struct {
    HWND w = nullptr;
    wrl::ComPtr<ICoreWebView2Controller> ctr;
    std::wstring id, outPath, report;
    bool fin = false;
    int exitCode = 2;
    bool check = false;                // --extcheck: the restart road, not the install road
} g_xt;

static const wchar_t* WxHrName(HRESULT hr) {
    if (hr == S_OK) return L"S_OK";
    if (hr == E_NOINTERFACE) return L"E_NOINTERFACE - this runtime has no extension API (update Microsoft Edge)";
    if (hr == E_ACCESSDENIED) return L"E_ACCESSDENIED - the package carries a '_' name the engine reserves";
    if (hr == E_INVALIDARG) return L"E_INVALIDARG";
    if (hr == E_FAIL) return L"E_FAIL - the engine refused the package (often the Manifest V2 cutoff)";
    if (hr == HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)) return L"ERROR_NOT_SUPPORTED - the engine came up with extensions off";
    if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) return L"ERROR_FILE_NOT_FOUND - manifest.json missing or invalid";
    if (hr == HRESULT_FROM_WIN32(ERROR_INVALID_STATE)) return L"ERROR_INVALID_STATE - the browser process refused extension ops (another instance's engine, machine policy, inherited WEBVIEW2_* env vars, or this runtime build); one engine restart runs automatically";
    return L"";
}
static void WxTestRep(const wchar_t* fmt, ...) {
    wchar_t msg[700]; va_list ap; va_start(ap, fmt);
    _vsnwprintf_s(msg, _TRUNCATE, fmt, ap); va_end(ap);
    g_xt.report += msg; g_xt.report += L"\r\n";
    WxLogf(L"test: %s", msg);
}
static void WxTestFinish(int code) {
    if (g_xt.fin) return;
    g_xt.fin = true;
    g_xt.exitCode = code;
    {   wchar_t n[64]; swprintf_s(n, L"exit code: %d\r\n", code); g_xt.report += n; }
    std::string raw;                                    // the fetch/download steps speak
    {                                                   // only in webext.log: the tail rides along
        WxReadFile(WxAppDataDir() + L"\\webext.log", raw);
        std::wstring p = g_xt.outPath.empty() ? (WxAppDataDir() + L"\\exttest.txt") : g_xt.outPath;
        if (raw.size() > 1) {
            size_t n = raw.size() / 2, from = n > 5000 ? n - 5000 : 0;    // UTF-16LE tail
            g_xt.report += L"\r\n---- webext.log (tail) ----\r\n";
            for (size_t i = from; i < n; i++)
                g_xt.report += (wchar_t)((unsigned char)raw[i * 2] | ((wchar_t)(unsigned char)raw[i * 2 + 1] << 8));
        }
        size_t sl = p.find_last_of(L'\\');
        if (sl != std::wstring::npos) WxMkdirs(p.substr(0, sl));
        std::string u8 = WxU(g_xt.report);
        std::vector<unsigned char> d; const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
        d.insert(d.end(), bom, bom + 3); d.insert(d.end(), u8.begin(), u8.end());
        WxWriteFile(p, d.data(), d.size());
    }
    if (g_xt.ctr) { g_xt.ctr->Close(); g_xt.ctr.Reset(); }
    PostMessageW(g_xt.w, WM_CLOSE, 0, 0);
}
static void WxTestList(ICoreWebView2Profile7* p, std::function<void(const std::vector<std::wstring>&)> done) {
    if (!p) { done({}); return; }
    HRESULT hr = p->GetBrowserExtensions(
        Microsoft::WRL::Callback<ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler>(
            [done](HRESULT hr, ICoreWebView2BrowserExtensionList* list) -> HRESULT {
                std::vector<std::wstring> ids;
                UINT n = 0;
                if (SUCCEEDED(hr) && list && SUCCEEDED(list->get_Count(&n)))
                    for (UINT i = 0; i < n; i++) {
                        wrl::ComPtr<ICoreWebView2BrowserExtension> e;
                        if (SUCCEEDED(list->GetValueAtIndex(i, &e)) && e) {
                            LPWSTR id = nullptr;
                            if (SUCCEEDED(e->get_Id(&id)) && id) { ids.push_back(id); CoTaskMemFree(id); }
                        }
                    }
                if (FAILED(hr)) WxTestRep(L"GetBrowserExtensions: 0x%08lX %s", (unsigned long)hr, WxHrName(hr));
                done(ids);
                return S_OK;
            }).Get());
    if (FAILED(hr)) { WxTestRep(L"GetBrowserExtensions refused synchronously 0x%08lX", (unsigned long)hr); done({}); }
}
// --extcheck's verdict, polled while WxInit's roads run. The folders are the
// truth: every one must come back riding a live registration, and every one
// with a popup must carry its enabled switch - exactly the state the toolbar's
// icons are drawn from. A folder whose registration died lands here as FAIL
// with the machine's own words, never a guess.
static void WxCheckPoll() {
    std::wstring root = WxRoot();
    std::vector<std::wstring> dirs;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
            dirs.push_back(root + L"\\" + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (dirs.empty()) { WxTestRep(L"check: no extension folders under %s yet", root.c_str()); return; }
    bool all = true;
    for (auto& d : dirs) {
        std::wstring nm = d.substr(d.find_last_of(L'\\') + 1);
        WebExt probe; probe.dir = d; probe.id = nm; probe.storeId = nm;
        WxLoadInfo(probe);                        // the manifest: name, popup, icon
        if (probe.icon) { delete probe.icon; probe.icon = nullptr; }
        const WebExt* e = nullptr;
        for (auto& o : g_wx) if (o.dir == d) { e = &o; break; }
        bool ok = e && e->ext && (e->popup.empty() || e->enabled);
        WxTestRep(L"check: %s '%s' - %s", nm.c_str(), probe.name.c_str(),
                  !e ? L"NOT LISTED" : !e->ext ? L"NO LIVE REGISTRATION" :
                  !ok ? L"OFF" : L"on");
        if (!ok) all = false;
    }
    if (all) { WxTestRep(L"VERDICT: PASS - the restart persists every extension the toolbar draws"); WxTestFinish(0); }
}
static LRESULT CALLBACK WxTestProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_TIMER:
        if (wp == 1 && !g_xt.fin) { WxTestRep(L"TIMEOUT after 120s - the engine stopped answering"); WxTestFinish(2); }
        if (wp == 2 && !g_xt.fin && g_xt.check) WxCheckPoll();
        return 0;
    case WM_APP + 5: {                        // the fetch thread is back: unpacked, or refused
        std::unique_ptr<WxJob> j((WxJob*)lp);
        if (!j || g_xt.fin) return 0;
        if (!j->ok) { WxTestRep(L"download/unpack: FAILED - %s", j->err.c_str()); WxTestFinish(1); return 0; }
        WxTestRep(L"download/unpack: ok -> %s", j->dir.c_str());
        std::wstring id = j->id;
        WxAddFolderFresh(j->dir, id, [id](HRESULT hr, ICoreWebView2BrowserExtension* ext) {
            WxTestRep(L"AddBrowserExtension: 0x%08lX %s", (unsigned long)hr, WxHrName(hr));
            if (FAILED(hr) || !ext) { WxTestFinish(1); return; }
            WxTestList(g_wxProf.Get(), [id](const std::vector<std::wstring>& ids) {
                bool on = false;
                for (auto& i : ids) if (i == id) on = true;
                if (on) { WxTestRep(L"VERDICT: PASS - %s is installed and listed", id.c_str()); WxTestFinish(0); }
                else { WxTestRep(L"VERDICT: FAIL - the add answered ok, but the profile does not list it"); WxTestFinish(1); }
            });
        });
        return 0; }
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(g_xt.exitCode); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static int WxExtTestMain(const std::wstring& spec, const std::wstring& out) {
    g_xt.outPath = out;
    if (!spec.empty()) {
        g_xt.id = WxStoreIdOf(spec);
        if (g_xt.id.empty() && spec.find(L"/detail/") != std::wstring::npos) {
            size_t p = spec.rfind(L'/');
            if (p != std::wstring::npos && WxIsExtId(spec.substr(p + 1))) g_xt.id = spec.substr(p + 1);
        }
        if (g_xt.id.empty() && WxIsExtId(spec)) g_xt.id = spec;
    }
    WNDCLASSEXW wc{ sizeof wc };
    wc.lpfnWndProc = WxTestProc; wc.hInstance = g.hinst; wc.lpszClassName = L"DocsyExtTest";
    RegisterClassExW(&wc);
    g_xt.w = CreateWindowExW(WS_EX_TOOLWINDOW, L"DocsyExtTest", L"", WS_POPUP, 0, 0, 8, 8,
                             nullptr, nullptr, g.hinst, nullptr);
    SetTimer(g_xt.w, 1, 120000, nullptr);
    SYSTEMTIME st; GetLocalTime(&st);
    WxTestRep(L"Docsy extension self-test  %04u-%02u-%02u %02u:%02u:%02u",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    WxTestRep(L"target: %s", g_xt.id.empty() ? L"(diagnose only)" : g_xt.id.c_str());
    WxCleanWebViewEnvVars();
    WxLogOtherDocsy();
    WxLogPolicies();
    LPWSTR ver = nullptr;
    if (SUCCEEDED(GetAvailableCoreWebView2BrowserVersionString(nullptr, &ver)) && ver) {
        g_webVer = ver; CoTaskMemFree(ver);
    }
    WxTestRep(L"runtime: %s", g_webVer.empty() ? L"(none - the WebView2 runtime is missing)" : g_webVer.c_str());
    if (g_webVer.empty()) { WxTestFinish(1); }
    else {
        std::wstring udf = WxAppDataDir(L"WebView2");   // the same home the app itself uses
        WxTestRep(L"user data folder: %s", udf.c_str());
        auto envOpts = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        bool extOn = false;
        wrl::ComPtr<ICoreWebView2EnvironmentOptions6> o6;
        if (envOpts && SUCCEEDED(envOpts.As(&o6)) && o6)
            extOn = SUCCEEDED(o6->put_AreBrowserExtensionsEnabled(TRUE));
        wrl::ComPtr<ICoreWebView2EnvironmentOptions> oBase;         // the base interface carries
        if (envOpts && SUCCEEDED(envOpts.As(&oBase)) && oBase)      // the additional arguments
            oBase->put_AdditionalBrowserArguments(
                L"--disable-features=ExtensionManifestV2Unsupported,ExtensionManifestV2Disabled"
                L" --disable-gpu-compositing"
                L" --use-angle=d3d11-warp");        // the same road the GUI runs, flags and all
        WxTestRep(L"extensions flag: %s, mv2 keep-alive + ANGLE d3d11-warp arguments set", extOn ? L"on" : L"COULD NOT SET");
        HRESULT hrE = CreateCoreWebView2EnvironmentWithOptions(nullptr, udf.c_str(), envOpts.Get(),
            Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
                    if (FAILED(hr) || !env) { WxTestRep(L"environment: FAILED 0x%08lX %s", (unsigned long)hr, WxHrName(hr)); WxTestFinish(1); return S_OK; }
                    wrl::ComPtr<ICoreWebView2Environment> e = env;
                    e->CreateCoreWebView2Controller(g_xt.w,
                        Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                            [](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                                if (FAILED(hr) || !c) { WxTestRep(L"controller: FAILED 0x%08lX %s", (unsigned long)hr, WxHrName(hr)); WxTestFinish(1); return S_OK; }
                                WxTestRep(L"controller: created");
                                g_xt.ctr = c;
                                c->put_IsVisible(FALSE);
                                wrl::ComPtr<ICoreWebView2> w;
                                c->get_CoreWebView2(&w);
                                wrl::ComPtr<ICoreWebView2_13> w13; wrl::ComPtr<ICoreWebView2Profile> pr;
                                wrl::ComPtr<ICoreWebView2Profile7> p7;
                                if (w && SUCCEEDED(w.As(&w13)) && w13 && SUCCEEDED(w13->get_Profile(&pr)) && pr &&
                                    SUCCEEDED(pr.As(&p7)) && p7) {
                                    g_wxProf = p7;               // the real install road uses this handle
                                    WxTestRep(L"profile: ICoreWebView2Profile7 ok");
                                } else {
                                    WxTestRep(L"profile: NO ICoreWebView2Profile7 - this runtime cannot install extensions");
                                    WxTestFinish(1); return S_OK;
                                }
                                WxTestList(p7.Get(), [](const std::vector<std::wstring>& ids) {
                                    WxTestRep(L"profile carries %u extension(s) already", (unsigned)ids.size());
                                    for (auto& i : ids) WxTestRep(L"  installed: %s", i.c_str());
                                    if (g_xt.check) {          // the restart road itself: no download,
                                        SetTimer(g_xt.w, 2, 250, nullptr);   // and no install - the exact
                                        WxInit();              // WxInit a real launch runs, and the
                                        return;                // poll decides what the toolbar will see
                                    }
                                    if (g_xt.id.empty()) { WxTestRep(L"VERDICT: engine ok (diagnose-only run)"); WxTestFinish(0); return; }
                                    std::thread([]() {          // the same thread-and-post the GUI install runs
                                        WxJob* j = new WxJob; j->id = g_xt.id;
                                        WxFetch(*j, g_webVer, WxRoot());
                                        PostMessageW(g_xt.w, WM_APP + 5, 0, (LPARAM)j);
                                    }).detach();
                                });
                                return S_OK;
                            }).Get());
                    return S_OK;
                }).Get());
        if (FAILED(hrE)) { WxTestRep(L"environment refused synchronously 0x%08lX", (unsigned long)hrE); WxTestFinish(1); }
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return g_xt.exitCode;
}


// ---------------------------------------------------------------------------
// Headless persistence self-test: docsy --persisttest  [out=path]  (writer)
//                            docsy --persisttest2 [out=path]  (reader, a fresh process)
// The writer plants known values through the app's own save machinery - the
// settings keys the window stand, the summarizer's card, the reader's tab
// deck and the browser's session ride - plus one chat conversation through
// AiHistUpsert and one bookmark row through BmSave, then reads them back in
// the same process. The reader is a SEPARATE process started after the
// writer is gone: it reads every value through the app's own load machinery
// and verifies each byte. CI chains the two on a real Windows machine, so
// "the app forgets" stops being one desktop's word: a green persist-r.txt in
// the release proves the whole chain - the folder, the JSON store, the chat
// history, the bookmarks - round-trips a process boundary. No window, no
// engine, no network: pure file work.
// ---------------------------------------------------------------------------
static std::wstring WxPtOut(const std::wstring& out) {
    return out.empty() ? (WxAppDataDir() + L"\\persist.txt") : out;
}
static void WxPtRep(std::wstring& rep, const wchar_t* fmt, ...) {
    wchar_t msg[512]; va_list ap; va_start(ap, fmt);
    _vsnwprintf_s(msg, _TRUNCATE, fmt, ap); va_end(ap);
    rep += msg; rep += L"\r\n";
}
static void WxPtFinish(const std::wstring& outPath, const std::wstring& rep) {
    std::wstring p = WxPtOut(outPath);
    size_t sl = p.find_last_of(L'\\');
    if (sl != std::wstring::npos) WxMkdirs(p.substr(0, sl));
    std::string u8 = WxU(rep);
    std::vector<unsigned char> d; const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
    d.insert(d.end(), bom, bom + 3); d.insert(d.end(), u8.begin(), u8.end());
    WxWriteFile(p, d.data(), d.size());
}

// the planted values, one table for both phases: the writer sets them, the
// fresh process expects them, and the reader walks the same rows
struct PtChk { const char* k; const char* want; };
static const PtChk g_ptKeys[] = {
    { "app.winx", "173" },   { "app.winy", "-89" },   { "app.winw", "1616" },
    { "app.winh", "986" },   { "app.winmax", "0" },
    { "summary.win.w", "561" },      { "summary.win.h", "631" },
    { "summary.win.relx", "88" },    { "summary.win.rely", "44" },
    { "summary.win.web.w", "482" },  { "summary.win.web.h", "540" },
    { "summary.win.web.relx", "12" },{ "summary.win.web.rely", "33" },
    { "summary.lang", "Esperanto" }, { "summary.words", "777" },
    { "app.actA", "1" },     { "web.session.cur", "1" },
    { "word.deck", "5 1.0\n6 1.25\n7 1.75\n" },   // the word tabs' own deck: ids, zooms
    { "word.act", "2" },     { "word.nextid", "8" },
    { "app.view", "editor" },{ "app.edside", "0" },   // the Pages button's stand
};
static const char* PT_TABS = "C:\\persist-a.pdf\nC:\\persist-b.pdf\n";
static const char* PT_URLS = "[\"https://example.com/persist\",\"https://www.google.com/\"]";
static const wchar_t* PT_DIGEST =
    L"Persist probe digest: the summarizer's card must carry this exact text "
    L"across the process boundary - one, two, three.";
static const char* PT_DOCREF = "C:\\p.pdf";

static int WxPersistTestWrite(const std::wstring& outPath) {
    std::wstring rep;
    int fails = 0;
    std::wstring root = AiRootDir();            // builds %LocalAppData%\Docsy\AI on the spot
    WxPtRep(rep, L"home: %s", root.c_str());
    WxPtRep(rep, L"build: %s", WX_BUILD_TAG);
    // the poison probe: the store's own past failure - a "null" settings.json
    // the old reset bug left behind - must heal on the next write, not brick
    // the store. Every build that passes this row can never ship that death.
    {
        std::wstring sp = root + L"\\settings.json";
        WxWriteFile(sp, (const unsigned char*)"null", 4);
    }
    AiSetSetting("app.winx", "173");  AiSetSetting("app.winy", "-89");
    AiSetSetting("app.winw", "1616"); AiSetSetting("app.winh", "986");
    AiSetSetting("app.winmax", "0");
    AiSetSetting("summary.win.w", "561");       AiSetSetting("summary.win.h", "631");
    AiSetSetting("summary.win.relx", "88");     AiSetSetting("summary.win.rely", "44");
    AiSetSetting("summary.win.web.w", "482");   AiSetSetting("summary.win.web.h", "540");
    AiSetSetting("summary.win.web.relx", "12"); AiSetSetting("summary.win.web.rely", "33");
    AiSetSetting("summary.lang", "Esperanto");  AiSetSetting("summary.words", "777");
    AiSetSetting("app.view", "editor");         AiSetSetting("app.edside", "0");
    AiSetSetting("word.deck", "5 1.0\n6 1.25\n7 1.75\n");
    AiSetSetting("word.act", "2");              AiSetSetting("word.nextid", "8");
    AiSetSetting("app.tabsA", PT_TABS);         AiSetSetting("app.actA", "1");
    AiSetSetting("web.session.urls", PT_URLS);  AiSetSetting("web.session.cur", "1");
    AiSetSetting("summary.digest." + AiDocSessionKey(WxW(PT_DOCREF)), WxU(PT_DIGEST));
    {   std::vector<AiChatMsg> msgs;
        AiChatMsg q; q.role = 0; q.content = "persist question one"; msgs.push_back(q);
        AiChatMsg a; a.role = 1; a.content = "persist answer two"; msgs.push_back(a);
        AiHistUpsert("persist-conv", "doc", PT_DOCREF, "Persist Title", msgs);
    }
    {   g_bm.clear();
        Bm b; b.url = L"https://example.com/persist"; b.title = L"Persist Page";
        g_bm.push_back(b);
        Bm bare; bare.url = L"https://scholar.google.com/";   // the icon-only save: the name
        g_bm.push_back(bare);                                 // field emptied is a choice, and
        BmSave();                                             // the file must keep it a choice
    }
    int same = 0;
    for (const PtChk& c : g_ptKeys) {
        std::string got = AiGetSetting(c.k, "<missing>");
        if (got != c.want) { fails++; WxPtRep(rep, L"FAIL writeback %S got=%S", c.k, got.c_str()); }
        else same++;
    }
    if (AiGetSetting("app.tabsA", "") != PT_TABS) { fails++; WxPtRep(rep, L"FAIL writeback app.tabsA"); } else same++;
    if (AiGetSetting("web.session.urls", "") != PT_URLS) { fails++; WxPtRep(rep, L"FAIL writeback web.session.urls"); } else same++;
    if (AiGetSetting("summary.digest." + AiDocSessionKey(WxW(PT_DOCREF)), "") != WxU(PT_DIGEST))
        { fails++; WxPtRep(rep, L"FAIL writeback digest"); } else same++;
    WxPtRep(rep, L"same-process readback: %d ok, %d failed", same, fails);
    WxPtRep(rep, L"write phase %s", fails ? L"FAILED" : L"PASSED");
    WxPtFinish(outPath, rep);
    return fails ? 1 : 0;
}

static int WxPersistTestRead(const std::wstring& outPath) {
    std::wstring rep;
    int fails = 0, ok = 0;
    WxPtRep(rep, L"home: %s", AiRootDir().c_str());
    WxPtRep(rep, L"build: %s", WX_BUILD_TAG);
    for (const PtChk& c : g_ptKeys) {
        std::string got = AiGetSetting(c.k, "<missing>");
        if (got != c.want) { fails++; WxPtRep(rep, L"FAIL %S got=%S want=%S", c.k, got.c_str(), c.want); }
        else { ok++; WxPtRep(rep, L"PASS %S", c.k); }
    }
    if (AiGetSetting("app.tabsA", "") != PT_TABS) { fails++; WxPtRep(rep, L"FAIL app.tabsA"); }
    else { ok++; WxPtRep(rep, L"PASS app.tabsA"); }
    if (AiGetSetting("web.session.urls", "") != PT_URLS) { fails++; WxPtRep(rep, L"FAIL web.session.urls"); }
    else { ok++; WxPtRep(rep, L"PASS web.session.urls"); }
    if (AiGetSetting("summary.digest." + AiDocSessionKey(WxW(PT_DOCREF)), "") != WxU(PT_DIGEST))
        { fails++; WxPtRep(rep, L"FAIL digest"); }
    else { ok++; WxPtRep(rep, L"PASS digest"); }
    AiHistLoad();
    AiConv* cv = AiHistLatest("doc", PT_DOCREF);
    if (!cv || cv->msgs.size() != 2 || cv->msgs[0].content != "persist question one" ||
        cv->msgs[1].content != "persist answer two")
        { fails++; WxPtRep(rep, L"FAIL chat history (rows=%d)", cv ? (int)cv->msgs.size() : -1); }
    else { ok++; WxPtRep(rep, L"PASS chat history"); }
    g_bmLoaded = false; g_bm.clear();
    BmLoad();
    bool bmOk = false, bareOk = false;
    for (const Bm& b : g_bm) {
        if (b.url == L"https://example.com/persist" && b.title == L"Persist Page") bmOk = true;
        if (b.url == L"https://scholar.google.com/" && b.title.empty()) bareOk = true;   // icon-only
    }
    if (!bmOk) { fails++; WxPtRep(rep, L"FAIL bookmarks (rows=%d)", (int)g_bm.size()); }
    else { ok++; WxPtRep(rep, L"PASS bookmarks"); }
    if (!bareOk) { fails++; WxPtRep(rep, L"FAIL icon-only bookmark (the empty name grew text)"); }
    else { ok++; WxPtRep(rep, L"PASS icon-only bookmark"); }
    {   // the reader light's own ground: every sentence's raw span must sit
        // inside the text and reconstruct the sentence the splitter emitted -
        // the played PCM walks to the words by these seats, a wrong seat walks
        // the light to the wrong word
        const char* src = "First one. Second one!\nThird...done";
        std::vector<std::string> ss;
        std::vector<TtsSentSpan> sp;
        TtsSplitSentences(src, ss, &sp);
        bool spanOk = (ss.size() == 3 && sp.size() == ss.size());
        for (size_t k = 0; spanOk && k < ss.size(); k++) {
            if (sp[k].b <= sp[k].a || sp[k].b > strlen(src)) { spanOk = false; break; }
            if (std::string(src + sp[k].a, src + sp[k].b) != ss[k]) spanOk = false;
        }
        if (TtsUtf16Units("a\xc3\xa9z", 3) != 2) spanOk = false;   // a+é = 2 utf-16
        {   // the paused word's own start: a seat inside "quick" snaps BACK to
            // "quick" itself - the comeback replays the word the ear sat in, it
            // does not skip it; a seat on the gap walks forward, the end stays
            std::string snapSrc = "The quick brown fox.";
            if (TtsSnapWordStart(snapSrc, 8, snapSrc.size()) != 4) spanOk = false;
            if (TtsSnapWordStart(snapSrc, 16, snapSrc.size()) != 16) spanOk = false;
            if (TtsSnapWordStart(snapSrc, snapSrc.size(), snapSrc.size())
                != snapSrc.size()) spanOk = false;     // nothing ahead: the end
        }
        {   // the false full-stop law: initials, abbreviations and bare numbers
            // keep the sentence alive - the voice never stops mid-flow where
            // the text wrote no sentence end; a real terminator still cuts
            std::vector<std::string> ab;
            TtsSplitSentences("Dr. Smith met J. K. Rowling at 3. See U.S. policy. "
                              "Next one.", ab, nullptr);
            if (ab.size() != 2) spanOk = false;
            else if (ab[0] != "Dr. Smith met J. K. Rowling at 3. See U.S. policy."
                     || ab[1] != "Next one.") spanOk = false;
            std::vector<std::string> mk;
            TtsSplitSentences("1. First point. 2. Second point.", mk, nullptr);
            if (mk.size() != 2) spanOk = false;        // a marker rides its point
            else if (mk[0] != "1. First point." || mk[1] != "2. Second point.")
                spanOk = false;
            std::vector<std::string> yr;
            TtsSplitSentences("It ended in 1969. Later came peace.", yr, nullptr);
            if (yr.size() != 2) spanOk = false;        // a four-digit year ends its
            else if (yr[0] != "It ended in 1969."      // own sentence
                     || yr[1] != "Later came peace.") spanOk = false;
        }
        {   // the calibrated walk: complete sentences' chars over their audio
            // bytes - the generating sentence's seat rides this rate, never
            // its own unground span (the pause-leap and the frozen light)
            std::vector<unsigned char> gc = { 1, 0 };
            std::vector<TtsSentGen> gg = { {0, 44100}, {44100, 0} };
            std::vector<TtsSentSpan> gt = { {0, 14}, {14, 28} };
            double r = TtsCharsPerByteSnap(gc, gg, gt);
            if (r <= 0.0 || r > 0.001) spanOk = false;   // 14 chars / 44100 bytes
            std::vector<unsigned char> gc2 = { 0, 0 };
            if (TtsCharsPerByteSnap(gc2, gg, gt) != 0.0) spanOk = false;  // nothing
        }                                                // complete: no rate yet
        if (!spanOk) { fails++; WxPtRep(rep, L"FAIL tts sentence spans (n=%d)", (int)ss.size()); }
        else { ok++; WxPtRep(rep, L"PASS tts sentence spans"); }
    }
    WxPtRep(rep, L"cross-process readback: %d ok, %d failed", ok, fails);
    WxPtRep(rep, L"read phase %s", fails ? L"FAILED" : L"PASSED");
    WxPtFinish(outPath, rep);
    return fails ? 1 : 0;
}
