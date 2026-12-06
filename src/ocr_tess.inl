// ---------------------------------------------------------------------------
// ocr_tess.inl - Tesseract, KillerPDF's own OCR engine, embedded here too.
//
// The "fails to detect basic text" bug was never just the raster budget (the
// previous fix). The engine was. The selection layer's scan fallback
// recognized through Windows.Media.Ocr - the OS recognizer two steps weaker
// than what KillerPDF actually ships, and one language pack away from dead:
// OcrEngine::TryCreateFromUserProfileLanguages returns null whenever no OCR
// pack is installed for the user's languages, and every scanned page then
// keeps no selection at all, silently. KillerPDF carries its recognizer
// INSIDE the exe (OcrNativeBootstrap): tesseract50.dll + leptonica-1.82.0.dll
// - the standard Tesseract 5 Windows x64 build - and eng.traineddata,
// extracted to stable folders on first use, and recognizes grayscale renders
// with Sauvola thresholding, the variable that rescues gray sheets and phone
// photos where one whole-page Otsu split loses every word on the sheet
// (TesseractOcrFallback.cs: "Sauvola thresholds each neighborhood against
// its own background").
//
// The same engine lands here, riding the exact roads pdfium.dll already
// rides (pdf_fpu.inl): the CI build embeds the two dlls and the English
// model as RCDATA resources 502/503/504 (tess_embed.rc, written when the
// files are in the build tree, a comment stub when they are not, so local
// builds without them keep working); on first OCR use they are extracted -
// dlls to %LOCALAPPDATA%\Docsy\ocr\ (reused while the size and ends checksum
// match, rewritten when a new build ships different bytes, written through a
// .tmp + MoveFileEx REPLACE), the model to %LOCALAPPDATA%\Docsy\tessdata\
// (only if missing, so packs the user dropped there survive every update) -
// and every entry point binds through GetProcAddress: no import table, no
// header to ship. A pair of dlls the user dropped beside the exe (ocr\
// subfolder) wins, exactly like a loose pdfium.dll does.
//
// Language: the engine inits with every .traineddata the two tessdata
// folders carry (eng first, cap 4), so an ara.traineddata next to the exe
// makes Arabic scans read without a rebuild. If Tesseract cannot be had at
// all, the OS recognizer stays the fallback (and it now falls back across
// every pack Windows has installed, not just the profile's languages).
//
// Threading: one engine, one mutex. TtFor's synchronous build and the AI
// flight's recognition land on different threads; Tesseract's API is not
// thread-safe, so the recognize call serializes under g_ocrTessM - the same
// one-flight-at-a-time serialization the flight already gives itself.
// ---------------------------------------------------------------------------
#ifndef DOCSY_OCR_TESS_INL
#define DOCSY_OCR_TESS_INL

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

// ---- the word level: RIL_WORD in tesseract's publictypes.h ----
#define OCR_TESS_RIL_WORD 3

// ---- KillerPDF's GrayCrop luma: BGRA bytes -> one gray byte (pure) ----
static void OcrTessGrayFromBgra(const unsigned char* px, int stride, int w, int h,
                                std::vector<unsigned char>& gray,
                                int* lo = nullptr, int* hi = nullptr, long long* sum = nullptr) {
    gray.assign((size_t)w * (size_t)h, 255);
    if (!px || w <= 0 || h <= 0) return;
    int mn = 255, mx = 0; long long acc = 0;
    for (int y = 0; y < h; y++) {
        const unsigned char* row = px + (size_t)y * (size_t)stride;
        unsigned char* out = gray.data() + (size_t)y * (size_t)w;
        for (int x = 0; x < w; x++) {
            const unsigned char* p = row + (size_t)x * 4;
            int g = (p[0] * 114 + p[1] * 587 + p[2] * 299 + 500) / 1000;
            out[x] = (unsigned char)g;
            if (g < mn) mn = g;
            if (g > mx) mx = g;
            acc += g;
        }
    }
    if (lo) *lo = mn;
    if (hi) *hi = mx;
    if (sum) *sum = acc;
}

#ifdef _WIN32
// ---- the API surface, bound at first use (capi.h's names, verbatim) ----
typedef void* (*TessFnCreate)(void);
typedef void (*TessFnDelete)(void*);
typedef int (*TessFnInit3)(void*, const char*, const char*);
typedef int (*TessFnSetVariable)(void*, const char*, const char*);
typedef void (*TessFnSetImage)(void*, const unsigned char*, int, int, int, int);
typedef int (*TessFnRecognize)(void*, void*);
typedef void* (*TessFnGetIterator)(void*);
typedef char* (*TessFnIterText)(void*, int);
typedef float (*TessFnIterConf)(void*, int);
typedef int (*TessFnIterBox)(void*, int, int*, int*, int*, int*);
typedef int (*TessFnIterNext)(void*, int);
typedef void (*TessFnIterDelete)(void*);
typedef void (*TessFnDeleteText)(char*);
typedef void (*TessFnClear)(void*);
typedef char* (*TessFnGetText)(void*);

static std::mutex g_ocrTessM;
static HMODULE g_tessLept = nullptr;        // leptonica-1.82.0.dll
static HMODULE g_tessMod = nullptr;         // tesseract50.dll
static bool g_tessLoadTried = false;
static void* g_tessApi = nullptr;
static bool g_tessInitTried = false;
static std::wstring g_tessLangs;            // what the engine answered with
static TessFnCreate f_TessCreate = nullptr;
static TessFnDelete f_TessDelete = nullptr;
static TessFnInit3 f_TessInit3 = nullptr;
static TessFnSetVariable f_TessSetVariable = nullptr;
static TessFnSetImage f_TessSetImage = nullptr;
static TessFnRecognize f_TessRecognize = nullptr;
static TessFnGetIterator f_TessGetIterator = nullptr;
static TessFnIterText f_TessIterText = nullptr;
static TessFnIterConf f_TessIterConf = nullptr;
static TessFnIterBox f_TessIterBox = nullptr;
static TessFnIterNext f_TessIterNext = nullptr;
static TessFnIterDelete f_TessIterDelete = nullptr;
static TessFnDeleteText f_TessDeleteText = nullptr;
static TessFnClear f_TessClear = nullptr;
static TessFnGetText f_TessGetText = nullptr;

static std::string TessUtf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n <= 0 ? 0 : n, 0);
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring TessWide(const char* u) {
    if (!u || !*u) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, u, -1, nullptr, 0);
    std::wstring w(n <= 0 ? 0 : n - 1, 0);
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, u, -1, w.data(), n);
    return w;
}

// One embedded RCDATA blob (tess_embed.rc: the CI job writes the three lines
// when the files are in the build tree; local builds keep the stub, this
// answers null, and the OS recognizer stays the engine).
static bool TessResource(int id, const void** data, DWORD* len) {
    HRSRC hs = FindResourceW(nullptr, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    HGLOBAL hg = hs ? LoadResource(nullptr, hs) : nullptr;
    const void* d = hg ? LockResource(hg) : nullptr;
    DWORD l = hs ? SizeofResource(nullptr, hs) : 0;
    if (!d || !l) return false;
    *data = d; *len = l;
    return true;
}

// The pdfium extraction road (pdf_fpu.inl's FpuEmbedded, generalized): the
// file is reused while it matches the embedded bytes (FpuEndsMatch's size +
// ends checksum), rewritten when a newer build ships different bytes, and
// written through a .tmp + MoveFileEx REPLACE so a crash mid-extract never
// leaves a half dll that "matches" by size.
static std::wstring TessExtract(const void* data, DWORD len, const std::wstring& dir,
                                const wchar_t* name, bool onlyIfMissing = false) {
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring path = dir + L"\\" + name;
    // KillerPDF's split: language data is extracted only-if-missing (a pack
    // the user upgraded must never be clobbered by the next build's bundled
    // copy), native libs are checksum-checked so a same-length replacement
    // cannot be trusted.
    if (onlyIfMissing && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return path;
    if (FpuEndsMatch(data, len, path)) return path;
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return path;      // locked or unwritable: an
                                                     // older copy beats none
    DWORD wrote = 0, off = 0;
    const BYTE* p = (const BYTE*)data;
    while (off < len && WriteFile(h, p + off, min(len - off, (DWORD)0x100000), &wrote, nullptr) && wrote)
        off += wrote;
    CloseHandle(h);
    if (off != len) { DeleteFileW(tmp.c_str()); return path; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        DeleteFileW(tmp.c_str());                    // a loaded dll the replace could
                                                     // not take: the old one still works
    return path;
}

// The loader, KillerPDF's OcrNativeBootstrap order: leptonica first (its
// junior tesseract50.dll depends on it), both with LOAD_WITH_ALTERED_SEARCH_PATH
// so each dll's own directory answers its dependencies.
static bool TessLoad() {
    if (g_tessLoadTried) return g_tessMod != nullptr;
    g_tessLoadTried = true;
    wchar_t exe[MAX_PATH + 8] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wchar_t* sl = wcsrchr(exe, L'\\');
    if (sl) *(sl + 1) = 0; else exe[0] = 0;
    const void* d = nullptr; DWORD l = 0;
    // a pair the user dropped beside the exe wins, like a loose pdfium.dll
    std::wstring sideDir = std::wstring(exe) + L"ocr\\";
    if (GetFileAttributesW((sideDir + L"tesseract50.dll").c_str()) != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW((sideDir + L"leptonica-1.82.0.dll").c_str()) != INVALID_FILE_ATTRIBUTES) {
        g_tessLept = LoadLibraryExW((sideDir + L"leptonica-1.82.0.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        g_tessMod = LoadLibraryExW((sideDir + L"tesseract50.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    if (!g_tessMod) {                                // else the copies the build carried
        if (g_tessLept) FreeLibrary(g_tessLept);     // a side pair the loader could
        g_tessLept = nullptr;                        // not finish: back to square one
        wchar_t root[MAX_PATH];
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH)) return false;
        CreateDirectoryW((std::wstring(root) + L"\\Docsy").c_str(), nullptr);   // OCR can
                                             // run before pdfium's own first extract has
                                             // made the home; the chain must not lean on it
        std::wstring ocrDir = std::wstring(root) + L"\\Docsy\\ocr";
        if (TessResource(503, &d, &l)) {
            std::wstring p = TessExtract(d, l, ocrDir, L"leptonica-1.82.0.dll");
            g_tessLept = LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
        if (TessResource(502, &d, &l)) {
            std::wstring p = TessExtract(d, l, ocrDir, L"tesseract50.dll");
            g_tessMod = LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
    }
    if (!g_tessMod) return false;
    struct TBind { const char* name; void** out; } binds[] = {
        { "TessBaseAPICreate", (void**)&f_TessCreate },
        { "TessBaseAPIDelete", (void**)&f_TessDelete },
        { "TessBaseAPIInit3", (void**)&f_TessInit3 },
        { "TessBaseAPISetVariable", (void**)&f_TessSetVariable },
        { "TessBaseAPISetImage", (void**)&f_TessSetImage },
        { "TessBaseAPIRecognize", (void**)&f_TessRecognize },
        { "TessBaseAPIGetIterator", (void**)&f_TessGetIterator },
        { "TessResultIteratorGetUTF8Text", (void**)&f_TessIterText },
        { "TessResultIteratorConfidence", (void**)&f_TessIterConf },
        { "TessPageIteratorBoundingBox", (void**)&f_TessIterBox },
        { "TessResultIteratorNext", (void**)&f_TessIterNext },
        { "TessResultIteratorDelete", (void**)&f_TessIterDelete },
        { "TessDeleteText", (void**)&f_TessDeleteText },
        { "TessBaseAPIClear", (void**)&f_TessClear },
        { "TessBaseAPIGetUTF8Text", (void**)&f_TessGetText },
    };
    for (auto& b : binds)
        if (!(*b.out = (void*)GetProcAddress(g_tessMod, b.name))) return false;
    return true;
}

// Every .traineddata a folder carries, stems only.
static void TessLangsOf(const std::wstring& dir, std::vector<std::wstring>& out) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*.traineddata").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            std::wstring f = fd.cFileName;
            size_t dot = f.rfind(L'.');
            if (dot != std::wstring::npos && dot > 0) out.push_back(f.substr(0, dot));
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

// The engine's one-time init: extract + load, pick the language set (eng
// first, cap 4 - every extra pack slows the init and the read), init with
// the join, then with eng alone, then with the first pack, and set
// KillerPDF's Sauvola threshold. One failed attempt stands down for the
// session - a retry would just re-pay the same failure every page.
static bool TessReadyLocked() {
    if (g_tessApi) return true;
    if (g_tessInitTried) return false;
    g_tessInitTried = true;
    if (!TessLoad()) return false;
    wchar_t root[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH)) return false;
    CreateDirectoryW((std::wstring(root) + L"\\Docsy").c_str(), nullptr);
    std::wstring dataDir = std::wstring(root) + L"\\Docsy\\tessdata";
    const void* d = nullptr; DWORD l = 0;
    if (TessResource(504, &d, &l))
        TessExtract(d, l, dataDir, L"eng.traineddata", /*onlyIfMissing=*/true);
    std::vector<std::wstring> packs;
    TessLangsOf(dataDir, packs);
    wchar_t exe[MAX_PATH + 8] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wchar_t* sl = wcsrchr(exe, L'\\');
    if (sl) *(sl + 1) = 0;
    TessLangsOf(std::wstring(exe) + L"tessdata", packs);   // a portable folder's
                                                           // packs ride with the exe
    std::sort(packs.begin(), packs.end());
    std::vector<std::wstring> order;
    for (auto& p : packs) if (p == L"eng") { order.push_back(p); break; }
    for (auto& p : packs) if (p != L"eng" && order.size() < 4) order.push_back(p);
    if (order.empty()) return false;
    g_tessLangs = order[0];
    for (size_t k = 1; k < order.size(); k++) g_tessLangs += L"+" + order[k];
    std::string d8 = TessUtf8(dataDir);
    auto tryInit = [&](const std::wstring& langs) {
        if (g_tessApi) { f_TessDelete(g_tessApi); g_tessApi = nullptr; }
        g_tessApi = f_TessCreate();
        return g_tessApi && f_TessInit3(g_tessApi, d8.c_str(), TessUtf8(langs).c_str()) == 0;
    };
    if (!tryInit(g_tessLangs) && !tryInit(L"eng") && !tryInit(order[0])) {
        if (g_tessApi) { f_TessDelete(g_tessApi); g_tessApi = nullptr; }
        return false;
    }
    // KillerPDF's TesseractOcrFallback: Tesseract's default is one Otsu
    // threshold for the whole page; a gray scanned sheet on a white page
    // splits at the paper's edge and every word on the sheet is lost.
    // Sauvola thresholds each neighborhood against its own background.
    f_TessSetVariable(g_tessApi, "thresholding_method", "2");
    return true;
}

// The public ask. True when the bundled engine is live.
static bool OcrTessReady() {
    std::lock_guard<std::mutex> lk(g_ocrTessM);
    return TessReadyLocked();
}

// Which engine answered (the --ocrtest report's first line).
static std::wstring OcrTessEngineName() {
    std::lock_guard<std::mutex> lk(g_ocrTessM);
    return g_tessApi ? (std::wstring(L"tesseract ") + g_tessLangs) : std::wstring();
}

// One grayscale page through Tesseract: word boxes in image pixels scaled by
// (kx, ky) into page DIPs, one TxtCell per word, reading order as the
// iterator yields it (TtLines re-groups into visual lines below). The diag,
// when asked, records what the engine actually saw and said - the --ocrtest
// report reads it, so a zero-word read on a real machine says WHY.
struct OcrDiag {
    int rc = -99;                // TessBaseAPIRecognize's verdict
    int words = -1;              // what the iterator yielded
    int textLen = -1;            // the whole-page UTF8 text's length
    std::string head;            // its first 240 bytes
};
static bool OcrTessRecognizeGray(const unsigned char* gray, int w, int h,
                                 float kx, float ky, std::vector<TxtCell>& cells,
                                 OcrDiag* diag = nullptr) {
    if (!gray || w <= 0 || h <= 0) return false;
    std::lock_guard<std::mutex> lk(g_ocrTessM);
    if (!TessReadyLocked()) return false;
    f_TessSetImage(g_tessApi, gray, w, h, 1, w);
    int rc = f_TessRecognize(g_tessApi, nullptr);
    if (diag) diag->rc = rc;
    if (rc != 0) { f_TessClear(g_tessApi); return false; }
    bool got = false;
    if (void* it = f_TessGetIterator(g_tessApi)) {
        do {                                     // apiexample.c's own loop shape:
            char* t = f_TessIterText(it, OCR_TESS_RIL_WORD);   // GetIterator lands ON
            if (t && *t) {                       // the first word; Next() after
                std::wstring ws = TessWide(t);
                bool blank = true;
                for (wchar_t c : ws)
                    if (c != L' ' && c != L'\t' && c != L'\n' && c != L'\r' && c != L'\f') { blank = false; break; }
                int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
                if (!blank && f_TessIterBox(it, OCR_TESS_RIL_WORD, &x1, &y1, &x2, &y2) &&
                    x2 > x1 && y2 > y1) {
                    TxtCell c;
                    c.text = std::move(ws);
                    c.l = x1 * kx; c.t = y1 * ky;
                    c.r = x2 * kx; c.b = y2 * ky;
                    c.word = (int)cells.size();  // one OCR box = one word, GroupWords' role
                    cells.push_back(std::move(c));
                    got = true;
                }
            }
            if (t) f_TessDeleteText(t);
        } while (f_TessIterNext(it, OCR_TESS_RIL_WORD));
        f_TessIterDelete(it);
    }
    if (diag) {
        diag->words = (int)cells.size();
        if (char* all = f_TessGetText(g_tessApi)) {
            diag->textLen = (int)strlen(all);
            diag->head = all;
            if (diag->head.size() > 240) diag->head.resize(240);
            f_TessDeleteText(all);
        }
    }
    f_TessClear(g_tessApi);
    return got;
}

// The OCR raster's own road: a rendered SoftwareBitmap (Bgra8 - both the
// PDFium flight's BMP decode and the engine fallback land there) -> gray ->
// Tesseract. The buffer is read through IMemoryBufferByteAccess, the stride
// from the plane description, and nothing but the gray copy outlives the
// lock. The interface is declared here, not borrowed: its C++/WinRT
// projection does not exist in every SDK and its MIDL header hides in
// different folders across them - but the face is frozen ABI (one method,
// a fixed IID out of windows.foundation.idl), and declaring it locally
// binds the same way GetProcAddress binds everything else in this app.
// (The harness neutralizes the attribute: __declspec is MSVC's.)
#ifndef OCR_TESS_HARNESS
#define OCR_TESS_UUID(x) __declspec(uuid(x))
#else
#define OCR_TESS_UUID(x)
#endif
namespace ocr_abi {
struct OCR_TESS_UUID("4B1D78F1-47CB-4C1C-870C-AB18D75C4AE6")   // IMemoryBufferByteAccess
IMemoryBufferByteAccess : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetBytePointer(BYTE** value, UINT32* capacity) = 0;
};
}
static bool OcrSoftRecognize(const winrt::Windows::Graphics::Imaging::SoftwareBitmap& soft,
                             float kx, float ky, std::vector<TxtCell>& cells,
                             OcrDiag* diag = nullptr, int* minG = nullptr, int* maxG = nullptr,
                             long long* sumG = nullptr, int* gw = nullptr, int* gh = nullptr) {
    try {
        namespace wg = winrt::Windows::Graphics::Imaging;
        wg::SoftwareBitmap bmp = (soft.BitmapPixelFormat() == wg::BitmapPixelFormat::Bgra8)
            ? soft : wg::SoftwareBitmap::Convert(soft, wg::BitmapPixelFormat::Bgra8);
        wg::BitmapBuffer buf = bmp.LockBuffer(wg::BitmapBufferAccessMode::Read);
        auto ref = buf.CreateReference();
        auto acc = ref.as<ocr_abi::IMemoryBufferByteAccess>();
        BYTE* px = nullptr; UINT32 cap = 0;
        winrt::check_hresult(acc->GetBytePointer(&px, &cap));
        int stride = buf.GetPlaneDescription(0).Stride;
        int w = bmp.PixelWidth(), h = bmp.PixelHeight();
        if (gw) *gw = w;
        if (gh) *gh = h;
        if (!px || w <= 0 || h <= 0) return false;
        std::vector<unsigned char> gray;
        OcrTessGrayFromBgra(px, stride, w, h, gray, minG, maxG, sumG);
        return OcrTessRecognizeGray(gray.data(), w, h, kx, ky, cells, diag);
    } catch (...) { return false; }
}
#endif // _WIN32

#endif // DOCSY_OCR_TESS_INL
