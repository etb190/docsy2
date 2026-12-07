// Docsy - minimal, fast, native Win32 PDF reader whose text editor IS Word:
// the editor mode loads the working Word app (the AI docs engine this project
// split out of genoffice, served from its GitHub Pages origin) inside the
// editor's own WebView2, with the same fixed NVIDIA AI backend relayed by a
// local loopback bridge compiled into this exe (word_bridge.cpp).
// Modularized architecture: components separated into clean modules.

#include <exception>
#include <cstdarg>
#include "common.h"

// the local AI relay (its own translation unit: winsock2.h must precede
// windows.h, and this file's include order is the app's spine)
void StartWordBridge();
#include "pdf_text.inl"      // KillerPDF's engine text layer, ported (before pdf_render: TtFor calls it)
#include "pdf_fpu.inl"       // the PDFium fallback raster for pages the engine cannot decode
#include "ocr_tess.inl"      // Tesseract (KillerPDF's own OCR engine): the scanned
                             // pages' recognizer, embedded like pdfium.dll
#include "pdf_render.inl"
#include "tabs.inl"
#include "annotations.inl"
#include "page_view.inl"
#include "tab_strip.inl"
#include "footer.inl"
#include "crx_unpack.inl"
#include "ai_evt.inl"
#include "extensions.inl"
#include "sum_tts.inl"        // Piper TTS: the summary popups' read-aloud voice
#include "bookmarks.inl"
#include "browser.inl"
#include "history.inl"
#include "editor.inl"
#include "ai_core.inl"
#include "ai_index.inl"
#include "find_bar.inl"
#include "sidebar.inl"
#include "doc_info.inl"
#include "discord_rpc.inl"
#include "save_dialog.inl"
#include "main_window.inl"
#include "ai_ui.inl"
#include "ai_ui2.inl"
#include "ai_ui3.inl"
#include "ext_selftest.inl"

// ---- the crash record (the "whole app crashes" reports' black box) ----
// Every death the process cannot survive - an access violation, an uncaught
// exception anywhere, a terminate - lands in %LocalAppData%\Docsy\AI\crash.log
// as one line: what died, where (module + offset), on which thread. The filter
// keeps the default death (CONTINUE_SEARCH); it only makes the death SPEAK, so
// a user's "it crashes" report carries the faulting frame instead of a guess.
// Stack-buffer + WriteFile only: the heap may be the thing that is broken.
static void CrashLogWrite(const char* kind, void* addr, unsigned long code) {
    std::wstring root = WxAppDataDir(L"AI");   // the app's own home - the crash record lives
                                               // beside the settings it may be needed to explain
    wchar_t path[MAX_PATH];
    lstrcpyW(path, root.c_str()); lstrcatW(path, L"\\crash.log");
    char lines[4096];
    int n = 0;
    auto put = [&](const char* fmt, ...) {
        va_list ap; va_start(ap, fmt);
        n += _vsnprintf_s(lines + n, sizeof(lines) - n, _TRUNCATE, fmt, ap);
        va_end(ap);
    };
    put("[crash] %s code=0x%08lx addr=%p thread=%lu tick=%llu\r\n",
        kind, code, addr, GetCurrentThreadId(), (unsigned long long)GetTickCount64());
    void* st[24];
    USHORT frames = RtlCaptureStackBackTrace(1, 24, st, nullptr);
    put("[crash] stack (%u frames):\r\n", (unsigned)frames);
    for (USHORT i = 0; i < frames; i++) {
        HMODULE mod = nullptr;
        char name[MAX_PATH] = "?";
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)st[i], &mod);
        if (mod) {
            wchar_t mp[MAX_PATH];
            if (GetModuleFileNameW(mod, mp, MAX_PATH)) {
                wchar_t* fn = mp;
                for (wchar_t* c = mp; *c; c++) if (*c == L'\\' || *c == L'/') fn = c + 1;
                WideCharToMultiByte(CP_UTF8, 0, fn, -1, name, MAX_PATH, nullptr, nullptr);
            }
            put("[crash]   %02u %s +0x%Ix\r\n", (unsigned)(i + 1), name,
                (uintptr_t)st[i] - (uintptr_t)mod);
        } else {
            put("[crash]   %02u %p\r\n", (unsigned)(i + 1), st[i]);
        }
    }
    put("\r\n");
    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(h, lines, (DWORD)n, &w, nullptr);
    CloseHandle(h);
}
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep) {
    if (ep && ep->ExceptionRecord) {
        CrashLogWrite("exception", ep->ExceptionRecord->ExceptionAddress,
                      ep->ExceptionRecord->ExceptionCode);
        // an access violation says MORE than its PC: which address it touched
        // and whether the access was a read or a write. A fault on a write to
        // static memory reads as corruption; one near the stack base reads as
        // exhaustion - the two fixes are worlds apart, so the record carries
        // the distinction.
        if (ep->ExceptionRecord->ExceptionCode == 0xC0000005 &&
            ep->ExceptionRecord->ExceptionInformationCount >= 2) {
            void* acc = (void*)ep->ExceptionRecord->ExceptionInformation[1];
            const char* rw = ep->ExceptionRecord->ExceptionInformation[0]
                                 ? "WRITE" : "READ";
            ULONG_PTR lo = 0, hi = 0;
            GetCurrentThreadStackLimits(&lo, &hi);
            HANDLE h;
            std::wstring root = WxAppDataDir(L"AI");
            wchar_t pth[MAX_PATH];
            lstrcpyW(pth, root.c_str()); lstrcatW(pth, L"\\crash.log");
            char line[256];
            int n = _snprintf_s(line, sizeof(line), _TRUNCATE,
                "[crash] access %s addr=%p stack=[%p..%p]\r\n\r\n",
                rw, acc, (void*)lo, (void*)hi);
            HANDLE f = CreateFileW(pth, FILE_APPEND_DATA,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                DWORD w = 0; WriteFile(f, line, (DWORD)n, &w, nullptr); CloseHandle(f);
            }
            (void)h;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;   // the default death, now with a record
}
static void CrashTerminate() {
    CrashLogWrite("terminate", nullptr, 0);
    abort();   // the default terminate's own end
}

#ifdef DOC_HEAPWATCH
#include <crtdbg.h>
// the heap-validating build: every allocation walks the whole heap and freed
// blocks stay poisoned, so a corrupter is caught at the heap operation RIGHT
// AFTER its write - a plain release build finds it minutes later, wherever
// allocates next (the user's record #86 detonated inside the range pump's
// tick, twenty-one minutes after launch). The report hook turns the CRT's
// heap verdict into a crash.log record with a stack, then fails fast.
static int HeapWatchHook(int type, char*, int* ret) {
    if (type == 2 /* _CRT_ERROR */) {
        CrashLogWrite("heapwatch", nullptr, (unsigned long)type);
        TerminateProcess(GetCurrentProcess(), 0xDEAD0045ul);
    }
    if (ret) *ret = 0;
    return 0;
}
#endif

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int show) {
#ifdef DOC_HEAPWATCH
    _CrtSetReportHook(HeapWatchHook);
    _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_CHECK_ALWAYS_DF |
                   _CRTDBG_DELAY_FREE_MEM_DF);
#endif
    SetUnhandledExceptionFilter(CrashFilter);
    std::set_terminate(CrashTerminate);
    // the persistence self-test runs before anything else - no bridge, no
    // apartment, no window: two headless phases, a writer and a fresh
    // process that reads what the writer left. CI chains them, and a green
    // persist-r.txt in the release is the proof the store round-trips a
    // process boundary on a real machine (see ext_selftest.inl's tail).
    {
        int pargc = 0; wchar_t** pargv = CommandLineToArgvW(GetCommandLineW(), &pargc);
        const wchar_t* pmode = (pargc >= 2) ? pargv[1] : nullptr;
        bool writer = pmode && !lstrcmpW(pmode, L"--persisttest");
        bool reader = pmode && !lstrcmpW(pmode, L"--persisttest2");
        if (writer || reader) {
            std::wstring pout;
            for (int a = 2; a < pargc; a++) if (wcsncmp(pargv[a], L"out=", 4) == 0) pout = pargv[a] + 4;
            LocalFree(pargv);
            return writer ? WxPersistTestWrite(pout) : WxPersistTestRead(pout);
        }
        // --edseed [tabs=<path>]: plants the exact state a close-with-Word-last
        // leaves - the editor view on stage, Word's deck holding two tabs with
        // their zooms, the reader's strip carrying one document, the AI panel
        // open - through the store's own road (AiSetSetting flushes to disk
        // every call), then exits before any window exists. A plain relaunch
        // afterwards walks the user's own reopen road; CI chains exactly that
        // and a death there lands in crash.log with the faulting frame.
        if (pmode && !lstrcmpW(pmode, L"--edseed")) {
            std::wstring tabs;
            for (int a = 2; a < pargc; a++) if (wcsncmp(pargv[a], L"tabs=", 5) == 0) tabs = pargv[a] + 5;
            LocalFree(pargv);
            AiSetSetting("app.view", "editor");
            AiSetSetting("word.deck", "5 1.0\n6 1.25\n");
            AiSetSetting("word.act", "0");
            AiSetSetting("word.nextid", "6");
            AiSetSetting("app.aion", "1");
            AiSetSetting("app.notes", "0");
            AiSetSetting("app.sideon", "1");
            AiSetSetting("app.webside", "0");
            AiSetSetting("app.split", "0");
            AiSetSetting("app.focusB", "0");
            if (!tabs.empty()) {
                AiSetSetting("app.tabsA", WxU(tabs) + "\n");
                AiSetSetting("app.actA", "0");
                AiSetSetting("app.doc", WxU(tabs));
            } else {
                AiSetSetting("app.tabsA", "");
                AiSetSetting("app.actA", "-1");
                AiSetSetting("app.doc", "");
            }
            AiSetSetting("app.tabsB", "");
            AiSetSetting("app.actB", "-1");
            return 0;
        }
        if (pargv) LocalFree(pargv);
    }
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    Gdiplus::GdiplusStartupInput gi; ULONG_PTR tok;
    Gdiplus::GdiplusStartup(&tok, &gi, nullptr);
    // the Word editor's AI relay runs for the whole process lifetime; the web
    // app probes 127.0.0.1:8791-8799 once and routes its AI traffic there
    StartWordBridge();
    int argc = 0; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool aitest = argc >= 2 && !lstrcmpW(argv[1], L"--aitest");
    if (aitest) {   // the heapwatch driver's parameters, read before the window:
                    // doc=<path> to open, cycles=<n> of churn, out=<dir> for the
                    // report and the shot pngs
        for (int a = 2; a < argc; a++) {
            const wchar_t* v = argv[a];
            if (wcsncmp(v, L"doc=", 4) == 0) g_hwDoc = v + 4;
            else if (wcsncmp(v, L"out=", 4) == 0) g_hwOut = v + 4;
            else if (wcsncmp(v, L"cycles=", 7) == 0) g_hwCycles = _wtoi(v + 7);
        }
    }
    bool shot = argc >= 4 && !lstrcmpW(argv[1], L"--shot");
    bool ocrtest = argc >= 3 && !lstrcmpW(argv[1], L"--ocrtest");
    g.quiet = shot || ocrtest; g.hinst = hi; g_sync = shot || ocrtest;   // shots render
                                                   // synchronously: the
                                                   // preview composites one frame directly
    // --exttest <id|store-url> [out=path] / --extdiag: the headless extension
    // self-test - it builds the same environment the GUI builds, runs the same
    // install road a store click runs, and reports PASS/FAIL with an HRESULT.
    // CI runs it on a real machine; a mute "fails" report becomes a fact.
    // --extcheck <id|store-url> [out=path]: the restart road in the same harness -
    // a fresh process over the profile a previous one left behind, running the
    // GUI's own WxInit, and polling until every folder rides a live registration
    // the way the toolbar's icons need. CI chains it after --exttest, so "the
    // icons vanish on reopen" is a verdict a build carries, not a user's word.
    if (argc >= 2 && (!lstrcmpW(argv[1], L"--exttest") || !lstrcmpW(argv[1], L"--extdiag") || !lstrcmpW(argv[1], L"--extcheck"))) {
        g_xt.check = !lstrcmpW(argv[1], L"--extcheck");
        std::wstring spec = (!lstrcmpW(argv[1], L"--extdiag") || argc < 3) ? std::wstring() : std::wstring(argv[2]);
        std::wstring out;
        for (int a = 2; a < argc; a++) if (wcsncmp(argv[a], L"out=", 4) == 0) out = argv[a] + 4;
        return WxExtTestMain(spec, out);
    }

    // One Docsy: when the file association (or a second double-click) starts
    // another copy while one is already up, the new process hands its files to
    // the running window - they land as new tabs through the same queue a drop
    // rides - brings that window to the front, and goes away. The check stands
    // here, before this process has built anything: a window of its own would
    // be the first one FindWindow meets, the handshake would arrive at itself,
    // open nothing, and quit - the bug the first cut of this guard shipped.
    // A refused handshake (an elevated first instance, say) stays a second
    // copy, like the old behavior; the mutex is held for this process's life
    // either way, so the next launch finds this window instead. The screenshot
    // harness (shot) never takes part: it must shoot beside an instance.
    if (!shot && !ocrtest) {
        HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\Docsy.SingleInstance");
        if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            const DWORD mine = GetCurrentProcessId();
            HWND up = nullptr;               // the running window: it may still be
            for (int tries = 0; tries < 30 && !up; tries++) {   // building it - a moment's
                up = FindWindowW(L"Docsy", nullptr);            // wait. And never our own:
                if (up) {                    // this process owns no window here, but a
                    DWORD pid = 0;           // later move of this check must not let it
                    GetWindowThreadProcessId(up, &pid);      // shake hands with itself
                    if (pid == mine) up = nullptr;
                }
                if (!up) Sleep(100);
            }
            if (up) {
                std::wstring files;
                for (int a = 1; a < argc; a++) {     // full paths: the running reader's
                    wchar_t full[MAX_PATH * 4];      // working directory is not this launch's
                    if (GetFullPathNameW(argv[a], (DWORD)_countof(full), full, nullptr))
                        files += std::wstring(full) + L"\n";
                }
                bool delivered = false;
                if (!files.empty()) {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(up, &pid);
                    AllowSetForegroundWindow(pid);   // hand this launch's foreground right to
                                                     // the window before it claims the front
                    COPYDATASTRUCT cd{};
                    cd.dwData = 0x44535931;          // 'DSY1': the handshake's tag
                    cd.cbData = (DWORD)((files.size() + 1) * sizeof(wchar_t));
                    cd.lpData = (void*)files.c_str();
                    delivered = SendMessageW(up, WM_COPYDATA, 0, (LPARAM)&cd) == TRUE;   // synchronous:
                }                                    // the files are read before this leaves
                if (delivered || files.empty()) {
                    SetForegroundWindow(up);
                    CloseHandle(mutex);
                    return 0;                        // the file opens as a tab over there
                }
                // the handshake was refused: keep this copy and let it open the files
            }
        }
    }

    // The bundled Killer Sans faces (KillerPDF's BrandSansFont / UiFont, OFL,
    // subset to latin-1 + dashes in src/fonts). Loading them from memory keeps
    // them process-private: no install, no file next to the exe.
    for (int id : { 201, 202 }) {
        HRSRC hs = FindResourceW(hi, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
        HGLOBAL hg = hs ? LoadResource(hi, hs) : nullptr;
        const void* data = hg ? LockResource(hg) : nullptr;
        DWORD len = hs ? SizeofResource(hi, hs) : 0;
        if (data && len) {
            DWORD n = 0;
            AddFontMemResourceEx(const_cast<void*>(data), len, nullptr, &n);
        }
    }

    WNDCLASSEXW wc{ sizeof wc };
    wc.lpfnWndProc = Proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"Docsy";
    RegisterClassExW(&wc);

    WNDCLASSEXW vc{ sizeof vc };
    vc.style = CS_DBLCLKS;               // double-click word selection
    vc.lpfnWndProc = ViewProc; vc.hInstance = hi;
    vc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    vc.lpszClassName = L"DocsyView";
    RegisterClassExW(&vc);

    WNDCLASSEXW sc{ sizeof sc };
    sc.lpfnWndProc = SideProc; sc.hInstance = hi;
    sc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    sc.lpszClassName = L"DocsySide";
    RegisterClassExW(&sc);

    WNDCLASSEXW tc{ sizeof tc };                    // the footer status bar
    tc.lpfnWndProc = StatusProc; tc.hInstance = hi;
    tc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    tc.lpszClassName = L"DocsyStatus";
    RegisterClassExW(&tc);

    WNDCLASSEXW bc{ sizeof bc };                    // the toolbar row: reader tools, or the
    bc.style = CS_DBLCLKS;                          // browser's tab row (a double-click on
    bc.lpfnWndProc = BarProc; bc.hInstance = hi;    // bare sheet opens a tab, like the strip)
    bc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    bc.lpszClassName = L"DocsyBar";
    RegisterClassExW(&bc);

    WNDCLASSEXW wtc{ sizeof wtc };                  // browser mode's top toolbar (one button: PDF)
    wtc.lpfnWndProc = WebToolProc; wtc.hInstance = hi;
    wtc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wtc.lpszClassName = L"DocsyWebTool";
    RegisterClassExW(&wtc);

    WNDCLASSEXW etc{ sizeof etc };                  // text editor toolbar
    etc.lpfnWndProc = EditorToolProc; etc.hInstance = hi;
    etc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    etc.lpszClassName = L"DocsyEditorTool";
    RegisterClassExW(&etc);

    WNDCLASSEXW wtb{ sizeof wtb };                  // Word's tab band: one open
    wtb.style = CS_DBLCLKS;                         // document per tab, the +
    wtb.lpfnWndProc = EditorTabsProc; wtb.hInstance = hi;   // that opens the next
    wtb.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wtb.lpszClassName = L"DocsyWordTabs";
    RegisterClassExW(&wtb);

    WNDCLASSEXW xpc{ sizeof xpc };                  // an extension's popup window
    xpc.style = CS_DROPSHADOW;
    xpc.lpfnWndProc = WxPopProc; xpc.hInstance = hi;
    xpc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    xpc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    xpc.lpszClassName = L"DocsyExtPopup";
    RegisterClassExW(&xpc);

    WNDCLASSEXW bpc{ sizeof bpc };                  // the bookmark bubble: the star's save prompt,
    bpc.style = CS_DROPSHADOW | CS_SAVEBITS;        // a dark card with the chrome's own manners
    bpc.lpfnWndProc = BmPopProc; bpc.hInstance = hi;
    bpc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    bpc.lpszClassName = L"DocsyBmPop";
    RegisterClassExW(&bpc);

    HistRegister(hi);

    WNDCLASSEXW wbc{ sizeof wbc };                  // the browser's Safari toolbar (top): the
    wbc.style = CS_DBLCLKS;                         // logo, back/forward, the search pill,
    wbc.lpfnWndProc = WebStripProc; wbc.hInstance = hi;
    wbc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wbc.lpszClassName = L"DocsyWebStrip";
    RegisterClassExW(&wbc);

    WNDCLASSEXW rc{ sizeof rc };                    // the sidebar rail: Split / Pages / Info
    rc.lpfnWndProc = RailProc; rc.hInstance = hi;
    rc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    rc.lpszClassName = L"DocsyRail";
    RegisterClassExW(&rc);

    WNDCLASSEXW ic{ sizeof ic };                    // the Document Info dialog (F4)
    ic.lpfnWndProc = InfoDlgProc; ic.hInstance = hi;
    ic.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    ic.lpszClassName = L"DocsyInfoDlg";
    RegisterClassExW(&ic);

    WNDCLASSEXW qc{ sizeof qc };                    // the save/quit prompt (KillerDialog)
    qc.lpfnWndProc = AskDlgProc; qc.hInstance = hi;
    qc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    qc.lpszClassName = L"DocsyAskDlg";
    RegisterClassExW(&qc);

    WNDCLASSEXW zc{ sizeof zc };                    // the zoom dropdown popup
    zc.style = CS_SAVEBITS | CS_DROPSHADOW;         // menu-like: saved bits + a soft shadow
    zc.lpfnWndProc = ZoomPopProc; zc.hInstance = hi;
    zc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    zc.lpszClassName = L"DocsyZoomPop";
    RegisterClassExW(&zc);

    WNDCLASSEXW lc{ sizeof lc };                    // the bars' menu-list popup (fonts, Transform)
    lc.style = CS_SAVEBITS | CS_DROPSHADOW;
    lc.lpfnWndProc = ListPopProc; lc.hInstance = hi;
    lc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    lc.lpszClassName = L"DocsyListPop";
    RegisterClassExW(&lc);

    WNDCLASSEXW cc2{ sizeof cc2 };                  // the color picker popup ("More colors...")
    cc2.style = CS_SAVEBITS | CS_DROPSHADOW;
    cc2.lpfnWndProc = ColorPopProc; cc2.hInstance = hi;
    cc2.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cc2.lpszClassName = L"DocsyColorPop";
    RegisterClassExW(&cc2);

    WNDCLASSEXW pc2{ sizeof pc2 };                  // the paragraph editor ("Edit paragraph")
    pc2.lpfnWndProc = ParaDlgProc; pc2.hInstance = hi;
    pc2.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    pc2.lpszClassName = L"DocsyPara";
    RegisterClassExW(&pc2);

    // WS_CAPTION is dropped (see the chrome notes above): a captioned window
    // has DWM paint its stock title bar on the first activation until a
    // minimize/restore forces a frame recalc - the "minimize then maximize
    // once on launch" glitch. Without the style there is no native caption to
    // paint at all; the thickframe still owns resize borders, Aero Snap, the
    // system menu and the Win11 snap flyout. SWP_FRAMECHANGED syncs the final
    // frame before the first present.
    DWORD style = (WS_OVERLAPPEDWINDOW & ~WS_CAPTION) | WS_CLIPCHILDREN;
    CreateWindowExW(0, L"Docsy", L"Docsy", style, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                    nullptr, nullptr, hi, nullptr);
    if (!g.main) return 1;
    SetWindowPos(g.main, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    if (shot) {
        if (lstrcmpW(argv[3], L"-") && !TabOpenInto(false, argv[3])) return 2;
        // CI preview seed: a committed selection over one page's per-character carets
        // (sel=page:c0:c1), so the release screenshot shows the selection quads
        if (argc >= 5 && !wcsncmp(argv[4], L"sel=", 4)) {
            const wchar_t* q = argv[4] + 4;
            const wchar_t* c1p = wcschr(q, L':');
            const wchar_t* c2p = c1p ? wcschr(c1p + 1, L':') : nullptr;
            if (c1p && c2p) {
                int pg = _wtoi(q), c0 = _wtoi(c1p + 1), c1 = _wtoi(c2p + 1);
                TxtPage* pt = TtFor(g.d, pg);
                if (pt && !pt->cells.empty()) {
                    int n = (int)pt->cells.size();
                    g.d.selAPage = g.d.selFPage = pg;
                    g.d.selACaret = std::clamp(c0, 0, n);
                    g.d.selFCaret = std::clamp(c1, 0, n);
                    if (g.d.selACaret != g.d.selFCaret) g.d.selRange = true;
                }
            }
        }
        // CI preview seed 2: find=<query> opens the Find bar with the query and
        // scans synchronously (no windows here - the bar paints through Shot), so
        // the release screenshot shows the bar, the counter and the highlights
        if (argc >= 6 && !wcsncmp(argv[5], L"find=", 5)) {
            FindOpen(false);
            fd.query = argv[5] + 5;
            if (fd.query.size() >= 2) {
                fd.done = false;
                std::vector<FRect> rs;
                DocState& D = DVF();
                while (fd.scan < D.n) {
                    TxtPage* pt = TtFor(D, fd.scan);
                    if (pt && !pt->cells.empty() &&
                        FdMatch(*pt, fd.query, fd.matchCase, fd.wholeWord, rs) > 0)
                        for (const FRect& r : rs) fd.hits.push_back({ fd.scan, r });
                    fd.scan++;
                }
                fd.done = true;
                FindFinish();
            }
        }
        // Size the window so the client is exactly 880x680: WM_NCCALCSIZE gives
        // the caption back to the client, so only the side borders remain.
        SetWindowPos(g.main, nullptr, 0, 0, 880, 680, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        for (int pass = 0; pass < 2; pass++) {
            RECT c; GetClientRect(g.main, &c);
            if (c.right == 880 && c.bottom == 680) break;
            SetWindowPos(g.main, nullptr, 0, 0, 880 * 2 - c.right, 680 * 2 - c.bottom,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        RECT c; GetClientRect(g.main, &c);
        // CI preview seed 3: zoom=NN pins the zoom to NN percent - Fit Width
        // rides the page edge-to-edge, which hides every card corner, so the
        // release screenshot zooms out and shows the margins, the ring, the
        // four corners and the gutter's shadow the way a reader at 35-56% sees
        // them.
        if (argc >= 7 && !wcsncmp(argv[6], L"zoom=", 5))
            SetZoom(_wtof(argv[6] + 5) / 100.0, g.cw / 2, g.ch / 2);
        // CI preview seed 4: split=on runs the real toggle - pane A keeps its
        // document, pane B shows its fresh start screen (KillerPDF's split opens
        // empty), and the window grows by pane B's column exactly as it does
        // live; the shot re-reads the client rect so the wider frame is honest
        for (int a = 3; a < argc; a++)
            if (!wcscmp(argv[a], L"split=on")) ToggleSplit();
        // CI preview seed 5: info=open renders the Document Info dialog's paint
        // over the view - the same InfoDialogDraw the live modal window runs
        for (int a = 3; a < argc; a++)
            if (!wcscmp(argv[a], L"info=open")) {
                PdfInfo pi;
                PdfInfoRead(DVF().path, pi);
                g_idlg = InfoDlg{};
                g_idlg.title = pi.title;      // raw values, like the live dialog
                g_idlg.author = pi.author;
                g_idlg.subject = pi.subject;
                g_idlg.keywords = pi.keywords;
                g_idlg.creator = pi.creator;
                g_idlg.producer = pi.producer;
                g_idlg.ver = pi.version;
                g_idlg.pages = DVF().n;
                WIN32_FILE_ATTRIBUTE_DATA fa;
                g_idlg.bytes = GetFileAttributesExW(DVF().path.c_str(), GetFileExInfoStandard, &fa)
                             ? (long long)(((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) : 0;
                g_idlgShots = true;
            }
        // CI preview seed 6: fileB=<path> loads pane B so the split's scrollbar
        // math can be verified against a REAL second document - pane B's own
        // pair of overlay bars rides its own card edges, pane A's hugs the
        // divider, and neither thumb may wash out over a page or a stale strip
        for (int a = 3; a < argc; a++)
            if (!wcsncmp(argv[a], L"fileB=", 6)) TabOpenInto(true, argv[a] + 6);
        // CI preview seed 6b: tab2=<path> opens a second document as a new tab
        // in pane A through the real TabOpenInto, so the release screenshot
        // shows the band KillerPDF shows from its second document - the front
        // tab with its accent stripe and dirty dot, the neighbor on the field,
        // the hairline and the + at the card's edge
        for (int a = 3; a < argc; a++)
            if (!wcsncmp(argv[a], L"tab2=", 5)) TabOpenInto(false, argv[a] + 5);
        // CI preview seed 7: tool=N switches the focused pane's tool through the
        // real SetTool, so the rail's selected-state face and the tool's cursor
        // state are what the shot shows
        for (int a = 3; a < argc; a++)
            if (!wcsncmp(argv[a], L"tool=", 5)) SetTool(_wtoi(argv[a] + 5), FocusB());
        // CI preview seed 8: annot=demo seeds one committed annotation of each
        // primitive KillerPDF's tools produce - a yellow per-line highlight, a
        // red ink stroke (Draw/Line's commit) and a filled red rectangle
        // (Shapes' commit) - over page 1's own DIP space, so the render path
        // and its overlay order are pixel-verifiable
        for (int a = 3; a < argc; a++)
            if (!wcscmp(argv[a], L"annot=demo")) {
                DocState& D = DVF();
                if (D.n) {
                    TtFor(D, 0);   // the text layer warms the same way a live drag would
                    Annot hl; hl.type = AT_HIGHLIGHT;
                    hl.color = RGB(0xff, 0xff, 0x00); hl.alpha = 80;
                    hl.lines.push_back(FRect{ 60, 60, 200, 16 });
                    hl.x = 60; hl.y = 60; hl.w = 200; hl.h = 16;
                    D.annos[0].push_back(hl);
                    Annot ink; ink.type = AT_INK; ink.width = 3;
                    ink.color = RGB(0xff, 0x00, 0x00);
                    ink.ix = { 60, 120, 180, 240 }; ink.iy = { 110, 90, 130, 100 };
                    D.annos[0].push_back(ink);
                    Annot sh; sh.type = AT_HIGHLIGHT; sh.color = RGB(0xff, 0x00, 0x00); sh.alpha = 255;
                    sh.lines.push_back(FRect{ 60, 150, 180, 60 });
                    sh.x = 60; sh.y = 150; sh.w = 180; sh.h = 60;
                    D.annos[0].push_back(sh);
                    Annot el; el.type = AT_INK; el.width = 3; el.color = RGB(0x2E, 0x86, 0xDE);
                    for (int k2 = 0; k2 <= 64; k2++) {   // the ellipse's 64 segments
                        float ang = k2 * 6.2831853f / 64;
                        el.ix.push_back(240 + 80 * cosf(ang)); el.iy.push_back(180 + 40 * sinf(ang));
                    }
                    el.fill = RGB(0x2E, 0x86, 0xDE); el.fillA = 64;
                    D.annos[0].push_back(el);
                    Annot tx; tx.type = AT_TEXT; tx.fsize = 24;
                    tx.x = 60; tx.y = 270; tx.w = 165; tx.h = 30;
                    tx.color = RGB(0, 0, 0); tx.text = L"Docsy";
                    D.annos[0].push_back(tx);
                }
            }
        // CI preview seed 9: save=<path> writes the CURRENT document - demo
        // marks and all - through the real writer, no dialogs (shot mode is
        // quiet). The release then carries a file docsy itself produced, and
        // the reopen shot next to it proves what a reader finds inside.
        std::wstring saveErr;
        for (int a = 3; a < argc; a++)
            if (!wcsncmp(argv[a], L"save=", 5)) {
                DocState& D = DVF();
                if (D.n && !WriteAnnotatedPdf(D, argv[a] + 5, saveErr))
                    OutputDebugStringW((L"save seed: " + saveErr + L"\n").c_str());
            }
        // CI preview seed 10: ask=save composites the save prompt's paint -
        // KillerDialog's chrome with the amber "!" ring, the Replace message
        // and the three-button row - over the view, the same AskDialogDraw the
        // live window runs. annot=demo before it gives the shot a dirty
        // document, the only state the prompt exists in.
        for (int a = 3; a < argc; a++)
            if (!wcscmp(argv[a], L"ask=save")) {
                DocState& D = DVF();
                g_ask = AskDlg{};
                g_ask.qualifier = L" - Save";
                g_ask.message = std::wstring(L"Replace ")
                              + (D.n ? D.name : std::wstring(L"sample.pdf")) + L"?";
                g_ask.btn[0] = L"Cancel"; g_ask.btn[1] = L"Save As"; g_ask.btn[2] = L"Overwrite";
                g_ask.def = 2;
                AskMeasure();
                g_askShots = true;
            }
        // CI preview seed 11: web=1 dresses the window in the browser mode's
        // chrome and nothing else - the Safari toolbar, the reader's tab strip with
        // the green rule on the front tab, and the empty rounded content card.
        // The two web tabs carry titles but NO controller, so no engine is
        // created, nothing loads and no network is touched - the frame is as
        // deterministic as the reader's own (WebToggle itself is barred in shot
        // mode for exactly that reason: a real tab builds the environment).
        for (int a = 3; a < argc; a++)
            if (!wcscmp(argv[a], L"web=1")) {
                WebTab t1; t1.id = g_wtIds++;
                t1.url = L"https://www.google.com/"; t1.title = L"Google";
                WebTab t2; t2.id = g_wtIds++;
                t2.url = L"https://github.com/etb190/docsy";
                t2.title = L"GitHub - etb190/docsy";
                g_wt.push_back(std::move(t1)); g_wt.push_back(std::move(t2));
                g_wtCur = 0;
                g_webOn = true;
                BmLoad(); g_bm.clear(); g_bmHot = g_bmPress = -1;   // the shot's list is the demo's
                BmSeedDemo();                          // own: deterministic rows, no threads, no fetches
                if (g_wtool) ShowWindow(g_wtool, SW_SHOWNOACTIVATE);
                if (g_wstrip) ShowWindow(g_wstrip, SW_SHOWNOACTIVATE);
                LayoutMain();
                WebBarLayout();
                if (g_wedit) SetWindowTextW(g_wedit, L"");   // the edit's pixels are not part of
                                                             // the composite: an empty pill paints
                                                             // the field's centered placeholder instead
                WebSideLayout(); WebSideSync();
                WebRepaintChrome();
                if (g.view) InvalidateRect(g.view, nullptr, FALSE);
                UpdateTitle();
            }
        GetClientRect(g.main, &c);             // the seeds may have resized (split=on grows
        for (int k = 0; k <= DVF().n; k++) if (!SidePump()) break;   // the window like the real
        return Shot(argv[2], c.right, c.bottom);                     // toggle does) - re-read it
    }

    if (ocrtest) {
        // CI's OCR self-test: the bundled Tesseract against a REAL scan - the
        // sample's own lines rastered onto paper by ci/make_scan.py and wrapped
        // back into an image PDF, exactly the file a scanner hands over -
        // recognized through the same road the selection layer flies (the
        // OcrRenderMax raster, the gray conversion, KillerPDF's Sauvola). The
        // engine's name and every word land in out=<path>; CI greps them for
        // what the page carries, and a page read into nothing fails the build.
        if (!TabOpenInto(false, argv[2])) return 2;
        DocState& D = DVF();
        if (!D.n) return 2;
        std::vector<TxtCell> words;
        std::wstring engine = OcrTessReady() ? OcrTessEngineName() : std::wstring();
        if (engine.empty()) engine = L"none";
        int ow, oh;
        OcrRasterSize(D.pw[0], D.ph[0], ow, oh);
        // the direct road: the page's pixels straight into gray - the test
        // proves the RENDER and the ENGINE, not the SoftwareBitmap roundtrip
        // the OS recognizer needs (which answers null headless)
        OcrDiag diag;
        int minG = -1, maxG = -1, gw = 0, gh = 0; long long sumG = -1;
        std::vector<unsigned char> gray;
        int rot = D.prot.count(0) ? D.prot[0] : 0;
        int flip = D.pflip.count(0) ? D.pflip[0] : 0;
        bool rastered = FpuRenderGrayPage(D.path, 0, ow, oh, rot, flip, gray,
                                          &gw, &gh, &minG, &maxG, &sumG);
        bool got = rastered && OcrTessRecognizeGray(gray.data(), gw, gh,
                                                    (float)D.pw[0] / ow, (float)D.ph[0] / oh,
                                                    words, &diag);
        if (!got && engine.rfind(L"tesseract", 0) == 0) engine = L"tesseract (no words)";
        if (!rastered && engine.rfind(L"tesseract", 0) == 0) engine = L"tesseract (no raster)";
        std::wstring out = L"ocrtest.txt";
        for (int a = 3; a < argc; a++) if (!wcsncmp(argv[a], L"out=", 4)) out = argv[a] + 4;
        // the report's first lines say WHY a read came back empty: the raster the
        // engine was handed (its gray stats - a blank page reads min=max=255), the
        // recognizer's own verdict, what the iterator yielded, and the whole-page
        // text head. CI greps the words below them.
        char dg[320];
        _snprintf_s(dg, sizeof(dg), _TRUNCATE,
                    "diag raster=%dx%d rasted=%d gray=%d..%d mean=%lld rc=%d words=%d textLen=%d",
                    gw, gh, (int)rastered, minG, maxG,
                    sumG < 0 ? -1LL : (long long)(sumG / max(1, gw * gh)),
                    diag.rc, diag.words, diag.textLen);
        std::wstring text = engine + L"\n" + TessWide(dg);
        // the layer audit: the sample has no text layer (none), the partial
        // variant carries an INVISIBLE layer that maps only some lines - the
        // shape of a publisher's hidden scan-OCR that missed lines, whose
        // holes the ink audit must catch (CI greps layer=sparse there, and
        // greps the words the layer HIDES below: the engine reads them whole)
        {
            TxtPage nat; nat.w = D.pw[0]; nat.h = D.ph[0];
            bool natOk = false;
            try { natOk = TtNativeBuild(D, 0, nat); } catch (...) { natOk = false; }
            char la[96];
            if (!natOk) {
                strcpy_s(la, sizeof(la), "layer=none");
            } else {
                int holes = 0;
                bool sparse = false;
                try { sparse = rastered && !gray.empty() &&
                                TtLayerSparseRaster(gray.data(), gw, gh,
                                                    (double)D.pw[0], (double)D.ph[0],
                                                    nat.cells, &holes); }
                catch (...) { sparse = false; }
                _snprintf_s(la, sizeof(la), _TRUNCATE, "layer=%s holes=%d",
                            sparse ? "sparse" : "full", holes);
            }
            text += L"\n" + TessWide(la);
        }
        if (diag.head.size()) text += L"\n" + TessWide(diag.head.c_str());
        for (auto& c2 : words) text += L"\n" + c2.text;
        HANDLE h = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return 4;
        std::string u8 = WxU(text);
        DWORD w2 = 0; size_t off2 = 0;
        while (off2 < u8.size() && WriteFile(h, u8.data() + off2, (DWORD)(u8.size() - off2), &w2, nullptr) && w2)
            off2 += w2;
        CloseHandle(h);
        return (got && off2 == u8.size()) ? 0 : 3;
    }

    WxLoadDisk();
    BmLoad();                                  // the bookmarks' list: one file read, before any
                                               // window can paint the bar
    HistLoad();
    PrefsLoad();                               // the reading stand: the view mode, fit,
                                               // zoom and night lamp, before the first paint
    RECT wr; bool zoomed = false;
    if (WinPlaceLoad(wr, zoomed))              // the window's own stand: the size and spot
        MoveWindow(g.main, wr.left, wr.top,    // it was closed at, before the first paint
                   wr.right - wr.left, wr.bottom - wr.top, FALSE);
    ShowWindow(g.main, zoomed ? SW_SHOWMAXIMIZED : show);
    UpdateWindow(g.main);
    if (aitest) {                            // the heapwatch driver: a reader
        g_hwOn = true;                       // session's churn under heap validation
        SetTimer(g.main, 4716, 500, nullptr);
    }
    SetTimer(g.main, 4721, 2500, nullptr);   // the summary navigator's idle prewarm:
                                             // its hidden seat builds itself before
                                             // the first click needs it
    SetTimer(g.main, 4725, 70, nullptr);    // the reader's walking light: while a
                                            // read is on the air the voice's own
                                            // position walks the words green -
                                            // the tick no-ops when none plays
    // the safe-mode verdict, before anything restores: a session.ok left by
    // the last run means it ended cleanly, so everything arms; its absence
    // means that run died - this one stands the OCR pipeline down
    g_safeMode = SessionEndedBadly();
    SessionMarkClear();
    if (g_safeMode) CrashLogWrite("safemode", nullptr, 0);
    SessionRestore(argc > 1 ? argv[1] : nullptr);   // every open document rides back in,
                                                    // through the drop queue's road; a file
                                                    // on the line joins last and leads
    if (AiGetSetting("summary.discord.enabled", "0") == "1")
        DiscordPresenceStart();             // the Discord toggle's own law at boot:
                                            // on means the presence DISPLAYS, off
                                            // means the engine never starts
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
