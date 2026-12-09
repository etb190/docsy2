// ---------------------------------------------------------------------------
// pdf_fpu.inl - PDFium, the app's FIRST raster.
//
// docsy used to render with Windows.Data.Pdf and call PDFium only for the
// pages pdf_text.inl flagged (JPXDecode/JBIG2Decode images). Two real books
// later the black boxes were still there: the loose pdfium.dll the release
// ships only works when the user copies it beside the exe (a step the notes
// beg for and downloads skip), and the engine garbles more than the two
// codecs the scan knows - CMYK JPEGs, 12/16-bit images, exotic SMask chains,
// features no scan can enumerate. So the preference flipped: every page
// renders with PDFium, the renderer Edge and Chrome ship and the engine the
// reference reader tracks, and Windows.Data.Pdf becomes the fallback for the
// rare file PDFium refuses to open or a page it cannot load. One engine's
// quirks instead of a patchwork of "what the scan happened to catch".
//
// Still self-sufficient: pdfium.dll is looked up beside the exe first (a dll
// the user dropped there wins, updates without a new build), then the dll
// the CI build carried INSIDE the exe (resource 501) - extracted to
// %LOCALAPPDATA%\docsy\pdfium.dll on first use, reused while its size and
// ends checksum match the embedded bytes, rewritten when a new build ships a
// different one. A machine with neither keeps a working app: every render
// attempt reports !used and Windows.Data.Pdf answers. Every entry point
// binds through GetProcAddress: no import table, no header to ship.
//
// Threading: every raster call lands on the one render worker, or on the UI
// thread in shot mode - the serialization g_renderM gives Windows.Data.Pdf.
// The fallback keeps its own mutex so a sync UI render (save writer, shot
// mode, OCR prewarm) can never race the worker's fallback on the same
// cached FPDF_DOCUMENT. FpuBind runs under that same mutex, so the one-time
// dll lookup and the embedded extraction are as serialized as the renders
// they serve.
// ---------------------------------------------------------------------------
#ifndef DOCSY_PDF_FPU_INL
#define DOCSY_PDF_FPU_INL

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <mutex>

// ---- the API surface docsy needs, bound at first use ----
typedef struct _fpdf_document* FPDF_DOCUMENT;
typedef struct _fpdf_page* FPDF_PAGE;
typedef struct _fpdf_bitmap* FPDF_BITMAP;
typedef void (*FpuFnInit)(void);
typedef FPDF_DOCUMENT (*FpuFnLoadDoc64)(void*, size_t, const char*);
typedef FPDF_DOCUMENT (*FpuFnLoadDoc)(const void*, size_t, const char*);
typedef FPDF_PAGE (*FpuFnLoadPage)(FPDF_DOCUMENT, int);
typedef void (*FpuFnClosePage)(FPDF_PAGE);
typedef void (*FpuFnCloseDoc)(FPDF_DOCUMENT);
typedef FPDF_BITMAP (*FpuFnBmpCreate)(int, int, int);
typedef void (*FpuFnBmpDestroy)(FPDF_BITMAP);
typedef int (*FpuFnBmpStride)(FPDF_BITMAP);
typedef void* (*FpuFnBmpBuffer)(FPDF_BITMAP);
typedef int (*FpuFnBmpFill)(FPDF_BITMAP, int, int, int, int, unsigned long);
typedef void (*FpuFnRender)(FPDF_BITMAP, FPDF_PAGE, int, int, int, int, int, int);

typedef unsigned int FPDF_BOOL_;
// the save road: PDFium's own writer keeps the document VECTOR ----
// FPDF_SaveWithVersion re-serializes the loaded document, reusing every
// original stream byte-for-byte where it can; the raster save (SvWrite's
// JPEG-per-page writer) stays as the fallback for machines without pdfium
// and documents with no source file. A loaded-then-saved doc with no edits
// comes out within a few percent of its input size, instead of one 2x
// JPEG per page (a 3MB text PDF became 128MB that way).
typedef void* FPDF_PAGEOBJECT;                // fpdf_view.h's opaque page object
typedef struct _fpdf_path* FPDF_PATH;         // fpdf_edit.h's path handle (same pointer
                                              // family; separate typedef keeps intent clear)
typedef struct _fpdf_textobject* FPDF_TEXTOBJECT;
typedef void* FPDF_FONT;                      // fpdf_font.h's handle
typedef int (*FpuFnSaveWriteCb)(void*, unsigned long long, size_t, const void*);
typedef unsigned int (*FpuFnSaveVer)(FPDF_DOCUMENT, FpuFnSaveWriteCb, void*, FPDF_BOOL_, int);
typedef FPDF_PAGEOBJECT (*FpuFnPageObjNewPath)(void);
typedef FPDF_PAGEOBJECT (*FpuFnPageObjNewText)(void);
typedef int (*FpuFnPathMoveTo)(FPDF_PATH, float, float);
typedef int (*FpuFnPathLineTo)(FPDF_PATH, float, float);
typedef int (*FpuFnPathCurveTo)(FPDF_PATH, float, float, float, float, float, float);
typedef int (*FpuFnPathClose)(FPDF_PATH);
typedef int (*FpuFnPageObjSetStrokeColor)(FPDF_PAGEOBJECT, unsigned int, unsigned int, unsigned int);
typedef int (*FpuFnPageObjSetFillColor)(FPDF_PAGEOBJECT, unsigned int, unsigned int, unsigned int);
typedef int (*FpuFnPageObjSetStrokeWidth)(FPDF_PAGEOBJECT, float);
typedef void (*FpuFnPathSetDrawMode)(FPDF_PATH, int, int);
typedef int (*FpuFnPageObjInsert)(FPDF_PAGE, int, FPDF_PAGEOBJECT);
typedef int (*FpuFnPageObjSetText)(FPDF_TEXTOBJECT, const unsigned short*);
typedef FPDF_FONT (*FpuFnTextLoadFont)(const char*, const char*);
typedef int (*FpuFnTextObjCreate)(FPDF_TEXTOBJECT, FPDF_FONT, int);
typedef int (*FpuFnTextObjSetFontSize)(FPDF_TEXTOBJECT, float);
typedef int (*FpuFnPageObjSetMatrix)(FPDF_PAGEOBJECT, const double*);   // fpdf_edit.h's
                                       // FPDFPageObj_SetMatrix takes 6 doubles: a b c d e f
typedef int (*FpuFnPageObjSetStrokeColorArgb)(FPDF_PAGEOBJECT, unsigned long);
typedef int (*FpuFnPageSetRotation)(FPDF_PAGE, int);
typedef int (*FpuFnPageGenerateContent)(FPDF_PAGE);

static HMODULE g_fpuMod = nullptr;          // pdfium.dll beside the exe
static bool g_fpuTried = false;             // the lookup ran once
static FpuFnInit f_FpuInit = nullptr;
static FpuFnLoadDoc64 f_LoadDoc64 = nullptr;
static FpuFnLoadDoc f_LoadDoc = nullptr;
static FpuFnLoadPage f_LoadPage = nullptr;
static FpuFnClosePage f_ClosePage = nullptr;
static FpuFnCloseDoc f_CloseDoc = nullptr;
static FpuFnBmpCreate f_BmpCreate = nullptr;
static FpuFnBmpDestroy f_BmpDestroy = nullptr;
static FpuFnBmpStride f_BmpStride = nullptr;
static FpuFnBmpBuffer f_BmpBuffer = nullptr;
static FpuFnBmpFill f_BmpFill = nullptr;
static FpuFnRender f_RenderPage = nullptr;
// the save road's bindings (all optional in spirit, but pdfium ships them
// all; a missing one fails FpuBind and the raster fallback answers)
static FpuFnSaveVer f_SaveVer = nullptr;
static FpuFnPageObjNewPath f_ObjNewPath = nullptr;
static FpuFnPageObjNewText f_ObjNewText = nullptr;
static FpuFnPathMoveTo f_PathMoveTo = nullptr;
static FpuFnPathLineTo f_PathLineTo = nullptr;
static FpuFnPathCurveTo f_PathCurveTo = nullptr;
static FpuFnPathClose f_PathClose = nullptr;
static FpuFnPageObjSetStrokeColor f_ObjSetStroke = nullptr;
static FpuFnPageObjSetFillColor f_ObjSetFill = nullptr;
static FpuFnPageObjSetStrokeWidth f_ObjSetStrokeW = nullptr;
static FpuFnPathSetDrawMode f_PathSetDrawMode = nullptr;
static FpuFnPageObjInsert f_ObjInsert = nullptr;
static FpuFnPageObjSetText f_ObjSetText = nullptr;
static FpuFnTextLoadFont f_TextLoadFont = nullptr;
static FpuFnTextObjCreate f_TextObjCreate = nullptr;
static FpuFnTextObjSetFontSize f_TextObjSetFontSize = nullptr;
static FpuFnPageObjSetMatrix f_ObjSetMatrix = nullptr;
static FpuFnPageObjSetStrokeColorArgb f_ObjSetStrokeArgb = nullptr;
static FpuFnPageSetRotation f_PageSetRotation = nullptr;
static FpuFnPageGenerateContent f_PageGenerateContent = nullptr;

// The build's embedded copy: resource 501 (pdfium_embed.rc - the CI job
// writes "501 RCDATA \"pdfium.dll\"" when the dll is in the build tree, a
// comment-only stub when it is not, so FindResource answers null and the
// engine render stands in). Extraction lands in %LOCALAPPDATA%\docsy\, the
// one directory the app already owns for its state: Program Files installs
// make the exe's own folder read-only, and %TEMP% gets swept. The file is
// reused while it matches the embedded bytes (size + an FNV-1a over the
// first and last 64KB - a version bump changes the size in practice, and
// the ends check catches the coincidence), rewritten when a newer build
// ships a different dll, and written through a .tmp + MoveFileEx REPLACE so
// a crash mid-extract never leaves a half dll that "matches" by size.
// Everything runs under g_fpuM (the caller's lock): the worker and the sync
// paths cannot race the extraction.
static bool FpuEndsMatch(const void* data, DWORD len, const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) return false;
    long long sz = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    if (sz != (long long)len) return false;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    auto fnv = [&](long long off, long long cnt) {
        unsigned long long hv = 1469598103934665603ULL;
        BYTE buf[4096];
        LARGE_INTEGER li{}; li.QuadPart = off;
        if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) return hv;
        for (long long r = 0; r < cnt; r += sizeof(buf)) {
            DWORD want = (DWORD)min((long long)sizeof(buf), cnt - r), got = 0;
            if (!ReadFile(h, buf, want, &got, nullptr) || got != want) return hv;
            for (DWORD k = 0; k < got; k++) { hv ^= buf[k]; hv *= 1099511628211ULL; }
        }
        return hv;
    };
    unsigned long long a = fnv(0, min((long long)len, 65536LL));
    unsigned long long b = fnv(max(0LL, (long long)len - 65536), min((long long)len, 65536LL));
    CloseHandle(h);
    const BYTE* p = (const BYTE*)data;
    auto finv = [&](DWORD off, DWORD cnt) {
        unsigned long long hv = 1469598103934665603ULL;
        for (DWORD k = 0; k < cnt; k++) { hv ^= p[off + k]; hv *= 1099511628211ULL; }
        return hv;
    };
    DWORD tail = min((DWORD)len, (DWORD)65536);
    return a == finv(0, tail) && b == finv(len - tail, tail);
}

static HMODULE FpuEmbedded() {
    HRSRC hs = FindResourceW(nullptr, MAKEINTRESOURCEW(501), (LPCWSTR)RT_RCDATA);
    HGLOBAL hg = hs ? LoadResource(nullptr, hs) : nullptr;
    const void* data = hg ? LockResource(hg) : nullptr;
    DWORD len = hs ? SizeofResource(nullptr, hs) : 0;
    if (!data || !len) return nullptr;               // a build without the dll: the
                                                     // engine render stands in
    wchar_t root[MAX_PATH];
    DWORD rl = GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
    if (!rl || rl >= MAX_PATH - 32) return nullptr;
    wchar_t dir[MAX_PATH];
    lstrcpyW(dir, root); lstrcatW(dir, L"\\Docsy");
    CreateDirectoryW(dir, nullptr);
    wchar_t path[MAX_PATH], tmp[MAX_PATH];
    lstrcpyW(path, dir); lstrcatW(path, L"\\pdfium.dll");
    lstrcpyW(tmp, dir); lstrcatW(tmp, L"\\pdfium.dll.tmp");
    // already there and byte-identical at the probe points: load it, no rewrite
    if (FpuEndsMatch(data, len, path)) return LoadLibraryW(path);
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return LoadLibraryW(path);   // locked or unwritable:
                                                                // an older copy beats none
    DWORD wrote = 0, off = 0;
    const BYTE* p = (const BYTE*)data;
    while (off < len && WriteFile(h, p + off, min(len - off, (DWORD)0x100000), &wrote, nullptr) && wrote)
        off += wrote;
    CloseHandle(h);
    if (off != len) { DeleteFileW(tmp); return LoadLibraryW(path); }
    if (!MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp);
        return LoadLibraryW(path);                   // a loaded dll the replace could
                                                     // not take: the old one still works
    }
    return LoadLibraryW(path);
}

static bool FpuBind() {
    if (g_fpuTried) return g_fpuMod != nullptr;
    g_fpuTried = true;
    wchar_t dir[MAX_PATH + 16] = L"";
    GetModuleFileNameW(nullptr, dir, MAX_PATH);
    wchar_t* sl = wcsrchr(dir, L'\\');
    if (sl) *(sl + 1) = 0; else dir[0] = 0;
    std::wstring dll = std::wstring(dir) + L"pdfium.dll";
    g_fpuMod = LoadLibraryW(dll.c_str());            // a dll the user dropped beside
                                                     // the exe wins: updates without
                                                     // waiting for a new build
    if (!g_fpuMod) g_fpuMod = FpuEmbedded();         // else the copy the build carried
    if (!g_fpuMod) return false;
    struct Bind { const char* name; void** out; } binds[] = {
        { "FPDF_InitLibrary", (void**)&f_FpuInit },
        { "FPDF_LoadMemDocument64", (void**)&f_LoadDoc64 },
        { "FPDF_LoadMemDocument", (void**)&f_LoadDoc },
        { "FPDF_LoadPage", (void**)&f_LoadPage },
        { "FPDF_ClosePage", (void**)&f_ClosePage },
        { "FPDF_CloseDocument", (void**)&f_CloseDoc },
        { "FPDFBitmap_Create", (void**)&f_BmpCreate },
        { "FPDFBitmap_Destroy", (void**)&f_BmpDestroy },
        { "FPDFBitmap_GetStride", (void**)&f_BmpStride },
        { "FPDFBitmap_GetBuffer", (void**)&f_BmpBuffer },
        { "FPDFBitmap_FillRect", (void**)&f_BmpFill },
        { "FPDF_RenderPageBitmap", (void**)&f_RenderPage },
        // the save road: every one of these must bind or the whole bind fails
        // and the raster fallback answers (pdfium ships them all; a partial
        // dll means a foreign build, not one of ours)
        { "FPDF_SaveWithVersion", (void**)&f_SaveVer },
        { "FPDFPageObj_NewPathObj", (void**)&f_ObjNewPath },
        { "FPDFPageObj_NewTextObj", (void**)&f_ObjNewText },
        { "FPDFPath_MoveTo", (void**)&f_PathMoveTo },
        { "FPDFPath_LineTo", (void**)&f_PathLineTo },
        { "FPDFPath_BezierTo", (void**)&f_PathCurveTo },
        { "FPDFPath_Close", (void**)&f_PathClose },
        { "FPDFPageObj_SetStrokeColor", (void**)&f_ObjSetStroke },
        { "FPDFPageObj_SetFillColor", (void**)&f_ObjSetFill },
        { "FPDFPageObj_SetStrokeWidth", (void**)&f_ObjSetStrokeW },
        { "FPDFPath_SetDrawMode", (void**)&f_PathSetDrawMode },
        { "FPDFPage_InsertObject", (void**)&f_ObjInsert },
        { "FPDFText_SetText", (void**)&f_ObjSetText },
        { "FPDFText_LoadFont", (void**)&f_TextLoadFont },
        { "FPDFTextObj_Create", (void**)&f_TextObjCreate },
        { "FPDFTextObj_SetFontSize", (void**)&f_TextObjSetFontSize },
        { "FPDFPageObj_SetMatrix", (void**)&f_ObjSetMatrix },
        { "FPDFPageObj_SetStrokeColorARGB", (void**)&f_ObjSetStrokeArgb },
        { "FPDFPage_SetRotation", (void**)&f_PageSetRotation },
        { "FPDFPage_GenerateContent", (void**)&f_PageGenerateContent },
    };
    for (auto& b : binds) {
        *b.out = (void*)GetProcAddress(g_fpuMod, b.name);
        if (!*b.out) { g_fpuMod = nullptr; return false; }
    }
    f_FpuInit();
    return true;
}

// The one-document cache: FPDF_LoadMemDocument does not copy its buffer, so
// the file's bytes stay alive beside the handle, and a re-opened (changed)
// file replaces both. `bad` marks a document PDFium refused to open - pages
// stop retrying until the file's stamp changes.
static std::mutex g_fpuM;
static FPDF_DOCUMENT g_fpuDoc = nullptr;
static std::vector<uint8_t> g_fpuBytes;
static std::wstring g_fpuPath;
static long long g_fpuSize = 0;
static unsigned long long g_fpuStamp = 0;
static bool g_fpuBad = false;

static void FpuDropDoc() {
    if (g_fpuDoc && f_CloseDoc) f_CloseDoc(g_fpuDoc);
    g_fpuDoc = nullptr;
    g_fpuBytes.clear();
    g_fpuBytes.shrink_to_fit();
    g_fpuPath.clear();
    g_fpuSize = 0;
    g_fpuStamp = 0;
    g_fpuBad = false;
}

// File stamp: size + last-write time in one wash. A re-saved file (the
// editor's own write-out) invalidates the cached document.
static unsigned long long FpuStamp(const WIN32_FILE_ATTRIBUTE_DATA& fa) {
    unsigned long long t = ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) |
                           fa.ftLastWriteTime.dwLowDateTime;
    return t * 1315423911ULL + (unsigned long long)fa.nFileSizeLow +
           ((unsigned long long)fa.nFileSizeHigh << 32);
}

static bool FpuEnsureDoc(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) return false;
    long long sz = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    unsigned long long st = FpuStamp(fa);
    // same file as before: the cached document answers (or a cached refusal -
    // pages stop re-opening a file PDFium rejected until the stamp changes)
    if (g_fpuPath == path && g_fpuSize == sz && g_fpuStamp == st)
        return g_fpuDoc != nullptr;
    FpuDropDoc();
    if (sz <= 0) return false;
    HANDLE fh = CreateFileW(path.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (fh == INVALID_HANDLE_VALUE) return false;
    std::vector<uint8_t> bytes((size_t)sz);
    long long got = 0;
    DWORD rd = 0;
    while (got < sz &&
           ReadFile(fh, bytes.data() + got, (DWORD)min((long long)0x4000000, sz - got), &rd, nullptr) && rd)
        got += rd;
    CloseHandle(fh);
    if (got != sz) return false;
    FPDF_DOCUMENT d = nullptr;
    if (f_LoadDoc64) d = f_LoadDoc64(bytes.data(), bytes.size(), nullptr);
    else if (f_LoadDoc) d = f_LoadDoc(bytes.data(), bytes.size(), nullptr);
    if (!d) {
        // the refusal caches per file stamp: pages stop re-opening it until
        // the file changes
        g_fpuBad = true;
        g_fpuPath = path;
        g_fpuSize = sz;
        g_fpuStamp = st;
        return false;
    }
    g_fpuDoc = d;
    g_fpuBytes = std::move(bytes);   // FPDF_LoadMemDocument does not copy
    g_fpuPath = path;
    g_fpuSize = sz;
    g_fpuStamp = st;
    return true;
}

// The unrotated raster: PDFium maps the page onto the whole bitmap exactly the
// way Windows.Data.Pdf maps it onto DestinationWidth/Height (the layout's own
// pixel size), white background, annotations on. BGRA bytes straight into a
// top-down DIB section - PDFium's in-memory BGRA row order is the DIB's.
static HBITMAP FpuRenderFlat(const std::wstring& path, int page, int w, int h, bool* used) {
    *used = false;
    if (w <= 0 || h <= 0 || page < 0) return nullptr;
    std::lock_guard<std::mutex> lk(g_fpuM);   // the bind, the doc cache and the
    if (!FpuBind()) return nullptr;           // render share one thread-shape:
    if (!FpuEnsureDoc(path)) return nullptr;  // the first caller binds, the rest answer
    FPDF_PAGE pg = f_LoadPage(g_fpuDoc, page);
    if (!pg) return nullptr;
    HBITMAP out = nullptr;
    // alpha=1: BGRA, so the fourth byte is a real alpha the GDI+ rot/flip
    // path can trust - alpha=0's BGRx leaves it undefined, and GetHBITMAP
    // would composite every pixel onto white (a rotated page would come back
    // blank). The white fill pins every pixel opaque before the render.
    FPDF_BITMAP bm = f_BmpCreate(w, h, 1);
    if (bm) {
        f_BmpFill(bm, 0, 0, w, h, 0xFFFFFFFF);
        f_RenderPage(bm, pg, 0, 0, w, h, 0, 1 /*FPDF_ANNOT*/);
        int stride = f_BmpStride(bm);
        void* buf = f_BmpBuffer(bm);
        if (buf && stride >= w * 4) {
            BITMAPINFO bi{};
            bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
            BYTE* bits = nullptr;
            HDC tdc = GetDC(nullptr);
            out = tdc ? CreateDIBSection(tdc, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0) : nullptr;
            if (tdc) ReleaseDC(nullptr, tdc);
            if (out && bits) {
                size_t row = (size_t)w * 4;
                if ((size_t)stride == row) memcpy(bits, buf, row * (size_t)h);
                else for (int y = 0; y < h; y++)
                        memcpy(bits + (size_t)y * row, (uint8_t*)buf + (size_t)y * stride, row);
            } else if (out) {
                DeleteObject(out);
                out = nullptr;
            }
        }
        f_BmpDestroy(bm);
    }
    f_ClosePage(pg);
    if (out) *used = true;
    return out;
}

// The fallback's page entry: page `page` of `path` onto w x h pixels, the
// rot/flip transform baked the way RenderCore bakes it (raster at the
// UNROTATED aspect, then GDI+ rotates/flips into the caller's bitmap, so every
// downstream path reads ordinary w x h pixels). *used tells the caller the
// fallback truly produced this raster; anything else means the caller falls
// back to the engine render.
static HBITMAP FpuRenderPage(const std::wstring& path, int page, int w, int h,
                             int rot, int flip, bool* used) {
    *used = false;
    int rw = (rot % 2 == 0) ? w : h, rh = (rot % 2 == 0) ? h : w;
    HBITMAP flat = FpuRenderFlat(path, page, rw, rh, used);
    if (!flat || !*used) return flat;
    if (rot == 0 && flip == 0) return flat;
    // the HBITMAP-wrapped Bitmap is a read-only view: Clone to writable
    // memory first, transform the clone, then read the result out
    Gdiplus::Bitmap view(flat, nullptr);
    if (view.GetLastStatus() != Gdiplus::Ok) { DeleteObject(flat); *used = false; return nullptr; }
    Gdiplus::Bitmap* out = view.Clone(0, 0, view.GetWidth(), view.GetHeight(), PixelFormat32bppARGB);
    DeleteObject(flat);
    if (!out || out->GetLastStatus() != Gdiplus::Ok) { delete out; *used = false; return nullptr; }
    if (flip & 1) out->RotateFlip(Gdiplus::RotateNoneFlipX);
    if (flip & 2) out->RotateFlip(Gdiplus::RotateNoneFlipY);
    if ((rot & 3) == 1) out->RotateFlip(Gdiplus::Rotate90FlipNone);
    else if ((rot & 3) == 2) out->RotateFlip(Gdiplus::Rotate180FlipNone);
    else if ((rot & 3) == 3) out->RotateFlip(Gdiplus::Rotate270FlipNone);
    HBITMAP hb = nullptr;
    out->GetHBITMAP(Gdiplus::Color(255, 255, 255), &hb);
    delete out;
    if (!hb) *used = false;
    return hb;
}

// The OCR flight's raster: the same pixels as FpuRenderPage, re-encoded as a
// BMP stream and decoded into a SoftwareBitmap - the input format the OS OCR
// engine consumes (RenderSoftDoc's own tail, over the fallback's raster).
static winrt::Windows::Graphics::Imaging::SoftwareBitmap FpuRenderSoftPage(
        const std::wstring& path, int page, int w, int h, int rot, int flip, bool* used) {
    *used = false;
    HBITMAP fb = FpuRenderPage(path, page, w, h, rot, flip, used);
    if (!fb || !*used) return nullptr;
    try {
        Gdiplus::Bitmap view(fb, nullptr);
        if (view.GetLastStatus() != Gdiplus::Ok) { DeleteObject(fb); *used = false; return nullptr; }
        Gdiplus::Bitmap* out = view.Clone(0, 0, view.GetWidth(), view.GetHeight(), PixelFormat32bppARGB);
        DeleteObject(fb);
        if (!out || out->GetLastStatus() != Gdiplus::Ok) { delete out; *used = false; return nullptr; }
        CLSID bmpCls{};
        UINT cnt = 0, bytes = 0;
        Gdiplus::GetImageEncodersSize(&cnt, &bytes);
        std::vector<BYTE> buf(bytes);
        auto* enc = (Gdiplus::ImageCodecInfo*)buf.data();
        Gdiplus::GetImageEncoders(cnt, bytes, enc);
        for (UINT e = 0; e < cnt; e++) if (!lstrcmpW(enc[e].MimeType, L"image/bmp")) bmpCls = enc[e].Clsid;
        winrt::Windows::Storage::Streams::InMemoryRandomAccessStream st;
        winrt::com_ptr<IStream> os;
        winrt::check_hresult(CreateStreamOverRandomAccessStream(winrt::get_unknown(st), winrt::guid_of<IStream>(), os.put_void()));
        out->Save(os.get(), &bmpCls, nullptr);
        delete out;
        LARGE_INTEGER z0{};
        z0.QuadPart = 0;
        os->Seek(z0, STREAM_SEEK_SET, nullptr);
        auto dec = winrt::Windows::Graphics::Imaging::BitmapDecoder::CreateAsync(st).get();
        return dec.GetSoftwareBitmapAsync().get();
    } catch (...) {
        *used = false;
        return nullptr;
    }
}

// ---- the vector save --------------------------------------------------------
// The writer's own road: load a PRIVATE FPDF_DOCUMENT from the source file's
// bytes (never the shared render cache - the save runs on the worker thread
// while the UI may be rendering), apply the snapshot's annotations as real
// PDF page objects (paths for ink/highlight/shapes, text objects for text),
// set the per-page rotations, then let FPDF_SaveWithVersion re-serialize the
// whole document. Every original stream - the vector text, the embedded
// fonts, the JPEGs the file already carries - rides through as-is, so a
// 3MB text PDF saves as ~3MB, not one 2x JPEG per page (the old raster
// writer turned that 3MB into 128MB). Returns false when pdfium is missing
// or refuses the file; the caller falls back to the raster writer.
//
// Coordinate law: docsy stores annotation geometry in DIPs against the
// UNROTATED page (pw x ph at 96/inch, origin top-left, y down). PDF user
// space is points at 72/inch, origin bottom-left, y up, and the page's own
// /Rotate is applied by the viewer around the page box. A page the user
// rotated to rot gets /Rotate rot on save and its annotations bake against
// the SAME unrotated box the reader drew them on - identical geometry to
// the burn-in the raster writer paints, one writer per law.
static bool FpuSaveVector(const std::wstring& srcPath, const std::wstring& target,
                          const std::vector<float>& pw, const std::vector<float>& ph,
                          const std::unordered_map<int, int>& prot,
                          const std::unordered_map<int, BYTE>& pflip,
                          const std::vector<std::vector<Annot>>& pageAnnos,
                          int n, std::wstring& err) {
    if (!FpuBind() || !f_SaveVer) { err = L"no pdfium"; return false; }
    // the source bytes: the file on disk is the truth (S.src), never a
    // possibly-stale cache
    HANDLE fh = CreateFileW(srcPath.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (fh == INVALID_HANDLE_VALUE) { err = L"the source could not be read"; return false; }
    std::vector<uint8_t> bytes;
    {
        LARGE_INTEGER sz{};
        if (!GetFileSizeEx(fh, &sz) || sz.QuadPart <= 0) { CloseHandle(fh); err = L"the source is empty"; return false; }
        bytes.resize((size_t)sz.QuadPart);
        long long got = 0; DWORD rd = 0;
        while (got < sz.QuadPart &&
               ReadFile(fh, bytes.data() + got, (DWORD)min((long long)0x4000000, sz.QuadPart - got), &rd, nullptr) && rd)
            got += rd;
        CloseHandle(fh);
        if (got != sz.QuadPart) { err = L"the source could not be read"; return false; }
    }
    FPDF_DOCUMENT doc = nullptr;
    if (f_LoadDoc64) doc = f_LoadDoc64(bytes.data(), bytes.size(), nullptr);
    else if (f_LoadDoc) doc = f_LoadDoc(bytes.data(), bytes.size(), nullptr);
    if (!doc) { err = L"pdfium refused the document"; return false; }
    auto die = [&](const wchar_t* why) { if (doc && f_CloseDoc) f_CloseDoc(doc); err = why; return false; };

    // one font seat for every text object (Helvetica, the reader's own
    // stand-in - FPDFText_LoadFont with a null data pointer references the
    // standard-14 name, embedded nothing; the reader's own faces stay a
    // raster-save concern)
    FPDF_FONT font = f_TextLoadFont ? f_TextLoadFont("Helvetica", nullptr) : nullptr;

    for (int i = 0; i < n; i++) {
        FPDF_PAGE pg = f_LoadPage(doc, i);
        if (!pg) return die(L"a page could not be opened");
        // the rotation the reader wears: /Rotate carries it for every
        // downstream viewer (the reader's own render, Chrome, print)
        auto ri = prot.find(i);
        if (ri != prot.end() && (ri->second & 3))
            f_PageSetRotation(pg, ri->second & 3);
        // the annotations, burned as real page objects at their stored
        // unrotated geometry. k: DIP -> point, y flipped into user space
        float PW = (i < (int)pw.size()) ? pw[i] : 612.f;
        float PH = (i < (int)ph.size()) ? ph[i] : 792.f;
        auto xOf = [&](float x) { return x * 0.75f; };
        auto yOf = [&](float y) { return PH * 0.75f - y * 0.75f; };   // y down -> y up
        const std::vector<Annot>& ann = (i < (int)pageAnnos.size()) ? pageAnnos[i] : std::vector<Annot>();
        for (const Annot& a : ann) {
            unsigned int cr = GetRValue(a.color), cg = GetGValue(a.color), cb = GetBValue(a.color);
            unsigned int fr = GetRValue(a.fill), fg = GetGValue(a.fill), fb2 = GetBValue(a.fill);
            if (a.type == AT_INK) {
                // ink polylines, boxes, ellipses, lines and draws: every
                // shape the reader commits rides as a polyline in ix/iy
                // (closed shapes repeat their first point; PaintAnnosVec
                // burns the same geometry into the raster writer)
                FPDF_PAGEOBJECT po = f_ObjNewPath();
                if (!po) continue;
                FPDF_PATH p = (FPDF_PATH)po;
                bool ok = true;
                size_t pc = a.ix.size();
                if (pc >= 2) {
                    ok &= f_PathMoveTo(p, xOf(a.ix[0]), yOf(a.iy[0])) != 0;
                    for (size_t v = 1; v < pc && ok; v++)
                        ok &= f_PathLineTo(p, xOf(a.ix[v]), yOf(a.iy[v])) != 0;
                }
                if (!ok) { continue; }              // this object dies; the save lives
                f_ObjSetStroke(po, cr, cg, cb);
                if (a.fillA) {                      // a filled ellipse carries its fill
                    f_ObjSetFill(po, fr, fg, fb2);
                    f_PathSetDrawMode(p, 1 /*filled*/, 1 /*stroked*/);
                } else {
                    f_PathSetDrawMode(p, 0, 1);     // stroke only
                }
                f_ObjSetStrokeW(po, a.width * 0.75f);
                f_ObjInsert(pg, -1, po);
            } else if (a.type == AT_HIGHLIGHT) {
                // highlight quads: translucent fill rectangles - PDF has no
                // alpha per path object, so the quad rides a ExtGState; the
                // edit API has none, so the highlight burns at its color's
                // own pre-blended tone (multiply-approximate: the reader's
                // own alpha law is 0.4, so each channel drops toward the
                // paper's white by its own 40%)
                FPDF_PAGEOBJECT po = f_ObjNewPath();
                if (!po) continue;
                FPDF_PATH p = (FPDF_PATH)po;
                bool ok = true;
                for (const FRect& q : a.lines) {
                    float x0 = xOf(q.x), x1 = xOf(q.x + q.w);
                    float y0 = yOf(q.y + q.h), y1 = yOf(q.y);   // flip: top edge is the LARGER y in user space
                    ok &= f_PathMoveTo(p, x0, y1) != 0;
                    ok &= f_PathLineTo(p, x1, y1) != 0;
                    ok &= f_PathLineTo(p, x1, y0) != 0;
                    ok &= f_PathLineTo(p, x0, y0) != 0;
                    ok &= f_PathClose(p) != 0;
                    if (!ok) break;
                }
                if (!ok) continue;
                // pre-blend toward white at the reader's 0.4 alpha (a.fillA
                // holds the reader's own value when it carries one)
                double al = a.alpha ? (a.alpha / 255.0 * 0.4) : 0.4;
                unsigned int hr = (unsigned int)(255 - al * (255 - cr));
                unsigned int hg = (unsigned int)(255 - al * (255 - cg));
                unsigned int hb = (unsigned int)(255 - al * (255 - cb));
                f_ObjSetFill(po, hr, hg, hb);
                f_PathSetDrawMode(p, 1, 0);         // fill only, no stroke
                f_ObjInsert(pg, -1, po);
            } else if (a.type == AT_TEXT && !a.text.empty()) {
                // text boxes: one text object per box, Helvetica at the
                // stored size (bold/italic pick their standard-14 face -
                // the reader's own font law stays a raster-save concern)
                FPDF_PAGEOBJECT po = f_ObjNewText();
                if (!po) continue;
                const char* face = a.bold ? (a.italic ? "Helvetica-BoldOblique" : "Helvetica-Bold")
                                : (a.italic ? "Helvetica-Oblique" : "Helvetica");
                FPDF_FONT f2 = f_TextLoadFont ? f_TextLoadFont(face, nullptr) : nullptr;
                if (f_TextObjCreate && f2) {
                    if (!f_TextObjCreate((FPDF_TEXTOBJECT)po, f2, 0)) { continue; }
                } else if (font) {
                    if (!f_TextObjCreate((FPDF_TEXTOBJECT)po, font, 0)) { continue; }
                } else continue;
                f_TextObjSetFontSize((FPDF_TEXTOBJECT)po, a.fsize * 0.75f);
                // the text: UTF-16LE for FPDFText_SetText, newlines and all
                std::vector<unsigned short> wtxt(a.text.begin(), a.text.end());
                wtxt.push_back(0);
                f_ObjSetText((FPDF_TEXTOBJECT)po, wtxt.data());
                // the box's seat: the text matrix carries the origin. The
                // matrix's d rides NEGATIVE - PDF text space measures glyphs
                // UP from the baseline while the reader stores the box's TOP
                // edge in DIPs, so the flip lands the first line under the
                // box's own top the way the reader paints it
                float tx = xOf(a.x), ty = yOf(a.y + a.h);   // the baseline: the
                                                            // box's bottom edge
                double fs = fmax(1.0, a.fsize * 0.75);
                double mat[6] = { fs, 0, 0, -fs, (double)tx, (double)ty };
                f_ObjSetMatrix(po, mat);
                f_ObjSetStrokeColorArgb(po, 0xFF000000u | ((unsigned long)cr << 16) |
                                             ((unsigned long)cg << 8) | (unsigned long)cb);
                f_ObjInsert(pg, -1, po);
                // NOTE: the box fill and the word-level styling (BIUS, the
                // per-word letterspacing) stay raster-writer concerns; the
                // vector road carries the words, their seat and their size,
                // which is what a save must never lose
            }
        }
        if (f_PageGenerateContent(pg) == 0) { f_ClosePage(pg); return die(L"a page's content could not be written"); }
        f_ClosePage(pg);
    }
    // the write itself: a sibling temp then REPLACE, the same law the raster
    // writer follows - a half-written save never eats its own target
    std::wstring tmp = target + L".docsy-tmp";
    HANDLE out = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return die(L"the file could not be written");
    auto writeCb = [](void* ctx, unsigned long long offset, size_t len, const void* buf) -> int {
        HANDLE h = (HANDLE)ctx;
        LARGE_INTEGER li{}; li.QuadPart = (LONGLONG)offset;
        if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) return 0;
        DWORD wr2 = 0;
        return WriteFile(h, buf, (DWORD)len, &wr2, nullptr) && wr2 == (DWORD)len ? 1 : 0;
    };
    // FPDF_SaveWithVersion's callback ABI (fpdf_save.h): the doc, the write
    // hook, its context, FPDF_INCREMENTAL (the flag rides false: a fresh
    // file wants a full rewrite, an incremental append would grow forever
    // across re-saves), the file spec 15 (PDF 1.5 - xref streams, the
    // writer's own densest layout)
    unsigned int sv = f_SaveVer(doc, writeCb, out, 0 /*full rewrite*/, 15);
    CloseHandle(out);
    if (!sv) { DeleteFileW(tmp.c_str()); return die(L"the document could not be serialized"); }
    if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return die(L"the file could not be replaced");
    }
    if (f_CloseDoc) f_CloseDoc(doc);
    return true;
}

#endif // DOCSY_PDF_FPU_INL
