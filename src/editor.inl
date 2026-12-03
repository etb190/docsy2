// Docsy2 - Text Editor module: the editor IS Word.
//
// The Quill text editor this module used to host (embedded editor_page.html,
// RCDATA 301, html open/save) is gone. In its place the editor mode loads the
// working Word app - the AI docs engine split out of genoffice and served from
// https://etb190.github.io/word/ - inside this module's own WebView2, the same
// page Word.exe opens, with Word's own ribbon, templates, recents, AI panel
// and docx open/save riding the page itself. The host keeps the mode flip, the
// toolbar (Close / Web / PDF / AI), the WebView2 zoom and the rail card, and
// runs Word's fixed AI backend relay (word_bridge.cpp) for the whole process
// lifetime, so the page's AI chat works with nothing to configure.
#pragma once

// Forward declarations
static void WebToggle(bool on);
static void LayoutMain();
static void UpdateTitle();
static void WebEnsureEnv();

// ---- Word editor state ----
static wrl::ComPtr<ICoreWebView2Controller> g_edCtr;
static wrl::ComPtr<ICoreWebView2> g_edWeb;
static bool g_edBuilding = false;
// g_edPath stays for the AI context keying (the reader's session binds by
// path); Word owns its documents, so the host never sets it now.
static std::wstring g_edPath;
static std::wstring g_edTitle = L"Word";   // rides DocumentTitleChanged: the AI
                                           // sidechat and the status cell bind
                                           // to the open document's own name

// g_edInvert and g_edZoom live in common.h: the footer's moon and combo read
// them, and the footer's module is compiled before this one.

// Toolbar buttons (Top Bar: navigation; Word's own ribbon owns document IO)
enum {
    EB_CLOSE, EB_WEB, EB_PDF, EB_AI,
    EB_COUNT
};
static const wchar_t* const EbLabel[EB_COUNT] = {
    L"Close", L"Web", L"PDF", L"AI"
};
static const wchar_t* const EbGlyph[EB_COUNT] = {
    L"\uE711", L"\uE774", L"\uE8F1", L"\uE8BD"
};   // EB_PDF rides the browser's own PDF glyph (E8F1): one icon means
     // "back to the reader" everywhere the app draws it

// the session store and the AI settings ride ai_core.inl, later in the TU
static std::string AiGetSetting(const std::string& key, const std::string& defVal);
static void AiSetSetting(const std::string& key, const std::string& val);

static int g_edHot = -1, g_edDown = -1;

// The footer's moon: the Word page runs its own light theme and reads no
// host invert command, so the reader's night lamp simply parks while Word
// owns the stage (the flag still flips, the reader finds it on return).
static void EditorToggleInvert() {
    g_edInvert = !g_edInvert;
    if (g_etool) InvalidateRect(g_etool, nullptr, FALSE);
}

// The editor's zoom rides the WebView2's own ZoomFactor - KillerPDF's
// browser-tab road: the page scales as one rendering, while this window's
// chrome (the Word toolbar, the footer) stays fixed like the reader's.
// 0 means "back to 100%".
static void EditorZoomBy(double f) {
    if (!g_edCtr) return;
    g_edZoom = (f == 0) ? 1.0 : std::clamp(g_edZoom * f, 0.25, 5.0);
    g_edCtr->put_ZoomFactor(g_edZoom);
    StatusRepaint();
}
static int EditorZoomCurrent() {                  // the nearest preset, the 2..7 space
    double pct = g_edZoom * 100;
    int best = 4; double bd = 1e9;
    for (int i = 0; i < 6; i++) {
        double d = fabs(ZoomPcts[i] * 100 - pct);
        if (d < bd) { bd = d; best = i + 2; }
    }
    return best;
}
static void EditorZoomApplyItem(int i) {
    EditorZoomBy(i == 2 ? 0 : ZoomPcts[i] / std::max(0.01, g_edZoom));
}

// The status cell's click, Word world: the open document's own name, held
// while read (the reader's StatusText_Click road over the page's title).
static void EditorStatusHoldInfo() {
    SetStatusHold(g_edTitle + L" - Word document");
}

// Full screen told the page: nothing to tell anymore (the Word page reads no
// host fullscreen command), but the footer's road still lands here.
static void EditorNotifyFull() {
}

// The rail's card rides the page now: the card photographs the LIVE webview
// itself - CapturePreview of the Word surface, whatever the document shows -
// so the rail reads as one app, not a stub. EditorToggle, ToggleSide and
// ToggleFull all land here.
static HBITMAP g_edThumbBmp = nullptr;
static int g_edThumbW = 0, g_edThumbH = 0;
static bool g_edCapturing = false;

static void EditorRailSync() {
    if (!g_edWeb || g_edCapturing) return;
    if (!(g_editOn && g_edSide && !g.full)) return;
    g_edCapturing = true;
    wrl::ComPtr<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || !stream) {
        g_edCapturing = false;
        return;
    }
    g_edWeb->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream.Get(),
        Microsoft::WRL::Callback<ICoreWebView2CapturePreviewCompletedHandler>(
            [stream](HRESULT hr) -> HRESULT {
                g_edCapturing = false;
                if (SUCCEEDED(hr) && stream) {
                    LARGE_INTEGER zero{}; stream->Seek(zero, STREAM_SEEK_SET, nullptr);
                    Gdiplus::Bitmap bmp(stream.Get());
                    if (bmp.GetLastStatus() == Gdiplus::Ok) {
                        HBITMAP hbm = nullptr;
                        bmp.GetHBITMAP(Gdiplus::Color(255, 255, 255, 255), &hbm);
                        if (hbm) {
                            if (g_edThumbBmp) DeleteObject(g_edThumbBmp);
                            g_edThumbBmp = hbm;
                            g_edThumbW = (int)bmp.GetWidth();
                            g_edThumbH = (int)bmp.GetHeight();
                            if (g.side) InvalidateRect(g.side, nullptr, FALSE);
                        }
                    }
                }
                return S_OK;
            }).Get());
}

static void EditorRefocus() {
    if (g_edCtr) {
        g_edCtr->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
}

// The sidebar's card: Word's own surface, photographed by EditorRailSync's
// CapturePreview (the page no longer rasterizes its own thumbnails - the old
// Quill page's 'thumbs' road is gone with it). Before the first capture lands
// the card reads as a fresh page - which is exactly what a new Word document is.
static void EditorSideDraw(HDC dc, int w, int h) {
    RECT r{ 0, 0, w, h };
    FillRect(dc, &r, GrainBrush(1)); // the shared dark chrome

    int cardW = min((int)(w - 32 * g.dpi), (int)(130 * g.dpi));
    int cardH = (int)(cardW * 1.294);
    int padT = (int)(8 * g.dpi), labH = (int)(20 * g.dpi), padB = (int)(6 * g.dpi), gap = (int)(2 * g.dpi);
    int x = (w - cardW) / 2;
    int y = padT;

    RECT cardR{ x, y, x + cardW, y + cardH };

    // Selection background band
    int btop = y - padT, bbot = y + cardH + gap + labH + padB;
    RECT bandR{ 0, max(0, btop), w, min(h, bbot) };
    {
        Gdiplus::Graphics gs(dc);
        Gdiplus::LinearGradientBrush gb(
            Gdiplus::Rect(bandR.left, bandR.top - 1, bandR.right - bandR.left, bandR.bottom - bandR.top + 2),
            Gdiplus::Color(255, 0x38, 0x75, 0x52),
            Gdiplus::Color(255, 0x10, 0x4e, 0x2b), 90.0f);
        gs.FillRectangle(&gb, (int)bandR.left, (int)bandR.top,
                         (int)(bandR.right - bandR.left), (int)(bandR.bottom - bandR.top));
    }

    // Card white background
    HBRUSH wbr = (HBRUSH)GetStockObject(WHITE_BRUSH);
    FillRect(dc, &cardR, wbr);

    // Blit the captured Word surface if one has landed
    if (g_edThumbBmp && g_edThumbW > 0 && g_edThumbH > 0) {
        HDC mdc = CreateCompatibleDC(dc);
        HGDIOBJ obm = SelectObject(mdc, g_edThumbBmp);
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, nullptr);
        StretchBlt(dc, x, y, cardW, cardH, mdc, 0, 0, g_edThumbW, g_edThumbH, SRCCOPY);
        SelectObject(mdc, obm);
        DeleteDC(mdc);
    }

    // Border around card
    FrameRect(dc, &cardR, ThumbEdgeBrush());

    // Label: the open document's own name (falls back to Word's own page)
    RECT lr{ 0, y + cardH + gap, w, y + cardH + gap + labH };
    SelectObject(dc, SideFont());
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0xff, 0xff, 0xff));
    const wchar_t* label = (g_edTitle.empty() || g_edTitle == L"Word") ? L"Word" : g_edTitle.c_str();
    DrawTextW(dc, label, -1, &lr, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS);
}

// The Word app's origin (the working build lives on GitHub Pages, exactly the
// deployment Word.exe opens) is baked into the start page below: it probes the
// origin, then location.replace()s to the app.

// The start page: Word.exe's own road. It probes the app origin (a tiny
// image; no CORS applies to images) and opens Word when online; offline it
// shows a clear error card with Try again - inside this window, never a
// browser. The page rides the string; no resource, no deflate step.
static const char WORD_START_HTML[] = R"rawl(<!doctype html>
<html lang="en">
  <head>
    <meta charset="utf-8" />
    <title>Word</title>
    <style>
      html, body { height: 100%; margin: 0; }
      body {
        font-family: 'Segoe UI', system-ui, sans-serif;
        background: #f3f2f1;
        color: #1b1b1b;
        display: flex; align-items: center; justify-content: center;
      }
      .card { width: 360px; text-align: center; }
      .logo {
        width: 72px; height: 72px; border-radius: 14px;
        background: #2b579a; color: #fff; font-size: 44px; font-weight: 600;
        line-height: 72px; margin: 0 auto 18px; user-select: none;
      }
      h1 { font-size: 20px; margin: 0 0 4px; font-weight: 600; }
      .status { font-size: 13px; color: #666; min-height: 18px; }
      .spin {
        width: 26px; height: 26px; border: 3px solid #dde3ee; border-top-color: #2b579a;
        border-radius: 50%; margin: 16px auto 10px; animation: s 0.9s linear infinite;
      }
      @keyframes s { to { transform: rotate(360deg); } }
      .err { display: none; }
      .err p { font-size: 13.5px; color: #444; line-height: 1.55; margin: 10px 0 14px; }
      button {
        font: 600 13.5px 'Segoe UI', sans-serif;
        background: #2b579a; color: #fff; border: 0; border-radius: 4px;
        padding: 8px 26px; cursor: pointer;
      }
      button:hover { background: #204175; }
      .tiny { font-size: 11px; color: #999; margin-top: 14px; line-height: 1.6; }
    </style>
  </head>
  <body>
    <div class="card">
      <div class="logo">W</div>
      <h1>Word</h1>
      <div id="run">
        <div class="spin"></div>
        <div class="status" id="st">Starting Word...</div>
      </div>
      <div class="err" id="err">
        <p>
          Word could not reach the internet.<br />The editor starts from the web, so it
          needs an online connection.
        </p>
        <button id="retry">Try again</button>
        <p class="tiny">Check your connection (Wi-Fi, VPN, proxy, firewall) and retry.</p>
      </div>
    </div>
    <script>
      var APP = 'https://etb190.github.io/word/',
        PROBE = 'https://etb190.github.io/word/probe.png',
        MAX = 3
      var st = document.getElementById('st'),
        run = document.getElementById('run'),
        err = document.getElementById('err')
      var n = 0
      function ok() {
        st.textContent = 'Connected - opening Word...'
        setTimeout(function () { location.replace(APP) }, 350)
      }
      function fail() { run.style.display = 'none'; err.style.display = 'block' }
      function probe() {
        n++
        if (n > MAX) { fail(); return }
        st.textContent =
          n === 1 ? 'Starting Word... checking connection'
                  : 'Still trying... (' + n + ' of ' + MAX + ')'
        var img = new Image(), done = false, timer = null
        function schedule() { setTimeout(probe, 900) }
        img.onload = function () { if (!done) { done = true; clearTimeout(timer); ok() } }
        img.onerror = function () {
          if (!done) { done = true; clearTimeout(timer); if (n >= MAX) { fail() } else { schedule() } }
        }
        timer = setTimeout(function () {
          if (!done) { done = true; if (n >= MAX) { fail() } else { schedule() } }
        }, 5000)
        img.src = PROBE + '?t=' + Date.now()
      }
      document.getElementById('retry').onclick = function () {
        err.style.display = 'none'; run.style.display = 'block'; n = 0; probe()
      }
      probe()
    </script>
  </body>
</html>)rawl";

static std::wstring WordStartHtml() {
    int n = MultiByteToWideChar(CP_UTF8, 0, WORD_START_HTML, -1, nullptr, 0);
    std::wstring w((size_t)max(n, 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, WORD_START_HTML, -1, w.data(), n);
    if (!w.empty() && w.back() == L'\0') w.pop_back();
    return w;
}

static void EditorEnsureInit() {
    if (g_edCtr || g_edBuilding) return;
    WebEnsureEnv();
    if (!g_wvEnv) return;
    g_edBuilding = true;
    g_wvEnv->CreateCoreWebView2Controller(g.view,
        Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            [](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                g_edBuilding = false;
                if (FAILED(hr) || !c) return S_OK;
                g_edCtr = c;
                c->get_CoreWebView2(&g_edWeb);
                wrl::ComPtr<ICoreWebView2Controller2> c2;
                if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2))) && c2)
                    c2->put_DefaultBackgroundColor({ 255, 0xf3, 0xf2, 0xf1 });
                EventRegistrationToken ptk;
                g_edWeb->add_PermissionRequested(
                    Microsoft::WRL::Callback<ICoreWebView2PermissionRequestedEventHandler>(
                        [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* a) -> HRESULT {
                            COREWEBVIEW2_PERMISSION_KIND kind =
                                COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION;
                            a->get_PermissionKind(&kind);
                            switch (kind) {
                            case COREWEBVIEW2_PERMISSION_KIND_MICROPHONE:
                            case COREWEBVIEW2_PERMISSION_KIND_CAMERA:
                            case COREWEBVIEW2_PERMISSION_KIND_GEOLOCATION:
                            case COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS:
                            case COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ:
                                // device/sensor capabilities a word processor has no use for
                                a->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
                                break;
                            default:
                                // everything else - local network access (the loopback AI
                                // bridge), window management, autoplay - is part of how
                                // Word works inside the app
                                a->put_State(COREWEBVIEW2_PERMISSION_STATE_ALLOW);
                                break;
                            }
                            return S_OK;
                        }).Get(), &ptk);
                EventRegistrationToken ttm;
                g_edWeb->add_DocumentTitleChanged(
                    Microsoft::WRL::Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
                        [](ICoreWebView2* w, IUnknown*) -> HRESULT {
                            LPWSTR t = nullptr;
                            if (w && SUCCEEDED(w->get_DocumentTitle(&t)) && t) {
                                if (t[0]) { g_edTitle = t; StatusRepaint(); }
                                CoTaskMemFree(t);
                            }
                            EditorRailSync();       // a named document re-photographs the card
                            return S_OK;
                        }).Get(), &ttm);
                std::wstring html = WordStartHtml();
                if (!html.empty()) {
                    g_edWeb->NavigateToString(html.c_str());
                }
                if (g_editOn) {
                    g_edCtr->put_IsVisible(TRUE);
                    RECT r; GetClientRect(g.view, &r);
                    g_edCtr->put_Bounds(r);
                    EditorRefocus();
                } else {
                    g_edCtr->put_IsVisible(FALSE);
                }
                EventRegistrationToken zkm;
                g_edCtr->add_ZoomFactorChanged(
                    Microsoft::WRL::Callback<ICoreWebView2ZoomFactorChangedEventHandler>(
                        // the event's args is a bare IUnknown - the new factor rides
                        // the sender controller's own get_ZoomFactor
                        [](ICoreWebView2Controller*, IUnknown*) -> HRESULT {
                            double f = 1.0;
                            if (g_edCtr && SUCCEEDED(g_edCtr->get_ZoomFactor(&f))) g_edZoom = f;
                            StatusRepaint();                            // the combo and the
                            return S_OK;                                // status line follow
                        }).Get(), &zkm);
                return S_OK;
            }).Get());
}

static void EditorToggle(bool on) {
    if (on == g_editOn) return;
    FlipLock flip(g.main);                         // the whole flip lands as ONE repaint -
                                                   // the reader's chrome and the Word
                                                   // surface swap in the same frame
    g_editOn = on;
    AiModeChanged();                               // the panel rebinds: Word <-> reader
    if (on) {
        g_edSide = g.sideOn;
        if (g_webOn) WebToggle(false);
        if (g.side) ShowWindow(g.side, (g_edSide && !g.full) ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (g.rail && !g.full) ShowWindow(g.rail, SW_SHOWNOACTIVATE);
        if (g.status && !g.full) ShowWindow(g.status, SW_SHOWNOACTIVATE);   // the footer
        if (g.bar) ShowWindow(g.bar, SW_HIDE);                              // rides again
        if (g_wstrip) ShowWindow(g_wstrip, SW_HIDE);
        if (g_wtool) ShowWindow(g_wtool, SW_HIDE);
        if (g_etool) ShowWindow(g_etool, SW_SHOWNOACTIVATE);
        EditorEnsureInit();
    } else {
        g.sideOn = g_edSide;
        // Word keeps its own state (its recents, its autosave, its ribbon's
        // save road); the page rides hidden in this controller, so switching
        // back to the reader costs nothing and the document survives.
        if (g_edCtr) g_edCtr->put_IsVisible(FALSE);
        if (g_etool) ShowWindow(g_etool, SW_HIDE);
        if (!g_webOn) {
            if (g.bar) ShowWindow(g.bar, SW_SHOWNOACTIVATE);
            if (g.status && !g.full) ShowWindow(g.status, SW_SHOWNOACTIVATE);
            if (g.side) ShowWindow(g.side, (g.sideOn && DVF().n && !g.full) ? SW_SHOWNOACTIVATE : SW_HIDE);
            if (g.rail && !g.full) ShowWindow(g.rail, SW_SHOWNOACTIVATE);
        }
    }
    // the strip's face swaps with the mode: without this the reader's page
    // thumbs (or the Word card) kept their old paint until the first
    // click or page turn - the stale surface read as "thumbnails don't switch"
    if (g.side) {
        InvalidateRect(g.side, nullptr, FALSE);
        SetTimer(g.side, 2, 25, nullptr);          // any pending thumbs pump in at once
    }
    LayoutMain();
    // the Word surface shows only here, after the layout: shown earlier it
    // composed at the view's OLD rect - DirectComposition reads no window
    // lock, so a webview must land at final bounds before it becomes visible
    if (g_editOn && g_edCtr) {
        RECT r; GetClientRect(g.view, &r);
        g_edCtr->put_Bounds(r);                    // LayoutMain already parked these bounds;
                                                   // the explicit set keeps the first open's
                                                   // creation callback honest too
        g_edCtr->put_IsVisible(TRUE);
        EditorRefocus();                           // the caret, not the first click
        EditorRailSync();                          // the rail's card photographs the app
    }
    RailRepaint();
    if (g.view) InvalidateRect(g.view, nullptr, FALSE);
    UpdateTitle();
    // the session remembers the view (the flag already flipped at the top)
    AiSetSetting("app.view", g_editOn ? "editor" : (g_webOn ? "web" : "pdf"));
    SumSearchReveal();   // the reader is back under Word: a card a word-search folded pops back
    SumStageSync();      // the face flip: each seat parks when its stage leaves and
                         // comes back when the stage returns - the reader's card
                         // folds over Word, and returns with the reader
}

// The session road (a saved editor view reopens, a drag lands while Word is
// up): Word owns its documents and its recents, so the host has nothing of
// its own to open here - the stub keeps the callers' shape.
static void EditorOpenFile(const std::wstring& path) {
    (void)path;
}

static RECT EditorBtnRect(int id, int w, int h) {
    HDC dc = GetDC(g.main);
    int bh = TbBtnH();
    int y0 = (int)(2 * g.dpi);
    int lx = (int)(4 * g.dpi);
    RECT res{ 0, 0, 0, 0 };
    for (int i = 0; i < EB_COUNT; i++) {
        RECT rc{ 0, 0, 0, 0 };
        HFONT of = (HFONT)SelectObject(dc, CaptionFont(g_tbcap, 14, false, L"Segoe UI"));
        DrawTextW(dc, EbLabel[i], -1, &rc, DT_CALCRECT | DT_SINGLELINE);
        SelectObject(dc, of);
        int bw = max((int)(24 * g.dpi), (int)(rc.right - rc.left)) + (int)(12 * g.dpi);
        if (i == id) {
            res = RECT{ lx, y0, lx + bw, y0 + bh };
            break;
        }
        lx += bw;
    }
    ReleaseDC(g.main, dc);
    return res;
}

static void EditorToolDraw(HDC dc, int w, int h) {
    if (w <= 0 || h <= 0) return;
    RECT bar{ 0, 0, w, h };
    FillRect(dc, &bar, GrainBrush(1));

    // Bottom fade
    {
        Gdiplus::Graphics gfade(dc);
        Gdiplus::Color c0(0, 0, 0, 0);
        Gdiplus::Color c1(0x22, 0, 0, 0);
        float fh = (float)h;
        Gdiplus::RectF fadeR(0.f, fh * 0.45f, (float)w, fh * 0.55f);
        Gdiplus::LinearGradientBrush fadeBr(fadeR, c0, c1, Gdiplus::LinearGradientModeVertical);
        gfade.FillRectangle(&fadeBr, fadeR);
    }

    SetBkMode(dc, TRANSPARENT);
    Gdiplus::Graphics gs(dc);
    gs.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    int capH = 0;
    {
        RECT mc{ 0, 0, 0, 0 };
        HFONT of = (HFONT)SelectObject(dc, CaptionFont(g_tbcap, 14, false, L"Segoe UI"));
        DrawTextW(dc, L"Word", -1, &mc, DT_CALCRECT | DT_SINGLELINE);
        SelectObject(dc, of);
        capH = mc.bottom - mc.top;
    }

    for (int i = 0; i < EB_COUNT; i++) {
        RECT r = EditorBtnRect(i, w, h);
        if (r.right <= r.left) continue;

        bool hot = (g_edHot == i);
        bool pr = (g_edDown == i && hot);

        if (hot || pr) {
            Gdiplus::GraphicsPath p;
            float rr = (float)(4 * g.dpi);
            float fx = (float)r.left, fy = (float)r.top;
            float fw = (float)(r.right - r.left), fh = (float)(r.bottom - r.top);
            p.AddArc(fx, fy, 2 * rr, 2 * rr, 180, 90);
            p.AddArc(fx + fw - 2 * rr, fy, 2 * rr, 2 * rr, 270, 90);
            p.AddArc(fx + fw - 2 * rr, fy + fh - 2 * rr, 2 * rr, 2 * rr, 0, 90);
            p.AddArc(fx, fy + fh - 2 * rr, 2 * rr, 2 * rr, 90, 90);
            p.CloseFigure();

            Gdiplus::SolidBrush fbr(pr ? Gdiplus::Color(208, 0x33, 0x33, 0x33)
                                       : Gdiplus::Color(196, 0x40, 0x40, 0x40));
            gs.FillPath(&fbr, &p);
        }

        int gh = (int)(24 * g.dpi), gap = (int)(2 * g.dpi);
        int colH = gh + gap + capH;
        int avail = (int)(r.bottom - r.top) - colH;
        int y0 = r.top + max(0, avail) / 2;
        RECT gr{ r.left, y0, r.right, y0 + gh };
        RECT cr{ r.left, y0 + gh + gap, r.right, y0 + gh + gap + capH };

        COLORREF fg = (hot || pr) ? RGB(0xff, 0xff, 0xff) : RGB(0xe0, 0xe0, 0xe0);

        // Draw Glyph
        SelectObject(dc, CaptionFont(g_tbglyph, 20, false, L"Segoe MDL2 Assets"));
        SetTextColor(dc, RGB(16, 16, 16));
        RECT gs1{ gr.left + 1, gr.top + 1, gr.right + 1, gr.bottom + 1 };
        DrawTextW(dc, EbGlyph[i], -1, &gs1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(dc, fg);
        DrawTextW(dc, EbGlyph[i], -1, &gr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Draw Label
        SelectObject(dc, CaptionFont(g_tbcap, 14, false, L"Segoe UI"));
        SetTextColor(dc, RGB(16, 16, 16));
        RECT cs1{ cr.left + 1, cr.top + 1, cr.right + 1, cr.bottom + 1 };
        DrawTextW(dc, EbLabel[i], -1, &cs1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(dc, fg);
        DrawTextW(dc, EbLabel[i], -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

static void EditorClick(int id, HWND h, const RECT& r) {
    switch (id) {
    case EB_CLOSE:
    case EB_PDF:
        EditorToggle(false);
        break;
    case EB_WEB:
        EditorToggle(false);
        WebToggle(true);
        break;
    case EB_AI:
        AiChatToggle();
        break;
    }
    EditorRefocus();
}

static HDC g_etooldc = nullptr;
static HBITMAP g_etoolbm = nullptr;
static int g_etoolw = 0, g_etoolh = 0;

static void EnsureEditorToolBack(HDC ref, int w, int h) {
    if (g_etooldc && g_etoolbm && g_etoolw == w && g_etoolh == h) return;
    if (g_etoolbm) DeleteObject(g_etoolbm);
    if (!g_etooldc) g_etooldc = CreateCompatibleDC(ref);
    g_etoolbm = CreateCompatibleBitmap(ref, max(1, w), max(1, h));
    SelectObject(g_etooldc, g_etoolbm);
    g_etoolw = w; g_etoolh = h;
}

static LRESULT CALLBACK EditorToolProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        if (r.right > 0 && r.bottom > 0) {
            EnsureEditorToolBack(dc, r.right, r.bottom);
            POINT po{ 0, 0 }; MapWindowPoints(h, g.main, &po, 1);
            SetBrushOrgEx(g_etooldc, -po.x, -po.y, nullptr);
            EditorToolDraw(g_etooldc, r.right, r.bottom);
            BitBlt(dc, 0, 0, r.right, r.bottom, g_etooldc, 0, 0, SRCCOPY);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: {
        RECT r; GetClientRect(h, &r);
        POINT po{ 0, 0 }; MapWindowPoints(h, g.main, &po, 1);
        SetBrushOrgEx((HDC)wp, -po.x, -po.y, nullptr);
        EditorToolDraw((HDC)wp, r.right, r.bottom);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT cl; GetClientRect(h, &cl);
        int hot = -1;
        for (int i = 0; i < EB_COUNT; i++) {
            RECT r = EditorBtnRect(i, cl.right, cl.bottom);
            if (PtInRect(&r, p)) { hot = i; break; }
        }
        if (hot != g_edHot) {
            g_edHot = hot;
            if (hot >= 0) TrackLeave(h);
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_edHot >= 0) {
            g_edHot = -1;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT cl; GetClientRect(h, &cl);
        for (int i = 0; i < EB_COUNT; i++) {
            RECT r = EditorBtnRect(i, cl.right, cl.bottom);
            if (PtInRect(&r, p)) {
                SetCapture(h);
                g_edDown = i; g_edHot = i;
                InvalidateRect(h, nullptr, FALSE);
                break;
            }
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (g_edDown >= 0) {
            int down = g_edDown;
            g_edDown = -1;
            if (GetCapture() == h) ReleaseCapture();
            POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            RECT cl; GetClientRect(h, &cl);
            RECT r = EditorBtnRect(down, cl.right, cl.bottom);
            bool inside = PtInRect(&r, p) != 0;
            g_edHot = -1;
            InvalidateRect(h, nullptr, FALSE);
            if (inside) {
                EditorClick(down, h, r);
            }
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (g_edDown >= 0) { g_edDown = -1; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p; GetCursorPos(&p); ScreenToClient(h, &p);
            RECT cl; GetClientRect(h, &cl);
            for (int i = 0; i < EB_COUNT; i++) {
                    RECT r = EditorBtnRect(i, cl.right, cl.bottom);
                if (PtInRect(&r, p)) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
        }
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}
