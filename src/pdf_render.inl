// ---- film-grain margins (port of KillerPDF's procedural GrainTexture) ----
// One seamless 256x256 tile of gray specks: Gaussian around 128 (sigma 150),
// softened with wrapping neighbours so the tile repeats without a seam, then
// contrast-boosted to keep dark and bright specks distinct. KillerPDF paints
// this tile at alpha 70/255 and then scales the whole overlay down by its
// theme resource GrainOpacity - 0.24 on the dark themes - so the effective
// blend is (70/255) * 0.24 ~= 0.066. Baking that product in reproduces the
// rendered frost exactly; painting at the raw alpha 70 reads as harsh TV
// static. The seed is fixed so every build shows the identical pattern, and
// the tile stays fixed to the window while pages scroll, matching KillerPDF's
// viewport-fixed overlay.
//
// Two KillerPDF details this port now keeps exactly:
//  * the lean specks. 40% of the specks lean toward the theme's secondary
//    color - the complement of the accent hue (LeanFor/Generate in
//    Controls/GrainTexture.cs). The green #22bb56 accent sits at hue 132, the
//    complement 312 lands on pink, and the family rule leans greens to purple
//    (285) instead: FromHsv(285, 0.55, 0.85) = RGB(187, 98, 217). A leaning
//    speck keeps its own lightness (k = 0.35 + 1.1*shade/255) and mixes 80% of
//    the way over, so the tint reads as a cool grey, never a color wash.
//  * the surfaces. The dark theme paints the title bar, the sidebar and the
//    footer the SAME BackgroundBrush #1c1c1c under one shared tile
//    (GrainBrushShared), which is why KillerPDF's frame reads as one
//    continuous container; only the document card is lighter (PaneBrush
//    #3a3a3a). docsy now bakes the same neutrals: slot 0 is the document
//    canvas, slot 1 the shared dark chrome (sidebar + footer + title bar all
//    return it), so the two frame the page area on two sides seamlessly.
static HBRUSH g_grainBrush[3] = { nullptr, nullptr, nullptr };
static HBITMAP g_grainBmp[3] = { nullptr, nullptr, nullptr };

static HBRUSH GrainBrush(int which) {
    if (which > 2) which = 2;
    if (g_grainBrush[which]) return g_grainBrush[which];
    const int S = 256;
    const double Spread = 150.0, Soften = 0.10, Contrast = 1.35;
    const double LeanShare = 0.40, LeanMix = 0.80;
    const double Alpha = 70.0 / 255.0 * 0.24;   // tile alpha 70 times the dark-theme GrainOpacity
    const BYTE back[3][3] = {
        { 58, 58, 58 },   // document canvas  - KillerPDF's BgCanvas/PaneBrush #3a3a3a
        { 28, 28, 28 },   // dark chrome      - BackgroundBrush/TitleBarBrush/FooterBackgroundBrush #1c1c1c
        { 20, 20, 20 },   // floating surface - MenuBackgroundBrush #141414 (the Find bar)
    };                                    // stored B,G,R; all neutral greys, exactly as the theme states them
    const double leanC[3] = { 217.0, 98.0, 187.0 };   // the purple lean, B,G,R
    auto cl = [](double v) { return v < 0 ? 0.0 : v > 255 ? 255.0 : v; };
    unsigned long long st = 1337;  // splitmix64: deterministic stream, same fixed-seed intent
    auto rnd = [&st]() {
        st += 0x9E3779B97F4A7C15ULL;
        unsigned long long z = st;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return ((z ^ (z >> 31)) >> 11) * (1.0 / 9007199254740992.0);  // [0,1)
    };
    std::vector<double> raw((size_t)S * S);
    std::vector<BYTE> lean((size_t)S * S);
    for (size_t i = 0; i < raw.size(); i++) {
        double u1 = 1.0 - rnd(), u2 = rnd();
        raw[i] = cl(128.0 + Spread * std::sqrt(-2.0 * std::log(u1)) * std::cos(2 * 3.14159265358979323846 * u2));
        lean[i] = rnd() < LeanShare;
    }
    BITMAPINFO bi{}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), S, S, 1, 32, BI_RGB };
    BYTE* px = nullptr;
    g_grainBmp[which] = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0);
    if (!px || !g_grainBmp[which]) return (HBRUSH)GetStockObject(GRAY_BRUSH);
    for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
            size_t i = (size_t)y * S + x;
            double around = (raw[((y + S - 1) % S) * S + x] + raw[((y + 1) % S) * S + x]
                           + raw[y * S + (x + S - 1) % S] + raw[y * S + (x + 1) % S]) / 4.0;
            double soft = raw[i] * (1.0 - Soften) + around * Soften;
            double shade = cl(128.0 + (soft - 128.0) * Contrast);
            double speck[3] = { shade, shade, shade };
            if (lean[i]) {
                double k = 0.35 + 1.1 * shade / 255.0;      // keeps the speck's own lightness
                for (int c = 0; c < 3; c++)
                    speck[c] = shade * (1.0 - LeanMix) + cl(leanC[c] * k) * LeanMix;
            }
            BYTE* p = px + i * 4;
            for (int c = 0; c < 3; c++) p[c] = (BYTE)std::lround(back[which][c] * (1.0 - Alpha) + speck[c] * Alpha);
            p[3] = 255;
        }
    }
    g_grainBrush[which] = CreatePatternBrush(g_grainBmp[which]);
    if (!g_grainBrush[which]) return (HBRUSH)GetStockObject(GRAY_BRUSH);
    return g_grainBrush[which];
}

static void ClearCache(DocState& D) {
    for (auto& kv : D.cache) DeleteObject(kv.second.b);
    D.cache.clear();
    D.cacheBytes = 0;
}

static void CacheDrop(DocState& D, int i) {   // one entry out, byte weight with it
    auto it = D.cache.find(i);
    if (it == D.cache.end()) return;
    D.cacheBytes -= (long long)it->second.w * it->second.h * 4;
    DeleteObject(it->second.b);
    D.cache.erase(it);
}

static HFONT UiFont() {
    if (!g_uifont) {
        g_uifont = CreateFontW(-MulDiv(9, (int)(g.dpi * 96), 72), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    }
    return g_uifont;
}

// The BMP the engine encodes is a plain 32bpp file: parse its headers straight
// into a DIB section instead of paying a GDI+ decode AND a GetHBITMAP copy on
// every page - the pixel copy is the only work left. Anything unexpected
// (palette, RLE, odd masks, absurd sizes, a short read) answers nullptr and
// the caller falls back to the GDI+ path, so this can stay naive about
// everything it does not recognize.
static HBITMAP BmpStreamToDib(IStream* is) {
    BITMAPFILEHEADER fh{};
    ULONG got = 0;
    if (!is || FAILED(is->Read(&fh, sizeof fh, &got)) || got != sizeof fh || fh.bfType != 0x4D42)
        return nullptr;
    BITMAPINFOHEADER ih{};
    if (FAILED(is->Read(&ih, sizeof ih, &got)) || got != sizeof ih || ih.biSize < sizeof ih)
        return nullptr;
    if (ih.biSize > sizeof ih) {                        // V4/V5 header: the shape is the
        LARGE_INTEGER skip{};                           // same 40-byte base plus extra fields
        skip.QuadPart = (LONGLONG)(ih.biSize - sizeof ih);
        if (FAILED(is->Seek(skip, STREAM_SEEK_CUR, nullptr))) return nullptr;
    }
    if (ih.biPlanes != 1 || ih.biBitCount != 32) return nullptr;
    if (ih.biCompression != BI_RGB && ih.biCompression != BI_BITFIELDS) return nullptr;
    if (ih.biCompression == BI_BITFIELDS) {             // only the standard BGRx masks ride -
        DWORD m[3]{};                                   // they sit right after the base header
        if (FAILED(is->Read(m, sizeof m, &got)) || got != sizeof m) return nullptr;   // in both the
        if (m[0] != 0x00FF0000u || m[1] != 0x0000FF00u || m[2] != 0x000000FFu) return nullptr;   // 40-byte and V4/V5 shapes
    }
    if (ih.biWidth <= 0 || ih.biWidth > 30000 || ih.biHeight == 0 ||
        ih.biHeight > 30000 || ih.biHeight < -30000) return nullptr;
    int w = (int)ih.biWidth, hh = (int)labs((long)ih.biHeight);
    long long stride = (long long)w * 4, bytes = stride * (long long)hh;
    if (bytes <= 0 || bytes > (512LL << 20)) return nullptr;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -hh;                        // top-down DIB: rows in scan order
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC tdc = CreateCompatibleDC(nullptr);
    HBITMAP hb = tdc ? CreateDIBSection(tdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (tdc) DeleteDC(tdc);
    if (!hb || !bits) { if (hb) DeleteObject(hb); return nullptr; }
    std::vector<BYTE> buf((size_t)bytes);
    if (FAILED(is->Read(buf.data(), (ULONG)bytes, &got)) || (long long)got != bytes) {
        DeleteObject(hb);
        return nullptr;
    }
    BYTE* dst = (BYTE*)bits;
    if (ih.biHeight < 0) memcpy(dst, buf.data(), (size_t)bytes);      // already top-down
    else for (int y = 0; y < hh; y++)                                 // bottom-up: flip
        memcpy(dst + (size_t)y * stride, buf.data() + (size_t)(hh - 1 - y) * stride, (size_t)stride);
    return hb;
}

// Every rasterizer of a PdfDocument - the worker's RenderCore and the UI
// thread's own renders (the OCR pass in RenderSoft, the save writer, shot
// mode) - queues behind this one gate: Windows.Data.Pdf does not survive two
// concurrent RenderToStreamAsync calls on one document, and before the gate a
// pre-warm OCR 250ms after a page settled raced the worker's render of the
// same page and took the process down. The wait is bounded by ONE page render
// (the lock is taken per call, never across the queue), and no path holds it
// together with the job-queue mutex, so the worker and the drain cannot cycle.
static std::mutex g_renderM;

static HBITMAP RenderCore(winrt::Windows::Data::Pdf::PdfDocument doc, int page, int w, int h,
                          int rot, int flip) {
    try {
        std::lock_guard<std::mutex> lk(g_renderM);
        // the Transform's quarter-turns and flips bake into the render: the page
        // rasterizes at its UNROTATED aspect, then GDI+ rotates/flips into the
        // caller's (already swapped) bitmap, so every downstream path - layout,
        // hit tests, annotation painting - reads ordinary w x h pixels
        int rw = (rot % 2 == 0) ? w : h, rh = (rot % 2 == 0) ? h : w;
        auto pageObj = doc.GetPage((uint32_t)page);
        PdfPageRenderOptions o;
        o.DestinationWidth((uint32_t)max(1, rw));
        o.DestinationHeight((uint32_t)max(1, rh));
        o.BackgroundColor(winrt::Windows::UI::Color{ 255, 255, 255, 255 });
        o.BitmapEncoderId(winrt::Windows::Graphics::Imaging::BitmapEncoder::BmpEncoderId()); // raw BMP: no PNG cost
        InMemoryRandomAccessStream st;
        pageObj.RenderToStreamAsync(st, o).get();
        st.Seek(0);
        winrt::com_ptr<IStream> is;
        winrt::check_hresult(CreateStreamOverRandomAccessStream(winrt::get_unknown(st), winrt::guid_of<IStream>(), is.put_void()));
        if (rot == 0 && flip == 0) {
            HBITMAP fast = BmpStreamToDib(is.get());   // one copy, no GDI+ decode:
            if (fast) return fast;                     // misses fall through to GDI+
        }
        Gdiplus::Bitmap bmp(is.get());
        if (bmp.GetLastStatus() != Gdiplus::Ok) return nullptr;
        HBITMAP hb = nullptr;
        if (rot == 0 && flip == 0) {
            bmp.GetHBITMAP(Gdiplus::Color(255, 255, 255), &hb);
            return hb;
        }
        Gdiplus::Bitmap* out = bmp.Clone(0, 0, bmp.GetWidth(), bmp.GetHeight(), PixelFormat32bppARGB);
        if (!out || out->GetLastStatus() != Gdiplus::Ok) { delete out; return nullptr; }
        // the compose order matches TransformApply's coordinate map exactly:
        // flips first, then the quarter-turns, one named call each - no enum
        // arithmetic to miscount
        if (flip & 1) out->RotateFlip(Gdiplus::RotateNoneFlipX);
        if (flip & 2) out->RotateFlip(Gdiplus::RotateNoneFlipY);
        if ((rot & 3) == 1) out->RotateFlip(Gdiplus::Rotate90FlipNone);
        else if ((rot & 3) == 2) out->RotateFlip(Gdiplus::Rotate180FlipNone);
        else if ((rot & 3) == 3) out->RotateFlip(Gdiplus::Rotate270FlipNone);
        out->GetHBITMAP(Gdiplus::Color(255, 255, 255), &hb);
        delete out;
        return hb;
    } catch (...) { return nullptr; }
}

static HBITMAP Render(DocState& D, int i, int w, int h) {
    int rot = D.prot.count(i) ? D.prot[i] : 0;
    int flip = D.pflip.count(i) ? D.pflip[i] : 0;
    // PDFium first: the engine Chrome and Edge ship reads every codec and
    // transparency feature the Windows engine garbles (JPX/JBIG2 scans, CMYK
    // JPEGs, SMask chains - the black boxes over the words). The engine render
    // stays underneath for the rare page PDFium cannot produce: no dll (the
    // exe's embedded copy missed too), a document PDFium refuses, a page that
    // fails to load.
    bool used = false;
    HBITMAP fb = FpuRenderPage(D.path, i, w, h, rot, flip, &used);
    if (fb && used) return fb;
    if (fb) DeleteObject(fb);
    return RenderCore(D.doc, i, w, h, rot, flip);
}

// Render's body generalized to its actual inputs: the file's path (PDFium
// opens its own handle) and the engine ref as the fallback. The save thread
// renders from its snapshot the same way the render worker does - never
// through a DocState& that the UI thread may be moving under it.
static HBITMAP RenderEx(const std::wstring& path, winrt::agile_ref<PdfDocument> doc,
                        int i, int w, int h, int rot, int flip) {
    bool used = false;
    HBITMAP fb = FpuRenderPage(path, i, w, h, rot, flip, &used);
    if (fb && used) return fb;
    if (fb) DeleteObject(fb);
    return RenderCore(doc.get(), i, w, h, rot, flip);
}

// ---- the async render pipeline ----
// Every page and thumbnail renders on one background worker: the UI thread
// asks (GetBmp / SidePump), gets a placeholder the same frame, and results
// land through a posted message whose drain inserts them into the same caches
// the sync path used. Shot mode (g_sync) keeps the old synchronous behavior -
// the CI previews composite one frame directly, so they must have every pixel
// now. Jobs carry the document's stable id and an agile PdfDocument ref, never
// a DocState*: the tabs vector reallocates, and the agile ref keeps the engine
// object alive even when the tab closes mid-render (the drain then finds no
// owner and frees the pixels).
static bool g_sync = false;                 // shot mode: render inside the asking call
static std::mutex g_rqM;
static std::condition_variable g_rqCv;
static bool g_rqQuit = false;
static HANDLE g_rqThread = nullptr;
static unsigned long long g_rqSeq = 0;      // bump on every ask; the worker answers the newest first
enum { RJ_PAGE, RJ_THUMB, RJ_OCR };   // OCR: the summary flight's OcrRasterSize text raster
struct RJob {
    int docId, page, kind;
    int w, h, rot, flip;                    // rot: quarter-turns; flip: 1=X 2=Y (RenderCore's own bits)
    winrt::agile_ref<winrt::Windows::Data::Pdf::PdfDocument> doc;
    unsigned long long seq;
    std::wstring path;                      // PDFium renders first now - its own file
                                            // handle rides the path; the engine ref is
                                            // the fallback's
};
struct RRes {
    int docId, page, kind;
    int w, h, rot, flip;                    // pages: rot = the packed Ent key (quarter | flip<<4)
    HBITMAP b;                              // may be null: a failed thumb caches its null as a placeholder
    unsigned long long seq;
    winrt::Windows::Graphics::Imaging::SoftwareBitmap soft{ nullptr };   // OCR jobs only:
                                            // the flight's raster - the drain hands it
                                            // to the recognition, never into a cache
};
static std::vector<RJob> g_rq;              // pending, consumed by the worker
static std::vector<RRes> g_rqDone;          // finished, drained on the UI thread
static bool RqSame(const RJob& j, int docId, int page, int kind, int w, int h, int rot, int flip) {
    return j.docId == docId && j.page == page && j.kind == kind &&
           j.w == w && j.h == h && j.rot == rot && j.flip == flip;
}
static void RqEnqueue(DocState& D, int i, int kind, int w, int h, int rot, int flip) {
    if (!D.id || !D.doc) return;
    std::lock_guard<std::mutex> lk(g_rqM);
    for (size_t k = 0; k < g_rq.size(); k++) {          // supersede a stale-size job for
        if (g_rq[k].docId == D.id && g_rq[k].page == i && g_rq[k].kind == kind) {   // the same slot
            if (RqSame(g_rq[k], D.id, i, kind, w, h, rot, flip)) {
                g_rq[k].seq = ++g_rqSeq;                // already asked: just raise its turn
                return;
            }
            g_rq[k] = g_rq.back(); g_rq.pop_back(); k--;    // old size is wasted work now
        }
    }
    for (auto& r : g_rqDone)                            // a matching result is waiting to
        if (r.docId == D.id && r.page == i && r.kind == kind &&
            r.w == w && r.h == h && r.rot == rot && r.flip == flip) return;   // drain: no second render
    g_rq.push_back(RJob{ D.id, i, kind, w, h, rot, flip, winrt::make_agile(D.doc), ++g_rqSeq,
                         D.path });
    g_rqCv.notify_one();
}
static void RqPurgeThumbs(int docId, int first, int last) {
    std::lock_guard<std::mutex> lk(g_rqM);
    for (size_t k = 0; k < g_rq.size(); k++) {          // thumb jobs for another document - the
        if (g_rq[k].kind != RJ_THUMB) continue;         // strip switched - or for pages the scroll
        if (g_rq[k].docId == docId && g_rq[k].page >= first - 1 && g_rq[k].page <= last + 1) continue;
        g_rq[k] = g_rq.back(); g_rq.pop_back(); k--;    // left behind: neither will ever be looked at,
    }                                                   // so the worker must not spend renders on them
}
// the worker's own OCR raster: the SoftwareBitmap input the recognition consumes
// (defined below the page render, forward-declared here because the queue runs first)
static winrt::Windows::Graphics::Imaging::SoftwareBitmap RenderSoftDoc(
        winrt::agile_ref<winrt::Windows::Data::Pdf::PdfDocument> doc,
        int i, int w, int h, int rot, int flip);
static DWORD WINAPI RqWorker(LPVOID) {
    try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
    for (;;) {
        RJob j;
        {
            std::unique_lock<std::mutex> lk(g_rqM);
            g_rqCv.wait(lk, [] { return g_rqQuit || !g_rq.empty(); });
            if (g_rqQuit) break;
            size_t best = 0; bool have = false;         // PAGES before thumbs: every open and tab
            unsigned long long bs = 0;                  // switch asks the strip's fifteen thumbs a
            for (size_t k = 0; k < g_rq.size(); k++)    // tick after the pages, and pure recency then
                if (g_rq[k].kind == RJ_PAGE && (!have || g_rq[k].seq > bs)) { best = k; bs = g_rq[k].seq; have = true; }
            if (!have)                                  // held the eye's page hostage behind the whole
                for (size_t k = 0; k < g_rq.size(); k++)// card shelf - seconds of white pages on every
                    if (!have || g_rq[k].seq > bs) { best = k; bs = g_rq[k].seq; have = true; }
            // an OCR flight's raster rides the same recency pass as the thumbs:
            // one flight at a time means at most one in the queue, and both are
            // background work
            j = g_rq[best];
            g_rq[best] = g_rq.back(); g_rq.pop_back();
        }
        HBITMAP b = nullptr;
        winrt::Windows::Graphics::Imaging::SoftwareBitmap soft{ nullptr };
        try {
            if (j.kind == RJ_OCR) {
                // the OCR flight's raster rides the same PDFium-first road:
                // garbage pixels would feed the recognizer garbage text, and
                // that text poisons the selection layer, the AI index and the
                // summarizer alike
                bool used = false;
                soft = FpuRenderSoftPage(j.path, j.page, j.w, j.h, j.rot, j.flip, &used);
                if (!used) soft = RenderSoftDoc(j.doc, j.page, j.w, j.h, j.rot, j.flip);
            } else {
                bool used = false;
                b = FpuRenderPage(j.path, j.page, j.w, j.h, j.rot, j.flip, &used);
                if (!used) b = RenderCore(j.doc.get(), j.page, j.w, j.h, j.rot, j.flip);
            }
        } catch (...) {}
        {
            std::lock_guard<std::mutex> lk(g_rqM);
            int protp = j.rot, flipp = j.flip;
            g_rqDone.push_back(RRes{ j.docId, j.page, j.kind, j.w, j.h,
                                     j.kind == RJ_PAGE ? (protp | (flipp << 4)) : 0, flipp, b, j.seq,
                                     std::move(soft) });
        }
        if (g.view) PostMessageW(g.view, WM_APP + 2, 0, 0);   // the drain paints the result
    }
    return 0;
}
static void RqEnsureThread() {
    if (!g_rqThread) g_rqThread = CreateThread(nullptr, 0, RqWorker, nullptr, 0, nullptr);
}
static void RqShutdown() {
    HANDLE t;
    { std::lock_guard<std::mutex> lk(g_rqM); g_rqQuit = true; t = g_rqThread; g_rqThread = nullptr; }
    g_rqCv.notify_all();
    if (t) { WaitForSingleObject(t, 3000); CloseHandle(t); }
}

// The paint ask. An exact hit answers itself. A miss enqueues the worker render
// and answers nothing (the frame paints a placeholder, the drain lands pixels).
// And a wrong-SIZE entry - a zoom the worker has not caught up with - keeps
// speaking for the page: it comes back with its true shape in bw/bh and Draw
// stretches it into the new rect, so a zoom gesture never blanks the pages it
// is resizing; the fresh render rides the queue the whole time. A transform
// mismatch still drops and goes white: sideways pixels stretched into an
// upright rect read broken, a placeholder reads pending. `exact` keeps the old
// contract for callers that sample page pixels at the CURRENT scale (the text
// box's tone sampler) - they must not be handed another zoom's raster.
static HBITMAP GetBmpEx(DocState& D, int i, int w, int h, int& bw, int& bh, bool exact) {
    bw = w; bh = h;
    auto it = D.cache.find(i);
    int rot = (D.prot.count(i) ? D.prot[i] : 0) | (D.pflip.count(i) ? D.pflip[i] << 4 : 0);
    if (it != D.cache.end()) {
        if (it->second.w == w && it->second.h == h && it->second.rot == rot) { it->second.t = ++D.tick; return it->second.b; }
        if (!exact && !g_sync && it->second.rot == rot) {   // stale size, same transform:
            it->second.t = ++D.tick;                        // the eye's page stays warm while
            RqEnqueue(D, i, RJ_PAGE, w, h, rot & 3, rot >> 4);   // the right-size render flies
            RqEnsureThread();
            bw = it->second.w; bh = it->second.h;
            return it->second.b;
        }
        CacheDrop(D, i);
    }
    if (!g_sync) {                                     // live: the worker owns the render -
        RqEnqueue(D, i, RJ_PAGE, w, h, rot & 3, rot >> 4);   // this frame paints the placeholder,
        RqEnsureThread();                              // the drain lands the pixels
        return nullptr;
    }
    HBITMAP b = Render(D, i, w, h);
    if (!b) return nullptr;
    D.cache[i] = Ent{ b, w, h, rot, ++D.tick };
    D.cacheBytes += (long long)w * h * 4;
    return b;
}
static HBITMAP GetBmp(DocState& D, int i, int w, int h) {
    int bw, bh;
    return GetBmpEx(D, i, w, h, bw, bh, true);
}

// The same render as Render(), decoded as a SoftwareBitmap - the input format the
// OS OCR engine consumes for the text-selection pass. Rotated/flipped pages bake
// their transform the same way, so a transformed page's OCR cells land in its
// new coordinate space and selection keeps working there. The core touches NO
// DocState - rot/flip ride as parameters - so the render worker can run it for
// the OCR flight's queue jobs, and the UI thread never waits under the render
// gate for a 2x raster it did not ask to look at.
static winrt::Windows::Graphics::Imaging::SoftwareBitmap RenderSoftDoc(
        winrt::agile_ref<winrt::Windows::Data::Pdf::PdfDocument> doc,
        int i, int w, int h, int rot, int flip) {
    try {
        std::lock_guard<std::mutex> lk(g_renderM);   // the same gate: Windows.Data.Pdf
        int rw = (rot % 2 == 0) ? w : h, rh = (rot % 2 == 0) ? h : w;   // takes one render at a time
        auto page = doc.get().GetPage((uint32_t)i);
        PdfPageRenderOptions o;
        o.DestinationWidth((uint32_t)max(1, rw));
        o.DestinationHeight((uint32_t)max(1, rh));
        o.BackgroundColor(winrt::Windows::UI::Color{ 255, 255, 255, 255 });
        o.BitmapEncoderId(winrt::Windows::Graphics::Imaging::BitmapEncoder::BmpEncoderId());
        InMemoryRandomAccessStream st;
        page.RenderToStreamAsync(st, o).get();
        st.Seek(0);
        winrt::com_ptr<IStream> is;
        winrt::check_hresult(CreateStreamOverRandomAccessStream(winrt::get_unknown(st), winrt::guid_of<IStream>(), is.put_void()));
        Gdiplus::Bitmap bmp(is.get());
        if (bmp.GetLastStatus() != Gdiplus::Ok) return nullptr;
        if (rot == 0 && flip == 0) {
            auto dec = winrt::Windows::Graphics::Imaging::BitmapDecoder::CreateAsync(st).get();
            return dec.GetSoftwareBitmapAsync().get();
        }
        Gdiplus::Bitmap* out = bmp.Clone(0, 0, bmp.GetWidth(), bmp.GetHeight(), PixelFormat32bppARGB);
        if (!out || out->GetLastStatus() != Gdiplus::Ok) { delete out; return nullptr; }
        if (flip & 1) out->RotateFlip(Gdiplus::RotateNoneFlipX);
        if (flip & 2) out->RotateFlip(Gdiplus::RotateNoneFlipY);
        if ((rot & 3) == 1) out->RotateFlip(Gdiplus::Rotate90FlipNone);
        else if ((rot & 3) == 2) out->RotateFlip(Gdiplus::Rotate180FlipNone);
        else if ((rot & 3) == 3) out->RotateFlip(Gdiplus::Rotate270FlipNone);
        // re-encode the rotated raster so the OCR path reads the same pixels
        CLSID bmpCls{}; UINT cnt = 0, bytes = 0;
        Gdiplus::GetImageEncodersSize(&cnt, &bytes);
        std::vector<BYTE> buf(bytes);
        auto* enc = (Gdiplus::ImageCodecInfo*)buf.data();
        Gdiplus::GetImageEncoders(cnt, bytes, enc);
        for (UINT e = 0; e < cnt; e++) if (!lstrcmpW(enc[e].MimeType, L"image/bmp")) bmpCls = enc[e].Clsid;
        InMemoryRandomAccessStream st2;
        winrt::com_ptr<IStream> os;
        winrt::check_hresult(CreateStreamOverRandomAccessStream(winrt::get_unknown(st2), winrt::guid_of<IStream>(), os.put_void()));
        out->Save(os.get(), &bmpCls, nullptr);
        delete out;
        LARGE_INTEGER z0{}; z0.QuadPart = 0;
        os->Seek(z0, STREAM_SEEK_SET, nullptr);
        auto dec2 = winrt::Windows::Graphics::Imaging::BitmapDecoder::CreateAsync(st2).get();
        return dec2.GetSoftwareBitmapAsync().get();
    } catch (...) { return nullptr; }
}
static winrt::Windows::Graphics::Imaging::SoftwareBitmap RenderSoft(DocState& D, int i, int w, int h) {
    int rot = D.prot.count(i) ? D.prot[i] : 0;
    int flip = D.pflip.count(i) ? D.pflip[i] : 0;
    // the OCR flight's raster follows the page render: PDFium first, the
    // engine's raster only when PDFium cannot answer - garbage pixels would
    // feed the recognizer garbage text, and that text poisons the selection
    // layer, the AI index and the summarizer alike
    bool used = false;
    auto fb = FpuRenderSoftPage(D.path, i, w, h, rot, flip, &used);
    if (used) return fb;
    return RenderSoftDoc(winrt::make_agile(D.doc), i, w, h, rot, flip);
}

static const long long PAGE_CACHE_BUDGET = 160LL << 20;   // per document: hundreds of
                                          // light pages survive; giant zoomed pages cap it
static const long long TAB_CACHE_BUDGET = 640LL << 20;    // across a pane's whole tab strip
static void Evict(DocState& D, int lo, int hi) {
    while ((D.cacheBytes > PAGE_CACHE_BUDGET && D.cache.size() > 24) || D.cache.size() > 4096) {
        int k = -1; unsigned long long best = ~0ULL;
        for (auto& kv : D.cache)
            if ((kv.first < lo - 1 || kv.first > hi + 1) && kv.second.t < best) { best = kv.second.t; k = kv.first; }
        if (k < 0) break;
        D.cacheBytes -= (long long)D.cache[k].w * D.cache[k].h * 4;
        DeleteObject(D.cache[k].b); D.cache.erase(k);
    }
}

static int PageIn(const std::vector<int>& top, int n, int y) {
    if (n <= 0 || top.empty()) return 0;
    if (n > (int)top.size() - 1) n = (int)top.size() - 1;   // a stale layout (the focused document
    if (n <= 0) return 0;                                   // switched under it) must not walk off
    auto it = std::upper_bound(top.begin(), top.begin() + n, y);   // the array it still describes
    return std::clamp((int)(it - top.begin()) - 1, 0, n - 1);
}

// ---- view modes (KillerPDF's F5-F8) over a row-based layout ----
// Continuous keeps the classic single column; Single lays out ONE page (the
// current one) and flips pages at the wheel's edges; TwoPage pairs pages into
// spreads ((0,1), (2,3) ... - KillerPDF's default pairing, book mode is its
// opt-in setting); Grid flows 3 columns (KillerPDF's default _gridColumns).
// top[] becomes the ROW tops, px[] each page's x inside its row, rh[] the row
// heights - the single column is just the 1-page-per-row case.
static int PerRow(const DocState& D) { return D.vm == 2 ? 2 : D.vm == 3 ? 3 : 1; }
static int RowCount(const DocState& D) {
    if (!D.n) return 0;
    if (D.vm == 1) return 1;                          // single: one row holding the current page
    return (D.n + PerRow(D) - 1) / PerRow(D);
}
static int RowPage(const DocState& D, int r, int k) { return D.vm == 1 ? D.cur : r * PerRow(D) + k; }
static int RowAt(const DocState& D, int y) { return PageIn(D.top, RowCount(D), y); }
static int PageTop(const DocState& D, int i) {       // page's row top (pixel)
    if (!D.n || D.top.empty()) return 0;
    int r = std::clamp(i / PerRow(D), 0, (int)D.top.size() - 2);
    return D.top[r];
}
static int PageAt(const DocState& D, int y) {        // primary page at a viewport y
    if (!D.n) return 0;
    int r = RowAt(D, y);
    return D.vm == 1 ? D.cur : min(D.n - 1, r * PerRow(D));
}

// ---------------- text selection core (verbatim-portable geometry) ----------------
// Everything in this block is pure std:: - the same functions are compiled by
// scripts/text_check.cpp on Linux against synthetic pages.

// KillerPDF's IsRightToLeftText, over one line's cells: every Hebrew/Arabic/
// Syriac-range code point (U+0590-08FF, the presentation forms) counts right,
// every other letter counts left, and the majority sets the line's direction.
// The engine's rule is a count, not UAX #9's first-strong - a mixed line
// follows its letters.
static bool TtBandIsRtl(const TxtPage& pt, const std::vector<int>& idx) {
    int rtl = 0, ltr = 0;
    for (int i : idx)
        for (wchar_t c : pt.cells[i].text) {
            if ((c >= 0x0590 && c <= 0x08FF) ||
                (c >= 0xFB1D && c <= 0xFDFF) ||
                (c >= 0xFE70 && c <= 0xFEFF)) rtl++;
            else if (iswalpha(c) ||
                     (c >= 0x0370 && c <= 0x1FFF) ||          // Greek, Cyrillic...
                     (c >= 0x3040 && c <= 0x9FFF) ||          // kana, ideographs
                     (c >= 0xAC00 && c <= 0xD7FF) ||          // Hangul
                     (c >= 0xF900 && c <= 0xFAFF)) ltr++;
        }
    return rtl > ltr;
}

// Group cells into visual lines: a cell joins a line when its vertical band overlaps
// the line's band by at least half the smaller height, and bands grow as members join.
// Then KillerPDF's #185 column-aware reading order: each band is split at gutter-sized
// gaps into segments; narrow segments cluster into columns by X-interval overlap and
// whole columns emit left-to-right (top-to-bottom inside each), while wide segments -
// titles and footers spanning the text width - flush the open column first. Each
// line's own direction comes from TtBandIsRtl: an RTL line's words and letters both
// stream right-to-left, so the flattened cells read in logical order.
// Cells grouped into line bands by MEDIAN-CENTER proximity - KillerPDF's
// BuildLines baseline model (a new line when the baseline steps past 0.35 em)
// in box space. Docsy's old banding tested each cell against the band's
// ACCUMULATED extent, and that extent grows with every tall glyph: a line of
// parens and quotes swallowed the line below it, then the next, and two
// justified lines in one band read as interleaved garbage with doubled words
// wherever their x-ranges agreed. The median never grows: a tall glyph rides
// its own line's band without chaining it open, and lines one pitch apart
// stay split the way BuildLines' baseline step keeps them split.
struct TtBand { std::vector<int> idx; float top, bottom, med = 0; };
static std::vector<TtBand> TtMedianBands(const std::vector<TxtCell>& cells) {
    std::vector<TtBand> bands;
    std::vector<int> order(cells.size());
    for (int i = 0; i < (int)cells.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        float ca = cells[a].t + (cells[a].b - cells[a].t) / 2;
        float cb = cells[b].t + (cells[b].b - cells[b].t) / 2;
        return ca < cb;
    });
    std::vector<float> hs;
    for (const TxtCell& c : cells) if (c.b > c.t) hs.push_back(c.b - c.t);
    float hMed = 1.0f;
    if (!hs.empty()) {
        std::nth_element(hs.begin(), hs.begin() + hs.size() / 2, hs.end());
        hMed = max(1.0f, hs[hs.size() / 2]);
    }
    for (int i : order) {
        const TxtCell& c = cells[i];
        float cy = c.t + (c.b - c.t) / 2;
        int found = -1; float bestD = 0;
        for (int k = 0; k < (int)bands.size(); k++) {
            float d = fabs(cy - bands[k].med);
            if (d <= 0.5f * hMed && (found < 0 || d < bestD)) { found = k; bestD = d; }
        }
        if (found < 0) bands.push_back({ {i}, c.t, c.b, cy });
        else {
            TtBand& b = bands[found];
            b.idx.push_back(i);
            b.med = b.med + (cy - b.med) / (float)b.idx.size();  // running mean:
            b.top = min(b.top, c.t);              // a single tall member cannot
            b.bottom = max(b.bottom, c.b);         // drag the line's center
        }
    }
    std::sort(bands.begin(), bands.end(), [](const TtBand& a, const TtBand& b) { return a.top < b.top; });
    return bands;
}

static void TtLines(TxtPage& pt) {
    if (pt.cells.empty()) return;
    struct Band { std::vector<int> idx; float top, bottom; };
    std::vector<Band> bands;
    for (const TtBand& b : TtMedianBands(pt.cells))
        bands.push_back({ b.idx, b.top, b.bottom });
    std::sort(bands.begin(), bands.end(), [](const Band& a, const Band& b) { return a.top < b.top; });

    float textL = FLT_MAX, textR = -FLT_MAX;
    for (const TxtCell& c : pt.cells) { textL = min(textL, c.l); textR = max(textR, c.r); }
    float wideW = (textR - textL) * 0.62f;   // spans most of the text width = not a column line

    std::vector<Band> ordered;
    struct Seg { std::vector<int> idx; float top, bottom, l, r; };
    std::vector<Seg> pending;
    auto flush = [&]() {
        if (pending.empty()) return;
        struct Col { float l, r; std::vector<int> idx; };
        std::vector<Col> cols;
        std::vector<int> byLeft(pending.size());
        for (int i = 0; i < (int)pending.size(); i++) byLeft[i] = i;
        std::sort(byLeft.begin(), byLeft.end(), [&](int a, int b) { return pending[a].l < pending[b].l; });
        for (int i : byLeft) {
            int hit = -1;
            for (int c = 0; c < (int)cols.size() && hit < 0; c++) {
                float ov = min(cols[c].r, pending[i].r) - max(cols[c].l, pending[i].l);
                float mw = min(cols[c].r - cols[c].l, pending[i].r - pending[i].l);
                if (mw > 0 && ov >= mw * 0.5f) hit = c;
            }
            if (hit < 0) cols.push_back({ pending[i].l, pending[i].r, {i} });
            else {
                cols[hit].idx.push_back(i);
                cols[hit].l = min(cols[hit].l, pending[i].l);
                cols[hit].r = max(cols[hit].r, pending[i].r);
            }
        }
        std::sort(cols.begin(), cols.end(), [](const Col& a, const Col& b) { return a.l < b.l; });
        for (Col& col : cols) {
            std::sort(col.idx.begin(), col.idx.end(), [&](int a, int b) { return pending[a].top < pending[b].top; });
            for (int i : col.idx) ordered.push_back({ pending[i].idx, pending[i].top, pending[i].bottom });
        }
        pending.clear();
    };
    for (const Band& band : bands) {
        std::vector<int> sorted = band.idx;
        std::sort(sorted.begin(), sorted.end(), [&](int a, int b) { return pt.cells[a].l < pt.cells[b].l; });
        // split threshold: well past a word space (~0.25em) but below a column gutter
        float tw = 0; int tn = 0;
        for (int i : sorted) { tw += pt.cells[i].r - pt.cells[i].l; tn += max(1, (int)pt.cells[i].text.size()); }
        float gapT = max(10.0f, (tn > 0 ? tw / tn : 5.0f) * 3);
        std::vector<Seg> segs;
        segs.push_back({ {sorted[0]}, 0, 0, 0, 0 });
        for (size_t k = 1; k < sorted.size(); k++) {
            if (pt.cells[sorted[k]].l - pt.cells[sorted[k - 1]].r > gapT) segs.push_back({ {}, 0, 0, 0, 0 });
            segs.back().idx.push_back(sorted[k]);
        }
        for (Seg& seg : segs) {
            float sT = FLT_MAX, sB = -FLT_MAX, sL = FLT_MAX, sR = -FLT_MAX;
            for (int i : seg.idx) {
                const TxtCell& c = pt.cells[i];
                sT = min(sT, c.t); sB = max(sB, c.b); sL = min(sL, c.l); sR = max(sR, c.r);
            }
            seg.top = sT; seg.bottom = sB; seg.l = sL; seg.r = sR;
            if (sR - sL >= wideW) { flush(); ordered.push_back({ seg.idx, sT, sB }); }
            else pending.push_back(seg);
        }
    }
    flush();

    // flatten in reading order. KillerPDF's Build: the line's WORDS sort by the
    // line's own direction - an RTL line by Right descending, an LTR line by
    // Left ascending - each word's letters sort the same way, and word ordinals
    // renumber in that order. The word groups themselves arrive from the
    // engine's GroupWords (pdf_text.inl) on native pages and from the OCR word
    // boxes on scans, so the flatten never re-decides what a word is; it only
    // orders and numbers them. (The old gap heuristic here - and the space
    // glyphs it kept as cells - is exactly what tripled the Arabic gaps and
    // swallowed the ones around parentheses.)
    std::vector<TxtCell> flat; flat.reserve(pt.cells.size());
    int lineNo = 0, wordNo = 0;
    for (const Band& band : ordered) {
        bool rtl = TtBandIsRtl(pt, band.idx);
        // the band's cells grouped by their word id, in first-appearance order
        struct Grp { std::vector<int> idx; float l = FLT_MAX, r = -FLT_MAX; };
        std::vector<Grp> groups;
        std::unordered_map<int, int> gidx;
        for (int i : band.idx) {
            auto ins = gidx.emplace(pt.cells[i].word, (int)groups.size());
            if (ins.second) groups.push_back(Grp{});
            Grp& g = groups[ins.first->second];
            g.idx.push_back(i);
            g.l = min(g.l, pt.cells[i].l); g.r = max(g.r, pt.cells[i].r);
        }
        std::vector<int> gorder(groups.size());
        for (int g = 0; g < (int)groups.size(); g++) gorder[g] = g;
        std::sort(gorder.begin(), gorder.end(), [&](int a, int b) {
            if (rtl ? groups[a].r != groups[b].r : groups[a].l != groups[b].l)
                return rtl ? groups[a].r > groups[b].r : groups[a].l < groups[b].l;
            return a < b;                      // deterministic on equal boxes
        });
        TxtLine ln; ln.start = (int)flat.size(); ln.rtl = rtl;
        float lt = FLT_MAX, lb = -FLT_MAX, ll = FLT_MAX, lr = -FLT_MAX;
        for (int g : gorder) {
            std::vector<int>& mem = groups[g].idx;
            std::sort(mem.begin(), mem.end(), [&](int a, int b) {
                if (rtl ? pt.cells[a].r != pt.cells[b].r : pt.cells[a].l != pt.cells[b].l)
                    return rtl ? pt.cells[a].r > pt.cells[b].r : pt.cells[a].l < pt.cells[b].l;
                return a < b;
            });
            int wno = wordNo++;                // KillerPDF's per-word ordinal
            for (int i : mem) {
                TxtCell f = pt.cells[i];
                f.word = wno; f.line = lineNo;
                lt = min(lt, f.t); lb = max(lb, f.b); ll = min(ll, f.l); lr = max(lr, f.r);
                flat.push_back(std::move(f));
                ln.count++;
            }
        }
        ln.top = lt; ln.bottom = lb; ln.left = ll; ln.right = lr;
        pt.lines.push_back(ln);
        lineNo++;
    }
    pt.cells = std::move(flat);
}

// KillerPDF's cells are the engine's LETTERS; ours start as OCR word boxes. Slice
// every word box into one cell per character - a uniform advance across the box,
// which is what hit-testing needs since the caret only compares mid-points - so
// drags move character by character instead of snapping whole words, exactly at
// KillerPDF's granularity. Every character keeps the word's ordinal, so the space
// between words, the double-click word range and the copied text are unchanged.
// An RTL line's word text arrives in logical order, so character j lands on the
// tile counted from the RIGHT (the logical first letter is the rightmost glyph)
// and the cells push in logical order - the line keeps streaming right-to-left.
static void TtSplitChars(TxtPage& pt) {
    if (pt.cells.empty() || pt.lines.empty()) return;
    std::vector<TxtCell> out; out.reserve(pt.cells.size() * 4);
    std::vector<TxtLine> lines; lines.reserve(pt.lines.size());
    int lineStart = 0;
    for (const TxtLine& ln : pt.lines) {
        for (int i = ln.start; i < ln.end(); i++) {
            const TxtCell& w = pt.cells[i];
            int n = max(1, (int)w.text.size());
            float wl = (w.r - w.l) / n;
            for (int j = 0; j < n; j++) {
                int tile = ln.rtl ? (n - 1 - j) : j;
                TxtCell c;
                c.text.assign(1, w.text[j]);
                c.l = w.l + wl * tile; c.r = w.l + wl * (tile + 1);
                c.t = w.t; c.b = w.b;
                c.word = w.word; c.line = (int)lines.size();
                out.push_back(std::move(c));
            }
        }
        TxtLine nl = ln;                       // the band is the word band: contiguous
        nl.start = lineStart;                  // character tiles span the same extent
        nl.count = (int)out.size() - lineStart;
        lineStart = (int)out.size();
        lines.push_back(nl);
    }
    pt.cells = std::move(out);
    pt.lines = std::move(lines);
}

// True when the point sits ON text: inside a line's vertical band and within its
// horizontal extent (small slop). This is the gate that decides flowing selection
// vs doing nothing - a press on text selects, a press anywhere else is dead.
// The band carries KillerPDF's own 12% line-height pad (SelectionBounds grows
// every quad by exactly that), because the OCR word boxes hug the glyphs: a
// press between two lines' boxes or on a tall letter's headroom is ON that text
// for the user, and the highlight must arm there - not hint "no text".
static bool TtOverText(const TxtPage& pt, float x, float y) {
    const float slop = 2.0f;   // DIPs
    for (const TxtLine& ln : pt.lines) {
        float pad = (ln.bottom - ln.top) * 0.12f;
        if (y <= ln.bottom + pad + slop && y >= ln.top - pad - slop &&
            x >= ln.left - slop && x <= ln.right + slop)
            return true;
    }
    return false;
}

// Caret (0..cells) nearest a point, browser-style clamping: above the first line
// selects from the page start, below the last to the page end, between lines snaps
// to the closer line, beyond a line's ends clamps to its ends. (KillerPDF's
// CaretFromPoint at cell granularity; y grows downward in DIP space.)
static int TtCaret(const TxtPage& pt, float x, float y) {
    if (pt.lines.empty()) return 0;
    const TxtLine* target = nullptr;
    float bestV = FLT_MAX, bestH = FLT_MAX;
    for (const TxtLine& ln : pt.lines) {
        float v = y < ln.top ? ln.top - y : y > ln.bottom ? y - ln.bottom : 0;
        float h = x < ln.left ? ln.left - x : x > ln.right ? x - ln.right : 0;
        if (v < bestV || (v == bestV && h < bestH)) { bestV = v; bestH = h; target = &ln; }
    }
    if (!target) return 0;
    const TxtLine& first = pt.lines.front();
    const TxtLine& last = pt.lines.back();
    if (y < first.top && target == &first && x < first.left) return 0;
    if (y > last.bottom && target == &last && x > last.right) return (int)pt.cells.size();
    // RTL lines stream right-to-left (their cells are already in logical
    // order), so the caret clamps mirrored: past the right edge is the line's
    // START, past the left edge its END, and the mid-point scan follows the
    // cells' right-to-left march. Missing this branch is what pinned every
    // Arabic drag to the line's first cell - the whole-word-or-nothing feel.
    if (target->rtl) {
        if (x >= target->right) return target->start;
        if (x <= target->left) return target->end();
        for (int i = target->start; i < target->end(); i++) {
            const TxtCell& c = pt.cells[i];
            if (x > (c.l + c.r) * 0.5f) return i;
        }
        return target->end();
    }
    if (x <= target->left) return target->start;
    if (x >= target->right) return target->end();
    for (int i = target->start; i < target->end(); i++) {
        const TxtCell& c = pt.cells[i];
        if (x < (c.l + c.r) * 0.5f) return i;
    }
    return target->end();
}

// Caret range of the word (cell) under a point, or false when the point is outside
// selectable text - the double-click word selection.
static bool TtWordRange(const TxtPage& pt, float x, float y, int& s, int& e) {
    if (!TtOverText(pt, x, y)) return false;
    int best = -1; float bestD = FLT_MAX;
    for (int i = 0; i < (int)pt.cells.size(); i++) {
        const TxtCell& c = pt.cells[i];
        const TxtLine& ln = pt.lines[c.line];
        if (y < ln.top - 2 || y > ln.bottom + 2 || x < ln.left - 2 || x > ln.right + 2) continue;
        float d = x < c.l ? c.l - x : x > c.r ? x - c.r : 0;
        if (d < bestD) { bestD = d; best = i; }
    }
    if (best < 0) return false;
    int word = pt.cells[best].word;
    s = best; e = best + 1;
    while (s > 0 && pt.cells[s - 1].word == word) s--;
    while (e < (int)pt.cells.size() && pt.cells[e].word == word) e++;
    return true;
}

// Per-line selection rects covering carets [start, end): one rect per line, first
// selected cell to last, padded 12% of the line height - KillerPDF's SelectionBounds.
static void TtRects(const TxtPage& pt, int start, int end, std::vector<FRect>& out) {
    int i = max(0, start);
    end = min(end, (int)pt.cells.size());
    while (i < end) {
        const TxtLine& ln = pt.lines[pt.cells[i].line];
        int segEnd = min(end, ln.end());
        float left = FLT_MAX, right = -FLT_MAX;
        for (int k = i; k < segEnd; k++) { left = min(left, pt.cells[k].l); right = max(right, pt.cells[k].r); }
        float pad = (ln.bottom - ln.top) * 0.12f;
        out.push_back({ left, ln.top - pad, right - left, (ln.bottom + pad) - (ln.top - pad) });
        i = segEnd;
    }
}

// Text for the caret range [start, end): newlines between lines, single spaces
// between words; a cell's own text (which may contain spaces) is appended verbatim.
// Also reports how many distinct words the range touches.
static std::wstring TtText(const TxtPage& pt, int start, int end, int* words) {
    if (words) *words = 0;
    std::wstring out;
    int lastWord = -1, lastLine = -1;
    for (int i = max(0, start); i < min(end, (int)pt.cells.size()); i++) {
        const TxtCell& c = pt.cells[i];
        if (lastLine >= 0 && c.line != lastLine) out += L'\n';
        else if (lastWord >= 0 && c.word != lastWord) out += L' ';
        if (c.word != lastWord && words) (*words)++;
        out += c.text;
        lastWord = c.word; lastLine = c.line;
    }
    return out;
}

// ---------------- Find Text core (pure std:: - scripts/find_check.cpp) ----------------

// KillerPDF's PdfSearchText.Fold, reduced to what our OCR cells need: 1:1
// lower-case folding (a length-changing fold would break the char->cell map).
static std::wstring FdLower(const std::wstring& s) {
    std::wstring t(s);
    for (wchar_t& c : t) c = (wchar_t)towlower(c);
    return t;
}

// SearchService over the cell stream: the page flattens to a string (cells of
// one word join with no separator, a word gap or a line break one space), every
// occurrence is folded to lower case unless Match Case, Whole Word rejects
// letter/digit/underscore neighbours (KillerPDF's \p{L}\p{Nd}_ lookarounds), and
// each match lands as ONE RECT PER TOUCHED WORD - the union of that word's
// matched cell boxes, FindExactMatchesOnPage's word split. Occurrences scan
// forward without overlap, like the engine's. Returns the match count; the
// per-word rects come back through out.
static int FdMatch(const TxtPage& pt, const std::wstring& query, bool matchCase,
                   bool wholeWord, std::vector<FRect>& out) {
    out.clear();
    if (pt.cells.empty() || query.empty()) return 0;
    std::wstring text; text.reserve(pt.cells.size() * 3);
    std::vector<int> cellOf; cellOf.reserve(pt.cells.size() * 3);
    int lastWord = -1, lastLine = -1;
    for (int i = 0; i < (int)pt.cells.size(); i++) {
        const TxtCell& c = pt.cells[i];
        if (lastLine >= 0 && c.line != lastLine) { text += L' '; cellOf.push_back(-1); }
        else if (lastWord >= 0 && c.word != lastWord) { text += L' '; cellOf.push_back(-1); }
        for (wchar_t ch : c.text) { text += ch; cellOf.push_back(i); }
        lastWord = c.word; lastLine = c.line;
    }
    std::wstring hay = matchCase ? text : FdLower(text);
    std::wstring needle = matchCase ? query : FdLower(query);
    int n = (int)needle.length(), N = (int)hay.length();
    if (n == 0 || n > N) return 0;
    auto wordy = [](wchar_t c) { return iswalnum(c) || c == L'_'; };
    int matches = 0;
    for (int p = 0; p + n <= N; p++) {
        if (hay.compare(p, n, needle) != 0) continue;
        if (wholeWord && ((p > 0 && wordy(hay[p - 1])) || (p + n < N && wordy(hay[p + n])))) continue;
        int s = p, e = p + n;
        while (s < e && cellOf[s] < 0) s++;          // a query never starts or ends on a
        while (e > s && cellOf[e - 1] < 0) e--;      // separator; trim the join spaces
        if (s >= e) continue;
        int i = s;
        while (i < e) {                              // one rect per touched word
            if (cellOf[i] < 0) { i++; continue; }    // the join space between words
            int w = pt.cells[cellOf[i]].word;
            float l = FLT_MAX, r = -FLT_MAX, t = FLT_MAX, b = -FLT_MAX;
            while (i < e && pt.cells[cellOf[i]].word == w) {
                const TxtCell& c = pt.cells[cellOf[i]];
                l = min(l, c.l); r = max(r, c.r); t = min(t, c.t); b = max(b, c.b);
                i++;
            }
            out.push_back({ l, t, r - l, b - t });
        }
        matches++;
        p += n - 1;
    }
    return matches;
}

// The hidden-layer hole detector: no raster, no worker, no engine touch - the
// layer's own cells carry the verdict. Cluster the page's word boxes into
// horizontal bands the way a reader's eye does; a REAL text layer's bands
// follow the page's line pitch, and an interior gap of about a missing line's
// height between two real bands means the publisher's OCR layer skipped those
// lines - the exact holes the user's screenshots caught (mid-page lines dead
// while their neighbors select). A trailing gap is just the page ending, a
// leading one a heading's space; only an interior one convicts.
static bool TtLayerHoled(const TxtPage& pt) {
    std::vector<const TxtCell*> cs;
    std::vector<float> hs;
    for (const TxtCell& c : pt.cells) {
        if (c.text.empty() || c.b <= c.t) continue;
        cs.push_back(&c);
        hs.push_back(c.b - c.t);
    }
    if ((int)cs.size() < 6) return false;    // too little text to judge
    std::nth_element(hs.begin(), hs.begin() + hs.size() / 2, hs.end());
    const float h = std::max(1.0f, hs[hs.size() / 2]);   // the median cell height
    std::sort(cs.begin(), cs.end(),
              [](const TxtCell* a, const TxtCell* b) { return a->t < b->t; });
    struct Band { float top, bottom; int cells; };
    std::vector<Band> bands;
    float top = cs[0]->t, bottom = cs[0]->b;
    int n = 1;
    for (size_t k = 1; k < cs.size(); k++) {
        const TxtCell* c = cs[k];
        // a cell joins the band while it hangs inside the band's lowest extent
        // (a letter's own top never sits below its line's bottom); anything
        // lower opens the next band. The tiny fuzz absorbs box padding only -
        // the join used to ride a fraction of the letter height, which is
        // looser than a book's real leading and smeared adjacent lines into
        // one band, hiding every hole behind it.
        if (c->t > bottom + 0.1f * h) {      // past the band's extent: a new band
            bands.push_back({ top, bottom, n });
            top = c->t;
            bottom = c->b;
            n = 1;
        } else {
            bottom = std::max(bottom, c->b);
            n++;
        }
    }
    bands.push_back({ top, bottom, n });
    if (bands.size() < 3) return false;    // two bands carry no interior verdict
    // the page's own leading: its TIGHTEST gap between real bands is real
    // text's, so the bar rides it - a hole's gap is the leading plus a missing
    // line's pitch on top, which paragraph spacing never reaches (and pages
    // whose holes outnumber their gaps still convict, where a median would
    // learn the holes as normal)
    float lead = bands[1].top - bands[0].bottom;
    for (size_t k = 2; k < bands.size(); k++) {
        float g = bands[k].top - bands[k - 1].bottom;
        if (g < lead) lead = g;
    }
    for (size_t k = 1; k < bands.size(); k++)
        if (bands[k - 1].cells >= 2 && bands[k].cells >= 2 &&
            bands[k].top - bands[k - 1].bottom >= lead + 1.4f * h)
            return true;
    return false;
}

// The layer/OCR merge: the hidden layer's letters keep every line they really
// map, the recognizer's letters land only where the layer left voids - the
// dead lines and the dead half-lines the hole detector caught. The hard part
// is that the two sides' boxes speak different dialects: the layer's letters
// carry the font's own tight boxes, the recognizer's words carry ink-hugging
// boxes padded for ascenders and diacritics and drifted a couple of DIPs off
// the glyphs. Let those boxes speak raw and the page doubles - padded tiles
// graze past the layer's letters and survive the dedupe, then smear a band's
// bottom past the next line's top until TtLines merges physical lines and
// x-sorting interleaves their words into garbage. So the merge makes the
// recognizer's words conform to the layer's geometry instead:
//
//   - every word is assigned to the native band it vertically overlaps (the
//     layer's bands are tight and trustworthy), and its letters snap to that
//     band's exact extent - the padding evaporates;
//   - a word the band's native letters already span is dropped whole (whole-
//     word x-coverage survives the drift that breaks thin-tile overlap tests);
//   - only a word over a true void survives, cut into letters with the same
//     proportional tiles TtSplitChars has always shipped (an RTL word tiles
//     from the right), trimmed once more per tile against the band's letters;
//   - words no band reached keep the recognizer's OWN line ordinal (Windows
//     hands the words over grouped per line), snapped to their line's median
//     extent - no geometric clustering to smear.
//
// Words arrive in the cells the OCR loop pushed (one box = one word, the
// line ordinal in c.line); letters leave in out, and TtLines rebuilds the
// merged page's lines afterwards.
static void TtMergeLayer(const std::vector<TxtCell>& nat,
                         const std::vector<TxtCell>& words,
                         std::vector<TxtCell>& out) {
    out = nat;
    if (words.empty()) return;
    if (nat.empty()) {                       // nothing to conform to: the pure-scan
        for (const TxtCell& w : words) {     // shape - words as they came
            out.push_back(w);
        }
        return;
    }

    // the native bands: the layer's letters clustered the way TtLines clusters
    // them now (median-center, chain-proof), each band's letters kept sorted
    // by x for the coverage tests - the old accumulated-extent clustering
    // chained a tall glyph's band into the line below, and two justified
    // lines in one band made every void look covered by the other line's
    // letters at the same x, so the holes never filled
    struct Band { float top = 0, bottom = 0; std::vector<int> byX; };
    float hMed = 0;
    {
        std::vector<float> hs;
        for (const TxtCell& c : nat) if (c.b > c.t) hs.push_back(c.b - c.t);
        if (hs.empty()) return;
        std::nth_element(hs.begin(), hs.begin() + hs.size() / 2, hs.end());
        hMed = max(1.0f, hs[hs.size() / 2]);
    }
    std::vector<Band> bands;
    for (const TtBand& b : TtMedianBands(nat)) {
        bands.push_back(Band{ b.top, b.bottom, b.idx });
    }
    for (Band& b : bands)
        std::sort(b.byX.begin(), b.byX.end(),
                  [&](int a, int c) { return nat[a].l < nat[c].l; });

    // the two streams number their words independently and TtLines groups per
    // band by that ordinal - a same-id pair in one band would fuse a layer
    // word with its filler, so the recognizer's words ride past the layer's
    // whole id range
    int idBase = 0;
    for (const TxtCell& c : nat) idBase = max(idBase, c.word + 1);

    // the strong-character probe: a word's tiles run in its own reading
    // direction (an Arabic word's logical first letter is its rightmost tile)
    auto rtlWord = [](const std::wstring& t) {
        for (wchar_t ch : t) {
            if ((ch >= 0x0590 && ch <= 0x05FF) || (ch >= 0x0600 && ch <= 0x06FF)) return true;
            if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z')) return false;
        }
        return false;
    };
    // cut one word into letter tiles across its box, snapped to a band extent;
    // keep is the per-tile verdict (0 = keep, 1 = sits on a native letter)
    auto cutWord = [&](const TxtCell& w, float top, float bottom,
                       const std::vector<int>* natives) {
        int n = max(1, (int)w.text.size());
        float wl = (w.r - w.l) / n;
        bool rtl = rtlWord(w.text);
        for (int j = 0; j < n; j++) {
            int tile = rtl ? (n - 1 - j) : j;
            TxtCell c;
            c.text.assign(1, w.text[j]);
            c.l = w.l + wl * tile; c.r = w.l + wl * (tile + 1);
            c.t = top; c.b = bottom;
            c.word = w.word + idBase;
            if (natives) {                   // the layer's own glyphs win the stretch
                bool dup = false;
                for (int qi : *natives) {
                    const TxtCell& nc = nat[qi];
                    if (nc.l > c.r) break;   // sorted by x: the rest sits past it
                    if (nc.r < c.l) continue;
                    float x0 = max(c.l, nc.l), x1 = min(c.r, nc.r);
                    if (x1 > x0 && (x1 - x0) >= 0.4f * (c.r - c.l)) { dup = true; break; }
                }
                if (dup) continue;
            }
            out.push_back(std::move(c));
        }
    };

    // pass one: words that reach a native band
    std::vector<const TxtCell*> stray;       // words no band reached
    for (const TxtCell& w : words) {
        if (w.text.empty() || w.r <= w.l || w.b <= w.t) continue;
        float wh = w.b - w.t;
        int best = -1; float bestOv = 0;
        for (int k = 0; k < (int)bands.size(); k++) {
            float ov = min(w.b, bands[k].bottom) - max(w.t, bands[k].top);
            if (ov > bestOv) { bestOv = ov; best = k; }
        }
        if (best < 0 || bestOv < 0.5f * wh) { stray.push_back(&w); continue; }
        const Band& b = bands[best];
        // whole-word x-coverage: the drift that breaks a thin tile's overlap
        // test cannot hide a word the layer already names
        float cover = 0;
        for (int qi : b.byX) {
            const TxtCell& nc = nat[qi];
            if (nc.l >= w.r) break;
            if (nc.r > w.l) cover += min(w.r, nc.r) - max(w.l, nc.l);
        }
        if (cover >= 0.6f * (w.r - w.l)) continue;   // the layer owns this stretch
        cutWord(w, b.top, b.bottom, &b.byX);
    }

    // pass two: the strays, grouped by the recognizer's own line ordinal and
    // snapped to their line's median extent - its boxes pad, its LINE grouping
    // is the truth, and the median keeps one padded box from smearing it
    if (!stray.empty()) {
        std::sort(stray.begin(), stray.end(),
                  [](const TxtCell* a, const TxtCell* b) { return a->line < b->line; });
        size_t i = 0;
        while (i < stray.size()) {
            size_t j = i;
            while (j < stray.size() && stray[j]->line == stray[i]->line) j++;
            std::vector<float> ts, bs;
            for (size_t k = i; k < j; k++) { ts.push_back(stray[k]->t); bs.push_back(stray[k]->b); }
            std::nth_element(ts.begin(), ts.begin() + ts.size() / 2, ts.end());
            std::nth_element(bs.begin(), bs.begin() + bs.size() / 2, bs.end());
            float top = ts[ts.size() / 2], bottom = max(bs[bs.size() / 2], top + 0.5f * hMed);
            for (size_t k = i; k < j; k++) cutWord(*stray[k], top, bottom, nullptr);
            i = j;
        }
    }
}

// ---------------- text selection app glue ----------------

// The one OCR engine, created on first touch from the user's languages (no pack
// means selection is quietly off). Shared by the synchronous build below and by
// the AI pumps' async prewarm, so both faces read the same engine.
static winrt::Windows::Media::Ocr::OcrEngine OcrEngineGet() {
    static winrt::Windows::Media::Ocr::OcrEngine s_ocr = nullptr;
    static bool s_tried = false;
    if (!s_tried) {
        s_tried = true;
        s_ocr = winrt::Windows::Media::Ocr::OcrEngine::TryCreateFromUserProfileLanguages();
    }
    return s_ocr;
}

// ---- the OCR raster's size ----
// KillerPDF renders every page it OCRs at OcrRenderMax = 2600 px on the LONG
// edge (Features/Ocr/OcrController.cs: "about 300 DPI on a Letter page, which
// is the sweet spot... high enough for small body text"). Docsy's old 2x
// render, capped at 1600 px wide, handed Windows' recognizer an A4 at ~144
// dpi: footnote-size print came back empty or garbled while KillerPDF read
// the same scan's every word - the "fails to detect basic text" bug. The same
// budget lands here: the page's long edge at 2600, the short edge
// proportional, both under OcrEngine.MaxImageDimension (4096) so
// RecognizeAsync never refuses the bitmap. Both faces - the AI pumps' flight
// (ai_ui2.inl) and the synchronous build in TtFor - ask through this ONE
// helper, so their rasters and their boxes always agree.
static const int OCR_RASTER_EDGE = 2600;   // KillerPDF's OcrRenderMax
static void OcrRasterSize(float pw, float ph, int& ow, int& oh) {
    double w = max(1.0, (double)pw), h = max(1.0, (double)ph);
    double longEdge = max(w, h);
    double scale = (double)OCR_RASTER_EDGE / longEdge;   // the long edge lands at the budget
    ow = std::clamp((int)std::lround(w * scale), 1, 4096);
    oh = std::clamp((int)std::lround(h * scale), 1, 4096);
}
// The text cache's LRU tail: drop the stalest page's geometry past 256 entries
// (a 2,000-cell page is ~100KB, so 256 pages ride comfortably under 30MB).
// TtFor and the AI pumps' async arrivals both store through here.
static void TtTrim(DocState& D, int keepIdx) {
    while (D.txt.size() > 256) {
        auto oldest = D.txt.end();
        for (auto x = D.txt.begin(); x != D.txt.end(); ++x)
            if (x->first != keepIdx && (oldest == D.txt.end() || x->second.tick < oldest->second.tick)) oldest = x;
        if (oldest == D.txt.end()) break;
        D.txt.erase(oldest);
    }
}

// ---------------- KillerPDF's engine text layer (pdf_text.inl) ----------------

// Line direction is decided inside TtLines now (TtBandIsRtl, KillerPDF's
// IsRightToLeftText) and every RTL line's words and letters are SORTED into
// their reading order there - the old whole-line reversal after the fact is
// gone: it pinned every Arabic drag to the line's first cell (TtCaret had no
// RTL branch to mirror it) and scrambled word-internal order wherever glyph
// boxes overlap, which on Arabic ligatures read as gibberish.

// The engine text layer's cells for one page, or false when the page takes the
// OCR fallback: the file could not be parsed (or is encrypted), the page has
// no text (a scan), or the extraction is essentially all U+FFFD (>90% - a
// junk layer nothing can name; anything KillerPDF would show stays native).
// The letters land in page-DIP space the way KillerPDF's ReadTextPage does:
// cropbox-relative points, the page's /Rotate quarter-turns applied, y down.
static bool TtNativeBuild(DocState& D, int i, TxtPage& pt) {
    pdftext::PageText* pg = TtPdfPage(D, i);
    if (!pg || pg->letters.empty()) return false;
    // The OCR gate only fires on a page whose text layer is essentially ALL
    // placeholders (>90% unmapped): that is a scan with a junk text layer or
    // an encoding nothing can name. Everything under that keeps its native
    // letters - KillerPDF shows the same page to its reader with whatever the
    // ToUnicode carried, and the old 20% rule was the "detects nothing" bug:
    // a real Arabic file whose fonts map a fifth of their glyphs oddly (a
    // lam-alef ligature here, a kashida there) threw away nine pages of real
    // Arabic and OCR'd them into nothing the user never consented to.
    if (pg->fffd * 10 > (int)pg->letters.size() * 9) return false;
    int rot = ((pg->rotation % 360) + 360) % 360;
    if (rot % 90) rot = (int)(((rot + 45) / 90) * 90) % 360;
    double rw = (rot % 2 == 0) ? pg->boxW : pg->boxH;
    double rh = (rot % 2 == 0) ? pg->boxH : pg->boxW;
    // The rendered size Windows reports (D.pw/ph) and the rotated cropbox
    // agree within a point for every well-formed file; if they ever disagree,
    // scale to the render so the boxes still sit on the right pixels.
    float kx = (fabs((double)D.pw[i] - rw) <= 1.0 || rw <= 0) ? 1.0f : D.pw[i] / (float)rw;
    float ky = (fabs((double)D.ph[i] - rh) <= 1.0 || rh <= 0) ? 1.0f : D.ph[i] / (float)rh;
    pt.cells.reserve(pg->letters.size());
    for (const pdftext::Letter& L : pg->letters) {
        if (L.word == 0) continue;   // a whitespace letter: KillerPDF's GroupWords
                                     // flushed it out of every word - it is not a
                                     // selectable cell, and TextForRange's
                                     // word-ordinal rule owns the spaces between
                                     // words (cells carrying " " is what tripled
                                     // every Arabic gap)
        double rx1, ry1, rx2, ry2;
        pdftext::RotateToRender(rot, pg->boxW, pg->boxH, L.l, L.b, rx1, ry1);
        pdftext::RotateToRender(rot, pg->boxW, pg->boxH, L.r, L.t, rx2, ry2);
        TxtCell c;
        c.text = L.text;
        c.l = (float)(std::min(rx1, rx2) * kx);
        c.r = (float)(std::max(rx1, rx2) * kx);
        c.t = (float)(std::min(ry1, ry2) * ky);
        c.b = (float)(std::max(ry1, ry2) * ky);
        c.word = L.word;             // the engine's own content-order word group
        pt.cells.push_back(std::move(c));
    }
    return !pt.cells.empty();
}
// Per-page text geometry, built lazily on first touch (cursor, press or a
// selection slice) and LRU-capped at 48 pages, so a 2,000-page book never
// pre-extracts.
static TxtPage* TtFor(DocState& D, int i) {
    if (!D.n || i < 0 || i >= D.n) return nullptr;
    auto it = D.txt.find(i);
    // A parked shell (the pumps' "OCR in flight" marker) is not the page's
    // text: serving it made every pump-crossed page go dead for the rest of
    // the session - selectable at launch, gone a little later, back after a
    // restart. A parked page rebuilds here, on the touch that wants it.
    if (it != D.txt.end() && !it->second.parked) { it->second.tick = ++D.tick; return &it->second; }
    TxtPage pt; pt.w = D.pw[i]; pt.h = D.ph[i];
    // KillerPDF's engine text layer first (pdf_text.inl): the PDF's own text,
    // decoded letter by letter through the fonts' ToUnicode CMaps and standard
    // encodings - English, Arabic, French, whatever the text layer carries.
    bool native = false;
    try { native = TtNativeBuild(D, i, pt); } catch (...) { native = false; }
    // A hidden publisher layer that maps only SOME of a page's lines used to
    // pass as the page's verdict: the native build "succeeded", so the OCR
    // fallback below never fired, and every line the layer's own OCR missed
    // stayed dead for the life of the cache. The geometry detector above
    // catches that, and the page takes the SAME Windows OCR pass the pure-scan
    // fallback has run since day one - no rasters, no workers, no new engine,
    // once on the page's first touch, LRU-cached like every other read.
    bool holed = native && TtLayerHoled(pt);
    if (native && !holed) {
        TtLines(pt);        // TtLines sorts every RTL line into reading order itself
    } else {
        // The layer's letters survive everything below; park them while the
        // recognizer reads the raster into word boxes.
        std::vector<TxtCell> nat;
        if (holed) nat = std::move(pt.cells);
        pt.cells.clear();
        pt.lines.clear();
        try {
            // Windows.Data.Pdf exposes no text layer, so scanned pages take the
            // built-in OCR pass (Windows.Media.Ocr) over a fresh render: one box
            // per recognized word, scaled back to page DIPs, feeding KillerPDF's
            // exact cell pipeline below. Built lazily on first touch and LRU-capped,
            // so a 2,000-page book never OCRs what you never touch; no OCR language
            // pack means selection is quietly off and the page keeps its pan gesture.
            // The raster rides OcrRasterSize (KillerPDF's OcrRenderMax budget): the
            // old 2x-at-1600-wide render OCR'd an A4 at ~144 dpi and lost
            // footnote-size print whole pages at a time.
            auto s_ocr = OcrEngineGet();
            if (s_ocr) {
                int ow, oh;
                OcrRasterSize(D.pw[i], D.ph[i], ow, oh);
                auto soft = RenderSoft(D, i, ow, oh);
                if (soft) {
                    auto res = s_ocr.RecognizeAsync(soft).get();
                    float kx = pt.w / ow, ky = pt.h / oh;
                    int ln = 0;                      // the recognizer's own line
                    for (winrt::Windows::Media::Ocr::OcrLine line : res.Lines())
                    {
                        for (winrt::Windows::Media::Ocr::OcrWord wd : line.Words()) {
                            auto r = wd.BoundingRect();
                            if (r.Width <= 0 || r.Height <= 0 || wd.Text().empty()) continue;
                            TxtCell c;
                            c.text = std::wstring(wd.Text());
                            c.l = r.X * kx; c.t = r.Y * ky;
                            c.r = c.l + r.Width * kx; c.b = c.t + r.Height * ky;
                            c.word = (int)pt.cells.size();   // one OCR box = one word,
                                                             // GroupWords' role here
                            c.line = ln;      // the merge trusts the recognizer's own
                                              // line grouping over its padded boxes
                            pt.cells.push_back(std::move(c));
                        }
                        ln++;
                    }
                }
            }
        } catch (...) { /* no OCR pack / render failure: selection is just not offered here */ }
        if (holed) {
            // The merge at KillerPDF's own granularity: the layer's letters keep
            // every line they really map, the recognizer's letters fill only the
            // voids. The OCR words take the same TtLines + TtSplitChars ride the
            // pure-scan path has always shipped, so both sides meet as letters -
            // the old count-based bar compared OCR words against the layer's
            // letters and could never clear it, which is how the holes shipped
            // a second time.
            std::vector<TxtCell> merged;
            TtMergeLayer(nat, pt.cells, merged);   // word boxes in, letters out,
                                                   // conformed to the layer's bands
            pt.cells = std::move(merged);
            pt.lines.clear();
            TtLines(pt);       // the merged letters rebuild the page's lines
        } else {
            TtLines(pt);
            TtSplitChars(pt);   // word boxes -> KillerPDF's letter-granular cells (RTL
                                // lines tile their chars right-to-left, in logical order)
        }
    }
    pt.tick = ++D.tick;
    D.txt[i] = std::move(pt);
    TtTrim(D, i);
    return &D.txt[i];
}

// Peek at already-built text geometry without triggering the build - the
// cursor only advertises text that is ready, and the build itself happens off
// the click path (the pre-warm timer, or the first press as a last resort).
static TxtPage* TtPeek(DocState& D, int i) {
    auto it = D.txt.find(i);
    return it != D.txt.end() ? &it->second : nullptr;
}

static void SelClear(DocState& D) {
    bool had = D.selRange || D.selArm || D.selDrag || !D.selText.empty();
    D.selArm = D.selDrag = D.selRange = false;
    D.selAPage = D.selFPage = -1;
    D.selACaret = D.selFCaret = 0;
    D.selText.clear();
    g.selCommit = 0;                       // the flowing highlight's tool dies with the
    if (had && g.view) InvalidateRect(g.view, nullptr, FALSE);   // selection it rode
}

// The anchor->focus pair in reading order.
static void SelOrdered(const DocState& D, int& sp, int& sc, int& ep, int& ec) {
    bool aFirst = D.selAPage < D.selFPage || (D.selAPage == D.selFPage && D.selACaret <= D.selFCaret);
    if (aFirst) { sp = D.selAPage; sc = D.selACaret; ep = D.selFPage; ec = D.selFCaret; }
    else { sp = D.selFPage; sc = D.selFCaret; ep = D.selAPage; ec = D.selACaret; }
}

// The caret slice of the selection that falls on one page, or (0,0) when none.
static void SelSliceForPage(DocState& D, int page, int& start, int& end) {
    start = end = 0;
    int sp, sc, ep, ec;
    SelOrdered(D, sp, sc, ep, ec);
    if (page < sp || page > ep) return;
    TxtPage* pt = TtFor(D, page);
    int n = pt ? (int)pt->cells.size() : 0;
    start = page == sp ? sc : 0;
    end = page == ep ? ec : n;
    start = std::clamp(start, 0, n);
    end = std::clamp(end, 0, n);
    if (start > end) std::swap(start, end);
}

// Cross-page text: one page's slice per line group, pages joined with '\n'
// (KillerPDF's BuildSelectedText).
static std::wstring SelBuildText(DocState& D, int* words) {
    if (words) *words = 0;
    int sp, sc, ep, ec;
    SelOrdered(D, sp, sc, ep, ec);
    std::wstring out;
    for (int p = sp; p <= ep; p++) {
        TxtPage* pt = TtFor(D, p);
        if (!pt || pt->cells.empty()) continue;
        int s, e;
        SelSliceForPage(D, p, s, e);
        if (s >= e) continue;
        int w = 0;
        std::wstring t = TtText(*pt, s, e, &w);
        if (t.empty()) continue;
        if (!out.empty()) out += L'\n';
        out += t;
        if (words) *words += w;
    }
    return out;
}

static void CopyClipboard(const std::wstring& s) {
    if (!OpenClipboard(g.main)) return;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hg) {
        void* m = GlobalLock(hg);
        if (m) {
            memcpy(m, s.c_str(), bytes);
            GlobalUnlock(hg);
            if (!SetClipboardData(CF_UNICODETEXT, hg)) GlobalFree(hg);
        } else GlobalFree(hg);
    }
    CloseClipboard();
}

// Ctrl+A: flowing select-all on the current page and copy (KillerPDF's SelectAllText).
static void SelAll(DocState& D) {
    if (!D.n) return;
    int pg = PageAt(D, D.sy + g.ch / 3);
    TxtPage* pt = TtFor(D, pg);
    if (!pt || pt->cells.empty()) return;
    SelClear(D);
    D.selAPage = D.selFPage = pg;
    D.selACaret = 0;
    D.selFCaret = (int)pt->cells.size();
    D.selRange = true;
    D.selText = TtText(*pt, 0, (int)pt->cells.size(), nullptr);
    if (!D.selText.empty()) CopyClipboard(D.selText);
    InvalidateRect(g.view, nullptr, FALSE);
}

// The view->page transform, mirroring Draw()'s page placement exactly: which page a
// view point falls on and where it sits inside that page, in DIPs. The point is
// clamped into the page, so dragging past an edge parks the caret at the start or
// end of the nearest line instead of losing the selection (KillerPDF clamps the
// drag point into the page canvas the same way). Multi-column rows resolve the
// page by x (a point in the gap clamps to the nearest page, so a drag across a
// spread flows through both pages like KillerPDF's Continuous does).
// Pane-aware core: the caller names the scroll state the point lives in (pane
// B passes its own pair). Everything else is the classic mapping.
static bool ViewToPageAt(DocState& D, POINT v, int w, int h, int sx, int sy, int& page, float& dx, float& dy) {
    if (!D.n) return false;
    int gut = D.docH > h ? SBar() : 0;
    int offx = D.docW < w - gut ? (w - gut - D.docW) / 2 : -sx;
    int r = RowAt(D, v.y + sy);
    if (r < 0 || r >= RowCount(D)) return false;
    int cnt = D.vm == 1 ? 1 : min(PerRow(D), D.n - r * PerRow(D));
    int best = -1; float bestD = FLT_MAX;
    for (int k = 0; k < cnt; k++) {
        int i = RowPage(D, r, k);
        if (i < 0 || i >= D.n || i >= (int)D.px.size()) continue;   // vm 1 rides cur, which a
                                                                    // stale restore can park past
                                                                    // the page count - and an
                                                                    // un-laid-out document's px
                                                                    // is empty: neither may reach
                                                                    // the vector (the word-last
                                                                    // reopen crash's own read)
        int x0 = offx + D.px[i], x1 = x0 + PW(D, i);
        float d = v.x < x0 ? (float)(x0 - v.x) : v.x > x1 ? (float)(v.x - x1) : 0;
        if (d < bestD) { bestD = d; best = i; }
    }
    if (best < 0) return false;
    float k = (float)(D.zoom * g.dpi);
    if (k <= 0) return false;
    page = best;
    int py = D.top[r] - sy + (D.rh[r] - PH(D, best)) / 2;
    dx = (v.x - (offx + D.px[best])) / k;
    dy = (v.y - py) / k;
    dx = std::clamp(dx, 0.0f, (float)PW(D, best) / k);
    dy = std::clamp(dy, 0.0f, (float)PH(D, best) / k);
    return true;
}

static bool ViewToPage(DocState& D, POINT v, int w, int h, int& page, float& dx, float& dy) {
    return ViewToPageAt(D, v, w, h, D.sx, D.sy, page, dx, dy);
}

static void SideSync();
static void SideLayout();
static void LayoutMain();
static void StatusRepaint();

static void UpdateTitle() {   // the sidebar highlight follows the focused pane's
    DocState& D = DVF();                             // page under its upper third. The
    int c = D.n ? PageAt(D, FocusSy() + g.ch / 3) : -1;   // window text stays "Docsy" - the
    if (c != D.cur) {                             // open file's name shows nowhere.
        D.cur = c;
        if (g.view) SetTimer(g.view, 4, 160, nullptr);   // pre-warm the page's text once
        SideSync();                           // the scroll settles (never mid-gesture)
        StatusRepaint();                      // "Page N of M" moved
        DiscordPresenceNotify();
    }
}

static void UpdateScroll(DocState& D, bool b) {   // one pane's scroll clamps into ITS
    g.busy = true;                                // document's layout at ITS viewport: the
    D.sy = std::clamp(D.sy, 0, max(0, D.docH - ViewH(D, b)));   // reserved bar rows are part
    D.sx = std::clamp(D.sx, 0, max(0, D.docW - ViewW(D, b)));   // of the viewport now, so the
    g.busy = false;                               // content stops AT the bar, never under it
    D.scrollTick = GetTickCount64();
}

static void Layout(DocState& D, bool b) {   // one pane's document at the pane's own
    D.gap = Gap();                          // metrics: two panes hold two documents, so
    int per = PerRow(D);                    // two layouts - each reflows at its own card
    int rows = RowCount(D);                 // width and clamps at its own scroll range
    // single mode's row IS the current page, and a fresh open parks cur at -1
    // (the change signal UpdateTitle reads) until the restore seats a page:
    // the clamp keeps that state layout-safe instead of letting pw[-1] feed
    // the row height and px[-1] take a write - corruption one slot before the
    // buffer, invisible until the heap frees it
    int cur0 = D.vm == 1 ? std::clamp(D.cur, 0, max(0, D.n - 1)) : 0;
    D.top.assign((size_t)rows + 1, 0);
    D.px.assign((size_t)max(D.n, 1), 0);
    D.rh.assign((size_t)max(rows, 1), 0);
    int y = D.gap + BandInset(b); D.maxw = 0;   // the tab band is a layout row: KillerPDF's card
                                                // starts below its strip, so the pages do too -
                                                // the covered strip scrolls under the opaque band,
                                                // which is the same clip the ScrollViewer row draws
    for (int r = 0; r < rows; r++) {                 // pass 1: row heights and the widest row
        int i0 = D.vm == 1 ? cur0 : r * per;
        int cnt = D.vm == 1 ? 1 : min(per, D.n - r * per);
        int wsum = 0, hmax = 0;
        for (int k = 0; k < cnt; k++) { wsum += PW(D, i0 + k); hmax = max(hmax, PH(D, i0 + k)); }
        D.maxw = max(D.maxw, wsum + (cnt - 1) * D.gap);
        D.top[r] = y; D.rh[r] = hmax;
        y += hmax + D.gap;
    }
    D.top[rows] = y;
    D.docH = rows ? y : 0;
    D.docW = rows ? D.maxw + 2 * D.gap : 0;
    for (int r = 0; r < rows; r++) {                 // pass 2: each row centred on the widest one
        int i0 = D.vm == 1 ? cur0 : r * per;
        int cnt = D.vm == 1 ? 1 : min(per, D.n - r * per);
        int wsum = 0;
        for (int k = 0; k < cnt; k++) wsum += PW(D, i0 + k);
        int x = D.gap + (D.maxw - (wsum + (cnt - 1) * D.gap)) / 2;
        for (int k = 0; k < cnt; k++) { D.px[i0 + k] = x; x += PW(D, i0 + k) + D.gap; }
    }
    UpdateScroll(D, b);
    InvalidateRect(g.view, nullptr, FALSE);
    StatusRepaint();
    UpdateTitle();
}

static void SetZoomAt(double z, int ax, int ay, bool b) {
    DocState& D = DV(b);                          // the anchor names its pane: pane B zooms
    CommitTextEdit();                             // a zoom lands the open text box
    int& sxr = D.sx; int& syr = D.sy;             // around its own viewport point, in its
    z = std::clamp(z, 0.1, 4.0);                  // own document's layout
    double ry = D.docH ? (double)(syr + ay) / D.docH : 0, rx = D.docW ? (double)(sxr + ax) / D.docW : 0;
    D.zoom = z; D.fitMode = 2;              // an explicit zoom leaves the fit modes - and keeps
                                            // the rasters: stale-size entries still paint
                                            // stretched while the worker catches up (Evict
                                            // keeps their weight inside the byte budget)
    g.prefFit = 2; g.prefZoom = z;          // the app's stand follows the hand
    Layout(D, b);
    syr = (int)(ry * D.docH) - ay;
    if (D.docW > CardW(b)) sxr = (int)(rx * D.docW) - ax;
    UpdateScroll(D, b);
    InvalidateRect(g.view, nullptr, FALSE);
    UpdateTitle();
    StatusRepaint();
}

static void SetZoom(double z, int ax, int ay) { SetZoomAt(z, ax, ay, FocusB()); }

// KillerPDF's FitToWidth / FitToPage, mode-aware: the fit target is the widest
// ROW (a spread in TwoPage, 3 columns in Grid), and Page additionally height-
// limits the current row. The zoom% the status line and the combo show derives
// from the resulting scale.
static void ApplyFit(bool pageFit, bool b) {   // one pane's fit, at that pane's own
    DocState& D = DV(b);                       // card width - two panes fit independently
    if (!D.n || g.cw <= 0) return;
    int W = CardW(b) - SBar();   // the card's inner width minus the reserved overlay-bar column
    int per = PerRow(D);
    int c = PageAt(D, D.sy + g.ch / 3);
    int r = D.vm == 1 ? 0 : c / per;
    double z;
    if (D.vm == 2) {                         // the current spread's two pages share the row
        int a = c - c % 2, bb = min(D.n - 1, a + 1);
        z = (W - 3.0 * Gap()) / (max(1.f, D.pw[a] + D.pw[bb]) * g.dpi);
    } else if (D.vm == 3) {
        float mw = 0; for (float w : D.pw) mw = max(mw, w);
        z = (W - 4.0 * Gap()) / (per * mw * g.dpi);
    } else {
        int i = D.vm == 1 ? max(0, D.cur) : 0;
        float mw = D.vm == 1 ? D.pw[i] : 0;
        if (D.vm == 0) for (float w : D.pw) mw = max(mw, w);
        z = (W - 2.0 * Gap()) / (max(1.f, mw) * g.dpi);
    }
    if (pageFit) {                           // the current row must also fit vertically
        int i0 = D.vm == 1 ? max(0, D.cur) : r * per;
        int cnt = D.vm == 1 ? 1 : min(per, D.n - i0);
        float rh = 0; for (int k = 0; k < cnt; k++) rh = max(rh, D.ph[i0 + k]);
        z = min(z, (g.ch - BandInset(b) - 2.0 * Gap()) / (max(1.f, rh) * g.dpi));
    }
    SetZoomAt(z, 0, 0, b);
    D.fitMode = pageFit ? 1 : 0;
    g.prefFit = D.fitMode;                   // the app's stand follows the hand
    StatusRepaint();
}

// One pane's scroll: clamped into the shared layout, invalidated over THAT
// pane's pixels only, and the sidebar/status follow just the focused pane (a
// background pane may scroll without dragging the page ring along).
static void ScrollPane(bool b, int x, int y) {
    DocState& D = DV(b);                        // this pane's own document and viewport: the
    CommitTextEdit();                           // the box rides nothing: a scroll lands it
    x = std::clamp(x, 0, max(0, D.docW - ViewW(D, b)));   // clamps stop the content AT the
    y = std::clamp(y, 0, max(0, D.docH - ViewH(D, b)));   // reserved bars, KillerPDF's ScrollViewer
    if (x == D.sx && y == D.sy) return;
    D.sx = x; D.sy = y;
    D.scrollTick = GetTickCount64();
    if (g.view) {
        RECT r{ 0, 0, g.split ? g.splitX : g.cw, g.ch };   // pane A ends at the divider line,
        if (b) r = { g.splitX, 0, g.cw, g.ch };            // pane B starts at it - the gutter
        InvalidateRect(g.view, &r, FALSE);                 // straddles the line, 4px a side
    }
    if (b == FocusB()) UpdateTitle();
}

static void ScrollTo(int x, int y) { ScrollPane(FocusB(), x, y); }

// Single mode's page flip (KillerPDF's F6 view): the document IS one page, so
// navigation replaces it and parks at the top. The sidebar's current-page ring
// and the footer's "Page N of M" follow.
static void SetPage(int i) {
    DocState& D = DVF();                       // the flip acts on the focused pane's document
    if (!D.n) return;
    i = std::clamp(i, 0, D.n - 1);
    D.cur = i;
    if (D.fitMode != 2) ApplyFit(D.fitMode == 1, FocusB()); else Layout(D, FocusB());
    D.sx = 0; D.sy = 0;                        // the flip parks the focused pane at the top
    UpdateScroll(D, FocusB());
    if (g.view) SetTimer(g.view, 4, 160, nullptr);   // pre-warm the new page's text
    SideSync();
    StatusRepaint();
    DiscordPresenceNotify();
}

// A surface that names a page lands the reader on it: the summary card's range
// navigator (every range commit posts its first page), the remembered-position
// restore. Single mode flips (SetPage); continuous, two-page and grid scroll
// the page's row top into view - the thumbnail rail follows either way,
// SideSync riding the current-page ring, the status line riding UpdateTitle.
static void PdfNavigateToPage(int i) {
    DocState& D = DVF();
    if (!D.n) return;
    i = std::clamp(i, 0, D.n - 1);
    if (D.vm == 1) { SetPage(i); return; }
    ScrollTo(D.sx, max(0, PageTop(D, i) - Gap() / 2));   // the thumbnail click's own road
}

// Click/wheel focus (KillerPDF's FocusPaneFromPointer): the pane under the
// pointer becomes the one every window-level surface serves - the sidebar's
// ring retargets to its document, the footer's page/zoom reads it, the find
// bar anchors over its card. One switch, one repaint; no per-surface plumbing.
static void FocusPane(bool b) {
    if (!g.split || b == FocusB()) return;
    g.splitA = !b;
    for (auto& kv : sd.th) if (kv.second.b) DeleteObject(kv.second.b);   // the sidebar's thumbs
    sd.th.clear(); sd.thBytes = 0; sd.scroll = 0; sd.cur = -1; sd.hold = 0;              // belong to the focused
                                                    // pane's document now - and cw/ch stay:
                                                    // zeroing them early-returned the SideLayout
                                                    // below and dead-pumped the strip
    SideLayout();
    UpdateTitle();
    SideSync();
    StatusRepaint();
    RailRepaint();                        // the Pages tab's light rides the focused pane too
    if (g.bar) InvalidateRect(g.bar, nullptr, FALSE);   // the toolbar's selected tool is
                                                        // the focused pane's tool
    InvalidateRect(g.view, nullptr, FALSE);
    AiModeChanged();
    DiscordPresenceNotify();
}

static bool Open(DocState& D, const std::wstring& p) {   // opens into ONE pane: Ctrl+O and
    try {                                                // the toolbar act on the focused pane,
        wchar_t full[MAX_PATH * 4];                      // a drop loads the pane it landed on
        GetFullPathNameW(p.c_str(), (DWORD)_countof(full), full, nullptr);
        // the file is read into memory and the engine chews on the copy:
        // LoadFromFileAsync pins the on-disk file for the PdfDocument's whole
        // life, so every later in-place save died on a sharing violation and
        // the disk never changed - the reader's "save does nothing". A memory
        // copy holds no handle; the path stays free for Save's overwrite.
        HANDLE fh = CreateFileW(full, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (fh == INVALID_HANDLE_VALUE) throw std::runtime_error("open");
        LARGE_INTEGER fsz{};
        if (!GetFileSizeEx(fh, &fsz) || fsz.QuadPart <= 0) { CloseHandle(fh); throw std::runtime_error("size"); }
        std::vector<BYTE> bytes((size_t)fsz.QuadPart);
        DWORD got = 0, rd = 0;
        while (got < bytes.size() &&
               ReadFile(fh, bytes.data() + got, (DWORD)(bytes.size() - got), &rd, nullptr) && rd) got += rd;
        CloseHandle(fh);                                 // the disk file is nobody's hostage now
        if (got != bytes.size()) throw std::runtime_error("read");
        InMemoryRandomAccessStream st;
        DataWriter dw(st);
        dw.WriteBytes(winrt::array_view<const BYTE>(bytes.data(), bytes.data() + bytes.size()));
        dw.StoreAsync().get();
        dw.FlushAsync().get();
        dw.DetachStream();                               // the writer lets go; the doc keeps the stream
        st.Seek(0);
        winrt::Windows::Data::Pdf::PdfDocument d{ nullptr };   // the projection has no default ctor
        {   // the load queues behind the render gate too: the worker may be inside a page render
            // of ANOTHER document right now, and the engine's loader rides the same machinery
            std::lock_guard<std::mutex> lk(g_renderM);
            d = PdfDocument::LoadFromStreamAsync(st).get();
        }
        uint32_t n = d.PageCount();
        if (!n) throw std::runtime_error("empty");
        std::vector<float> w(n, 612.f), h(n, 792.f);
        for (uint32_t i = 0; i < n; i++) {
            try { auto s = d.GetPage(i).Size(); w[i] = s.Width; h[i] = s.Height; } catch (...) {}
        }
        std::wstring nm = full;
        size_t sl = nm.find_last_of(L"\\/");
        if (sl != std::wstring::npos) nm = nm.substr(sl + 1);
        ClearCache(D);
        TtPdfSessionDrop(D);              // the old file's text session dies with its document
        D.doc = d; D.n = (int)n; D.pw = w; D.ph = h; D.name = nm; D.path = full;
        D.id = ++g.nextDocId;               // the render queue's stable handle for this document
        D.sx = D.sy = 0; D.cur = -1;        // -1 so LayoutMain's UpdateTitle sees the change
        D.readStart = 0;                    // and syncs the sidebar highlight
        D.vm = g.prefVm;                    // every document opens at the app's own stand:
        D.fitMode = g.prefFit;              // the view mode, fit and zoom the reader last
        D.zoom = g.prefZoom;                // chose, remembered across runs
        D.txt.clear();               // the new document's text geometry starts fresh
        D.annos.clear();             // the tools' marks die with their document - KillerPDF's
                                     // annotations live in the PDF; docsy's live with it
        D.prot.clear(); D.pflip.clear();
        D.tool = TOOL_SELECT;        // the pane's tool re-lands on Select, like KillerPDF's
                                     // open path restores the toolbar
        g.annSelPage = -1; g.annSelIdx = -1;   // and the Select tool's ring has nothing to hold
        SelClear(D);
        SnapClean(D);                          // a fresh open IS the saved checkpoint
        bool mine = fd.pane == (&D == &g.dB);        // the find dies only when ITS document
        if (mine && fd.open) {                       // dies; the other pane's scan keeps going
            if (g.view) { KillTimer(g.view, 7); KillTimer(g.view, 8); }
            if (g_fedit) ShowWindow(g_fedit, SW_HIDE);
            fd = Find{};                             // the Find bar's results die with the old document
        }
        if (&D == &DVF()) {                          // the sidebar shows the FOCUSED pane's pages:
            for (auto& kv : sd.th) if (kv.second.b) DeleteObject(kv.second.b);   // a drop or open
            sd.th.clear(); sd.thBytes = 0; sd.scroll = 0; sd.cur = -1; sd.hold = 0; sd.tw = 0;   // into the pane
            sd.cw = 0; sd.ch = 0;                    // you read rebuilds the ring around it
            g.sideOn = true;
            if (g.side) ShowWindow(g.side, SW_SHOWNOACTIVATE);
            NotesRefresh();                          // the notes seat re-reads its document
        }
        // the document must be LAID OUT the moment it lands - no matter which
        // stage is up. The refit that builds px/top/rh lives in LayoutMain's
        // reader branch, and a PDF opened while Word owns the stage never
        // walks it: at 100% zoom (fitMode 2) no ApplyFit follows, and with no
        // remembered page PdfRestorePage bows out too - the document sat with
        // n>0 and EMPTY layout vectors, and the first mouse event over the
        // view walked ViewToPageAt into an empty px[] and the app died. That
        // was the word-last reopen crash: close with Word last, reopen, and
        // the session's PDF tabs load behind the editor with no layout at
        // all. CI's editor-reopen self-test caught it on a real machine
        // (edreopen.txt carries the stack). Layout here, pane-aware, before
        // anything can read the geometry: ApplyFit re-layouts at its own
        // width when a fit mode asks, and the reader's refit takes over when
        // the stage comes back - an extra pass costs nothing, a missing one
        // costs the process.
        if (D.n > 0 && D.px.empty()) Layout(D, &D == &g.dB);
        LayoutMain();
        if (g.view) InvalidateRect(g.view, nullptr, FALSE);   // the new document is the card now:
                                                              // WS_CLIPCHILDREN keeps the main
                                                              // window's repaint out of the view,
                                                              // and the band's arrival reflowed the
                                                              // pages - the card must not wait for a
                                                              // WM_SIZE or the render drain to show
        InvalidateRect(g.main, nullptr, FALSE);
        if (g.bar) InvalidateRect(g.bar, nullptr, FALSE);   // the Find Text button undims (Opacity 0.4 -> 1)
        RailRepaint();                                      // Pages/Info undim, the Pages light lands
        if (&D == &DVF()) AiModeChanged();
        DiscordPresenceNotify();
        return true;
    } catch (...) {
        if (!g.quiet) MessageBoxW(g.main, L"Could not open this file (invalid, encrypted or unsupported PDF).", L"Docsy", MB_ICONWARNING);
        return false;
    }
}

// ---- the remembered reading position ---------------------------------------
// The page the pane sits on rides out to the session store under the file's
// path, and every open of that file scrolls back to it: closing the document,
// closing the app, opening another file over it - none of it loses the place.
// Only the page is remembered (zoom and fit keep their open defaults); the
// thumbnail rail walks along on its own, because SideSync follows D.cur.
static void PdfRememberPage(const DocState& D) {         // the pane's page into the store
    if (g.quiet || D.path.empty() || D.n <= 0) return;
    int pg = (D.cur >= 0 && D.cur < D.n) ? D.cur : PageAt(D, D.sy + g.ch / 3);
    if (pg < 0 || pg >= D.n) return;
    AiSetSetting("app.pdfpage." + WxU(D.path), std::to_string(pg + 1));
}
static void PdfRestorePage(DocState& D, bool b) {        // the remembered page comes back:
    if (g.quiet || D.path.empty() || D.n <= 0) return;   // the pane scrolls to it right after
    std::string s = AiGetSetting("app.pdfpage." + WxU(D.path), "");   // the open, in its own
    int pg = atoi(s.c_str());                            // view mode, and the thumbnail rail
    if (pg < 1) return;                                  // lands there with it (SideSync)
    pg = min(pg, D.n);
    int i = pg - 1;
    if (D.vm == 1) {                                     // single mode IS the current page:
        D.cur = i;                                       // seat it and lay that page out -
        if (D.fitMode != 2) ApplyFit(D.fitMode == 1, b); else Layout(D, b);   // the same road
        D.sx = 0; D.sy = 0;                              // SetPage drives, pane-aware here so
        UpdateScroll(D, b);                              // a background pane restores too
        if (g.view) SetTimer(g.view, 4, 160, nullptr);   // pre-warm the restored page's text
    } else {
        ScrollPane(b, D.sx, max(0, PageTop(D, i) - Gap() / 2));   // continuous, two-page and
    }                                                    // grid rows top-align the page
    SideSync();
    StatusRepaint();
}

static void OpenDlg() {                          // the dialog opens into the FOCUSED pane
    wchar_t f[MAX_PATH * 2] = L"";
    OPENFILENAMEW o{}; o.lStructSize = sizeof o; o.hwndOwner = g.main;
    o.lpstrFilter = L"PDF files\0*.pdf\0All files\0*.*\0";
    o.lpstrFile = f; o.nMaxFile = (DWORD)_countof(f);
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&o)) TabOpenInto(FocusB(), f);   // OpenInNewTab: the dialog lands in
}

// The drop queue: every dropped file waits here and opens one per posted
// message, so a folder drop of tens of PDFs loads in sequence while the window
// keeps painting between loads - no single giant freeze.
static std::vector<std::wstring> g_dropQ;
static std::vector<bool> g_dropPane;

static void HandleDrop(HDROP d, HWND h) {        // the pane under the drop takes the files:
    if (g_editOn) {
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        if (n > 0) {
            wchar_t f[MAX_PATH * 2];
            if (DragQueryFileW(d, 0, f, (UINT)_countof(f))) {
                EditorOpenFile(f);
            }
        }
        DragFinish(d);
        return;
    }
    UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);   // the view maps the point to its
    POINT p; DragQueryPoint(d, &p);              // pane, a drop on the sidebar or the frame
    bool b = FocusB();                           // goes to the pane the reader is working in
    if (h == g.view) b = PaneB(p.x);
    for (UINT i = 0; i < n; i++) {
        wchar_t f[MAX_PATH * 2];
        if (!DragQueryFileW(d, i, f, (UINT)_countof(f))) continue;
        g_dropQ.push_back(f);
        g_dropPane.push_back(b);
    }
    DragFinish(d);
    if (!g_dropQ.empty()) PostMessageW(g.main, WM_APP + 3, 0, 0);   // one open per message
}

// ---------------- file cluster (KillerPDF's FileOperations.cs) ----------------
// Close / Open / Save, reduced to docsy's single-document model: a pane IS
// KillerPDF's tab.

// New_Click -> NewDocument: a blank one-page PDF opens temp-backed with the
// suggested name "Untitled.pdf" - the first Save asks where to keep it, which
// is SaveDoc's no-real-home -> Save As branch. The writer is the same minimal
// PDF the Flatten path emits; a blank page is its MediaBox and nothing else.
static void NewBlank() {
    static int seq = 0;
    wchar_t tmp[MAX_PATH * 2];
    GetTempPathW((DWORD)_countof(tmp), tmp);
    wchar_t file[MAX_PATH * 2];
    swprintf(file, MAX_PATH * 2, L"%sUntitled%d.pdf", tmp, ++seq);
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { SetStatusHold(L"New document failed: the file could not be written"); return; }
    std::string head = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    DWORD wr = 0;
    WriteFile(f, head.data(), (DWORD)head.size(), &wr, nullptr);
    long long pos = (long long)head.size();
    auto emit = [&](const std::string& s) { WriteFile(f, s.data(), (DWORD)s.size(), &wr, nullptr); pos += (long long)s.size(); };
    long long catOff = pos;
    emit("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
    long long pagesOff = pos;
    emit("2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n");
    long long pageOff = pos;
    emit("3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>\nendobj\n");
    long long xref = pos;
    std::string xr = "xref\n0 4\n0000000000 65535 f \n";
    auto off10 = [](long long v) { char b[16]; snprintf(b, 16, "%010lld", v); return std::string(b); };
    xr += off10(catOff) + " 00000 n \n" + off10(pagesOff) + " 00000 n \n" + off10(pageOff) + " 00000 n \n";
    xr += "trailer\n<< /Size 4 /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    emit(xr);
    CloseHandle(f);
    // NewDocument opens the blank in its OWN tab (BeginTabLoad): a busy front
    // tab keeps its state, an empty one is reused, so Ctrl+N never eats work
    if (TabOpenInto(FocusB(), file)) SetStatusHold(L"New blank document");
}

// CloseFile_Click -> CloseTab: the focused pane's front tab closes through the
// tab model's CloseTabCore - the neighbor takes the front, the last document
// lands on KillerPDF's empty state, and a dirty tab asks first.
static void CloseDoc() {
    CloseTabAt(FocusB(), Act(FocusB()));
}

// ---- the save thread ----
// The write-out (every page at ~150dpi with the annotations burned in, JPEG
// pages in a minimal PDF) no longer runs on the UI thread: it would render
// every page synchronously, and a hundred-page document froze the app for
// the whole write. SvEnqueue snapshots everything one save reads - the tab
// may close, switch or keep drawing the moment the UI thread hands over -
// and one background thread writes it out, FIFO, posting progress and
// completions to the main window (WM_APP + 20). The bytes still land in a
// sibling temp first and REPLACE the target only once the whole PDF is out -
// a half-written save must never eat the file it was saving - and pages the
// reader has not touched since the last save ride back out of that file
// verbatim, so a re-save renders only what changed.
struct SvSnap {                                 // everything one save's write-out reads
    int docId = 0;                              // the completion's owner lookup (DocById)
    std::wstring target;                        // the file this save writes
    std::wstring src;                           // the document's own path: PDFium's read
                                                // source and, when it is docsy's own save
                                                // format, the previous save's page pixels
    int n = 0;
    std::vector<float> pw, ph;
    std::unordered_map<int, int> prot;
    std::unordered_map<int, BYTE> pflip;
    std::unordered_map<int, std::vector<Annot>> annos;
    std::vector<char> same;                     // per page: matches the checkpoint, so its
                                                // pixels are already in the src file
    winrt::agile_ref<PdfDocument> doc;          // the engine fallback, kept alive by the ref
    std::function<void(int, int)> progress;     // (done, total): the status line counts along
    bool ok = false;                            // filled by the worker, read on the UI thread
    std::wstring err;
};
static std::mutex g_svM;
static std::condition_variable g_svCv;
static std::vector<SvSnap> g_svQ;               // pending write-outs, FIFO - one thread, so
static std::vector<SvSnap> g_svDone;            // two saves to one file never race its tmp
static bool g_svWorking = false;                // a write-out is on the thread right now
static bool g_svQuit = false;
static HANDLE g_svThread = nullptr;
static std::wstring g_svLabel;                  // the in-flight save's file name, for the status

// The previous save's page pixels, read back out of docsy's own save format:
// the header carries the marker, a classic xref table follows the objects,
// and page p's image is object 5+3p - a /DCTDecode stream whose /Length is a
// plain integer. Anything else (a foreign PDF, a truncated file, dimensions
// that do not match the render this save would produce) refuses, and the
// caller renders the page fresh.
static bool SvExtractImage(const std::wstring& file, int p, int wantW, int wantH,
                           int n, std::vector<BYTE>& out) {
    if (p < 0 || p >= n || n <= 0) return false;
    HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    auto fail = [&]() { CloseHandle(f); return false; };
    LARGE_INTEGER li;
    if (!GetFileSizeEx(f, &li) || li.QuadPart < 256) return fail();
    long long size = li.QuadPart;
    char head[65] = {};
    DWORD rd = 0;
    if (!ReadFile(f, head, 64, &rd, nullptr) || rd < 24 ||
        !strstr(head, "% docsy-raster-save")) return fail();
    long long tailLen = min(size, (long long)4 * 1024 * 1024);   // startxref and the xref
    std::vector<char> tb((size_t)tailLen + 1, 0);                // table: 20 bytes an object,
    li.QuadPart = size - tailLen;                                // 4MB covers 65k pages
    if (!SetFilePointerEx(f, li, nullptr, FILE_BEGIN)) return fail();
    if (!ReadFile(f, tb.data(), (DWORD)tailLen, &rd, nullptr) || rd != (DWORD)tailLen) return fail();
    const char* sx = nullptr;
    for (long long o = tailLen - 10; o >= 0; o--)           // the LAST startxref is ours
        if (!memcmp(tb.data() + o, "startxref", 9)) { sx = tb.data() + o; break; }
    if (!sx) return fail();
    long long xrefPos = _atoi64(sx + 9);
    if (xrefPos <= 0 || xrefPos >= size) return fail();
    char xb[64] = {};
    li.QuadPart = xrefPos;
    if (!SetFilePointerEx(f, li, nullptr, FILE_BEGIN)) return fail();
    if (!ReadFile(f, xb, 63, &rd, nullptr) || rd < 10) return fail();
    if (memcmp(xb, "xref\n0 ", 7)) return fail();
    if (atoi(xb + 7) != 3 + n * 3) return fail();           // another page count: not this
    const char* nl = strchr(xb + 7, '\n');                  // document's save - never reuse
    if (!nl) return fail();
    long long entry0 = xrefPos + (nl + 1 - xb);
    char eb[24] = {};                                       // entry k at entry0 + 20k; its
    li.QuadPart = entry0 + 20 * (long long)(5 + p * 3);     // first ten bytes are the offset
    if (!SetFilePointerEx(f, li, nullptr, FILE_BEGIN)) return fail();
    if (!ReadFile(f, eb, 20, &rd, nullptr) || rd < 20) return fail();
    eb[10] = 0;
    long long objOff = _atoi64(eb);
    if (objOff <= 0 || objOff >= size) return fail();
    char ob[513] = {};
    li.QuadPart = objOff;
    if (!SetFilePointerEx(f, li, nullptr, FILE_BEGIN)) return fail();
    if (!ReadFile(f, ob, 512, &rd, nullptr) || rd < 32) return fail();
    ob[512] = 0;
    char num[32];
    snprintf(num, 32, "%d 0 obj", 5 + p * 3);
    const char* wd = strstr(ob, "/Width ");
    const char* ht = strstr(ob, "/Height ");
    const char* ln = strstr(ob, "/Length ");
    const char* st = strstr(ob, "stream\n");
    if (!strstr(ob, num) || !wd || !ht || !ln || !st || st < ln) return fail();
    if (atoi(wd + 7) != wantW || atoi(ht + 8) != wantH) return fail();
    long long len = _atoi64(ln + 8);
    if (len <= 0 || len > 32 * 1024 * 1024) return fail();
    long long dataPos = objOff + (st + 7 - ob);
    if (dataPos + len + 12 > size) return fail();           // the endstream must fit too
    out.resize((size_t)len);
    li.QuadPart = dataPos;
    if (!SetFilePointerEx(f, li, nullptr, FILE_BEGIN)) return fail();
    if (!ReadFile(f, out.data(), (DWORD)len, &rd, nullptr) || rd != (DWORD)len) return fail();
    CloseHandle(f);
    return out.size() > 3 && out[0] == 0xFF && out[1] == 0xD8 &&
           out[out.size() - 2] == 0xFF && out[out.size() - 1] == 0xD9;
}
static const std::vector<Annot>& SvAnnos(const SvSnap& S, int i) {
    static const std::vector<Annot> kNone;
    auto it = S.annos.find(i);
    return it == S.annos.end() ? kNone : it->second;
}
static bool SvWrite(SvSnap& S, std::wstring& err) {
    std::wstring tmp = S.target + L".docsy-tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = L"the file could not be written"; return false; }
    auto pageJpeg = [&](int i, int w, int h, std::vector<BYTE>& out) -> bool {
        int rot = S.prot.count(i) ? S.prot[i] : 0;
        int flip = S.pflip.count(i) ? S.pflip[i] : 0;
        HBITMAP b = RenderEx(S.src, S.doc, i, w, h, rot, flip);   // the writer renders on its
        if (!b) return false;              // own thread: save needs every page's pixels,
                                           // but never at the cost of the UI's breath
                                           // (and a save-sized 2x render never
                                           // pollutes the view cache the way GetBmp did)
        // the burn-in lands on a private 32bpp DIB section, and the JPEG encoder
        // reads the section's OWN memory (Bitmap over scan0). The old path handed
        // GDI+ an HBITMAP that was selected into a DC - GetDIBits, which GDI+
        // reads pixels through, is undefined for a selected bitmap and came back
        // all zeros: the saved PDF was white pages, and the encoder's walk over
        // the bad buffer took the app down. A DIB section has no DC coupling and
        // no HBITMAP wrap at all - the buffer is ours, the pixels are real.
        void* bits = nullptr;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;                    // top-down, like every consumer here
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) { if (dib) DeleteObject(dib); return false; }
        HDC ddc = CreateCompatibleDC(nullptr);
        HGDIOBJ od = SelectObject(ddc, dib);
        HDC sdc = CreateCompatibleDC(nullptr);         // the fresh render is a read-only
        HGDIOBJ osel = SelectObject(sdc, b);           // source: a plain blit, never drawn into
        BitBlt(ddc, 0, 0, w, h, sdc, 0, 0, SRCCOPY);
        SelectObject(sdc, osel); DeleteDC(sdc);
        DeleteObject(b);                   // the fresh render was this call's own
        float k = (float)w / max(1.f, S.pw[i]);
        PaintAnnosVec(ddc, SvAnnos(S, i), 0, 0, k);    // the snapshot's annotations burn in
        CLSID jpg{}; UINT cnt = 0, bytes = 0;
        Gdiplus::GetImageEncodersSize(&cnt, &bytes);
        std::vector<BYTE> buf(bytes);
        auto* enc = (Gdiplus::ImageCodecInfo*)buf.data();
        Gdiplus::GetImageEncoders(cnt, bytes, enc);
        for (UINT e = 0; e < cnt; e++) if (!lstrcmpW(enc[e].MimeType, L"image/jpeg")) jpg = enc[e].Clsid;
        IStream* os = nullptr;
        if (CreateStreamOnHGlobal(nullptr, TRUE, &os) != S_OK) { SelectObject(ddc, od); DeleteDC(ddc); DeleteObject(dib); return false; }
        bool ok = false;
        {
            Gdiplus::Bitmap bm(w, h, w * 4, PixelFormat32bppRGB, (BYTE*)bits);   // wraps OUR
            ok = bm.Save(os, &jpg, nullptr) == Gdiplus::Ok;   // buffer - it stays alive
        }                                                     // until after this Save
        if (ok) {
            LARGE_INTEGER z1{}; z1.QuadPart = 0;
            os->Seek(z1, STREAM_SEEK_SET, nullptr);
            STATSTG st2{};
            os->Stat(&st2, STATFLAG_NONAME);
            ULARGE_INTEGER sz = st2.cbSize;
            out.resize((size_t)sz.QuadPart);
            ULONG rd = 0;
            ok = os->Read(out.data(), (ULONG)out.size(), &rd) == S_OK && rd == out.size();
        }
        os->Release();
        SelectObject(ddc, od); DeleteDC(ddc); DeleteObject(dib);   // the bitmap view is
        return ok && !out.empty();                                 // gone before the buffer
    };
    std::string head = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n% docsy-raster-save\n";
    DWORD wr = 0;
    WriteFile(f, head.data(), (DWORD)head.size(), &wr, nullptr);
    long long pos = (long long)head.size();
    auto emit = [&](const std::string& s) { WriteFile(f, s.data(), (DWORD)s.size(), &wr, nullptr); pos += (long long)s.size(); };
    long long catOff = pos;
    emit("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
    long long pagesOff = pos;
    std::string kids;
    // object numbering: catalog 1, pages 2, then THREE objects per page -
    // page 3+3i, contents 4+3i, image 5+3i. The old 2-per-page stride made
    // page i's number (3+2i) collide with page i-1's image (5+2(i-1)): two
    // "N 0 obj" bodies, an xref that pointed the Kids at image XObjects, and
    // a document whose pages rendered white everywhere but page one.
    for (int i = 0; i < S.n; i++) kids += std::to_string(3 + i * 3) + " 0 R ";
    emit("2 0 obj\n<< /Type /Pages /Kids [ " + kids + "] /Count " + std::to_string(S.n) + " >>\nendobj\n");
    std::vector<long long> pageOff(S.n), contOff(S.n), imgOff(S.n);
    bool failed = false;
    for (int i = 0; i < S.n && !failed; i++) {
        int wpx = std::clamp((int)std::lround(S.pw[i] * 2.0f), 64, 2400);
        int hpx = max(1, (int)std::lround((float)wpx * S.ph[i] / max(1.f, S.pw[i])));
        std::vector<BYTE> jpg;
        if (i < (int)S.same.size() && S.same[i] && SvExtractImage(S.src, i, wpx, hpx, S.n, jpg)) {
            // the disk image IS this page's saved pixels: a page the reader
            // has not touched since the last save rides back verbatim, and
            // only the pages that changed render again
        } else if (!pageJpeg(i, wpx, hpx, jpg)) { failed = true; break; }
        if (S.progress) S.progress(i + 1, S.n);        // the status line counts along
        // Windows.Data.Pdf's Size() is DIPs (96/inch); the page box wants PDF
        // points (72/inch) - x0.75 lands the saved page at its true print size
        // (the old x2 wrote DIPs as points and bloated every page by a third)
        float wpt = S.pw[i] * 0.75f, hpt = S.ph[i] * 0.75f;
        char hb2[256];
        pageOff[i] = pos;
        snprintf(hb2, 256, "%d 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %.2f %.2f] /Contents %d 0 R /Resources << /XObject << /Im %d 0 R >> >> >>\nendobj\n",
                 3 + i * 3, wpt, hpt, 4 + i * 3, 5 + i * 3);
        emit(hb2);
        contOff[i] = pos;
        std::string cs = "q\n" + std::to_string(wpt).substr(0, 8) + " 0 0 " + std::to_string(hpt).substr(0, 8) + " 0 0 cm\n/Im Do\nQ\n";
        emit(std::to_string(4 + i * 3) + " 0 obj\n<< /Length " + std::to_string(cs.size()) + " >>\nstream\n" + cs + "endstream\nendobj\n");
        imgOff[i] = pos;
        std::string ih = std::to_string(5 + i * 3) + " 0 obj\n<< /Type /XObject /Subtype /Image /Width " +
            std::to_string(wpx) +
            " /Height " + std::to_string(hpx) +
            " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode /Length " + std::to_string(jpg.size()) + " >>\nstream\n";
        emit(ih);
        WriteFile(f, jpg.data(), (DWORD)jpg.size(), &wr, nullptr);
        pos += (long long)jpg.size();
        emit("\nendstream\nendobj\n");
    }
    if (failed) {
        CloseHandle(f);
        DeleteFileW(tmp.c_str());   // the temp dies alone; the real file never knew
        err = L"a page could not be rendered";
        return false;
    }
    long long xref = pos;
    std::string xr = "xref\n0 " + std::to_string(3 + S.n * 3) + "\n0000000000 65535 f \n";
    auto off10 = [](long long v) { char b[16]; snprintf(b, 16, "%010lld", v); return std::string(b); };
    xr += off10(catOff) + " 00000 n \n" + off10(pagesOff) + " 00000 n \n";
    for (int i = 0; i < S.n; i++)
        xr += off10(pageOff[i]) + " 00000 n \n" + off10(contOff[i]) + " 00000 n \n" + off10(imgOff[i]) + " 00000 n \n";
    xr += "trailer\n<< /Size " + std::to_string(3 + S.n * 3) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    emit(xr);
    CloseHandle(f);
    if (!MoveFileExW(tmp.c_str(), S.target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());   // the temp dies alone; the real file never knew
        err = L"the file could not be replaced";
        return false;
    }
    return true;
}

static DWORD WINAPI SvWorker(LPVOID) {
    try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
    for (;;) {
        SvSnap S;
        {
            std::unique_lock<std::mutex> lk(g_svM);
            g_svCv.wait(lk, [] { return g_svQuit || !g_svQ.empty(); });
            if (g_svQuit) break;
            S = std::move(g_svQ.front());
            g_svQ.erase(g_svQ.begin());
            g_svWorking = true;
        }
        std::wstring err;
        bool ok = SvWrite(S, err);
        {
            std::lock_guard<std::mutex> lk(g_svM);
            S.ok = ok; S.err = std::move(err);
            g_svDone.push_back(std::move(S));
            g_svWorking = false;
        }
        if (g.main) PostMessageW(g.main, WM_APP + 20, 0, 0);   // the UI thread adopts the
    }                                                          // checkpoint and says "Saved"
    return 0;
}
static void SvKick() {                         // the thread starts with the first save and
    if (g_svThread) return;                    // lives for the process (SvShutdown joins it)
    g_svThread = CreateThread(nullptr, 0, SvWorker, nullptr, 0, nullptr);
}
// The UI's save entry: snapshot everything the write-out reads, pre-check the
// tmp file so an unwritable target refuses up front (a tab closing behind a
// save still gets the old guarantee - no writability, no close), and hand the
// job to the thread. Pages still matching the checkpoint (PageClean) are
// marked for the disk-reuse path: their pixels are already in the previous
// save's file, and only what changed renders.
static bool SvEnqueue(DocState& D, const std::wstring& target, std::wstring& err) {
    if (!D.n || target.empty()) { err = L"nothing to save"; return false; }
    HANDLE f = CreateFileW((target + L".docsy-tmp").c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = L"the file could not be written"; return false; }
    CloseHandle(f);                            // writability checked; the write-out's own
                                               // CREATE_ALWAYS restarts it fresh
    SvSnap S;
    S.docId = D.id; S.target = target; S.src = D.path; S.n = D.n;
    S.pw = D.pw; S.ph = D.ph; S.prot = D.prot; S.pflip = D.pflip; S.annos = D.annos;
    S.same.assign(D.n, 0);
    if (D.doc) S.doc = winrt::make_agile(D.doc);
    for (int p = 0; p < D.n; p++) S.same[p] = PageClean(D, p) ? 1 : 0;
    S.progress = [](int done, int total) {
        if (g.main) PostMessageW(g.main, WM_APP + 20, (WPARAM)done, (LPARAM)total);
    };
    size_t sl = target.find_last_of(L"\\/");
    {
        std::lock_guard<std::mutex> lk(g_svM);
        g_svLabel = sl == std::wstring::npos ? target : target.substr(sl + 1);
        for (auto& j : g_svQ)                  // a second save of a still-waiting document
            if (j.docId == S.docId) {          // replaces its snapshot: the thread has not
                j = std::move(S);              // started it, so the newest state must be
                return true;                   // the one that lands on disk
            }
        g_svQ.push_back(std::move(S));
    }
    SvKick();
    g_svCv.notify_one();
    return true;
}
static bool SvIdle() {                         // nothing queued, nothing in flight, and
    std::lock_guard<std::mutex> lk(g_svM);     // the finished jobs adopted by the UI thread
    return !g_svWorking && g_svQ.empty() && g_svDone.empty();
}
static void SvShutdown() {                     // WM_DESTROY: the in-flight write-out finishes
    if (!g_svThread) return;                   // (its temp must never be cut mid-move), then
    {                                          // the thread joins and the handle closes
        std::lock_guard<std::mutex> lk(g_svM);
        g_svQuit = true;
    }
    g_svCv.notify_all();
    WaitForSingleObject(g_svThread, INFINITE);
    CloseHandle(g_svThread);
    g_svThread = nullptr;
}
// The completion's owner check: does the live page still match the snapshot
// the thread wrote? Strict map-entry equality - the snapshot mirrors the
// enqueue-time state exactly.
static bool SvPageMatches(const DocState& D, const SvSnap& S, int p) {
    auto a = D.annos.find(p), sa = S.annos.find(p);
    if ((a == D.annos.end()) != (sa == S.annos.end())) return false;
    if (a != D.annos.end()) {
        if (a->second.size() != sa->second.size()) return false;
        for (size_t i = 0; i < a->second.size(); i++)
            if (!AnnotEq(a->second[i], sa->second[i])) return false;
    }
    auto pa = D.prot.find(p), ps = S.prot.find(p);
    if ((pa == D.prot.end()) != (ps == S.prot.end())) return false;
    if (pa != D.prot.end() && pa->second != ps->second) return false;
    auto fa = D.pflip.find(p), fs = S.pflip.find(p);
    if ((fa == D.pflip.end()) != (fs == S.pflip.end())) return false;
    if (fa != D.pflip.end() && fa->second != fs->second) return false;
    return true;
}
// The write landed: pages the reader did not touch while the thread worked
// adopt the snapshot as their new checkpoint (the disk now holds exactly that
// state); a page edited mid-save keeps its old checkpoint and stays dirty -
// the next save re-renders just it, off-thread as ever.
static void SvMergeCheckpoint(DocState& D, const SvSnap& S) {
    for (int p = 0; p < S.n; p++) {
        if (!SvPageMatches(D, S, p)) continue;
        auto sa = S.annos.find(p);
        if (sa == S.annos.end()) D.savedAnnos.erase(p); else D.savedAnnos[p] = sa->second;
        auto ps = S.prot.find(p);
        if (ps == S.prot.end()) D.savedProt.erase(p); else D.savedProt[p] = ps->second;
        auto fs = S.pflip.find(p);
        if (fs == S.pflip.end()) D.savedPflip.erase(p); else D.savedPflip[p] = fs->second;
    }
}
// The synchronous write-out, for the caller that must hold the bytes before
// it continues: the shot harness's save= (the CI validates the file it just
// wrote). The UI's saves ride SvEnqueue instead - same writer, own thread.
static bool WriteAnnotatedPdf(DocState& D, const std::wstring& file, std::wstring& err) {
    SvSnap S;
    S.docId = D.id; S.target = file; S.src = D.path; S.n = D.n;
    S.pw = D.pw; S.ph = D.ph; S.prot = D.prot; S.pflip = D.pflip; S.annos = D.annos;
    if (D.doc) S.doc = winrt::make_agile(D.doc);
    return SvWrite(S, err);                    // same: empty - every page renders fresh,
                                               // exactly as this path always has
}

// Save_Click: no document -> "Open a file first"; a real path -> KillerPDF's
// save prompt, but only over CHANGES - a document matching its checkpoint has
// nothing to replace, so Ctrl+S stays quiet ("No changes to save"). The
// prompt is the themed KillerDialog box, "Replace {name}?" answered with
// Overwrite (saves in place), Save As (the file dialog, then the new path is
// adopted) or Cancel; Save As (Ctrl+Shift+S or the chevron) always asks and
// always writes - export semantics, no dirty gate.
static void SaveDoc(bool saveAs) {
    DocState& D = DVF();
    if (!D.n) { SetStatusHold(L"Open a file first"); return; }
    if (g.tedit) CommitTextEdit();
    std::wstring file = D.path;
    if (saveAs || file.empty()) {
        wchar_t buf[MAX_PATH * 2] = L"";
        wcsncpy(buf, D.name.c_str(), MAX_PATH * 2 - 1);
        OPENFILENAMEW o{}; o.lStructSize = sizeof o; o.hwndOwner = g.main;
        o.lpstrFilter = L"PDF files (*.pdf)\0*.pdf\0All files\0*.*\0";
        o.lpstrFile = buf; o.nMaxFile = (DWORD)_countof(buf);
        o.lpstrTitle = L"Save PDF As"; o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        o.lpstrDefExt = L"pdf";
        if (!GetSaveFileNameW(&o)) { SetStatusHold(L"Save canceled (no file written)"); return; }
        file = buf;
    } else {
        if (!DocDirty(D)) { SetStatusHold(L"No changes to save"); return; }
        int r = AskPrompt3(L" - Save", (std::wstring(L"Replace ") + D.name + L"?").c_str(),
                           L"Cancel", L"Save As", L"Overwrite");
        if (r == 1) { SaveDoc(true); return; }          // Save As asks for the new path
        if (r != 2) { SetStatusHold(L"Save canceled"); return; }   // Cancel or dismissed
    }
    std::wstring err;
    if (!SvEnqueue(D, file, err)) {              // the write-out rides its own thread: the
        SetStatusHold(std::wstring(L"Save failed: ") + err);   // reader keeps working - the
        return;                                  // tmp's writability refused up front, and
    }                                            // the checkpoint lands as the pages do
    SetStatusHold(std::wstring(L"Saving ") + D.name + L"...");   // page progress counts along
}

// ---------------- sidebar ----------------

static int SW() {                                                     // sidebar window width
    int w = g.sideW ? g.sideW : (int)(180 * g.dpi);                   // KillerPDF's pages-panel default
    int lo = (int)(120 * g.dpi);                                      // nMinColumn
    int hi = (int)(234 * g.dpi);                                      // nMaxPages (KillerPDF's pages cap)
    RECT r;
    if (g.main && GetClientRect(g.main, &r) && r.right > 0)
        hi = max(lo, min(hi, (int)r.right - (int)(160 * g.dpi)));
    return std::clamp(w, lo, hi);
}
static int STH(int i) {                 // sidebar thumb height: the FOCUSED pane's pages,
    DocState& D = DVF();                // the sidebar is a window-level surface like KillerPDF's
    if (i < 0 || i >= D.n) return 1;    // a stale index (the document switched mid-flight) reads nothing
    return max(1, (int)std::lround(sd.tw * D.ph[i] / max(1.f, D.pw[i])));
}
static int SidePageAt(int y) { return PageIn(sd.top, DVF().n, y); }

static void SideScrollTo(int y) {
    y = std::clamp(y, 0, max(0, sd.docH - sd.ch));
    if (y == sd.scroll) return;
    sd.scroll = y;
    if (g.side && (GetWindowLongW(g.side, GWL_STYLE) & WS_VISIBLE)) {
        InvalidateRect(g.side, nullptr, FALSE);
        SetTimer(g.side, 2, 25, nullptr);   // pump newly visible thumbs
    }
}

static void SideLayout() {
    DocState& D = DVF();                    // the sidebar lays out the FOCUSED pane's pages
    if (!D.n || sd.cw <= 0) { sd.docH = 0; return; }
    if (!g.resizing) {                             // splitter drags keep the old pitch and thumbs;
        int tw = (int)(96 * g.dpi);                // fixed-size thumbs, centred: smaller than
        if (sd.tw != tw) {                         // KillerPDF's ~134px stretch-to-width card
            sd.tw = tw;
            for (auto& kv : sd.th) if (kv.second.b) DeleteObject(kv.second.b);
            sd.th.clear(); sd.thBytes = 0;
        }
        // KillerPDF's page item: a full-width ListBoxItem band (Padding 8,6) around a
        // StackPanel (Margin 8,2) holding the thumb and the label line. Consecutive
        // bands touch, the way list items stack - a selected band reads as one card.
        int padT = (int)(8 * g.dpi);                    // 6 item pad + 2 stack margin above the thumb
        int below = (int)(28 * g.dpi);                  // 2 gap + ~20 label line + 6 pad below it
        sd.top.assign((size_t)D.n + 1, 0);
        int y = (int)(8 * g.dpi);                       // the first band's top
        for (int i = 0; i < D.n; i++) { sd.top[i] = y + padT; y = sd.top[i] + STH(i) + below; }
        sd.top[D.n] = y;
        sd.docH = y + (int)(8 * g.dpi);
    }
    sd.scroll = std::clamp(sd.scroll, 0, max(0, sd.docH - sd.ch));
    InvalidateRect(g.side, nullptr, FALSE);
    SetTimer(g.side, 2, 25, nullptr);
}

// The rail's thumb LRU: evicts farthest-off-screen first, oldest first,
// against a byte budget and a hard entry ceiling - so a 2,000-page document
// keeps a couple thousand light thumbs resident while a giant-dpi strip gives
// memory back.
static const long long THUMB_CACHE_BUDGET = 96LL << 20;
static void SideThEvict(int first, int last) {
    for (;;) {
        if (sd.thBytes <= THUMB_CACHE_BUDGET && sd.th.size() <= 4096) return;
        int k = -1; unsigned long long best = ~0ULL;
        for (auto& kv : sd.th)
            if ((kv.first < first - 2 || kv.first > last + 2) && kv.second.t < best) { best = kv.second.t; k = kv.first; }
        if (k < 0) return;                       // everything left is on screen
        if (sd.th[k].b) { sd.thBytes -= (long long)sd.th[k].w * sd.th[k].h * 4; DeleteObject(sd.th[k].b); }
        sd.th.erase(k);
    }
}

// Asks for every visible thumbnail (the worker renders them in recency order,
// results land through the drain). Returns true while visible thumbs are still
// missing, so a 25 ms timer can re-pump the strip as the scroll reveals more.
// Shot mode keeps the old one-thumb-per-call contract - the startup loop
// expects to fill the rail synchronously before its one composite.
static bool SidePump() {
    DocState& D = DVF();                    // thumbs render from the FOCUSED pane's document
    if (!D.n || sd.ch <= 0 || sd.docH <= 0) return false;
    if (!(g.side && (GetWindowLongW(g.side, GWL_STYLE) & WS_VISIBLE))) return false;   // nothing to pump while hidden (shot mode shows it first)
    int first = SidePageAt(sd.scroll), last = first;
    while (last + 1 < D.n && sd.top[last + 1] < sd.scroll + sd.ch) last++;
    if (g_sync) {
        int pick = -1, bestd = INT_MAX, center = (first + last) / 2;
        for (int i = max(0, first - 1); i <= min(D.n - 1, last + 1); i++) {
            if (sd.th.find(i) != sd.th.end()) continue;
            int d = abs(i - center);
            if (d < bestd) { bestd = d; pick = i; }
        }
        if (pick < 0) return false;
        HBITMAP b = Render(D, pick, sd.tw, STH(pick));
        sd.th[pick] = Ent{ b, sd.tw, STH(pick), 0, ++sd.tick };   // b may be null: stays a placeholder, no retry spin
        if (b) sd.thBytes += (long long)sd.tw * STH(pick) * 4;
        SideThEvict(first, last);
        InvalidateRect(g.side, nullptr, FALSE);
        return true;
    }
    int missing = 0;
    RqPurgeThumbs(D.id, first, last);       // the strip's stale asks die here: another document's
    for (int i = max(0, first - 1); i <= min(D.n - 1, last + 1); i++) {   // thumbs, pages the scroll left
        if (sd.th.find(i) != sd.th.end()) continue;
        missing++;
        RqEnqueue(D, i, RJ_THUMB, sd.tw, STH(i), 0, 0);
    }
    return missing > 0;
}

// Keeps the sidebar highlight in step with the view and follows the current
// page. The follow is edge-reversed on purpose: a selection that runs off the
// bottom of the rail is scrolled flush to the TOP edge (the pages after it
// stay in sight below), and one that runs off the top lands flush at the
// bottom edge - instead of the usual ensure-visible, which anchored it the
// other way around and parked the selected card at the bottom of the rail.
static void SideSync() {
    DocState& D = DVF();                    // the ring follows the focused pane's page
    if (!g.side || !D.n) { sd.cur = -1; return; }
    int c = D.cur;
    if (c == sd.cur) return;
    sd.cur = c;
    if (c >= 0 && (size_t)c + 1 < sd.top.size() && sd.docH > 0 && GetTickCount64() >= sd.hold) {
        int y0 = sd.top[c] - (int)(8 * g.dpi);                        // the item band's edges
        int y1 = sd.top[c] + STH(c) + (int)(28 * g.dpi);
        if (y1 > sd.scroll + sd.ch) SideScrollTo(y0 - (int)(4 * g.dpi));          // off the bottom: card at the top
        else if (y0 < sd.scroll) SideScrollTo(y1 - sd.ch + (int)(4 * g.dpi));     // off the top: card at the bottom
    }
    if (g.side && (GetWindowLongW(g.side, GWL_STYLE) & WS_VISIBLE)) InvalidateRect(g.side, nullptr, FALSE);
}

