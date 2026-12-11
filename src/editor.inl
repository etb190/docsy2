// Docsy - Text Editor module: the editor IS Word.
//
// The Quill text editor this module used to host (embedded editor_page.html,
// RCDATA 301, html open/save) is gone. In its place the editor mode loads the
// working Word app - the AI docs engine split out of genoffice and served from
// https://etb190.github.io/word/ - inside this module's own WebView2, the same
// page Word.exe opens, with Word's own ribbon, templates, recents, AI panel
// and docx open/save riding the page itself. The host keeps the mode flip, the
// toolbar (Web / PDF / AI - no Close: PDF is the way back), the tab band where
// every open document is its own tab until its x closes it, the WebView2 zoom
// and the rail card, and runs Word's fixed AI backend relay (word_bridge.cpp)
// for the whole process lifetime, so the page's AI chat works with nothing to
// configure.
#pragma once

// Forward declarations
static void WebToggle(bool on);
static void LayoutMain();
static void UpdateTitle();
static void WebEnsureEnv();
static void EditorToggle(bool on);   // EditorTabCloseAt's last-tab road lands here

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
// No Close button: EB_PDF is the way back to the reader (it always was - both
// buttons ran the same EditorToggle(false)), and one button for one action.
// No Pages button either: the thumbnails' collapse lives on the rail's own
// Pages button (the bottom-left stack's E8A9, RB_PAGES -> ToggleSide's editor
// branch) - one door for one room, lit green while the sidebar stands, the
// stand riding the session store (app.edside).
enum {
    EB_WEB, EB_PDF,
    EB_COUNT
};
static const wchar_t* const EbLabel[EB_COUNT] = {
    L"Web", L"PDF"
};
static const wchar_t* const EbGlyph[EB_COUNT] = {
    L"\uE774", L"\uE8F1"
};   // EB_PDF rides the browser's own PDF glyph (E8F1): one icon means
     // "back to the reader" everywhere the app draws it
// EB_AI is gone with the editor chat (2026-12): Word carries no AI panel
// binding anymore - the browser's tab strip and the reader's rail own the
// two side chats, and each opens the panel from its own room.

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

// The rail's card rides the page now: the card photographs the LIVE webview,
// but only the document page, never the screen around it. CapturePreview grabs
// the whole Word surface - ribbon, canvas, panels - so the host first asks the
// page where the paper sits (EdPageRectJs: the most visible page's band) and
// crops the capture down to that rect, its pixel scale calibrated against the
// viewport size the page itself reports. The rail reads as a page thumb, the
// same card the reader draws for a PDF page; before Word's app has loaded
// (start card, error card) no paper exists and the capture stays whole.
// EditorToggle, ToggleSide and ToggleFull all land here.
static HBITMAP g_edThumbBmp = nullptr;
static int g_edThumbW = 0, g_edThumbH = 0;
static bool g_edCapturing = false;
static int g_edCropX = 0, g_edCropY = 0, g_edCropW = 0, g_edCropH = 0;
static int g_edCropVw = 0, g_edCropVh = 0;
static bool g_edCropOk = false;

static void EditorRailCapture();   // the script's answer lands here

// Where is the page? The page itself answers. The .page-wrap IS the paper
// width on screen; every .page-gap (carries excluded) is the seam between two
// papers, so the gap's center line splits one page from the next - no zoom
// math, the rects are already where the screen shows them. The probe lists
// each page's band and hands back the one most visible in the viewport, the
// same card the reader draws for a PDF page.
static const wchar_t* const EdPageRectJs =
    L"(function(){try{"
    L"var d=document,vw=d.documentElement.clientWidth,vh=d.documentElement.clientHeight;"
    L"var wrap=d.querySelector('.page-wrap');"
    L"if(!wrap)return JSON.stringify({ok:false});"
    L"var wr=wrap.getBoundingClientRect();"
    L"if(wr.width<8||wr.height<8)return JSON.stringify({ok:false});"
    L"var bounds=[wr.top];"
    L"var gs=wrap.querySelectorAll('.page-gap:not(.page-gap-carry)');"
    L"for(var i=0;i<gs.length;i++){var r=gs[i].getBoundingClientRect();"
    L"if(r.height>0&&r.top>wr.top&&r.bottom<wr.bottom)bounds.push((r.top+r.bottom)/2);}"
    L"bounds.push(wr.bottom);"
    L"var pick=-1,bestA=0;"
    L"for(var i=0;i+1<bounds.length;i++){"
    L"var t=Math.max(bounds[i],0),b=Math.min(bounds[i+1],vh);"
    L"if(b-t>bestA){bestA=b-t;pick=i;}}"
    L"if(pick<0)return JSON.stringify({ok:false});"
    L"var y0=Math.max(bounds[pick],0),y1=Math.min(bounds[pick+1],vh);"
    L"if(y1-y0<8)return JSON.stringify({ok:false});"
    L"return JSON.stringify({ok:true,x:wr.left,y:y0,w:wr.width,h:y1-y0,vw:vw,vh:vh});"
    L"}catch(e){return JSON.stringify({ok:false});}})()";

static void EditorRailSync() {
    if (!g_edWeb || g_edCapturing) return;
    if (!(g_editOn && g_edSide && !g.full)) return;
    g_edCapturing = true;
    g_edCropOk = false;
    g_edWeb->ExecuteScript(EdPageRectJs,
        Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [](HRESULT hr, LPCWSTR result) -> HRESULT {
                if (SUCCEEDED(hr) && result) {
                    crxk::J j;
                    std::string outer = WxU(result);
                    // the engine hands the script's own string back JSON-quoted:
                    // both the double-encoded and the direct shape are accepted
                    crxk::J inner;
                    if (crxk::JParse(outer, j) && j.t == 's') {
                        if (crxk::JParse(j.s, inner) && inner.t == 'o') j = inner;
                    } else if (crxk::JParse(outer, j) && j.t == 'o') {}
                    if (j.t == 'o') {
                        const crxk::J* ok = j.get("ok");
                        const crxk::J* x = j.get("x");
                        const crxk::J* y = j.get("y");
                        const crxk::J* w = j.get("w");
                        const crxk::J* h = j.get("h");
                        const crxk::J* vw = j.get("vw");
                        const crxk::J* vh = j.get("vh");
                        if (ok && ok->t == 'b' && ok->b &&
                            x && y && w && h && vw && vh &&
                            x->t == 'd' && y->t == 'd' && w->t == 'd' && h->t == 'd' &&
                            vw->t == 'd' && vh->t == 'd' &&
                            w->d >= 8 && h->d >= 8 && vw->d > 0 && vh->d > 0) {
                            g_edCropX = (int)(x->d + 0.5);
                            g_edCropY = (int)(y->d + 0.5);
                            g_edCropW = (int)(w->d + 0.5);
                            g_edCropH = (int)(h->d + 0.5);
                            g_edCropVw = (int)(vw->d + 0.5);
                            g_edCropVh = (int)(vh->d + 0.5);
                            g_edCropOk = true;
                        }
                    }
                }
                EditorRailCapture();
                return S_OK;
            }).Get());
}

static void EditorRailCapture() {
    if (!g_edWeb) { g_edCapturing = false; return; }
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
                        int bw = (int)bmp.GetWidth(), bh = (int)bmp.GetHeight();
                        int cx = 0, cy = 0, cw = bw, ch = bh;
                        if (g_edCropOk && bw > 0 && bh > 0 && g_edCropVw > 0 && g_edCropVh > 0) {
                            // Calibrate against the capture itself: the rect came
                            // back in CSS pixels, the capture is that viewport at
                            // whatever DPI/zoom the webview renders
                            double sx = (double)bw / (double)g_edCropVw;
                            double sy = (double)bh / (double)g_edCropVh;
                            cx = (int)(g_edCropX * sx + 0.5);
                            cy = (int)(g_edCropY * sy + 0.5);
                            cw = (int)(g_edCropW * sx + 0.5);
                            ch = (int)(g_edCropH * sy + 0.5);
                            if (cx < 0) cx = 0;
                            if (cy < 0) cy = 0;
                            if (cx + cw > bw) cw = bw - cx;
                            if (cy + ch > bh) ch = bh - cy;
                            if (cw < 4 || ch < 4) { cx = 0; cy = 0; cw = bw; ch = bh; }
                        }
                        HBITMAP hbm = nullptr;
                        if (cw > 0 && ch > 0 && (cw != bw || ch != bh || cx != 0 || cy != 0)) {
                            // the crop: the page alone, lifted off the surface
                            Gdiplus::Bitmap crop(cw, ch);
                            Gdiplus::Graphics gx(&crop);
                            gx.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
                            gx.DrawImage(&bmp, Gdiplus::Rect(0, 0, cw, ch),
                                         cx, cy, cw, ch, Gdiplus::UnitPixel);
                            if (crop.GetLastStatus() == Gdiplus::Ok)
                                crop.GetHBITMAP(Gdiplus::Color(255, 255, 255, 255), &hbm);
                        } else {
                            bmp.GetHBITMAP(Gdiplus::Color(255, 255, 255, 255), &hbm);
                        }
                        if (hbm) {
                            if (g_edThumbBmp) DeleteObject(g_edThumbBmp);
                            g_edThumbBmp = hbm;
                            g_edThumbW = cw;
                            g_edThumbH = ch;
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

// The page's own seat: the editor element takes keyboard focus again - the
// host-side half of the caret-comes-back law (the page installs the same road
// on its window focus event; this covers the activation that never re-fired
// it). A field the page already parked the focus in (a dialog's input, the AI
// composer) is left alone.
static void EdFocusFrontPage() {
    if (!g_edWeb) return;
    g_edWeb->ExecuteScript(
        L"(function(){try{var pm=document.querySelector('.ProseMirror');"
        L"var a=document.activeElement;"
        L"if(pm&&(!a||(!pm.contains(a)&&!/^(INPUT|TEXTAREA|SELECT)$/.test(a.tagName))))"
        L"pm.focus({preventScroll:true})}catch(e){}})()",
        nullptr);
}

// The sidebar's card: the document page, lifted out of the live webview by
// EditorRailSync's script probe + CapturePreview crop (the page no longer
// rasterizes its own thumbnails - the old Quill page's 'thumbs' road is gone
// with it). Before the first capture lands the card reads as a fresh page -
// which is exactly what a new Word document is.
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
// browser. The page rides the string; no resource, no deflate step. The tab's
// own id rides the app URL's hash (#wtab=<id>): every word tab's draft lives
// under its own key, and a session's tabs find their drafts again on restart.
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
      var APP = 'https://etb190.github.io/word/#wtab=__WTAB__',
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

static std::wstring WordStartHtml(unsigned tabId) {
    int n = MultiByteToWideChar(CP_UTF8, 0, WORD_START_HTML, -1, nullptr, 0);
    std::wstring w((size_t)max(n, 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, WORD_START_HTML, -1, w.data(), n);
    if (!w.empty() && w.back() == L'\0') w.pop_back();
    std::wstring wtab = std::to_wstring((unsigned long long)tabId);
    size_t p = w.find(L"__WTAB__");
    if (p != std::wstring::npos) w.replace(p, 8, wtab);
    return w;
}

// ---- Word tabs: one document per tab, the reader's band carried over ----
//
// Every open Word document is its own WebView2 riding the shared environment -
// the reader's session model (tabs.inl): the front tab's controller is the live
// working set, switching parks the outgoing surface invisible and shows the
// incoming one, and a tab lives until its own x closes it. The band's look is
// the reader strip's own (tab_strip.inl): the grainy field, the muted 1px #555
// divider between inactive tabs, the active tab marked by the green top rule,
// the muted close x that reddens under the cursor, and the + that opens the
// next document.
struct WordAsm {                   // one docx stream's assembly: chunks land by
    std::string b64;               // stream id and the end finalizes its own - two
    int n = 0, got = 0;            // streams in flight never touch each other's bytes
};
struct WordTab {
    wrl::ComPtr<ICoreWebView2Controller> ctr;
    wrl::ComPtr<ICoreWebView2> web;
    std::wstring title = L"Word";
    double zoom = 1.0;
    unsigned id = 0;               // the tab's seat in the deck: the page's draft
                                   // key (#wtab=<id>) and the session's own name
    // the docx streams' seats: the page's save roads arrive as chunked base64
    // webmessages (the shim wrapper posts the document's own export bytes),
    // reassembled here before the write-out lands on disk. ONE SEAT PER STREAM
    // ID: the close prompt's Save and the page's own 30-second draft tick can
    // be in flight at once, and the old single seat let the tick's chunks
    // reset the save's mid-air - the end came up short, the save "timed out",
    // and the window refused to quit. The oldest abandoned stream evicts
    // first, so memory stays bounded no matter how many streams a page fires.
    std::map<std::wstring, WordAsm> asmQ;
};
static std::vector<WordTab> g_wtabs;
static int g_wact = -1;                       // the front tab

// ---- the deck's ride: the open word tabs persist in settings.json ----
// (ids in strip order, the front one, the id mint) so a restart opens the
// same tabs, and every tab's page finds its own draft again under
// #wtab=<id> - the word drafts' law ends with the tab that owns them, but
// the APP closing keeps them, so the tabs have to come back to carry it.
// Written on every open/close/activate, so even a hard death loses nothing.
static std::vector<unsigned> g_wpend;   // a session's ids waiting for their controllers
static std::vector<double> g_wpendZoom; // each pending tab's saved zoom (index-aligned)
static unsigned g_wnextid = 0;          // the mint: never reissues a live id
static int g_wrestoreAct = -1;          // the session's front tab, activated when the chain lands
static bool g_wdeckLoaded = false;      // the deck rides in exactly once per process

static void WordSessionSave() {
    std::string deck;
    for (auto& t : g_wtabs)
        deck += std::to_string((unsigned long long)t.id) + " " +
                std::to_string(t.zoom > 0 ? t.zoom : 1.0) + "\n";
    AiSetSetting("word.deck", deck);
    AiSetSetting("word.act", std::to_string(g_wact));
    AiSetSetting("word.nextid", std::to_string((unsigned long long)g_wnextid));
}

// the deck rides in ONCE per process: at startup (a launch that restores into
// the editor view) or at the first flip into Word (a launch that restored the
// reader instead - the saved tabs must still come back, not one blank one),
// never both (a re-read would re-arm wrestoreAct and re-mint nextid).
static void EditorRestoreDeck() {
    if (g_wdeckLoaded) return;             // the startup road or the first
    g_wdeckLoaded = true;                  // EditorToggle(true) owns the read
    std::string deck = AiGetSetting("word.deck", "");
    g_wnextid = (unsigned)strtoul(AiGetSetting("word.nextid", "0").c_str(), nullptr, 10);
    g_wrestoreAct = atoi(AiGetSetting("word.act", "-1").c_str());
    g_wpend.clear();
    g_wpendZoom.clear();
    for (size_t i = 0; i < deck.size();) {
        size_t e = deck.find('\n', i);
        if (e == std::string::npos) e = deck.size();
        std::string line = deck.substr(i, e - i);
        i = e + 1;
        size_t sp = line.find(' ');
        std::string idTok = sp == std::string::npos ? line : line.substr(0, sp);
        double zoom = sp == std::string::npos ? 1.0 : strtod(line.c_str() + sp + 1, nullptr);
        unsigned id = (unsigned)strtoul(idTok.c_str(), nullptr, 10);
        if (id) {
            g_wpend.push_back(id);
            g_wpendZoom.push_back(zoom > 0.05 && zoom < 6.0 ? zoom : 1.0);
            if (id > g_wnextid) g_wnextid = id;
        }
    }
}

// the tab's draft dies with the tab: the page clears its own storage seat
// (its law: closing the document IS getting rid of it), and only then the
// surface closes - the script RETURNS a promise (both roads do: the hook's
// own and the fallback's), so ExecuteScript completes only after the delete
// has actually landed, and the completed callback's Close() can never kill
// the clear mid-write. The fallback covers a page whose module never got to
// install its hook.
static std::wstring WordClearDraftJsFor(unsigned id) {
    std::wstring key = L"draft:" + std::to_wstring((unsigned long long)id);
    std::wstring js =
        L"(function(){try{if(window.__wordHostClosed)return window.__wordHostClosed();"
        L"return new Promise(function(res){var r=indexedDB.open('wordweb',1);"
        L"r.onupgradeneeded=function(){if(!r.result.objectStoreNames.contains('kv'))"
        L"r.result.createObjectStore('kv')};"
        L"r.onsuccess=function(){var tx=r.result.transaction('kv','readwrite');"
        L"tx.objectStore('kv').delete('__DK__');"
        L"tx.oncomplete=function(){res()};tx.onerror=function(){res()};"
        L"tx.onabort=function(){res()}};"
        L"r.onerror=function(){res()}})}catch(e){return Promise.resolve()}})()";
    size_t p = js.find(L"__DK__");
    if (p != std::wstring::npos) js.replace(p, 6, key);
    return js;
}

// ---- Word's own save plumbing: the every-minute autosave, the close ----
// ---- prompt, and the scroll that rides the session back ----------------
//
// The page's desktop shim is the whole road: it owns the save commands, the
// close-check protocol (dirty / filePath answers) and the menu dispatch. The
// arm script (kEdArmScript) wraps that shim the moment the page installs it,
// so three things become host-visible:
//
//   * the document's docx bytes on every save road the page runs - its own
//     30-second draft tick included - arriving here as chunked base64
//     webmessages; the host writes them under %LocalAppData%\Docsy\autosave,
//     one file per tab, refreshed on every tick: the every-minute autosave,
//     in real .docx files that survive even a lost profile
//   * the page's close-check answers (dirty + filePath), so closing a tab or
//     the app asks KillerPDF's own prompt - Save writes in place, or through
//     a Save As dialog for a document that was never on disk
//   * the editor scroll, polled here and pushed back through the arm script's
//     watchdog, so a reopened session lands where the user left it

static bool SvWaitIdle(HWND h);               // main_window.inl, after this file
static bool ReaderAnyDirty();                 // the reader panes' dirty verdict
static bool ReaderCloseSaveAll(HWND h);       // the reader's in-place close saves

static std::wstring WordAutosaveDir() {       // the autosave home: %LocalAppData%\Docsy
    return WxAppDataDir(L"autosave");         // \autosave, created on demand
}

static std::string WordB64Char =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static bool WordB64Decode(const std::string& in, std::vector<unsigned char>& out) {
    out.clear();
    int val = 0, bits = 0;
    for (unsigned char c : in) {
        if (c == '=' || c == '\r' || c == '\n') continue;
        const char* p = (const char*)memchr(WordB64Char.c_str(), c, 64);
        if (!p) return false;
        val = (val << 6) | (int)(p - WordB64Char.c_str());
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((unsigned char)((val >> bits) & 0xff));
        }
    }
    return true;
}

static std::wstring WordUrlDecode(const std::wstring& s) {
    // the page percent-encodes names and paths (encodeURIComponent): the
    // escapes ride as UTF-8 bytes, so the bytes are collected first and only
    // then widened - a document named in any script comes back intact
    std::string b;
    b.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'%' && i + 2 < s.size()) {
            wchar_t hex[3] = { s[i + 1], s[i + 2], 0 };
            wchar_t* e = nullptr;
            long v = wcstol(hex, &e, 16);
            if (e == hex + 2 && v >= 0) { b.push_back((char)v); i += 2; continue; }
        }
        if (s[i] < 0x80) b.push_back((char)s[i]);
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, b.data(), (int)b.size(), nullptr, 0);
    std::wstring w((size_t)max(n, 1), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, b.data(), (int)b.size(), w.data(), n);
    w.resize((size_t)max(n, 0));
    return w;
}

static std::wstring WordSafeName(std::wstring n) {
    const wchar_t* bad = L"\\/:*?\"<>|";
    std::wstring out;
    for (wchar_t c : n) {
        if (c && !wcschr(bad, c) && (unsigned)c >= 32) out += c;
        if (out.size() > 96) break;
    }
    // a bare name without its extension gets one: the autosave file IS a docx
    if (out.size() < 6 || _wcsicmp(out.c_str() + out.size() - 5, L".docx") != 0) out += L".docx";
    if (out == L".docx") out = L"Draft.docx";
    return out;
}

static bool WordWriteBytesAtomic(const std::wstring& target, const std::vector<unsigned char>& b) {
    // a torn autosave must never read as a good one: the write lands on a
    // sibling temp first and only a completed move adopts the name
    std::wstring tmp = target + L".docsytmp";
    if (!WxWriteFile(tmp, b.data(), b.size())) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

static void WordStoreScroll(unsigned id, const std::wstring& sc) {
    // "t l" - the editor scroll container's two offsets; empty means no seat
    if (sc.empty()) return;
    size_t sp = sc.find(L' ');
    if (sp == std::wstring::npos || sp == 0) return;
    long t = wcstol(sc.c_str(), nullptr, 10);
    long l = wcstol(sc.c_str() + sp + 1, nullptr, 10);
    if (t < 0 || t > 100000000 || l < 0 || l > 100000000) return;
    AiSetSetting("word.scroll." + std::to_string((unsigned long long)id),
                 std::to_string(t) + " " + std::to_string(l));
}

static std::wstring WordScrollRestoreJs(unsigned id) {
    std::string sc = AiGetSetting("word.scroll." + std::to_string((unsigned long long)id), "");
    if (sc.empty()) return L"";
    size_t sp = sc.find(' ');
    if (sp == std::string::npos) return L"";
    long t = strtol(sc.c_str(), nullptr, 10);
    long l = strtol(sc.c_str() + sp + 1, nullptr, 10);
    if (t <= 0) return L"";
    return L"(function(){try{window.__docsyScrollTo={t:" + std::to_wstring(t) +
           L",l:" + std::to_wstring(l) + L"}}catch(e){}})()";
}

// the close-check probe: the page answers with its OWN dirty verdict (the
// registered onCloseCheck road), the file it came from, and the editor's
// scroll seat in one roundtrip. Values ride percent-encoded strings so the
// host's field reader never meets a quote or a backslash.
static const wchar_t* const kWordProbeJs =
    L"(function(){try{"
    L"var info=window.__docsyClose||null;"
    L"if(window.__docsyCloseProbe){window.__docsyClose=null;"
    L"try{window.__docsyCloseProbe()}catch(e){}info=window.__docsyClose||info}"
    L"var s=window.__docsyScroll?window.__docsyScroll():null;"
    L"var p=info&&info.filePath?String(info.filePath):'';"
    L"return {dirty:(info&&info.dirty)?'1':'0',path:encodeURIComponent(p),"
    L"name:encodeURIComponent(p?(p.split(/[\\\\/]/).pop()||''):''),"
    L"sc:s?(Math.round(s.t)+' '+Math.round(s.l)):''}"
    L"}catch(e){return {dirty:'0',path:'',name:'',sc:''}}})()";

static std::wstring WordSaveToJs(const std::wstring& path) {
    // the host-directed save: the target rides the arm script's __docsySaveTo
    // seat; the wrapped shim never opens a picker, the bytes come back as
    // webmessage chunks, and the page marks its own state saved
    std::wstring lit;
    for (wchar_t c : path) {
        if (c == L'\\' || c == L'"') lit += L'\\';
        lit += c;
    }
    return L"(function(){try{if(!window.__docsyMenuCmd)return'nocmd';"
           L"window.__docsySaveTo='" + lit + L"';window.__docsyMenuCmd('save');"
           L"return 'sent'}catch(e){return 'err'}})()";
}

static void WordScrollProbeFront(unsigned long long id) {
    // fire-and-forget: the outgoing tab's scroll seat rides out on switches
    for (auto& t : g_wtabs) {
        if (t.id != id || !t.web) continue;
        t.web->ExecuteScript(
            L"(function(){try{var s=window.__docsyScroll?window.__docsyScroll():null;"
            L"return s?{t:Math.round(s.t),l:Math.round(s.l)}:null}catch(e){return null}})()",
            Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                [id](HRESULT, LPCWSTR res) -> HRESULT {
                    if (!res || !*res) return S_OK;
                    std::wstring j = res;
                    size_t tp = j.find(L"\"t\":");
                    size_t lp = j.find(L"\"l\":");
                    if (tp == std::wstring::npos || lp == std::wstring::npos) return S_OK;
                    long tv = wcstol(j.c_str() + tp + 4, nullptr, 10);
                    long lv = wcstol(j.c_str() + lp + 4, nullptr, 10);
                    if (tv > 0) WordStoreScroll((unsigned)id,
                                   std::to_wstring(tv) + L" " + std::to_wstring(lv));
                    return S_OK;
                }).Get());
        return;
    }
}

// ---- the close gate: one shared prompt, word's documents and the reader's ----
struct WordCloseFlow {
    bool busy = false;            // a gate is walking: it owns the ending
    bool appClose = false;        // WM_CLOSE's flow: DestroyWindow at the end
    bool tabClose = false;        // one tab's x: WordTabCloseNow at the end
    int tabIdx = -1;
    HWND hwnd = nullptr;
    std::vector<int> tabs;        // the dirty ones, strip order
    std::vector<std::wstring> paths;   // each one's target ('' = ask)
    std::vector<std::wstring> names;   // each one's own name
    size_t cur = 0;               // the chain's walking finger
    std::wstring lastDir;         // the Save As dialog's last folder
    bool saving = false;          // a save is in flight (the chunks carry it)
    int pending = 0;              // probe answers still outstanding
};
static WordCloseFlow g_wclose;

static void WordDisarmSaveSeats() {
    // the armed saveTo burns on use; a gate that dies without a save (a fail,
    // a cancel, a timeout) disarms every tab - a stale seat must never hijack
    // the user's next Ctrl+S to some old path
    for (auto& t : g_wtabs)
        if (t.web) t.web->ExecuteScript(
            L"(function(){try{window.__docsySaveTo=''}catch(e){}})()", nullptr);
}

static void WordCloseReset() {
    if (g.main) KillTimer(g.main, 4742);
    WordDisarmSaveSeats();
    g_wclose = WordCloseFlow{};
}

static void WordSaveChainNext();
static void WordTabCloseNow(int i);
static void WordProbeVerdict();              // the app close's shared-prompt decision

static void WordSaveFailed(const wchar_t* why) {
    KillTimer(g.main, 4742);
    std::wstring msg = std::wstring(L"Save failed: ") + why;
    SetStatusHold(msg);
    WordDisarmSaveSeats();
    g_wclose = WordCloseFlow{};              // the window (or tab) stays: a refused
}                                            // save is not a close, the reader's law

static void WordSaveAdvance() {
    if (!g_wclose.saving) return;
    KillTimer(g.main, 4742);
    g_wclose.saving = false;
    g_wclose.cur++;
    WordSaveChainNext();
}

static void WordSaveTimedOut() {
    if (g_wclose.saving) {                     // a save never answered: it fails, the
        WordSaveFailed(L"the save timed out"); // window (or tab) stays, exactly like
        return;                                // the reader's refused write
    }
    if (g_wclose.busy && g_wclose.pending > 0 && g_wclose.tabClose) {
        int ti = g_wclose.tabIdx;              // a dead page's x still closes: the
        g_wclose = WordCloseFlow{};            // silent tab counts as clean
        WordTabCloseNow(ti);
        return;
    }
    if (g_wclose.busy && g_wclose.pending > 0 && !g_wclose.tabClose) {
        g_wclose.pending = 0;                  // the probes never all came back: the
        WordProbeVerdict();                    // answers that landed decide, silent
        return;                                // tabs count as clean - a dead page
    }                                          // never hangs the close forever
}

static void WordSaveOne(int idx, const std::wstring& path) {
    if (idx < 0 || idx >= (int)g_wtabs.size() || !g_wtabs[idx].web) {
        WordSaveFailed(L"the document's surface is gone");
        return;
    }
    WordTab& t = g_wtabs[idx];
    g_wclose.saving = true;
    if (g.main) SetTimer(g.main, 4742, 20000, nullptr);   // a hung page never blocks
                                                          // the close forever
    t.web->ExecuteScript(
        WordSaveToJs(path).c_str(),
        Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [idx](HRESULT, LPCWSTR res) -> HRESULT {
                std::wstring r = res ? res : L"";
                if (r.find(L"sent") == std::wstring::npos) {
                    // the page never armed (start page, dead page) or the road
                    // threw: no bytes will ever come - fail the save now
                    WordSaveFailed(L"the page has no save road");
                }
                return S_OK;
            }).Get());
}

static void WordSaveChainNext() {
    if (g_wclose.cur >= g_wclose.tabs.size()) {
        bool appClose = g_wclose.appClose, tabClose = g_wclose.tabClose;
        int ti = g_wclose.tabIdx;
        HWND h = g_wclose.hwnd;
        WordCloseReset();
        if (appClose && h) DestroyWindow(h);
        if (tabClose) WordTabCloseNow(ti);
        return;
    }
    int idx = g_wclose.tabs[g_wclose.cur];
    if (idx >= (int)g_wtabs.size()) {          // the tab died mid-chain: skip it
        g_wclose.cur++;
        WordSaveChainNext();
        return;
    }
    std::wstring path = g_wclose.paths[g_wclose.cur];
    if (path.empty()) {                        // never on disk: the Save As dialog,
                                               // prefilled with the document's name
                                               // and the last folder it chose
        std::wstring name = g_wclose.names[g_wclose.cur];
        if (name.empty()) name = g_wtabs[idx].title;
        if (name == L"Word") name = L"Draft.docx";
        wchar_t buf[MAX_PATH * 2] = L"";
        if (!g_wclose.lastDir.empty()) {
            wcsncpy(buf, g_wclose.lastDir.c_str(), MAX_PATH * 2 - 2);
            size_t l = wcslen(buf);
            if (l && buf[l - 1] != L'\\') buf[l++] = L'\\';
            wcsncpy(buf + l, WordSafeName(name).c_str(), MAX_PATH * 2 - l - 1);
            buf[MAX_PATH * 2 - 1] = 0;
        } else {
            wcsncpy(buf, WordSafeName(name).c_str(), MAX_PATH * 2 - 1);
        }
        OPENFILENAMEW o{};
        o.lStructSize = sizeof o;
        o.hwndOwner = g.main;
        o.lpstrFilter = L"Word documents (*.docx)\0*.docx\0All files\0*.*\0";
        o.lpstrFile = buf;
        o.nMaxFile = (DWORD)_countof(buf);
        o.lpstrTitle = L"Save Word Document As";
        o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        o.lpstrDefExt = L"docx";
        if (!GetSaveFileNameW(&o)) {           // cancel: the close aborts here, the
            SetStatusHold(L"Save canceled");   // document stays exactly as it was
            WordCloseReset();
            return;
        }
        path = buf;
        wchar_t* slash = wcsrchr(buf, L'\\');
        if (slash && slash != buf) g_wclose.lastDir = std::wstring(buf, slash);
        g_wclose.paths[g_wclose.cur] = path;
    }
    WordSaveOne(idx, path);
}

// the docx stream's write-out: the reassembled bytes land on the save's own
// target (the prompt's chosen path) and on the autosave copy, then the close
// chain walks on. ok=false means that ONE stream came up short - the page's
// other streams carry on untouched, their seats their own.
static void WordDocxEnd(int idx, const std::wstring& saveTo, const std::wstring& name,
                        bool ok, std::vector<unsigned char>& bytes) {
    if (idx < 0 || idx >= (int)g_wtabs.size()) return;
    WordTab& t = g_wtabs[idx];
    if (!ok) {
        if (!saveTo.empty() && g_wclose.saving) WordSaveFailed(L"the document bytes did not arrive");
        return;
    }
    std::wstring asname = WordSafeName(name.empty() ? L"Draft.docx" : name);
    std::wstring ascopy = WordAutosaveDir() + L"\\wtab-" +
                          std::to_wstring((unsigned long long)t.id) + L"-" + asname;
    WordWriteBytesAtomic(ascopy, bytes);       // the every-minute seat: always refreshed
    if (!saveTo.empty()) {
        if (WordWriteBytesAtomic(saveTo, bytes))
            SetStatusHold(L"Saved " + saveTo.substr(saveTo.find_last_of(L"\\/") + 1));
        else if (g_wclose.saving) {
            WordSaveFailed(L"the file could not be written");
            return;
        }
    }
    if (!saveTo.empty() && g_wclose.saving) WordSaveAdvance();
}

static void WordDocxChunk(int idx, const std::wstring& m) {
    if (idx < 0 || idx >= (int)g_wtabs.size()) return;
    WordTab& t = g_wtabs[idx];
    std::wstring kind = WebJsonField(m, L"kind");
    std::wstring id = WebJsonField(m, L"id");
    if (id.empty()) return;
    if (kind == L"chunk") {
        int i = (int)wcstol(WebJsonField(m, L"i").c_str(), nullptr, 10);
        int n = (int)wcstol(WebJsonField(m, L"n").c_str(), nullptr, 10);
        if (n <= 0 || n > 8192 || i < 0 || i >= n) return;
        WordAsm& a = t.asmQ[id];               // this stream's own seat: the page's
        if (a.n == 0) a.n = n;                 // draft tick may stream beside the
        if (i != a.got || (int)a.b64.size() > (1 << 27)) {
            t.asmQ.erase(id);                  // a gap or an oversized stream: that
            return;                            // stream dies, its end decides
        }
        a.b64 += WxU(WebJsonField(m, L"d"));
        a.got++;
        while (t.asmQ.size() > 6)              // the oldest abandoned stream evicts
            t.asmQ.erase(t.asmQ.begin());      // first - memory stays bounded
        return;
    }
    if (kind == L"end") {
        auto it = t.asmQ.find(id);
        bool complete = it != t.asmQ.end() && it->second.n > 0 && it->second.got == it->second.n;
        std::vector<unsigned char> bytes;
        if (complete) complete = WordB64Decode(it->second.b64, bytes) && !bytes.empty();
        if (it != t.asmQ.end()) t.asmQ.erase(it);
        std::wstring saveTo = WordUrlDecode(WebJsonField(m, L"saveTo"));
        std::wstring name = WordUrlDecode(WebJsonField(m, L"name"));
        WordDocxEnd(idx, saveTo, name, complete, bytes);
    }
}

// the probe's landing: the scroll seat rides out every time, the dirty verdict
// only while a close gate is walking. A tab that vanished mid-probe still
// counts its answer (as clean) - the verdict can never wait on a dead surface.
static void WordProbeAnswer(int i, const std::wstring& j) {
    bool gone = i < 0 || i >= (int)g_wtabs.size();
    if (!gone) {
        std::wstring sc = WebJsonField(j, L"sc");
        WordStoreScroll(g_wtabs[i].id, sc);
    }
    if (!g_wclose.busy || g_wclose.pending <= 0) return;
    if (g_wclose.tabClose) {
        g_wclose.pending = 0;
        if (gone || WebJsonField(j, L"dirty") != L"1") {
            int ti = g_wclose.tabIdx;
            WordCloseReset();
            WordTabCloseNow(ti);               // clean: the x just closes
            return;
        }
        int r = AskPrompt3(L"", L"This document has unsaved changes. Save them before closing it?",
                           L"Cancel", L"Don't Save", L"Save");
        if (r != 1 && r != 2) {                                    // Cancel, Escape, an
            WordCloseReset();               // outside click: nothing moves, the
            return;                         // dismissal is NOT a save
        }
        if (r == 1) { int ti = g_wclose.tabIdx; WordCloseReset(); WordTabCloseNow(ti); return; }
        g_wclose.tabs.push_back(i);
        g_wclose.paths.push_back(WordUrlDecode(WebJsonField(j, L"path")));
        g_wclose.names.push_back(WordUrlDecode(WebJsonField(j, L"name")));
        g_wclose.saving = false;
        WordSaveChainNext();
        return;
    }
    // the app-close flow: every tab's verdict collects, the last one decides
    if (!gone && WebJsonField(j, L"dirty") == L"1") {
        g_wclose.tabs.push_back(i);
        g_wclose.paths.push_back(WordUrlDecode(WebJsonField(j, L"path")));
        g_wclose.names.push_back(WordUrlDecode(WebJsonField(j, L"name")));
    }
    if (--g_wclose.pending > 0) return;
    WordProbeVerdict();
}

// the app close's verdict: the probes have all spoken (or the 20-second guard
// counted the silent ones as clean) - the shared prompt decides what happens
// to the window
static void WordProbeVerdict() {
    static bool walking = false;
    if (walking) return;                       // a verdict is already on its road: a
                                               // timer's re-entry must not stack a
                                               // second ask on the first one
    walking = true;
    HWND h = g_wclose.hwnd;
    bool wordDirty = !g_wclose.tabs.empty();
    if (!wordDirty && !ReaderAnyDirty()) {     // nothing needs a word: the reader's
        WordCloseReset();                      // own gate never even shows
        walking = false;
        if (h) DestroyWindow(h);
        return;
    }
    int r = AskPrompt3(L"", L"You have unsaved changes. Save them before closing Docsy?",
                       L"Cancel", L"Don't Save", L"Save");
    walking = false;                           // the ask is answered: the road is free
    if (r != 1 && r != 2) {                    // Cancel, Escape, an outside click - the
        WordCloseReset();                      // window stays, nothing saved, nothing
        return;                                // closed (the dismissal is NOT a save)
    }
    if (r == 1) {                       // don't save: the reader's panes die as they
        WordCloseReset();               // always did - word's drafts survive them all,
        if (h) DestroyWindow(h);        // so a reopen still finds every document
        return;
    }
    if (!ReaderCloseSaveAll(h)) {       // a refused pane write keeps the window up
        WordCloseReset();
        return;
    }
    g_wclose.saving = false;
    WordSaveChainNext();                // the word documents save one by one
}

static void WordProbeTab(int i) {
    if (i < 0 || i >= (int)g_wtabs.size()) return;
    WordTab& t = g_wtabs[i];
    if (!t.web) {
        WordProbeAnswer(i, L"{\"dirty\":\"0\",\"path\":\"\",\"name\":\"\",\"sc\":\"\"}");
        return;
    }
    t.web->ExecuteScript(
        kWordProbeJs,
        Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [i](HRESULT, LPCWSTR res) -> HRESULT {
                WordProbeAnswer(i, res && *res ? res : L"{\"dirty\":\"0\",\"path\":\"\",\"name\":\"\",\"sc\":\"\"}");
                return S_OK;
            }).Get());
}

static bool WordCloseGate(HWND h) {
    // the app's close asks word's documents first: their verdicts ride the
    // probes, then the shared prompt covers both word and the reader
    if (g_wclose.busy) return true;            // a gate is already walking
    if (g_wtabs.empty()) return false;         // no word tabs: the reader's own road
    g_wclose = WordCloseFlow{};
    g_wclose.busy = true;
    g_wclose.appClose = true;
    g_wclose.hwnd = h;
    g_wclose.pending = (int)g_wtabs.size();
    if (g.main) SetTimer(g.main, 4742, 20000, nullptr);   // a dead page never hangs
                                                          // the close: silent tabs
                                                          // count as clean
    for (int i = 0; i < (int)g_wtabs.size(); i++) WordProbeTab(i);
    return true;
}

// the minute tick: every tab's scroll seat rides out (the docx autosave rides
// the page's own 30-second draft tick through the shim wrapper - the host's
// part is only the scroll, the pruning, and the door)
static int g_wpruneCount = 0;

static void WordPruneAutosave() {
    std::wstring dir = WordAutosaveDir() + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(dir.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    struct Keep { FILETIME ft; std::wstring name; };
    std::vector<Keep> v;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        size_t l = wcslen(fd.cFileName);
        if (l > 9 && wcscmp(fd.cFileName + l - 9, L".docsytmp") == 0) {
            DeleteFileW((WordAutosaveDir() + L"\\" + fd.cFileName).c_str());
            continue;
        }
        v.push_back({ fd.ftLastWriteTime, fd.cFileName });
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (v.size() <= 40) return;
    std::sort(v.begin(), v.end(), [](const Keep& a, const Keep& b) {
        return CompareFileTime(&a.ft, &b.ft) < 0;
    });
    for (size_t i = 0; i + 40 < v.size(); i++)
        DeleteFileW((WordAutosaveDir() + L"\\" + v[i].name).c_str());
}

static void WordAutoTick() {
    if (g_wtabs.empty()) return;
    if (++g_wpruneCount >= 10) {               // every ten minutes: the autosave
        g_wpruneCount = 0;                     // folder never grows past its cap
        WordPruneAutosave();
    }
    for (size_t k = 0; k < g_wtabs.size(); k++) {
        WordTab& t = g_wtabs[k];
        if (!t.web || !t.id) continue;
        WordScrollProbeFront(t.id);
    }
}

static void EditorTabsInvalidate() {          // the band repaints (the window
    if (g_etabs) InvalidateRect(g_etabs, nullptr, FALSE);   // exists from WM_CREATE)
}

// g_edCtr / g_edWeb / g_edTitle / g_edZoom stay the FRONT tab's fields
// everywhere outside this module - the AI panel binds to g_edWeb, the footer's
// zoom reads g_edZoom, LayoutMain bounds g_edCtr - so the tab machine keeps
// them pointed at the active tab.
static void EdSyncActive() {
    if (g_wact < 0 || g_wact >= (int)g_wtabs.size()) {
        g_edCtr = nullptr;
        g_edWeb = nullptr;
        g_edTitle = L"Word";
        g_edZoom = 1.0;
        return;
    }
    WordTab& t = g_wtabs[g_wact];
    g_edCtr = t.ctr;
    g_edWeb = t.web;
    g_edTitle = t.title;
    g_edZoom = t.zoom;
}

// the tab a webview/controller belongs to (the events arrive with the sender)
static WordTab* EdTabByWeb(ICoreWebView2* w) {
    for (auto& t : g_wtabs)
        if (t.web.Get() == w) return &t;
    return nullptr;
}
static WordTab* EdTabByCtr(ICoreWebView2Controller* c) {
    for (auto& t : g_wtabs)
        if (t.ctr.Get() == c) return &t;
    return nullptr;
}

static void EditorTabActivate(int i) {
    if (i < 0 || i >= (int)g_wtabs.size()) return;
    bool was = i == g_wact;
    int outgoing = g_wact;             // the tab that is stepping down: its scroll
                                       // seat rides out with the switch
    if (!was && outgoing >= 0 && outgoing < (int)g_wtabs.size() && g_wtabs[outgoing].ctr)
        g_wtabs[outgoing].ctr->put_IsVisible(FALSE);   // the outgoing surface parks
    g_wact = i;
    EdSyncActive();
    WordTab& t = g_wtabs[i];
    if (t.ctr) {
        RECT r; GetClientRect(g.view, &r);
        t.ctr->put_Bounds(r);
        t.ctr->put_IsVisible(g_editOn ? TRUE : FALSE);
        t.ctr->put_ZoomFactor(t.zoom > 0 ? t.zoom : 1.0);
        if (g_editOn) t.ctr->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
    StatusRepaint();
    if (!was) EditorRailSync();       // the rail's card photographs the new front tab
    WordSessionSave();                // the front tab's seat rides out with every switch
    if (!was && outgoing >= 0 && outgoing < (int)g_wtabs.size() && g_wtabs[outgoing].id)
        WordScrollProbeFront(g_wtabs[outgoing].id);
    EditorTabsInvalidate();
}

// The arm script rides AddScriptToExecuteOnDocumentCreated (before any page
// script) AND NavigationCompleted (the belt), so it lives at file scope for
// both roads. Why it waits for html/head: at document-created time
// documentElement AND head are still NULL - the parser has not built them -
// and the two scripts this replaces were silent no-ops (the pin's
// `if(!d)return` returned for good; the style append threw on null head).
// The boot therefore waits for the parser to insert them (MutationObserver on
// document), which is still before the page's first module script; a 1.2s
// watchdog re-plants the edge override if the page strips it later.
// The theme is NOT touched: the page wears its own night on a dark-mode
// Windows (its CSS follows prefers-color-scheme when no explicit pick is
// stored) and its own light on a light one - an earlier build pinned
// data-theme=light here to chase the band and white-washed Word (the band
// was never the scheme, it was the .app card's gutters, killed below).
static const wchar_t* const kEdArmScript = LR"docsyarm(
(function(){
  try{
    if (window.__docsyArm) return; window.__docsyArm = 1;
    var boot = function(){
      if (window.__docsyBoot) return; window.__docsyBoot = 1;
      var d = document.documentElement;
      // the autosave toggle's default: the page reads 'aidocs.autoSave' from
      // localStorage (unset = off) and its settings effect can race the doc
      // load - so the first boot seeds '1' (on) unless the user's own pick is
      // already stored; their later off/on picks always win over this seed
      try{
        if (window.localStorage && localStorage.getItem('aidocs.autoSave') === null)
          localStorage.setItem('aidocs.autoSave', '1');
      }catch(e){}
      var ensure = function(){
        try{
          if (!document.getElementById('__docsyEdge')) {
            var s = document.createElement('style'); s.id = '__docsyEdge';
            s.textContent = '.app{height:100% !important;margin:0 !important;border:0 !important;'
              + 'border-radius:0 !important;box-shadow:none !important}';
            (document.head||d).appendChild(s);
          }
        }catch(e){}
      };
      ensure();
      setInterval(function(){
        try{
          ensure();
          var to = window.__docsyScrollTo;
          if (to && document.querySelector('.doc-page')) {
            var el = document.querySelector('.editor-scroll') || document.scrollingElement;
            if (el) {
              el.scrollTop = to.t; el.scrollLeft = to.l || 0;
              el.__docsyTries = (el.__docsyTries||0) + 1;
              if (Math.abs(el.scrollTop - to.t) < 4 || el.__docsyTries > 14) {
                window.__docsyScrollTo = null; el.__docsyTries = 0;
              } else setTimeout(function(){ try{ el.scrollTop = to.t; el.scrollLeft = to.l||0; }catch(e){} }, 900);
            }
          }
        }catch(e){}
      }, 1200);
      window.__docsyScroll = function(){
        try{
          var el = document.querySelector('.editor-scroll') || document.scrollingElement;
          return el ? {t: Math.round(el.scrollTop), l: Math.round(el.scrollLeft)} : null;
        }catch(e){ return null }
      };
      var cur;
      var post = function(o){ try{ o.__docsy = 1; window.chrome.webview.postMessage(JSON.stringify(o)); }catch(e){} };
      var b64 = function(buf){
        var u = new Uint8Array(buf), s = '', CH = 32768;
        for (var i = 0; i < u.length; i += CH) s += String.fromCharCode.apply(null, u.subarray(i, i + CH));
        return btoa(s);
      };
      var seq = 0;
      var stream = function(id, name, path, bytes, auto, saveTo){
        try{
          if (!bytes || !bytes.byteLength || bytes.byteLength > 134217728) return;
          // (the __docsySaveTo seat is NOT cleared here: the page's own draft
          // tick and recovery copies stream through this road every few
          // seconds, and a mid-flight stream used to burn the seat the host
          // armed for the close prompt's Save - the page's real saveDocx*
          // then took its own road, no bytes ever came, the save "timed out"
          // and the window refused to quit. The seat burns only when the
          // host-directed branch below actually takes it.)
          var b = b64(bytes), N = 65536, parts = Math.max(1, Math.ceil(b.length / N));
          for (var i = 0; i < parts; i++)
            post({kind:'chunk', id:id, i:String(i), n:String(parts), d:b.substr(i*N, N)});
          post({kind:'end', id:id, name:name||'Draft.docx', path:path||'', auto:auto?'1':'0', saveTo:saveTo||''});
        }catch(e){}
      };
      var wrapOne = function(orig, k){
        var fn = orig[k];
        if (k === 'writeRecoveryCopy') return function(p, b){
          try{ if (b) stream('r'+(++seq)+':'+Date.now(), String(p).split(/[\\\/]/).pop()||'Draft.docx', String(p), b, true, ''); }catch(e){}
          return fn.apply(orig, arguments);
        };
        return function(){
          var args = Array.prototype.slice.call(arguments);
          var saveTo = window.__docsySaveTo || '';
          var bytes = (args[1] && args[1].byteLength) ? args[1] : null;
          var auto = args[args.length-1] === true;
          var name = typeof args[0] === 'string' ? args[0] : '';
          var base = name.split(/[\\\/]/).pop() || 'Draft.docx';
          var path = typeof args[2] === 'string' ? args[2] : '';
          if (saveTo && bytes) {
            // the host-directed save (the close prompt's Save): the seat burns
            // on use - one directed save per arm - so a page stream can never
            // hijack a later save to the armed path
            window.__docsySaveTo = '';
            // no picker ever opens - the bytes ride to the host, the draft
            // store remembers the content, the page marks itself saved at
            // the chosen path
            try{ if (typeof orig.saveDocxNew === 'function') orig.saveDocxNew(base, bytes, true); }catch(e){}
            stream('s'+(++seq)+':'+Date.now(), base, path, bytes, true, saveTo);
            return {ok:true, path:saveTo};
          }
          var r = fn.apply(orig, args);
          try{
            if (r && typeof r.then === 'function') r.then(function(res){
              if (res && res.ok && bytes) stream('a'+(++seq)+':'+Date.now(), base, path||res.path||'', bytes, auto, '');
              else if (res && !res.ok && auto && bytes && typeof orig.saveDocxNew === 'function') {
                try{ orig.saveDocxNew(base, bytes, true); }catch(e){}
                stream('a'+(++seq)+':'+Date.now(), base, path||name, bytes, true, '');
              }
            }, function(){});
            else if (r && r.ok && bytes) stream('a'+(++seq)+':'+Date.now(), base, path||r.path||'', bytes, auto, '');
          }catch(e){}
          return r;
        };
      };
      var wrapDesktop = function(v){
        try{
          if (!v || typeof v !== 'object') return v;
          var w = {};
          for (var k in v) { try{ w[k] = v[k]; }catch(e){} }
          ['saveDocxNew','saveDocx','saveDocxAs','saveDocxTo'].forEach(function(k){
            if (typeof w[k] === 'function') w[k] = wrapOne(v, k);
          });
          if (typeof w.writeRecoveryCopy === 'function') w.writeRecoveryCopy = wrapOne(v, 'writeRecoveryCopy');
          if (typeof w.reportCloseCheck === 'function') w.reportCloseCheck = function(info){
            try{ window.__docsyClose = info; }catch(e){}
            return v.reportCloseCheck.apply(v, arguments);
          };
          if (typeof w.onCloseCheck === 'function') w.onCloseCheck = function(cb){
            try{ window.__docsyCloseProbe = cb; }catch(e){}
            return v.onCloseCheck.apply(v, arguments);
          };
          if (typeof w.onCloseSaveRequest === 'function') w.onCloseSaveRequest = function(cb){
            try{ window.__docsyCloseSaveReq = cb; }catch(e){}
            return v.onCloseSaveRequest.apply(v, arguments);
          };
          if (typeof w.onMenuCommand === 'function') w.onMenuCommand = function(cb){
            try{ window.__docsyMenuCmd = cb; }catch(e){}
            return v.onMenuCommand.apply(v, arguments);
          };
          // Word.exe mandates the autosave toggle on; the web shim leaves it
          // to chance and the user's every-minute autosave wants it standing
          if (typeof w.getAutoSaveDefault !== 'function') w.getAutoSaveDefault = function(){ return Promise.resolve({on:true, updatedAt:1}); };
          return w;
        }catch(e){ return v; }
      };
      var install = function(v){ cur = wrapDesktop(v); };
      if ('desktop' in window) { try{ install(window.desktop); }catch(e){} }
      try{
        Object.defineProperty(window, 'desktop', {
          configurable: true,
          get: function(){ return cur; },
          set: function(v){ install(v); }
        });
      }catch(e){}
    };
    if (document.documentElement && document.head) boot();
    else { try{ var mo = new MutationObserver(function(m, o){ o.disconnect(); boot(); }); mo.observe(document, {childList:true, subtree:true}); }catch(e){ try{ setTimeout(boot, 0); }catch(e2){} } }
  }catch(e){}
})();
)docsyarm";

static void EditorTabOpen() {
    if (g_edBuilding) return;
    WebEnsureEnv();
    if (!g_wvEnv) return;
    g_edBuilding = true;
    // the tab's seat: a session's pending id first (the restore's chain),
    // otherwise a fresh one from the mint - never a reissue of a live id
    unsigned id = 0;
    double zoom = 1.0;
    if (!g_wpend.empty()) {
        id = g_wpend.front();
        g_wpend.erase(g_wpend.begin());
        // the saved zoom rides with its own id (index-aligned; a deck written
        // by an older build has no zoom and reads 1.0)
        if (!g_wpendZoom.empty()) {
            zoom = g_wpendZoom.front();
            g_wpendZoom.erase(g_wpendZoom.begin());
        }
    }
    if (!id) id = ++g_wnextid;
    else if (id > g_wnextid) g_wnextid = id;
    int idx = (int)g_wtabs.size();
    g_wtabs.push_back(WordTab{});    // the slot is reserved at once: a title must
                                     // not outrun its own controller's callback
    g_wtabs.back().id = id;
    g_wtabs.back().zoom = zoom;      // the restored stand: the controller applies
                                     // it the moment its creation callback lands
    WordSessionSave();               // the deck remembers the tab the moment it exists
    if (g.main) SetTimer(g.main, 4740, 60000, nullptr);   // the word tick: scroll
                                                          // seats + autosave pruning
    g_wvEnv->CreateCoreWebView2Controller(g.view,
        Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            [idx](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                g_edBuilding = false;
                if (FAILED(hr) || !c) {
                    if (idx < (int)g_wtabs.size()) g_wtabs.erase(g_wtabs.begin() + idx);
                    if (idx < g_wact) g_wact--;
                    if (g_wact >= (int)g_wtabs.size()) g_wact = (int)g_wtabs.size() - 1;
                    EdSyncActive();
                    EditorTabsInvalidate();
                    WordSessionSave();
                    if (!g_wpend.empty()) EditorTabOpen();   // the session's next tab
                    return S_OK;
                }
                if (idx >= (int)g_wtabs.size()) {    // the world moved while this
                    c->Close();                      // controller was in flight
                    return S_OK;
                }
                WordTab& t = g_wtabs[idx];
                t.ctr = c;
                c->get_CoreWebView2(&t.web);
                wrl::ComPtr<ICoreWebView2Controller2> c2;
                if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2))) && c2)
                    c2->put_DefaultBackgroundColor({ 255, 0xf3, 0xf2, 0xf1 });
                // The black band under and beside the Word view was the page's
                // own floating-card look, in ONE layer: `@media screen` paints
                // body #1c1c1c and .app floats above it margin 0 8px 8px 0
                // with a 1px #555 border and a 12px black shadow - an 8px
                // gutter under and right of the app card, near-black with the
                // shadow in BOTH Windows themes. kEdArmScript's edge override
                // (margin 0, border 0, shadow none, height 100%) is what kills
                // it - NOT a theme pin: an earlier build pinned
                // data-theme=light chasing this band and only white-washed
                // Word, hurting eyes on a dark Windows. The page's palette is
                // the page's own business: it follows prefers-color-scheme
                // when no explicit pick is stored and honors the user's own
                // dark pick inside Word - the host pins nothing. The same
                // script wraps the page's own desktop shim (the save roads,
                // the close-check protocol, the menu dispatch) so the docx
                // bytes, the dirty verdicts and the scroll seats become
                // host-visible: see the save plumbing block above.
                t.web->AddScriptToExecuteOnDocumentCreated(kEdArmScript, nullptr);
                EventRegistrationToken ptk;
                t.web->add_PermissionRequested(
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
                t.web->add_DocumentTitleChanged(
                    Microsoft::WRL::Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
                        [](ICoreWebView2* w, IUnknown*) -> HRESULT {
                            WordTab* tab = EdTabByWeb(w);
                            if (!tab) return S_OK;
                            LPWSTR tit = nullptr;
                            if (w && SUCCEEDED(w->get_DocumentTitle(&tit)) && tit) {
                                if (tit[0]) tab->title = tit;
                                CoTaskMemFree(tit);
                            }
                            if (tab - &g_wtabs[0] == g_wact) {   // the front tab's name
                                g_edTitle = tab->title;          // rides the footer cell
                                StatusRepaint();
                            }
                            EditorTabsInvalidate();
                            EditorRailSync();       // a named document re-photographs the card
                            return S_OK;
                        }).Get(), &ttm);
                EventRegistrationToken zkm;
                t.ctr->add_ZoomFactorChanged(
                    Microsoft::WRL::Callback<ICoreWebView2ZoomFactorChangedEventHandler>(
                        // the event's args is a bare IUnknown - the new factor rides
                        // the sender controller's own get_ZoomFactor
                        [](ICoreWebView2Controller* sender, IUnknown*) -> HRESULT {
                            WordTab* tab = sender ? EdTabByCtr(sender) : nullptr;
                            double f = 1.0;
                            if (sender && SUCCEEDED(sender->get_ZoomFactor(&f)) && tab)
                                tab->zoom = f;
                            if (tab && tab - &g_wtabs[0] == g_wact) g_edZoom = f;
                            StatusRepaint();                            // the combo and the
                            return S_OK;                                // status line follow
                        }).Get(), &zkm);
                EventRegistrationToken nck;
                t.web->add_NavigationCompleted(
                    Microsoft::WRL::Callback<ICoreWebView2NavigationCompletedEventHandler>(
                        [idx](ICoreWebView2* w, ICoreWebView2NavigationCompletedEventArgs*) -> HRESULT {
                            WordTab* tab = EdTabByWeb(w);
                            if (!tab || !tab->web) return S_OK;
                            // the belt behind the document-created arm: the same
                            // script again on the finished document (idempotent -
                            // __docsyArm answers only when the first run is live),
                            // then the tab's saved scroll seat, so the app's own
                            // document opens where the session left it
                            tab->web->ExecuteScript(kEdArmScript, nullptr);
                            std::wstring js = WordScrollRestoreJs(tab->id);
                            if (!js.empty()) tab->web->ExecuteScript(js.c_str(), nullptr);
                            (void)idx;
                            return S_OK;
                        }).Get(), &nck);
                EventRegistrationToken wmk;
                // the stages' own keys, caught at the page's door: the Word
                // webview owns every key while the caret stands in it, and
                // F1/F2/F3 would die inside the page without this hook. The
                // reader's and the browser's F-keys ride their own windows -
                // the editor's ride the accelerator road because there is no
                // host window with the focus in Word mode
                t.ctr->add_AcceleratorKeyPressed(
                    Microsoft::WRL::Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
                        [](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* a) -> HRESULT {
                            COREWEBVIEW2_KEY_EVENT_KIND kind{};
                            if (FAILED(a->get_KeyEventKind(&kind)) ||
                                kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) return S_OK;
                            UINT vk = 0;
                            if (FAILED(a->get_VirtualKey(&vk)) || !ModeKey(vk)) return S_OK;
                            BOOL handled = TRUE;                 // the stage flip is ours -
                            a->put_Handled(handled);             // the page never sees the key
                            return S_OK;
                        }).Get(), &wmk);
                t.web->add_WebMessageReceived(
                    Microsoft::WRL::Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                        [idx](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                            LPWSTR msg = nullptr;
                            if (FAILED(a->TryGetWebMessageAsString(&msg)) || !msg) return S_OK;
                            std::wstring m = msg;
                            CoTaskMemFree(msg);
                            if (m.find(L"\"kind\"") == std::wstring::npos) return S_OK;
                            WordDocxChunk(idx, m);   // the docx bytes' road: chunks in,
                            return S_OK;             // the write-out and the chain ahead
                        }).Get(), &wmk);
                std::wstring html = WordStartHtml(t.id);
                if (!html.empty() && t.web) t.web->NavigateToString(html.c_str());
                EditorTabActivate(idx);   // the new tab takes the stage at once
                if (g_wpend.empty() && g_wrestoreAct >= 0) {
                    int a = g_wrestoreAct;          // the chain is done: the session's
                    g_wrestoreAct = -1;             // own front tab takes the stage back
                    if (a >= 0 && a < (int)g_wtabs.size() && a != g_wact) EditorTabActivate(a);
                }
                if (!g_wpend.empty()) EditorTabOpen();   // the session's next tab chains in
                return S_OK;
            }).Get());
}

static void EditorEnsureInit() {
    if (!g_wtabs.empty() || g_edBuilding) return;   // the mode IS its front
    EditorTabOpen();                                // document: ensure one tab
}

static void EditorTabCloseAt(int i) {
    if (i < 0 || i >= (int)g_wtabs.size()) return;
    // the dirty gate first: the page's own close-check answers, the shared
    // prompt asks (Save writes in place, or through Save As for a document
    // that never had a path), and only then WordTabCloseNow lands
    if (g_wclose.busy) return;                     // one gate at a time
    g_wclose = WordCloseFlow{};
    g_wclose.busy = true;
    g_wclose.tabClose = true;
    g_wclose.tabIdx = i;
    g_wclose.pending = 1;
    if (g.main) SetTimer(g.main, 4742, 20000, nullptr);   // a dead page never hangs
                                                          // the x: silent = clean
    WordProbeTab(i);
}

static void WordTabCloseNow(int i) {
    if (i < 0 || i >= (int)g_wtabs.size()) return;
    bool wasActive = i == g_wact;
    if (g_wtabs[i].ctr) {
        g_wtabs[i].ctr->put_IsVisible(FALSE);
        // the tab's own state dies WITH its draft: the clear script runs first
        // and its completed callback closes the surface, so the page's storage
        // seat is gone (or refused) before the webview ends. The ComPtr rides
        // the lambda: the surface stays alive until the script has spoken.
        wrl::ComPtr<ICoreWebView2Controller> dying = g_wtabs[i].ctr;
        if (g_wtabs[i].web) {
            std::wstring js = WordClearDraftJsFor(g_wtabs[i].id);
            g_wtabs[i].web->ExecuteScript(
                js.c_str(),
                Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                    [dying](HRESULT, LPCWSTR) -> HRESULT {
                        if (dying) dying->Close();
                        return S_OK;
                    }).Get());
        } else {
            dying->Close();
        }
    }
    g_wtabs.erase(g_wtabs.begin() + i);
    if (g_wtabs.empty()) {
        g_wact = -1;
        EdSyncActive();
        WordSessionSave();           // the empty deck rides out before the mode flips
        if (g.main) KillTimer(g.main, 4740);   // no tabs: the minute tick retires
        EditorToggle(false);         // the last tab closed: the reader owns the stage
        return;
    }
    if (wasActive) {
        g_wact = -1;                 // the neighbor takes the slot: activate re-syncs
        EditorTabActivate(min(i, (int)g_wtabs.size() - 1));
    } else if (i < g_wact) {
        g_wact--;                    // a tab ahead of the front one left: reindex
    }
    WordSessionSave();
    EditorTabsInvalidate();
}

static void EditorToggle(bool on) {
    if (on == g_editOn) return;
    FlipLock flip(g.main);                         // the whole flip lands as ONE repaint -
                                                   // the reader's chrome and the Word
                                                   // surface swap in the same frame
    g_editOn = on;
    AiModeChanged();                               // the panel rebinds: Word <-> reader
    if (on) {
        // Word's thumbnails stand is Word's OWN: read from the store, never
        // copied off the reader. Each stage's stand rides its own key -
        // app.edside here, app.sideon in the reader, app.webside in the
        // browser - and opening a sidebar in one room leaves the others alone.
        g_edSide = AiGetSetting("app.edside", "1") != "0";
        if (g_webOn) WebToggle(false);
        if (g.side) ShowWindow(g.side, (g_edSide && !g.full) ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (g.rail && !g.full) ShowWindow(g.rail, SW_SHOWNOACTIVATE);
        if (g.status && !g.full) ShowWindow(g.status, SW_SHOWNOACTIVATE);   // the footer
        if (g.bar) ShowWindow(g.bar, SW_HIDE);                              // rides again
        if (g_wstrip) ShowWindow(g_wstrip, SW_HIDE);
        if (g_wtool) ShowWindow(g_wtool, SW_HIDE);
        if (g_etool) ShowWindow(g_etool, SW_SHOWNOACTIVATE);
        if (g_etabs) ShowWindow(g_etabs, SW_SHOWNOACTIVATE);   // Word's tab band rides
        // a launch that restored the reader still owes Word its tabs: the deck
        // rides in here (once per process), and EditorEnsureInit's open chain
        // carries every saved tab back - not one blank one
        if (g_wtabs.empty()) EditorRestoreDeck();
        EditorEnsureInit();                                    // the toolbar's row
    } else {
        // the reader comes back to its OWN stand (app.sideon, applied below):
        // no copy of Word's - the rooms are independent
        // Word keeps its own state (its recents, its autosave, its ribbon's
        // save road); every tab rides hidden in its controller, so switching
        // back to the reader costs nothing and the documents survive.
        if (g_edCtr) g_edCtr->put_IsVisible(FALSE);
        if (g_etool) ShowWindow(g_etool, SW_HIDE);
        if (g_etabs) ShowWindow(g_etabs, SW_HIDE);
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
    DiscordPresenceNotify();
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
    FillRect(dc, &bar, GrainBrush(1));   // flat chrome: no fade - a gradient here
                                         // read as a shadow band stacked on the tab
                                         // band's own, and the two split the field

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

        COLORREF fg = (hot || pr) ? RGB(0xff, 0xff, 0xff)
                   : RGB(0xe0, 0xe0, 0xe0);   // the Pages light lives on the rail
                                              // now (RB_PAGES), not on this bar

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
    case EB_PDF:
        EditorToggle(false);
        break;
    case EB_WEB:
        EditorToggle(false);
        WebToggle(true);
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

// ---- the band: the reader strip's own look, Word's documents in the seats ----
//
// Geometry is the reader band's, at the window's DPI: cells between a 24px
// readability floor and the 260px ceiling (TabCeilingWidth), the + hugging the
// right edge in its own 22px cell, the 3px-in faces with the 1px #555 divider
// between inactive tabs, the active tab carrying the green top rule (the
// reader's PrimaryBrush stripe) and the brighter label, the close x owning its
// own 24px zone at the cell's right. No chevron and no drag ghost: word
// documents are few, and the cells shrink so every tab always fits.
static const int WTB_CEIL = 260, WTB_BTN = 22;   // TabCeilingWidth / the + and x cell
static int WTB(int v) { return (int)(v * g.dpi); }

static int EditorTabsHot = -1, EditorTabsHotBtn = 0;   // hovered slot / 1 x, 2 plus
static int EditorTabsDown = -1, EditorTabsDownBtn = 0;

struct WordTabsGeo {
    int x0, cell, n, faceTop, faceH, plusL, btnR;
};
static void EditorTabsGeo(WordTabsGeo& G, int w) {
    G.n = (int)g_wtabs.size();
    G.x0 = WTB(4);
    G.btnR = max(G.x0, w - WTB(4));
    G.plusL = max(G.x0, G.btnR - WTB(WTB_BTN));
    G.faceTop = WTB(3);
    G.faceH = WTB(29);
    int avail = max(0, G.plusL - WTB(4) - G.x0);
    G.cell = G.n > 0 ? max(WTB(24), min(WTB(WTB_CEIL), avail / G.n)) : 0;
}

// 0 field, 1 tab face, 2 close x, 3 the + - the paint's own geometry
static int EditorTabsHitAt(POINT p, int w, int h, int& idx) {
    idx = -1;
    WordTabsGeo G; EditorTabsGeo(G, w);
    if (p.x >= G.plusL && p.x < G.btnR && p.y >= WTB(4) && p.y < WTB(24)) return 3;
    for (int i = 0; i < G.n; i++) {
        int x = G.x0 + i * G.cell;
        if (p.x >= x && p.x < x + G.cell && p.y >= G.faceTop && p.y < G.faceTop + G.faceH) {
            idx = i;
            int xr = x + G.cell - WTB(2);
            if (p.x >= xr - WTB(24) && p.x < xr &&
                p.y >= G.faceTop + WTB(2) && p.y < G.faceTop + G.faceH - WTB(2))
                return 2;
            return 1;
        }
    }
    return 0;
}

static void EditorTabsPaint(HDC dc, int w, int h) {
    RECT band{ 0, 0, w, h };
    FillRect(dc, &band, GrainBrush(1));   // flat chrome: the field, no foot fade -
                                          // the band is the same surface the toolbar
                                          // and the card's field are, not a container
    WordTabsGeo G; EditorTabsGeo(G, w);
    auto drawX = [&](int xr, int cy, bool xhot) {
        HPEN xp = CreatePen(PS_SOLID, max(1, (int)std::lround(1.2 * g.dpi)),
                            xhot ? RGB(0xE0, 0x44, 0x44) : RGB(0xa3, 0xa3, 0xa3));
        HGDIOBJ op = SelectObject(dc, xp);
        int g2 = WTB(4);                        // the 8px cross inside the 24px zone
        MoveToEx(dc, xr - g2, cy - g2, nullptr); LineTo(dc, xr + g2, cy + g2);
        MoveToEx(dc, xr + g2, cy - g2, nullptr); LineTo(dc, xr - g2, cy + g2);
        SelectObject(dc, op);
        DeleteObject(xp);
    };
    for (int i = 0; i < G.n; i++) {
        int x = G.x0 + i * G.cell;
        RECT r{ x, G.faceTop, x + G.cell, G.faceTop + G.faceH };
        bool act = (i == g_wact);
        Gdiplus::Graphics gs(dc);
        if (act) {
            // the front tab: the green rule along the top edge, the mark of
            // the document the app is in (the reader's own stripe)
            Gdiplus::SolidBrush acc(Gdiplus::Color((BYTE)255, 0x22, 0xbb, 0x56));
            gs.FillRectangle(&acc, Gdiplus::RectF((float)r.left, (float)G.faceTop,
                                                  (float)(r.right - r.left),
                                                  (float)max(1, WTB(1))));
        } else {
            // the inactive divider: a 1px #555 right border, the strip's rule
            Gdiplus::SolidBrush db(Gdiplus::Color((BYTE)255, 0x55, 0x55, 0x55));
            gs.FillRectangle(&db, Gdiplus::RectF((float)r.right - 1.f, (float)G.faceTop,
                                                 1.f, (float)G.faceH));
        }
        // the label (the document's own name), ellipsized before the close x
        RECT tr{ r.left + WTB(10), G.faceTop, r.right - WTB(24) - WTB(6), G.faceTop + G.faceH };
        TabLabel(dc, g_wtabs[i].title, tr, act ? RGB(0xe0, 0xe0, 0xe0) : RGB(0xa3, 0xa3, 0xa3));
        int xr = r.right - WTB(2) - WTB(12), cy = G.faceTop + G.faceH / 2;
        drawX(xr, cy, EditorTabsHot == i && EditorTabsHotBtn == 1);
    }
    // the + (NewTabBtn): the next Word document, RowHover under the cursor
    bool plusHot = EditorTabsHotBtn == 2;
    if (plusHot) {
        Gdiplus::Graphics gs(dc);
        gs.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::SolidBrush hb(Gdiplus::Color((BYTE)255, 0x40, 0x40, 0x40));   // RowHoverBrush
        Gdiplus::GraphicsPath hp;
        float hr = (float)WTB(3);
        hp.AddArc((float)G.plusL, (float)WTB(4), 2 * hr, 2 * hr, 180, 90);
        hp.AddArc((float)G.plusL + WTB(WTB_BTN) - 2 * hr, (float)WTB(4), 2 * hr, 2 * hr, 270, 90);
        hp.AddArc((float)G.plusL + WTB(WTB_BTN) - 2 * hr, (float)WTB(24) - 2 * hr, 2 * hr, 2 * hr, 0, 90);
        hp.AddArc((float)G.plusL, (float)WTB(24) - 2 * hr, 2 * hr, 2 * hr, 90, 90);
        hp.CloseFigure();
        gs.FillPath(&hb, &hp);
    }
    {
        int cx = G.plusL + WTB(WTB_BTN) / 2, cy = (WTB(4) + WTB(24)) / 2;
        int g2 = WTB(5);                        // the 11px plus glyph
        HPEN xp = CreatePen(PS_SOLID, 1, plusHot ? RGB(0xe0, 0xe0, 0xe0) : RGB(0xa3, 0xa3, 0xa3));
        HGDIOBJ op = SelectObject(dc, xp);
        MoveToEx(dc, cx - g2, cy, nullptr); LineTo(dc, cx + g2, cy);
        MoveToEx(dc, cx, cy - g2, nullptr); LineTo(dc, cx, cy + g2);
        SelectObject(dc, op);
        DeleteObject(xp);
    }
}

static HDC g_wtabsdc = nullptr;
static HBITMAP g_wtabsbm = nullptr;
static int g_wtabsw = 0, g_wtabsh = 0;

static void EnsureEditorTabsBack(HDC ref, int w, int h) {
    if (g_wtabsdc && g_wtabsbm && g_wtabsw == w && g_wtabsh == h) return;
    if (g_wtabsbm) DeleteObject(g_wtabsbm);
    if (!g_wtabsdc) g_wtabsdc = CreateCompatibleDC(ref);
    g_wtabsbm = CreateCompatibleBitmap(ref, max(1, w), max(1, h));
    SelectObject(g_wtabsdc, g_wtabsbm);
    g_wtabsw = w; g_wtabsh = h;
}

static LRESULT CALLBACK EditorTabsProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        if (r.right > 0 && r.bottom > 0) {
            EnsureEditorTabsBack(dc, r.right, r.bottom);
            POINT po{ 0, 0 }; MapWindowPoints(h, g.main, &po, 1);
            SetBrushOrgEx(g_wtabsdc, -po.x, -po.y, nullptr);
            EditorTabsPaint(g_wtabsdc, r.right, r.bottom);
            BitBlt(dc, 0, 0, r.right, r.bottom, g_wtabsdc, 0, 0, SRCCOPY);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: {
        RECT r; GetClientRect(h, &r);
        POINT po{ 0, 0 }; MapWindowPoints(h, g.main, &po, 1);
        SetBrushOrgEx((HDC)wp, -po.x, -po.y, nullptr);
        EditorTabsPaint((HDC)wp, r.right, r.bottom);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT cl; GetClientRect(h, &cl);
        int idx = -1;
        int hit = EditorTabsHitAt(p, cl.right, cl.bottom, idx);
        int hot = hit == 1 ? idx : -1;
        int hotBtn = (hit == 2) ? 1 : (hit == 3 ? 2 : 0);
        if (hot != EditorTabsHot || hotBtn != EditorTabsHotBtn) {
            EditorTabsHot = hot;
            EditorTabsHotBtn = hotBtn;
            if (hot >= 0 || hotBtn) TrackLeave(h);
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (EditorTabsHot >= 0 || EditorTabsHotBtn) {
            EditorTabsHot = -1;
            EditorTabsHotBtn = 0;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT cl; GetClientRect(h, &cl);
        int idx = -1;
        int hit = EditorTabsHitAt(p, cl.right, cl.bottom, idx);
        EditorTabsDown = hit == 1 ? idx : -1;
        EditorTabsDownBtn = (hit == 2) ? 1 : (hit == 3 ? 2 : 0);
        if (EditorTabsDown >= 0 || EditorTabsDownBtn) SetCapture(h);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (EditorTabsDown < 0 && !EditorTabsDownBtn) return 0;
        int down = EditorTabsDown, downBtn = EditorTabsDownBtn;
        EditorTabsDown = -1; EditorTabsDownBtn = 0;
        if (GetCapture() == h) ReleaseCapture();
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT cl; GetClientRect(h, &cl);
        int idx = -1;
        int hit = EditorTabsHitAt(p, cl.right, cl.bottom, idx);
        int btn = (hit == 2) ? 1 : (hit == 3 ? 2 : 0);
        if (hit == 1 && down >= 0 && idx == down) EditorTabActivate(idx);
        else if (btn && downBtn == btn) {
            if (btn == 1 && idx >= 0) EditorTabCloseAt(idx);
            else if (btn == 2) EditorTabOpen();
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        EditorTabsDown = -1; EditorTabsDownBtn = 0;
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p; GetCursorPos(&p); ScreenToClient(h, &p);
            RECT cl; GetClientRect(h, &cl);
            int idx = -1;
            int hit = EditorTabsHitAt(p, cl.right, cl.bottom, idx);
            if (hit) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}
