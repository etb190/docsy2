// tess_check.cpp - a Linux behavior test for src/ocr_tess.inl (the bundled
// Tesseract engine, KillerPDF's own recognizer). The Win32/winrt surface and
// the Tesseract C API stand in as faithful stubs: real POSIX file I/O behind
// CreateFileW/MoveFileExW so the extraction road actually writes files, a
// fake recognizer that honors apiexample.c's iterator semantics and records
// everything the engine was asked, and a fake SoftwareBitmap serving planted
// BGRA pixels. Asserts: the dlls and the model extract to the right folders
// (a user's own eng pack is never clobbered), the engine inits against the
// tessdata folder with the '+'-joined language list (eng first, exe-dir packs
// ride along), KillerPDF's Sauvola threshold is set, the raster arrives as
// packed gray (bpp 1, stride honored, KillerPDF's GrayCrop luma), and the
// word harvest yields scaled cells in reading order with blank words gone.
//   g++ -std=c++20 -D_WIN32 -DOCR_TESS_HARNESS -Wno-deprecated-declarations
//       -Wno-changes-meaning -o tess_check scripts/tess_check.cpp && ./tess_check
#include <sys/stat.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <map>
#include <vector>
#include <array>
#include <codecvt>
#include <locale>
#include <algorithm>
using std::min;
using std::max;

static int g_failed = 0, g_total = 0;
static void Expect(bool ok, const char* what) {
    g_total++;
    if (!ok) { g_failed++; printf("  FAIL: %s\n", what); }
    else printf("  ok: %s\n", what);
}

// ================= Win32 surface, functional =================
typedef unsigned long DWORD;
typedef int BOOL;
typedef void* HANDLE;
typedef void* HMODULE;
typedef void* HGLOBAL;
typedef void* HRSRC;
typedef unsigned char BYTE;
typedef unsigned int UINT32;
typedef long HRESULT;
#define STDMETHODCALLTYPE
struct IUnknown {};   // the real face is on MSVC; the harness needs only the name
typedef const wchar_t* LPCWSTR;
#define MAX_PATH 260
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define FILE_ATTRIBUTE_NORMAL 0x80u
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define GENERIC_WRITE 0x40000000u
#define CREATE_ALWAYS 2u
#define MOVEFILE_REPLACE_EXISTING 1u
#define MOVEFILE_WRITE_THROUGH 2u
#define LOAD_WITH_ALTERED_SEARCH_PATH 8u
#define CP_UTF8 65001u
#define RT_RCDATA ((const wchar_t*)2)
#define MAKEINTRESOURCEW(i) ((const wchar_t*)(uintptr_t)(i))

struct WIN32_FIND_DATAW { DWORD dwFileAttributes; wchar_t cFileName[MAX_PATH]; };
struct DirHold { DIR* d; };

static const wchar_t* g_fakeExe = L"/tmp/tess-harness-fake\\docsy.exe";
static const char* g_fakeHome = "/tmp/tess-harness-home";

static std::map<int, std::pair<const void*, DWORD>>& Resources() {
    static std::map<int, std::pair<const void*, DWORD>> r;
    return r;
}
static std::wstring Wide(const char* u) {
    std::wstring_convert<std::codecvt_utf8<wchar_t>> c;
    return c.from_bytes(u ? u : "");
}
static std::string Utf8(const std::wstring& w) {
    std::wstring_convert<std::codecvt_utf8<wchar_t>> c;
    return c.to_bytes(w);
}
static std::string Narrow(const wchar_t* w) {
    std::string s = Utf8(std::wstring(w ? w : L""));
    std::replace(s.begin(), s.end(), '\\', '/');   // the app joins with '\'; POSIX
                                                  // wants '/' - same road, real file ops
    return s;
}

inline DWORD GetModuleFileNameW(void*, wchar_t* out, DWORD n) {
    wcsncpy(out, g_fakeExe, n);
    return (DWORD)wcslen(out);
}
inline DWORD GetEnvironmentVariableW(const wchar_t* name, wchar_t* buf, DWORD n) {
    if (wcscmp(name, L"LOCALAPPDATA")) return 0;
    std::wstring v = Wide(g_fakeHome);
    wcsncpy(buf, v.c_str(), n);
    return (DWORD)v.size();
}
inline BOOL CreateDirectoryW(const wchar_t* p, void*) {
    return mkdir(Narrow(p).c_str(), 0755) == 0 || errno == EEXIST;
}
inline DWORD GetFileAttributesW(const wchar_t* p) {
    struct stat st;
    if (stat(Narrow(p).c_str(), &st)) return INVALID_FILE_ATTRIBUTES;
    return S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0x80u;
}
inline HANDLE CreateFileW(const wchar_t* p, DWORD, DWORD, void*, DWORD, DWORD, void*) {
    int fd = open(Narrow(p).c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    return fd >= 0 ? (HANDLE)(intptr_t)fd : (HANDLE)-1;
}
inline BOOL WriteFile(HANDLE h, const void* buf, DWORD n, DWORD* wrote, void*) {
    ssize_t k = write((intptr_t)h, buf, n);
    if (k < 0) return 0;
    *wrote = (DWORD)k;
    return 1;
}
inline BOOL CloseHandle(HANDLE h) { return close((intptr_t)h) == 0; }
inline BOOL MoveFileExW(const wchar_t* from, const wchar_t* to, DWORD) {
    return rename(Narrow(from).c_str(), Narrow(to).c_str()) == 0;
}
inline BOOL DeleteFileW(const wchar_t* p) { return unlink(Narrow(p).c_str()) == 0; }
inline HMODULE LoadLibraryExW(const wchar_t*, void*, DWORD) { return (HMODULE)0x1; }
inline BOOL FreeLibrary(HMODULE) { return 1; }

inline HRSRC FindResourceW(void*, const wchar_t* id, const wchar_t*) {
    int k = (int)(uintptr_t)id;
    return Resources().count(k) ? (HRSRC)(intptr_t)k : nullptr;
}
inline HGLOBAL LoadResource(void*, HRSRC h) { return h; }
inline const void* LockResource(HGLOBAL h) { return Resources()[(int)(uintptr_t)h].first; }
inline DWORD SizeofResource(void*, HRSRC h) { return h ? Resources()[(int)(uintptr_t)h].second : 0; }

inline HANDLE FindFirstFileW(const wchar_t* pattern, WIN32_FIND_DATAW* fd) {
    std::string pat = Narrow(pattern);
    size_t slash = pat.rfind('/');
    std::string dir = slash == std::string::npos ? "." : pat.substr(0, slash);
    std::string leaf = slash == std::string::npos ? pat : pat.substr(slash + 1);
    size_t star = leaf.find('*');
    std::string suffix = star == std::string::npos ? "" : leaf.substr(star + 1);
    DIR* d = opendir(dir.c_str());
    if (!d) return (HANDLE)-1;
    struct dirent* e;
    while ((e = readdir(d))) {
        std::string n = e->d_name;
        if (n.size() > suffix.size() && n.substr(n.size() - suffix.size()) == suffix) {
            wcscpy(fd->cFileName, Wide(n.c_str()).c_str());
            fd->dwFileAttributes = 0x80u;
            return (HANDLE)new DirHold{d};
        }
    }
    closedir(d);
    return (HANDLE)-1;
}
inline BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW* fd) {
    DIR* d = ((DirHold*)h)->d;
    struct dirent* e;
    while ((e = readdir(d))) {
        std::string n = e->d_name;
        if (n.size() > 13 && n.substr(n.size() - 13) == ".traineddata") {
            wcscpy(fd->cFileName, Wide(n.c_str()).c_str());
            fd->dwFileAttributes = 0x80u;
            return 1;
        }
    }
    return 0;
}
inline BOOL FindClose(HANDLE h) { closedir(((DirHold*)h)->d); delete (DirHold*)h; return 1; }

// real conversions: the language strings ride these into the engine
inline int WideCharToMultiByte(unsigned, int, const wchar_t* w, int n, char* out, int cap, void*, void*) {
    std::string s = (n < 0) ? Utf8(std::wstring(w ? w : L"")) : Utf8(std::wstring(w, n));
    if (n < 0) s += '\0';
    if (!out) return (int)s.size();
    if ((int)s.size() > cap) return 0;
    memcpy(out, s.data(), s.size());
    return (int)s.size();
}
inline int MultiByteToWideChar(unsigned, int, const char* u, int n, wchar_t* out, int cap) {
    std::wstring s = (n < 0) ? Wide(u ? u : "") : Wide(std::string(u, (size_t)max(0, n)).c_str());
    if (!out) return (int)s.size() + 1;
    if ((int)s.size() > cap) return 0;
    memcpy(out, s.data(), s.size() * sizeof(wchar_t));
    return (int)s.size();
}

// pdf_fpu.inl owns the real one; the harness forces the extract road
static bool FpuEndsMatch(const void*, DWORD, const std::wstring&) { return false; }

// ================= winrt surface, fake =================
namespace winrt {
inline void check_hresult(long hr) { if (hr != 0) { printf("  hresult: %ld\n", hr); abort(); } }
namespace Windows {
namespace Graphics { namespace Imaging {
enum class BitmapPixelFormat { Bgra8, Gray8 };
enum class BitmapBufferAccessMode { Read };
struct BitmapPlaneDescription { int StartOffset = 0, Stride = 0, Width = 0, Height = 0; };
struct BitmapBuffer {
    BitmapPlaneDescription plane;
    unsigned char* px = nullptr;
    unsigned int cap = 0;
    BitmapPlaneDescription GetPlaneDescription(int) { return plane; }
    struct ConcreteAccess {   // one virtual, the same vtable shape the source's
                              // ocr_abi::IMemoryBufferByteAccess wears in the harness
        unsigned char* px; unsigned int cap;
        ConcreteAccess(unsigned char* p, unsigned int c) : px(p), cap(c) {}
        virtual long GetBytePointer(unsigned char** v, unsigned int* c) { *v = px; *c = cap; return 0; }
    };
    struct Ref {
        unsigned char* px; unsigned int cap;
        alignas(8) unsigned char sto[64];
        template <class T> struct Acc { Ref* r; T* operator->() { return reinterpret_cast<T*>(r->sto); } };
        template <class T> Acc<T> as() { static_assert(sizeof(T) <= sizeof(sto)); new (sto) ConcreteAccess{px, cap}; return Acc<T>{this}; }
    };
    Ref CreateReference() { return Ref{px, cap}; }
};
struct SoftwareBitmap {
    BitmapPixelFormat fmt = BitmapPixelFormat::Bgra8;
    int w = 0, h = 0, stride = 0;
    unsigned char* data = nullptr;
    int PixelWidth() const { return w; }
    int PixelHeight() const { return h; }
    BitmapBuffer LockBuffer(BitmapBufferAccessMode) {
        return BitmapBuffer{{0, stride, w, h}, data, (unsigned int)(stride * h)};
    }
    static SoftwareBitmap Convert(const SoftwareBitmap& s, BitmapPixelFormat f) {
        SoftwareBitmap r = s;
        r.fmt = f;
        return r;
    }
    ::winrt::Windows::Graphics::Imaging::BitmapPixelFormat BitmapPixelFormat() const { return fmt; }
};
}}}
} // namespace winrt

// the source declares ocr_abi::IMemoryBufferByteAccess itself; the fake
// SoftwareBitmap hands the pointer to whatever face as<T>() asks for

// ================= the Tesseract C API, fake =================
struct FakeApi {
    std::string datapath, lang;
    std::map<std::string, std::string> vars;
    int imgW = 0, imgH = 0, bpp = 0, bpl = 0;
    const unsigned char* img = nullptr;
};
static FakeApi* g_api = nullptr;
static std::vector<std::wstring> g_words = {L"Tiny", L"PDF", L" ", L"reader", L""};
static std::vector<std::array<int, 4>> g_boxes = {{10, 20, 50, 40}, {60, 20, 90, 40}, {100, 20, 130, 40},
                                                  {10, 60, 70, 90},  {80, 60, 100, 90}};
struct FakeIter { int idx = 0; };

extern "C" {
static void* TessBaseAPICreate() { g_api = new FakeApi(); return g_api; }
static void TessBaseAPIDelete(void* h) { delete (FakeApi*)h; }
static int TessBaseAPIInit3(void* h, const char* dp, const char* lang) {
    auto* a = (FakeApi*)h;
    a->datapath = dp ? dp : "";
    a->lang = lang ? lang : "";
    return 0;
}
static int TessBaseAPISetVariable(void* h, const char* k, const char* v) { ((FakeApi*)h)->vars[k] = v; return 1; }
static std::vector<unsigned char> g_graySeen;   // a copy: Clear nulls the pointer
                                                // before main's asserts read it
static void TessBaseAPISetImage(void* h, const unsigned char* img, int w, int hh, int bpp, int bpl) {
    auto* a = (FakeApi*)h;
    a->img = img; a->imgW = w; a->imgH = hh; a->bpp = bpp; a->bpl = bpl;
    if (img && w > 0) g_graySeen.assign(img, img + (size_t)bpl * hh);
    else g_graySeen.clear();
}
static int TessBaseAPIRecognize(void*, void*) { return 0; }
static void* TessBaseAPIGetIterator(void*) { return new FakeIter{0}; }
static char* TessResultIteratorGetUTF8Text(void* it, int) {
    int i = ((FakeIter*)it)->idx;
    if (i < 0 || i >= (int)g_words.size()) return nullptr;
    std::string u = Utf8(g_words[i]);
    char* s = (char*)malloc(u.size() + 1);
    memcpy(s, u.c_str(), u.size() + 1);
    return s;
}
static float TessResultIteratorConfidence(void*, int) { return 80.0f; }
static int TessPageIteratorBoundingBox(void* it, int, int* x1, int* y1, int* x2, int* y2) {
    int i = ((FakeIter*)it)->idx;
    if (i < 0 || i >= (int)g_boxes.size()) return 0;
    *x1 = g_boxes[i][0]; *y1 = g_boxes[i][1]; *x2 = g_boxes[i][2]; *y2 = g_boxes[i][3];
    return 1;
}
static int TessResultIteratorNext(void* it, int) { return ++((FakeIter*)it)->idx < (int)g_words.size(); }
static void TessResultIteratorDelete(void* it) { delete (FakeIter*)it; }
static void TessDeleteText(char* s) { free(s); }
static void TessBaseAPIClear(void* h) { auto* a = (FakeApi*)h; a->img = nullptr; }
static char* TessBaseAPIGetUTF8Text(void* h) {
    (void)h;
    std::string all;
    for (auto& w : g_words) { all += Utf8(w); all += " "; }
    char* s = (char*)malloc(all.size() + 1);
    memcpy(s, all.c_str(), all.size() + 1);
    return s;
}
} // extern "C"

inline void* GetProcAddress(HMODULE, const char* name) {
    std::string n = name;
    if (n == "TessBaseAPICreate") return (void*)TessBaseAPICreate;
    if (n == "TessBaseAPIDelete") return (void*)TessBaseAPIDelete;
    if (n == "TessBaseAPIInit3") return (void*)TessBaseAPIInit3;
    if (n == "TessBaseAPISetVariable") return (void*)TessBaseAPISetVariable;
    if (n == "TessBaseAPISetImage") return (void*)TessBaseAPISetImage;
    if (n == "TessBaseAPIRecognize") return (void*)TessBaseAPIRecognize;
    if (n == "TessBaseAPIGetIterator") return (void*)TessBaseAPIGetIterator;
    if (n == "TessResultIteratorGetUTF8Text") return (void*)TessResultIteratorGetUTF8Text;
    if (n == "TessResultIteratorConfidence") return (void*)TessResultIteratorConfidence;
    if (n == "TessPageIteratorBoundingBox") return (void*)TessPageIteratorBoundingBox;
    if (n == "TessResultIteratorNext") return (void*)TessResultIteratorNext;
    if (n == "TessResultIteratorDelete") return (void*)TessResultIteratorDelete;
    if (n == "TessDeleteText") return (void*)TessDeleteText;
    if (n == "TessBaseAPIClear") return (void*)TessBaseAPIClear;
    if (n == "TessBaseAPIGetUTF8Text") return (void*)TessBaseAPIGetUTF8Text;
    return nullptr;
}

// ================= the file under test =================
#include "../src/txt_types.h"   // the app gets it through common.h; the real
                                 // header compiles everywhere (no Windows here)
#include "../src/ocr_tess.inl"

// ================= the test =================
static std::vector<char> Blob(int seed, int n) {
    std::vector<char> b(n);
    for (int k = 0; k < n; k++) b[k] = (char)(seed + k * 31);
    return b;
}
static long long FileSize(const char* p) {
    struct stat st;
    return stat(p, &st) ? -1 : (long long)st.st_size;
}
static std::string FileHead(const char* p, int n) {
    FILE* f = fopen(p, "rb");
    if (!f) return "";
    std::string s(n, 0);
    size_t got = fread(s.data(), 1, n, f);
    fclose(f);
    return s.substr(0, got);
}

int main() {
    system("rm -rf /tmp/tess-harness-home /tmp/tess-harness-fake");
    auto& res = Resources();
    static std::vector<char> t50 = Blob(7, 12345), lept = Blob(11, 4321), eng = Blob(13, 9876);
    res[502] = {t50.data(), (DWORD)t50.size()};
    res[503] = {lept.data(), (DWORD)lept.size()};
    res[504] = {eng.data(), (DWORD)eng.size()};
    // a user's own (better) English pack: the bundled copy must never clobber it
    std::string home = g_fakeHome;
    mkdir(home.c_str(), 0755);
    mkdir((home + "/Docsy").c_str(), 0755);
    mkdir((home + "/Docsy/tessdata").c_str(), 0755);
    const char* userPack = "USER PACK USER PACK USER PACK";
    FILE* f = fopen((home + "/Docsy/tessdata/eng.traineddata").c_str(), "wb");
    fwrite(userPack, 1, 30, f);
    fclose(f);
    // an exe-dir pack (a portable folder's own language) joins the list
    mkdir("/tmp/tess-harness-fake", 0755);
    mkdir("/tmp/tess-harness-fake/tessdata", 0755);
    f = fopen("/tmp/tess-harness-fake/tessdata/ara.traineddata", "wb");
    fwrite("ARA", 1, 3, f);
    fclose(f);

    printf("loader + init\n"); fflush(stdout);
    Expect(OcrTessReady(), "the engine goes ready against the stubbed dll road");
    Expect(g_api && g_api->datapath == home + "\\Docsy\\tessdata", "init datapath is the stable tessdata folder");
    Expect(g_api && g_api->lang == "eng+ara", "langs joined '+', eng first, exe-dir pack along");
    Expect(g_api && g_api->vars["thresholding_method"] == "2", "KillerPDF's Sauvola threshold is set");
    Expect(FileSize((home + "/Docsy/ocr/tesseract50.dll").c_str()) == 12345, "tesseract50.dll extracted");
    Expect(FileSize((home + "/Docsy/ocr/leptonica-1.82.0.dll").c_str()) == 4321, "leptonica-1.82.0.dll extracted");
    Expect(FileHead((home + "/Docsy/tessdata/eng.traineddata").c_str(), 9) == "USER PACK",
           "the user's own eng pack was not clobbered");

    printf("gray conversion + recognition\n"); fflush(stdout);
    // a 12x6 BGRA raster, stride padded to 56: white paper, one dark pixel
    const int W = 12, H = 6, STR = 56;
    std::vector<unsigned char> px((size_t)STR * H, 0);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            unsigned char* p = px.data() + (size_t)y * STR + (size_t)x * 4;
            p[0] = 255; p[1] = 255; p[2] = 255; p[3] = 255;
        }
    {   // BGRA (10,20,30,255) at (3,1): KillerPDF's luma -> (1140+11740+8970+500)/1000 = 22
        unsigned char* p = px.data() + STR + 3 * 4;
        p[0] = 10; p[1] = 20; p[2] = 30; p[3] = 255;
    }
    winrt::Windows::Graphics::Imaging::SoftwareBitmap soft;
    soft.w = W; soft.h = H; soft.stride = STR; soft.data = px.data();

    std::vector<TxtCell> cells;
    bool ok = OcrSoftRecognize(soft, 0.5f, 2.0f, cells);
    Expect(ok, "recognition answered through the SoftwareBitmap road");
    Expect(g_api && g_api->bpp == 1 && g_api->bpl == W, "the raster arrived packed gray (bpp 1, stride = width)");
    Expect(g_graySeen.size() == (size_t)W * H && g_graySeen[W + 3] == 22, "the luma conversion (KillerPDF's GrayCrop) is right");
    Expect(g_graySeen.size() == (size_t)W * H && g_graySeen[0] == 255, "white paper stays white");
    Expect((int)cells.size() == 3, "3 word cells (blank and empty words filtered)");
    if (cells.size() == 3) {
        if (cells[0].text != L"Tiny" || cells[1].text != L"PDF" || cells[2].text != L"reader")
            printf("    texts: [%ls] [%ls] [%ls]\n", cells[0].text.c_str(),
                   cells[1].text.c_str(), cells[2].text.c_str());
        Expect(cells[0].text == L"Tiny" && cells[1].text == L"PDF" && cells[2].text == L"reader",
               "words in reading order, texts intact");
        Expect(cells[0].word == 0 && cells[1].word == 1 && cells[2].word == 2, "word ordinals renumbered");
        bool box0 = cells[0].l == 5.0f && cells[0].t == 40.0f && cells[0].r == 25.0f && cells[0].b == 80.0f;
        bool box2 = cells[2].l == 5.0f && cells[2].t == 120.0f && cells[2].r == 35.0f && cells[2].b == 180.0f;
        Expect(box0 && box2, "boxes scaled by (kx, ky) into page DIPs");
    }
    Expect(g_api && g_api->img == nullptr, "TessBaseAPIClear released the raster copy");

    printf("the diag report\n");
    std::vector<TxtCell> cells2;
    OcrDiag diag;
    bool ok2 = OcrSoftRecognize(soft, 1.0f, 1.0f, cells2, &diag);
    Expect(ok2 && diag.rc == 0 && diag.words == 3, "diag records the recognize verdict and the word count");
    Expect(diag.textLen > 0 && diag.head.find("Tiny") != std::string::npos,
           "diag carries the whole-page text head");

    printf("%d/%d checks passed\n", g_total - g_failed, g_total);
    return g_failed ? 1 : 0;
}
