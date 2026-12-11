// ============================================================
//  Bookmarks. The bar rides INSIDE the browser's strip window -
//  WEBSTRIPH() grows by its band, so the tab row and the card flow
//  below it with no layout road of their own. One flat list, one
//  level of folders: a folder is a name items wear, a folder's own
//  seat on the bar exists while any item wears the name or while a
//  seat line survives in the file. Saved through the star in the
//  omnibox capsule - an unsaved page opens the small dark bubble
//  (name, folder choice, Done), a saved page is removed by the
//  same click. Favicons are the site's own /favicon.ico, fetched
//  once in the background (the store download's own WinHTTP road)
//  and cached in Docsy\Favicons\<hash>; a site without one wears
//  the letter tile, asked about once and never again. The whole
//  state is %LOCALAPPDATA%\Docsy\bookmarks.txt: one UTF-8 line per
//  row, written to a temp file and renamed over, so a kill mid-
//  write never takes the list's tail with it.
// ============================================================

static void WebGo(const std::wstring& what);
static void WebNewTab(std::wstring url, bool makeCurrent);
static WebTab* WebCur();
static void WebRound(Gdiplus::GraphicsPath& p, float l, float t, float r, float b, float rr);
static HFONT WebGlyphFont(int px);
static void HistAdd(const std::wstring& url, const std::wstring& title);
static void HistUpdateTitle(const std::wstring& url, const std::wstring& title);
static void HistNotifyRepaint();
static void BmBubbleOpen(unsigned long long id);   // the save bubble, at the foot of this file

struct Bm {
    unsigned long long id = 0;
    std::wstring url, title, folder;      // folder empty = the item sits on the bar itself;
                                          // url empty = the folder's own seat line
    Gdiplus::Bitmap* ico = nullptr;       // the site's favicon, decoded once - WxLoadIcon's road
    bool icoTried = false;                // the fetch road has run for this item, whatever it answered
};
static std::vector<Bm> g_bm;
static unsigned long long g_bmIds = 1;
static bool g_bmLoaded = false;
static int g_bmHot = -1, g_bmPress = -1;           // the bar row's hover and press, like g_wxHot
static std::vector<std::wstring> g_wxFavBusy;      // hosts a fetch thread is out for right now

// the save bubble's state - defined here so BmRepaint can see it, filled
// and driven by the roads at the foot of this file
static struct BmPopState {
    HWND h = nullptr;
    HWND edit = nullptr;               // the name field
    HWND fedit = nullptr;              // the new-folder field, only while naming a folder
    bool newFolder = false;
    unsigned long long target = 0;     // the item being edited; 0 = a brand-new save
    std::wstring url, title, folder;
    RECT folderR{}, doneR{}, remR{};
    int hot = 0;                       // 1 folder row, 2 Done, 3 Remove
    bool menuUp = false;               // a TrackPopupMenu is running from the bubble's own rows:
                                       // its SetForegroundWindow deactivates the bubble, and that
                                       // deactivation must never be read as a click-away save
} g_bmPop;

// ---- small string roads ------------------------------------------------

static std::wstring BmHostOf(const std::wstring& url) {
    size_t s = url.find(L"://");
    if (s == std::wstring::npos) return url;
    size_t a = s + 3, b = url.find_first_of(L"/?#", a);
    std::wstring h = url.substr(a, b == std::wstring::npos ? std::wstring::npos : b - a);
    size_t at = h.rfind(L'@');                    // user@host - the user part is not the address
    if (at != std::wstring::npos) h = h.substr(at + 1);
    if (h.size() > 4 && h.rfind(L"www.", 0) == 0) h = h.substr(4);
    return h;
}
static std::wstring BmNormUrl(const std::wstring& url) {    // the dedup key: no fragment, no
    std::wstring u = url;                                   // trailing slash, one letter case
    size_t f = u.find(L'#');
    if (f != std::wstring::npos) u.erase(f);
    while (!u.empty() && u[u.size() - 1] == L'/') u.pop_back();
    for (wchar_t& c : u) if (c >= L'A' && c <= L'Z') c -= L'A' - L'a';
    return u;
}
static std::wstring BmEsc(std::wstring s) {                // the file's fields are tab-separated:
    std::wstring r;                                        // a literal tab or newline rides as an
    for (wchar_t c : s) {                                  // escape, a backslash doubles itself
        if (c == L'\\') r += L"\\\\";
        else if (c == L'\t') r += L"\\t";
        else if (c == L'\n') r += L"\\n";
        else if (c == L'\r') {}
        else r += c;
    }
    return r;
}
static std::wstring BmUnesc(const std::wstring& s) {
    std::wstring r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'\\' && i + 1 < s.size()) {
            i++;
            if (s[i] == L't') r += L'\t';
            else if (s[i] == L'n') r += L'\n';
            else if (s[i] == L'\\') r += L'\\';
            else r += s[i];
        } else r += s[i];
    }
    return r;
}
static std::wstring BmWide(const std::string& s) {         // the file is UTF-8, the app is UTF-16
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

// ---- storage ------------------------------------------------------------

static std::wstring BmFilePath() {
    // the list's home is %LocalAppData%\Docsy\bookmarks.txt - the fork's own
    // literal had mangled into a RELATIVE "Docsy2bookmarks.txt" that landed in
    // whatever directory the launch started from, so every new launch folder
    // met an empty bar. The original docsy's list imports once, so the reader
    // who comes over finds the bookmarks already standing.
    std::wstring p = WxAppDataDir() + L"\\bookmarks.txt";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa) &&
        (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
        return p;                                 // our own list exists - it wins
    PWSTR la = nullptr;                           // the one-time import: docsy's list,
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &la))) {
        std::wstring old = std::wstring(la) + L"\\Docsy\\bookmarks.txt";
        CoTaskMemFree(la);
        if (CopyFileW(old.c_str(), (p + L".tmp").c_str(), FALSE))   // the import copies to a temp first:
            MoveFileExW((p + L".tmp").c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);   // one move, atomic
    }
    return p;
}
static void BmSave() {
    std::string txt = "docsy-bookmarks 1\n";
    std::vector<std::wstring> seen;               // seat lines for folders the list no longer
    for (const Bm& b : g_bm)                      // names: an empty folder is a choice, kept
        if (b.url.empty() && !b.folder.empty() &&
            std::find(seen.begin(), seen.end(), b.folder) == seen.end())
            txt += "f\t" + WxU(BmEsc(b.folder)) + "\n", seen.push_back(b.folder);
    for (const Bm& b : g_bm) {
        if (b.url.empty()) continue;
        txt += "b\t" + WxU(BmEsc(b.url)) + "\t" + WxU(BmEsc(b.title)) + "\t" + WxU(BmEsc(b.folder)) + "\n";
    }
    std::wstring p = BmFilePath();
    std::wstring tmp = p + L".tmp";
    WxMkdirs(p.substr(0, p.find_last_of(L'\\')));
    if (WxWriteFile(tmp, (const unsigned char*)txt.data(), txt.size()))
        MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);
    else DeleteFileW(tmp.c_str());
}
static void BmLoad() {
    if (g_bmLoaded) return;
    g_bmLoaded = true;
    std::string raw;
    if (!WxReadFile(BmFilePath(), raw) || raw.size() < 8) return;
    size_t pos = 0;
    while (pos <= raw.size()) {
        size_t e = raw.find('\n', pos);
        if (e == std::string::npos) e = raw.size();
        std::string line = raw.substr(pos, e - pos);
        pos = e + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.size() < 2 || line[1] != '\t') continue;
        char kind = line[0];
        std::vector<std::wstring> f;
        {   std::wstring ln = BmWide(line.substr(2));   // one decode, then split on real tabs
            size_t a = 0;
            for (;;) {
                size_t t = ln.find(L'\t', a);
                f.push_back(ln.substr(a, t == std::wstring::npos ? std::wstring::npos : t - a));
                if (t == std::wstring::npos) break;
                a = t + 1;
            }
        }
        if (kind == 'f' && !f.empty() && !f[0].empty()) {
            Bm b; b.id = g_bmIds++; b.folder = BmUnesc(f[0]);   // a seat line becomes a Bm whose
            g_bm.push_back(std::move(b));                       // url stays empty - the bar reads
        } else if (kind == 'b' && f.size() >= 2) {              // it as the folder's own seat
            Bm b; b.id = g_bmIds++;
            b.url = BmUnesc(f[0]); b.title = BmUnesc(f[1]);
            if (f.size() >= 3) b.folder = BmUnesc(f[2]);
            if (!b.url.empty()) g_bm.push_back(std::move(b));
        }
    }
}
static void BmSeedDemo() {                        // the CI screenshot's list - never saved to
    Bm f; f.id = g_bmIds++; f.folder = L"Docs";   // disk, never fetched (shot mode builds no threads)
    g_bm.push_back(std::move(f));
    const wchar_t* d[][2] = {
        { L"https://www.google.com/", L"Google" },
        { L"https://github.com/etb190/docsy", L"GitHub - etb190/docsy" },
        { L"https://learn.microsoft.com/windows/win32/api/", L"Win32 API" },
    };
    for (int i = 0; i < 3; i++) {
        Bm b; b.id = g_bmIds++;
        if (i == 2) b.folder = L"Docs";
        b.url = d[i][0]; b.title = d[i][1];
        g_bm.push_back(std::move(b));
    }
}

// ---- the list's own roads ----------------------------------------------

static int BmFindUrl(const std::wstring& url) {
    std::wstring n = BmNormUrl(url);
    for (size_t i = 0; i < g_bm.size(); i++)
        if (!g_bm[i].url.empty() && BmNormUrl(g_bm[i].url) == n) return (int)i;
    return -1;
}
static void BmRepaint() {
    if (g_wstrip) InvalidateRect(g_wstrip, nullptr, FALSE);
    if (g_bmPop.h) InvalidateRect(g_bmPop.h, nullptr, FALSE);   // the bubble wears the star's state
}
static void BmStarSync() {                        // the current tab's URL changed: the star's
    if (g_wstrip) InvalidateRect(g_wstrip, nullptr, FALSE);   // fill follows, wherever the road came from
}
static void BmRemoveAt(int i) {
    if (i < 0 || i >= (int)g_bm.size()) return;
    if (g_bm[i].ico) { delete g_bm[i].ico; g_bm[i].ico = nullptr; }
    g_bm.erase(g_bm.begin() + i);
    BmSave();
    BmRepaint();
}
static void BmUpsert(unsigned long long id, const std::wstring& url, const std::wstring& title,
                     const std::wstring& folder) {
    int i = -1;
    for (size_t k = 0; k < g_bm.size(); k++) if (g_bm[k].id == id) { i = (int)k; break; }
    if (i < 0) {                                  // a brand-new bookmark joins at the list's tail:
        Bm b; b.id = g_bmIds++;                   // insertion order, the bar reads left to right
        b.url = url; b.title = title; b.folder = folder;
        g_bm.push_back(std::move(b));
    } else {
        g_bm[i].title = title; g_bm[i].folder = folder;
    }
    BmSave();
    BmRepaint();
}

// ---- favicons ------------------------------------------------------------
// Multi-source favicon loader: direct site favicon, with Google Favicon Service
// and DuckDuckGo fallbacks. Decoded into memory cache g_favCache, and saved to
// Docsy\Favicons\<hash>.png. WM_APP+9 notifies the UI thread.

static std::unordered_map<std::wstring, Gdiplus::Bitmap*> g_favCache;
static std::unordered_map<std::wstring, unsigned long long> g_favMissTick;

static bool BmFavIsPngFile(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    unsigned char hdr[8]{};
    DWORD got = 0;
    BOOL rd = ReadFile(f, hdr, 8, &got, nullptr);
    CloseHandle(f);
    if (!rd || got < 8) return false;
    return hdr[0] == 0x89 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G' &&
           hdr[4] == '\r' && hdr[5] == '\n' && hdr[6] == 0x1A && hdr[7] == '\n';
}

static Gdiplus::Bitmap* BmLoadCachedFavicon(const std::wstring& path) {
    if (!BmFavIsPngFile(path)) return nullptr;
    return WxLoadIcon(path);
}

static Gdiplus::Bitmap* BmBitmapFromBytes(const unsigned char* data, size_t len) {
    if (!data || len < 8 || len > (16u << 20)) return nullptr;
    IStream* in = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &in)) || !in) return nullptr;
    ULONG wr = 0;
    in->Write(data, (ULONG)len, &wr);
    LARGE_INTEGER z{}; in->Seek(z, STREAM_SEEK_SET, nullptr);
    Gdiplus::Bitmap* src = Gdiplus::Bitmap::FromStream(in);
    in->Release();
    if (!src || src->GetLastStatus() != Gdiplus::Ok || src->GetWidth() == 0 || src->GetHeight() == 0) {
        if (src) delete src;
        return nullptr;
    }
    UINT w = src->GetWidth(), h = src->GetHeight();
    Gdiplus::Bitmap* copy = new Gdiplus::Bitmap((INT)w, (INT)h, PixelFormat32bppPARGB);
    { Gdiplus::Graphics gs(copy); gs.SetCompositingMode(Gdiplus::CompositingModeSourceCopy); gs.DrawImage(src, 0, 0, (INT)w, (INT)h); }
    delete src;
    if (!WxBitmapHasPixels(copy)) { delete copy; return nullptr; }
    return copy;
}

// Extracts the largest embedded PNG frame from a modern PNG-in-ICO container
// (what Google Scholar and many sites serve at /favicon.ico, which GDI+'s
// legacy ICO decoder fails to read), falling back to standard GDI+ decode.
static Gdiplus::Bitmap* BmDecodeFaviconBytes(const std::vector<unsigned char>& d) {
    if (d.size() >= 22 && d[0] == 0 && d[1] == 0 && d[2] == 1 && d[3] == 0) {
        unsigned count = (unsigned)d[4] | ((unsigned)d[5] << 8);
        if (count > 32) count = 32;
        size_t bestOff = 0, bestSz = 0;
        unsigned bestArea = 0;
        for (unsigned i = 0; i < count; i++) {
            size_t e = 6 + (size_t)i * 16;
            if (e + 16 > d.size()) break;
            unsigned w = d[e] ? (unsigned)d[e] : 256u;
            unsigned h = d[e + 1] ? (unsigned)d[e + 1] : 256u;
            size_t sz = (size_t)d[e + 8] | ((size_t)d[e + 9] << 8) | ((size_t)d[e + 10] << 16) | ((size_t)d[e + 11] << 24);
            size_t off = (size_t)d[e + 12] | ((size_t)d[e + 13] << 8) | ((size_t)d[e + 14] << 16) | ((size_t)d[e + 15] << 24);
            if (sz >= 16 && off <= d.size() && sz <= d.size() - off &&
                d[off] == 0x89 && d[off + 1] == 'P' && d[off + 2] == 'N' && d[off + 3] == 'G') {
                unsigned area = w * h;
                if (area >= bestArea) { bestArea = area; bestOff = off; bestSz = sz; }
            }
        }
        if (bestSz > 0) {
            if (Gdiplus::Bitmap* bm = BmBitmapFromBytes(d.data() + bestOff, bestSz)) return bm;
        }
    }
    return BmBitmapFromBytes(d.data(), d.size());
}

static std::wstring BmFavDir() {
    return WxAppDataDir(L"Favicons");            // the cache's own folder, created on the spot
}
static std::wstring BmFavPath(const std::wstring& host) {
    unsigned char h[32];
    std::string k = WxU(host);
    crxk::Sha256((const unsigned char*)k.data(), k.size(), h);
    wchar_t hex[17];
    for (int i = 0; i < 8; i++) swprintf_s(hex + i * 2, 3, L"%02x", h[i]);
    hex[16] = 0;
    return BmFavDir() + L"\\" + hex + L".png";
}

// ---- the favicon road's markup helpers -------------------------------------
// Sites keep their favicon in more places than the classic /favicon.ico: the
// <link rel="icon"> markup in their pages is the road Google Scholar and
// plenty of others actually speak - their icon hangs off a custom path and
// the markup is the only place that names it. These helpers read that markup
// and turn what a page declares into fetchable URLs.
static char BmLo(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
static bool BmWordChar(char c) { c = BmLo(c); return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; }

// one attribute of a tag: tagLo is the lowercased tag (for the name match),
// tagRaw the original (for the value's own bytes - URLs are case-sensitive)
static std::string BmTagAttr(const std::string& tagLo, const std::string& tagRaw, const char* attr) {
    std::string lo(attr);
    for (char& c : lo) c = BmLo(c);
    for (size_t a = tagLo.find(lo); a != std::string::npos; a = tagLo.find(lo, a + 1)) {
        if (a && BmWordChar(tagLo[a - 1])) continue;   // a longer name (data-href): not this one
        size_t q = a + lo.size();
        while (q < tagLo.size() && (tagLo[q] == ' ' || tagLo[q] == '\t' || tagLo[q] == '\r' || tagLo[q] == '\n')) q++;
        if (q >= tagLo.size() || tagLo[q] != '=') continue;
        q++;
        while (q < tagLo.size() && (tagLo[q] == ' ' || tagLo[q] == '\t')) q++;
        if (q >= tagRaw.size()) continue;
        if (tagRaw[q] == '"' || tagRaw[q] == '\'') {
            size_t e = tagRaw.find(tagRaw[q], q + 1);
            if (e == std::string::npos) continue;
            return tagRaw.substr(q + 1, e - q - 1);
        }
        size_t e = q;
        while (e < tagRaw.size() && tagRaw[e] != ' ' && tagRaw[e] != '\t' && tagRaw[e] != '>' && tagRaw[e] != '\n') e++;
        return tagRaw.substr(q, e - q);
    }
    return "";
}

// every icon URL a page declares, in the order it declares them: the link rel
// icons (shortcut icon, icon, apple-touch-icon - all carry "icon") and the
// tile image meta, the large square some sites keep for the desktop
static void BmCollectIconHints(const std::string& html, std::vector<std::wstring>& out) {
    std::string lo = html;
    for (char& c : lo) c = BmLo(c);
    auto scan = [&](const char* tag) {
        for (size_t pos = lo.find(tag); pos != std::string::npos; pos = lo.find(tag, pos + 1)) {
            size_t end = lo.find('>', pos);
            if (end == std::string::npos || end - pos > 4096) break;
            std::string tagLo = lo.substr(pos, end - pos + 1), tagRaw = html.substr(pos, end - pos + 1);
            if (tag[1] == 'm') {                     // <meta>: the tile image speaks in content=
                std::string name = BmTagAttr(tagLo, tagRaw, "name");
                for (char& c : name) c = BmLo(c);
                if (name.find("tileimage") == std::string::npos) continue;
                std::string v = BmTagAttr(tagLo, tagRaw, "content");
                if (!v.empty()) out.push_back(WxW(v));
                continue;
            }
            std::string rel = BmTagAttr(tagLo, tagRaw, "rel");
            for (char& c : rel) c = BmLo(c);
            if (rel.find("icon") == std::string::npos) continue;
            std::string tp = BmTagAttr(tagLo, tagRaw, "type");
            for (char& c : tp) c = BmLo(c);
            if (tp.find("svg") != std::string::npos) continue;
            std::string v = BmTagAttr(tagLo, tagRaw, "href");
            if (!v.empty()) out.push_back(WxW(v));
        }
    };
    scan("<link");
    scan("<meta");
}
static bool BmIcoStartsWith(const std::wstring& h, const wchar_t* pre) {
    std::wstring p(pre);
    if (h.size() < p.size()) return false;
    for (size_t i = 0; i < p.size(); i++) {
        wchar_t a = h[i];
        if (a >= L'A' && a <= L'Z') a = (wchar_t)(a - L'A' + L'a');
        if (a != p[i]) return false;
    }
    return true;
}

// a hint's absolute URL: page-declared paths hang off the host's root
static std::wstring BmResolveIconHint(std::wstring h, const std::wstring& host) {
    while (!h.empty() && (h[0] == L' ' || h[0] == L'\t' || h[0] == L'\r' || h[0] == L'\n')) h.erase(0, 1);
    while (!h.empty() && (h[h.size() - 1] == L' ' || h[h.size() - 1] == L'\t'
                          || h[h.size() - 1] == L'\r' || h[h.size() - 1] == L'\n')) h.erase(h.size() - 1, 1);
    for (size_t p = h.find(L"&amp;"); p != std::wstring::npos; p = h.find(L"&amp;", p))
        h.replace(p, 5, L"&");
    if (h.size() < 4 || BmIcoStartsWith(h, L"data:")) return L"";   // inline data is no road for the fetcher
    if (BmIcoStartsWith(h, L"http://") || BmIcoStartsWith(h, L"https://")) return h;
    if (BmIcoStartsWith(h, L"//")) return L"https:" + h;
    if (BmIcoStartsWith(h, L"/")) return L"https://" + host + h;
    return L"https://" + host + L"/" + h;
}

static void EnsureHostFavicon(const std::wstring& host) {
    if (host.empty() || g.quiet) return;
    if (std::find(g_wxFavBusy.begin(), g_wxFavBusy.end(), host) != g_wxFavBusy.end()) return;
    std::wstring p = BmFavPath(host);
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (BmFavIsPngFile(p)) return;
        DeleteFileW(p.c_str());   // pre-fix raw .ico or corrupt cache: replace it
    }
    // A miss is remembered, not for life: a marker older than half an hour
    // retires so a site whose first attempt met a dead Wi-Fi, a waking machine
    // or one dead road gets its real favicon on a later road instead of
    // wearing the letter tile for the rest of its days. The span is thirty
    // minutes - the old day-long stand turned ONE failed fetch (a launch
    // before the network came up was enough) into a bare bookmark for a day
    // and the next one too; Google Scholar paid it in full. The busy list and
    // the marker itself keep the retire-and-retry from hammering: one flight
    // per host, and a fresh miss answers with two file attributes, nothing more.
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (GetFileAttributesExW((p + L".miss").c_str(), GetFileExInfoStandard, &fa)) {
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        unsigned long long wrote = ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
        unsigned long long stamp = ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
        if (stamp - wrote < 30ull * 60 * 10000000ull) return;   // a fresh miss stands
        DeleteFileW((p + L".miss").c_str());                    // a stale one retires
    }
    g_wxFavBusy.push_back(host);
    WxMkdirs(BmFavDir());
    HWND main = g.main;
    std::wstring* done = new std::wstring(host);
    std::thread([host, p, main, done]() {
        std::vector<unsigned char> d;
        std::wstring err;
        auto isValidImg = [](const std::vector<unsigned char>& data) -> bool {
            if (data.size() < 8) return false;
            if (data[0] == '<' || data[0] == 0xEF) return false;   // html, svg or a BOM: markup, not a decodable image
            if (data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G') return true;
            if (data[0] == 0 && data[1] == 0 && (data[2] == 1 || data[2] == 2) && data[3] == 0) return true;
            if (data[0] == 'B' && data[1] == 'M') return true;
            if (data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) return true;
            if (data[0] == 'G' && data[1] == 'I' && data[2] == 'F') return true;
            return false;   // webp left the list on purpose: gdiplus cannot decode
                            // it, so accepting it only cached bytes that never load
        };

        const wchar_t* const ua = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";
        bool ok = false;
        // The cache keeps ONLY bytes the app's own decoders are proven to read:
        // every road's answer is decoded and re-encoded to PNG before it lands
        // on disk. GDI+'s ICO codec predates Vista's PNG-in-ICO convention and
        // chokes on exactly the container Google Scholar serves (an .ico whose
        // four frames are all PNG) - the old code wrote those bytes as-is, the
        // arrive step's WxLoadIcon could not read them back, deleted the file,
        // and the next fetch wrote the same undecodable .ico again: a loop the
        // bookmark paid for with a bare tile forever, while the roads that
        // could have answered (Google's s2 PNG) were never asked because the
        // first road kept "succeeding". An answer that will not decode now
        // falls through to the next road - scholar's lands on s2's PNG - and
        // whatever is cached decodes for good. webext.log carries every
        // verdict, so a bare tile always has numbers behind it.
        auto tryUrl = [&](const std::wstring& url) {
            if (ok || url.empty()) return;
            d.clear(); err.clear();
            if (!WxHttpGet(url, ua, d, err) || !isValidImg(d)) {
                WxLogf(L"fav: %s - road %s gave no usable answer (%s, %u bytes)",
                       host.c_str(), url.c_str(), err.c_str(), (unsigned)d.size());
                return;
            }
            bool saved = false;
            Gdiplus::Bitmap* src = BmDecodeFaviconBytes(d);
            if (src) {
                IStream* out = nullptr;
                if (SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &out)) && out) {
                    const CLSID png{ 0x557CF406, 0x1A04, 0x11D3, { 0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E } };
                    if (src->Save(out, &png, nullptr) == Gdiplus::Ok) {
                        STATSTG stg{};
                        if (SUCCEEDED(out->Stat(&stg, STATFLAG_NONAME)) && stg.cbSize.QuadPart > 64) {
                            HGLOBAL h = nullptr;
                            if (SUCCEEDED(GetHGlobalFromStream(out, &h)) && h) {
                                void* pv = GlobalLock(h);
                                if (pv) {
                                    const unsigned char* b = (const unsigned char*)pv;
                                    if (b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') {
                                        WxWriteFile(p, b, (unsigned long)stg.cbSize.QuadPart);
                                        saved = true;
                                    }
                                    GlobalUnlock(h);
                                }
                            }
                        }
                    }
                    out->Release();
                }
                delete src;
            }
            if (saved) WxLogf(L"fav: %s - road %s cached as PNG (%u bytes in)",
                              host.c_str(), url.c_str(), (unsigned)d.size());
            else WxLogf(L"fav: %s - road %s would not decode (%u bytes); the next road takes it",
                        host.c_str(), url.c_str(), (unsigned)d.size());
            ok = saved;
        };
        // 1. the classic /favicon.ico - most sites still keep one there
        tryUrl(L"https://" + host + L"/favicon.ico");
        // 2. the icons the site's own page declares: their icon hangs off a
        //    custom path and the markup is the only place that names it
        if (!ok) {
            std::vector<unsigned char> pg;
            std::wstring e2;
            if (WxHttpGet(L"https://" + host + L"/", ua, pg, e2) && pg.size() > 16 && pg.size() < (4u << 20)) {
                std::string html(pg.begin(), pg.end());
                std::vector<std::wstring> hints;
                BmCollectIconHints(html, hints);
                std::vector<std::wstring> urls;
                for (const std::wstring& h : hints) {
                    std::wstring u = BmResolveIconHint(h, host);
                    if (u.empty()) continue;
                    std::wstring t4 = u.size() >= 4 ? u.substr(u.size() - 4) : L"";
                    for (auto& c : t4) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
                    if (t4 == L".svg") continue;              // no svg decoder: spend the road elsewhere
                    if (std::find(urls.begin(), urls.end(), u) == urls.end()) {
                        urls.push_back(u);
                        if (urls.size() >= 6) break;
                    }
                }
                for (const std::wstring& u : urls) { tryUrl(u); if (ok) break; }
            }
        }
        // 3. the touch icon: big and square on the sites that keep one
        tryUrl(L"https://" + host + L"/apple-touch-icon.png");
        // 4. Google's favicon service, at 64px so it stays sharp at the strip's
        //    size. The services answer 404 with their globe when they have
        //    nothing, and the status check drops that: no placeholder is cached
        tryUrl(L"https://www.google.com/s2/favicons?domain=" + host + L"&sz=64");
        // 5. DuckDuckGo's service
        tryUrl(L"https://icons.duckduckgo.com/ip3/" + host + L".ico");
        // 6. Parent domain fallback for subdomains whose own host has no icon
        if (!ok) {
            size_t dot1 = host.find(L'.');
            if (dot1 != std::wstring::npos) {
                std::wstring parent = host.substr(dot1 + 1);
                if (parent.find(L'.') != std::wstring::npos) {
                    tryUrl(L"https://www.google.com/s2/favicons?domain=" + parent + L"&sz=64");
                    tryUrl(L"https://icons.duckduckgo.com/ip3/" + parent + L".ico");
                }
            }
        }
        if (!ok) {
            WxWriteFile(p + L".miss", (const unsigned char*)"x", 1);
        } else {
            DeleteFileW((p + L".miss").c_str());
            DeleteFileW((p + L".none").c_str());
        }
        if (!PostMessageW(main, WM_APP + 9, 0, (LPARAM)done)) delete done;
    }).detach();
}
static void BmFaviconArrived(std::wstring* host) {   // WM_APP+9, the UI thread: the thread's
    if (host) {
        for (size_t i = 0; i < g_wxFavBusy.size(); i++) {
            if (g_wxFavBusy[i] == *host) { g_wxFavBusy.erase(g_wxFavBusy.begin() + i); break; }
        }
        std::wstring p = BmFavPath(*host);
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
            auto it = g_favCache.find(*host);
            if (it != g_favCache.end() && it->second) {
                delete it->second;
                it->second = nullptr;
            }
            Gdiplus::Bitmap* bm = BmLoadCachedFavicon(p);
            if (bm) {
                g_favCache[*host] = bm;
                g_favMissTick.erase(*host);
            } else {
                // the bytes will not decode: drop the file and the miss marker so
                // a later run runs the roads again, instead of a letter tile that
                // never heals and a cache entry that bars every future attempt
                DeleteFileW(p.c_str());
                DeleteFileW((p + L".miss").c_str());
                auto it2 = g_favCache.find(*host);
                if (it2 != g_favCache.end() && !it2->second) g_favCache.erase(it2);
            }
        }
    }
    bool any = false;
    for (Bm& b : g_bm) {
        if (b.ico || b.url.empty()) continue;    // no icoTried gate: a bookmark whose
                                                 // first attempt met a miss marker
                                                 // still wears its letter tile here,
                                                 // and the fetch landing is the moment
                                                 // that tile must turn into the icon
        std::wstring hp = BmHostOf(b.url);
        if (host && hp != *host) continue;
        std::wstring p = BmFavPath(hp);
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        b.ico = BmLoadCachedFavicon(p);
        if (b.ico) { b.icoTried = true; any = true; }
    }
    delete host;
    if (any) BmRepaint();
    WebRepaintChrome();
    if (g_wstrip) InvalidateRect(g_wstrip, nullptr, FALSE);
    HistNotifyRepaint();
}
static void BmEnsureIco(Bm& b) {
    if (b.ico || b.icoTried || b.url.empty() || g.quiet) return;
    std::wstring host = BmHostOf(b.url);
    if (host.empty()) return;
    std::wstring p = BmFavPath(host);
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
        b.ico = BmLoadCachedFavicon(p);
        if (!b.ico) {
            // the cached bytes will not decode: retire them and let the roads
            // run again, instead of pinning the letter tile on this bookmark
            DeleteFileW(p.c_str());
            DeleteFileW((p + L".miss").c_str());
            EnsureHostFavicon(host);
        }
        b.icoTried = true;
        return;
    }
    // no latch when the file is absent: a fresh miss marker parks the roads,
    // and the moment it retires - half an hour after the failed attempt - this
    // paint-path call walks them again. The bookmark heals inside the session
    // that missed it, instead of a day and a restart later; until then the
    // marker and the busy list answer each per-paint call with two file
    // attributes and one list scan, nothing heavier.
    EnsureHostFavicon(host);
}

// ---- the bar's rows ------------------------------------------------------
// Rows are computed fresh for paint and hit alike - a handful of items, a
// handful of rects, no state to drift. A folder rides the bar at the seat
// its first appearance in the list gives it, whether that is a seat line
// or an item wearing the name; the chevron says what it is, a click opens
// its menu, and whatever the bar could not seat answers to the » at the
// right end. A name the user emptied stays emptied: the row saves ICON-ONLY -
// just the tile on the bar, the strip's hover tooltip speaking its address -
// and never grows back the host name the user erased.

struct BmRow { int kind; int idx; RECT r; };      // kind: 0 item, 1 folder, 2 the overflow's »
static std::vector<BmRow> g_bmRows;
static std::vector<std::wstring> g_bmRowFolders;
static int WebBarH() { return (g_webOn && g_webBarOn && !g_webFail) ? (int)(30 * g.dpi) : 0; }

static HFONT g_bmFont = nullptr;
static HFONT BmFont() {
    if (!g_bmFont) {
        g_bmFont = CreateFontW(-(int)std::lround(13 * g.dpi), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    }
    return g_bmFont;
}

static void BmBarRows(int w) {
    g_bmRows.clear();
    g_bmRowFolders.clear();
    if (!g_webOn || !g_webBarOn || !g_wstrip) return;
    int y0 = (int)(44 * g.dpi), y1 = y0 + (int)(30 * g.dpi);
    if (y1 <= y0) return;
    int x = (int)(8 * g.dpi), lim = w - (int)(8 * g.dpi);
    int moreW = (int)(26 * g.dpi);
    HDC dc = GetDC(g_wstrip);
    HGDIOBJ of = SelectObject(dc, BmFont());
    auto textW = [&](const std::wstring& s, int cap) {
        SIZE sz{};
        int n = (int)s.size();
        if (n > cap) n = cap;
        GetTextExtentPoint32W(dc, s.c_str(), n, &sz);
        return min((int)sz.cx, cap);          // sz.cx is a LONG: std::min needs one type to deduce
    };
    auto FolderAt = [&](const std::wstring& f) {
        for (size_t k = 0; k < g_bmRowFolders.size(); k++) if (g_bmRowFolders[k] == f) return (int)k;
        g_bmRowFolders.push_back(f);
        return (int)g_bmRowFolders.size() - 1;
    };
    auto Seated = [&](int fi) {
        for (const BmRow& r : g_bmRows) if (r.kind == 1 && r.idx == fi) return true;
        return false;
    };
    auto Full = [&]() { return !g_bmRows.empty() && x > lim - moreW - (int)(40 * g.dpi); };
    for (int i = 0; i < (int)g_bm.size(); i++) {
        const Bm& b = g_bm[i];
        if (b.url.empty()) {
            if (!b.folder.empty()) {
                int fi = FolderAt(b.folder);
                if (!Seated(fi)) {
                    int tw = (int)(7 * g.dpi) + (int)(16 * g.dpi) + (int)(6 * g.dpi)
                           + textW(g_bmRowFolders[fi], (int)(150 * g.dpi)) + (int)(14 * g.dpi);
                    if (Full()) {
                        g_bmRows.push_back({ 2, i, { lim - moreW, y0 + (int)(3 * g.dpi), lim, y1 - (int)(3 * g.dpi) } });
                        break;
                    }
                    g_bmRows.push_back({ 1, fi, { x, y0 + (int)(3 * g.dpi), x + tw, y1 - (int)(3 * g.dpi) } });
                    x += tw;
                }
            }
            continue;
        }
        if (!b.folder.empty()) {                         // an item wearing a folder seats that
            int fi = FolderAt(b.folder);                 // folder the moment it is first reached
            if (Seated(fi)) continue;                    // (already on the bar: its items are the
            int tw = (int)(7 * g.dpi) + (int)(16 * g.dpi) + (int)(6 * g.dpi)
                   + textW(g_bmRowFolders[fi], (int)(150 * g.dpi)) + (int)(14 * g.dpi);
            if (Full()) {
                g_bmRows.push_back({ 2, i, { lim - moreW, y0 + (int)(3 * g.dpi), lim, y1 - (int)(3 * g.dpi) } });
                break;
            }
            g_bmRows.push_back({ 1, fi, { x, y0 + (int)(3 * g.dpi), x + tw, y1 - (int)(3 * g.dpi) } });
            x += tw;
            continue;
        }
        int tw = (int)(7 * g.dpi) + (int)(16 * g.dpi)
               + (b.title.empty()                          // icon-only: a compact square tile
                      ? (int)(9 * g.dpi)
                      : (int)(5 * g.dpi) + textW(b.title, (int)(150 * g.dpi)) + (int)(14 * g.dpi));
        if (Full()) {                                    // the bar is full: everything left
            g_bmRows.push_back({ 2, i, { lim - moreW, y0 + (int)(3 * g.dpi), lim, y1 - (int)(3 * g.dpi) } });
            break;                                       // answers to the » at the right end
        }
        g_bmRows.push_back({ 0, i, { x, y0 + (int)(3 * g.dpi), x + tw, y1 - (int)(3 * g.dpi) } });
        x += tw;
    }
    SelectObject(dc, of);
    ReleaseDC(g_wstrip, dc);
}
static int BmHit(POINT p) {
    for (size_t k = 0; k < g_bmRows.size(); k++) {
        const RECT& r = g_bmRows[k].r;
        if (p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom) return (int)k;
    }
    return -1;
}

static void BmTileDisc(Gdiplus::Graphics& gx, HDC dc, const RECT& rc, const std::wstring& label,
                       const std::wstring& seed) {
    unsigned hh = 0;                              // the disc's hue comes from the host: every
    for (wchar_t c : seed) hh = hh * 31 + (unsigned)c;   // site wears its own color, no two alike
    float hue = (hh % 360) / 360.0f;
    float h6 = hue * 6.0f;
    int seg = (int)h6 % 6;
    float f = h6 - (float)seg, v = 150.0f;        // HSV, S=1: q and t ride the value, not 255
    float q = v * (1.0f - f), t = v * f;
    BYTE r0 = 0, g0 = 0, b0 = 0;
    switch (seg % 6) {
    case 0: r0 = (BYTE)v; g0 = (BYTE)t; b0 = (BYTE)q; break;
    case 1: r0 = (BYTE)q; g0 = (BYTE)v; b0 = (BYTE)t; break;
    case 2: r0 = (BYTE)t; g0 = (BYTE)v; b0 = (BYTE)q; break;
    case 3: r0 = (BYTE)q; g0 = (BYTE)t; b0 = (BYTE)v; break;
    case 4: r0 = (BYTE)t; g0 = (BYTE)q; b0 = (BYTE)v; break;
    default: r0 = (BYTE)v; g0 = (BYTE)q; b0 = (BYTE)t; break;
    }
    Gdiplus::Color c(255, r0, g0, b0);
    int is = rc.bottom - rc.top;
    Gdiplus::SolidBrush br(c);
    gx.FillEllipse(&br, (Gdiplus::REAL)rc.left, (Gdiplus::REAL)rc.top, (Gdiplus::REAL)is, (Gdiplus::REAL)is);
    wchar_t ch[2] = { label.empty() ? L'?' : (wchar_t)towupper(label[0]), 0 };
    SelectObject(dc, g_webEditFont ? g_webEditFont : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
    SetTextColor(dc, wvb::Ink);
    DrawTextW(dc, ch, 1, (RECT*)&rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void BmDrawFavicon(Gdiplus::Graphics& gx, HDC dc, const RECT& r, const std::wstring& url, const std::wstring& title) {
    std::wstring host = BmHostOf(url);
    if (!host.empty()) {
        Gdiplus::Bitmap* bmp = nullptr;
        auto it = g_favCache.find(host);
        if (it != g_favCache.end() && it->second) {
            bmp = it->second;
        } else {
            std::wstring p = BmFavPath(host);
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
                bmp = BmLoadCachedFavicon(p);
                if (!bmp) {
                    DeleteFileW(p.c_str());
                    DeleteFileW((p + L".miss").c_str());
                    EnsureHostFavicon(host);
                } else {
                    g_favCache[host] = bmp;
                    g_favMissTick.erase(host);
                }
            } else {
                unsigned long long now = GetTickCount64();
                auto mt = g_favMissTick.find(host);
                if (mt == g_favMissTick.end() || now - mt->second >= 5000) {
                    g_favMissTick[host] = now;
                    EnsureHostFavicon(host);
                }
            }
        }
        if (bmp) {
            gx.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            gx.DrawImage(bmp, (int)r.left, (int)r.top, (int)(r.right - r.left), (int)(r.bottom - r.top));
            return;
        }
    }
    BmTileDisc(gx, dc, r, title, host.empty() ? title : host);
}
static void BmBarDraw(HDC dc, int w, int h) {
    if (!g_webOn || !g_webBarOn) return;
    int y0 = (int)(44 * g.dpi);
    if (y0 >= h) return;
    BmBarRows(w);
    RECT band{ 0, y0, w, h };
    HBRUSH bg = CreateSolidBrush(wvb::StripBg);   // one flat sheet
    FillRect(dc, &band, bg); DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    Gdiplus::Graphics gx(dc);
    gx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    int is = (int)(16 * g.dpi);
    for (size_t k = 0; k < g_bmRows.size(); k++) {
        BmRow& r = g_bmRows[k];
        RECT rc = r.r;
        bool hot = (int)k == g_bmHot, pr = (int)k == g_bmPress;
        if (hot || pr) {                          // the toolbar's own tile story, 6px corners
            Gdiplus::GraphicsPath p;
            WebRound(p, (float)rc.left, (float)rc.top + 1, (float)rc.right, (float)rc.bottom - 1,
                     6.0f * (float)g.dpi);
            Gdiplus::SolidBrush tb(Gdiplus::Color(255, GetRValue(pr ? wvb::Pressed : wvb::Hover),
                                                  GetGValue(pr ? wvb::Pressed : wvb::Hover),
                                                  GetBValue(pr ? wvb::Pressed : wvb::Hover)));
            gx.FillPath(&tb, &p);
        }
        if (r.kind == 2) {                        // » : everything the bar could not seat
            SelectObject(dc, WebGlyphFont(13));
            SetTextColor(dc, wvb::InkDim);
            DrawTextW(dc, L"\uE712", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            continue;
        }
        RECT ir{ rc.left + (int)(7 * g.dpi), rc.top + (rc.bottom - rc.top - is) / 2,
                 rc.left + (int)(7 * g.dpi) + is, rc.top + (rc.bottom - rc.top + is) / 2 };
        if (r.kind == 1) {                        // a folder: true folder icon, matching font
            SelectObject(dc, WebGlyphFont(13));
            SetTextColor(dc, wvb::Ink);
            DrawTextW(dc, L"\uE8B7", -1, &ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            RECT tr{ ir.right + (int)(6 * g.dpi), rc.top, rc.right - (int)(4 * g.dpi), rc.bottom };
            const std::wstring& label = g_bmRowFolders[r.idx];
            SelectObject(dc, BmFont());
            SetTextColor(dc, wvb::Ink);
            DrawTextW(dc, label.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            continue;
        }
        Bm& b = g_bm[r.idx];
        BmEnsureIco(b);
        if (b.ico) {
            gx.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            gx.DrawImage(b.ico, ir.left, ir.top, is, is);
        } else {
            std::wstring host = BmHostOf(b.url);
            BmTileDisc(gx, dc, ir,                    // the letter tile wears the host's own initial
                       b.title.empty() ? host : b.title,   // when the name is icon-only - never
                       host.empty() ? b.title : host);     // the '?' of an empty label
        }
        RECT tr{ ir.right + (int)(6 * g.dpi), rc.top, rc.right - (int)(4 * g.dpi), rc.bottom };
        SelectObject(dc, BmFont());
        SetTextColor(dc, wvb::Ink);
        DrawTextW(dc, b.title.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

// ---- the bar's clicks and menus -----------------------------------------

static void BmOpenRow(const Bm& b, bool newTab) {
    if (b.url.empty()) return;
    HistAdd(b.url, b.title.empty() ? BmHostOf(b.url) : b.title);
    if (newTab) WebNewTab(b.url, true);
    else WebGo(b.url);                            // the omnibox's own road: the URL is absolute,
}                                                 // so it navigates without a search detour

static void BmItemMenu(const Bm& b, POINT screen) {
    HMENU m = CreatePopupMenu();
    if (!m) return;
    AppendMenuW(m, MF_STRING, 1, L"Open in new tab");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 2, L"Edit\u2026");
    AppendMenuW(m, MF_STRING, 3, L"Remove");
    SetForegroundWindow(g.main);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, g.main, nullptr);
    DestroyMenu(m);
    if (c == 1) BmOpenRow(b, true);
    else if (c == 2) BmBubbleOpen(b.id);
    else if (c == 3) {
        for (size_t i = 0; i < g_bm.size(); i++) if (g_bm[i].id == b.id) { BmRemoveAt((int)i); break; }
    }
}

static void BmFolderMenu(const std::wstring& name, POINT screen) {
    HMENU m = CreatePopupMenu();
    if (!m) return;
    UINT base = 100;
    int n = 0;
    HMENU editSub = CreatePopupMenu();
    HMENU remSub = CreatePopupMenu();
    UINT editBase = 1000;
    UINT remBase = 2000;
    for (size_t i = 0; i < g_bm.size(); i++) {
        const Bm& b = g_bm[i];
        if (b.folder == name && !b.url.empty()) {
            std::wstring label = b.title.empty() ? BmHostOf(b.url) : b.title;   // icon-only rows
            std::wstring esc;                         // speak their address in the menus
            for (wchar_t ch : label) { esc += ch; if (ch == L'&') esc += ch; }
            label = esc;
            AppendMenuW(m, MF_STRING, base + (UINT)i, label.c_str());
            AppendMenuW(editSub, MF_STRING, editBase + (UINT)i, label.c_str());
            AppendMenuW(remSub, MF_STRING, remBase + (UINT)i, label.c_str());
            n++;
        }
    }
    if (!n) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"(empty)");
    if (n > 0) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_POPUP, (UINT_PTR)editSub, L"Edit bookmark");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)remSub, L"Remove bookmark");
    } else {
        if (editSub) DestroyMenu(editSub);
        if (remSub) DestroyMenu(remSub);
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 2, L"Remove folder");
    SetForegroundWindow(g.main);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, g.main, nullptr);
    DestroyMenu(m);
    if (c == 2) {                                 // the folder goes, its items come back to the
        for (Bm& b : g_bm) if (b.folder == name) b.folder.clear();   // bar - nothing is lost
        for (size_t i = g_bm.size(); i > 0; i--)  // and the folder's own seat line goes with it
            if (g_bm[i - 1].url.empty() && g_bm[i - 1].folder == name)
                g_bm.erase(g_bm.begin() + (i - 1));
        BmSave();
        BmRepaint();
    } else if (c >= 2000 && (size_t)(c - 2000) < g_bm.size()) {
        BmRemoveAt((int)(c - 2000));
    } else if (c >= 1000 && (size_t)(c - 1000) < g_bm.size()) {
        BmBubbleOpen(g_bm[c - 1000].id);
    } else if (c >= 100 && (size_t)(c - 100) < g_bm.size()) {
        BmOpenRow(g_bm[c - 100], false);
    }
}

static void BmRowMenu(int k) {
    if (k < 0 || k >= (int)g_bmRows.size() || g_bmRows[k].kind == 2) return;
    BmRow& r = g_bmRows[k];
    POINT s{ r.r.left, r.r.bottom };
    ClientToScreen(g_wstrip, &s);
    if (r.kind == 1) BmFolderMenu(g_bmRowFolders[r.idx], s);
    else BmItemMenu(g_bm[r.idx], s);
}

static void BmMoreMenu(int firstIdx) {            // the »'s list: everything past the bar's edge,
    HMENU m = CreatePopupMenu();                  // one flat menu, in the list's own order
    if (!m) return;
    UINT base = 500;
    int n = 0;
    for (int i = firstIdx; i < (int)g_bm.size(); i++) {
        const Bm& b = g_bm[i];
        if (b.url.empty()) continue;              // folders keep their own seats; their items speak
        std::wstring label = b.title.empty() ? BmHostOf(b.url) : b.title;   // icon-only rows
        std::wstring esc;                             // speak their address in the menus
        for (wchar_t ch : label) { esc += ch; if (ch == L'&') esc += ch; }
        label = esc;
        if (!b.folder.empty()) label = std::wstring(b.folder) + L":  " + label;
        AppendMenuW(m, MF_STRING, base + (UINT)i, label.c_str());
        n++;
    }
    if (!n) { DestroyMenu(m); return; }
    SetForegroundWindow(g.main);
    RECT mr{ 0, 0, 0, 0 };
    if (g_bmRows.size()) {
        mr = g_bmRows[g_bmRows.size() - 1].r;
        ClientToScreen(g_wstrip, (POINT*)&mr);    // the menu opens at the »'s left foot
    }
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, mr.left, mr.bottom, 0, g.main, nullptr);
    DestroyMenu(m);
    if (c >= 500 && (size_t)(c - 500) < g_bm.size()) BmOpenRow(g_bm[c - 500], false);
}

static void BmClick(int k, bool newTab) {
    if (k < 0 || k >= (int)g_bmRows.size()) return;
    BmRow& r = g_bmRows[k];
    if (r.kind == 2) { BmMoreMenu(r.idx); return; }
    if (r.kind == 1) {
        POINT s{ r.r.left, r.r.bottom };
        ClientToScreen(g_wstrip, &s);
        BmFolderMenu(g_bmRowFolders[r.idx], s);
        return;
    }
    BmOpenRow(g_bm[r.idx], newTab);
}

// ---- the save bubble -------------------------------------------------------
// The star's own prompt, in the window and of the chrome's language: a
// dark card under the star with the page's name editable, the folder one
// menu away (an existing one, or New folder... which turns the row into
// a field), Done and Remove where a thumb expects them. Enter saves,
// Esc leaves the page as it was, a click anywhere outside saves - the
// Chrome bubble's manners at a fraction of its weight.

static std::vector<std::wstring> BmAllFolders() {
    std::vector<std::wstring> v;
    for (const Bm& b : g_bm)
        if (!b.folder.empty() && std::find(v.begin(), v.end(), b.folder) == v.end())
            v.push_back(b.folder);
    return v;
}

static HDC g_bmpopdc = nullptr;
static HBITMAP g_bmpopbm = nullptr;
static int g_bmpopw = 0, g_bmpoph = 0;

static void EnsureBmPopBack(HDC ref, int w, int h) {
    if (g_bmpopdc && g_bmpopbm && g_bmpopw == w && g_bmpoph == h) return;
    if (g_bmpopbm) DeleteObject(g_bmpopbm);
    if (!g_bmpopdc) g_bmpopdc = CreateCompatibleDC(ref);
    g_bmpopbm = CreateCompatibleBitmap(ref, max(1, w), max(1, h));
    SelectObject(g_bmpopdc, g_bmpopbm);
    g_bmpopw = w; g_bmpoph = h;
}

static void BmPopDestroy() {                      // the window and its controls go, state clears
    HWND h = g_bmPop.h;
    g_bmPop.h = nullptr;
    if (g_bmPop.edit) { DestroyWindow(g_bmPop.edit); g_bmPop.edit = nullptr; }
    if (g_bmPop.fedit) { DestroyWindow(g_bmPop.fedit); g_bmPop.fedit = nullptr; }
    g_bmPop.newFolder = false; g_bmPop.target = 0; g_bmPop.hot = 0;
    g_bmPop.url.clear(); g_bmPop.title.clear(); g_bmPop.folder.clear();
    if (g_bmpopbm) { DeleteObject(g_bmpopbm); g_bmpopbm = nullptr; }
    if (g_bmpopdc) { DeleteDC(g_bmpopdc); g_bmpopdc = nullptr; }
    g_bmpopw = g_bmpoph = 0;
    if (h) DestroyWindow(h);
}
static void BmPopCommit() {                       // Enter, Done, or the click that went elsewhere:
    if (!g_bmPop.h) return;                       // the bubble's answer lands in the list
    std::wstring name, folder = g_bmPop.folder, url = g_bmPop.url;
    unsigned long long id = g_bmPop.target;
    if (g_bmPop.edit) {
        wchar_t t[256] = L"";
        GetWindowTextW(g_bmPop.edit, t, 256);
        name = t;
    }
    if (g_bmPop.fedit) {                          // a folder was being named when the answer came:
        wchar_t t[128] = L"";                     // what the field holds IS the choice
        GetWindowTextW(g_bmPop.fedit, t, 128);
        std::wstring fld = t;
        while (!fld.empty() && fld[0] == L' ') fld.erase(0, 1);
        while (!fld.empty() && fld.back() == L' ') fld.pop_back();
        if (!fld.empty()) {
            folder = fld;
            bool exists = false;
            for (const auto& b : g_bm) if (b.folder == fld) { exists = true; break; }
            if (!exists) {
                Bm b; b.id = g_bmIds++; b.folder = fld;
                g_bm.push_back(std::move(b));
                BmSave();
            }
        }
    }
    while (!name.empty() && name[0] == L' ') name.erase(0, 1);
    while (!name.empty() && name[name.size() - 1] == L' ') name.pop_back();
    // an emptied name field is a choice, not a blank: the bookmark saves ICON-ONLY -
    // just its tile on the bar, the strip's hover tooltip carrying the full address.
    // The old road filled the gap with BmHostOf (then "Bookmark"), so deleting the
    // text and clicking save came back with the same words, and the icon-only save
    // the bar should speak could not exist.
    BmPopDestroy();
    BmUpsert(id, url, name, folder);
}
static WNDPROC g_bmEditPrev = nullptr, g_bmFEditPrev = nullptr;
static LRESULT CALLBACK BmEditProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_KEYDOWN) {
        if (wp == VK_RETURN) {                        // Enter answers where the caret lives: the
            if (h == g_bmPop.fedit) {                 // folder field names the folder and returns
                wchar_t t[128] = L"";
                GetWindowTextW(h, t, 128);
                std::wstring fld = t;
                while (!fld.empty() && fld[0] == L' ') fld.erase(0, 1);
                while (!fld.empty() && fld.back() == L' ') fld.pop_back();
                if (!fld.empty()) {
                    g_bmPop.folder = fld;
                    bool exists = false;
                    for (const auto& b : g_bm) if (b.folder == fld) { exists = true; break; }
                    if (!exists) {
                        Bm b; b.id = g_bmIds++; b.folder = fld;
                        g_bm.push_back(std::move(b));
                        BmSave();
                        BmRepaint();
                    }
                }
                DestroyWindow(h);
                g_bmPop.fedit = nullptr; g_bmPop.newFolder = false;
                if (g_bmPop.h) {
                    InvalidateRect(g_bmPop.h, nullptr, FALSE);
                    if (g_bmPop.edit) SetFocus(g_bmPop.edit);
                }
                return 0;
            }
            BmPopCommit();                            // the name field commits the whole bubble
            return 0;
        }
        if (wp == VK_ESCAPE) {                        // Esc: the naming, or the whole bubble, unsaved
            if (h == g_bmPop.fedit) {
                DestroyWindow(h);
                g_bmPop.fedit = nullptr; g_bmPop.newFolder = false;
                if (g_bmPop.h) {
                    InvalidateRect(g_bmPop.h, nullptr, FALSE);
                    if (g_bmPop.edit) SetFocus(g_bmPop.edit);
                }
            } else BmPopDestroy();
            return 0;
        }
    }
    return CallWindowProcW(h == g_bmPop.fedit ? g_bmFEditPrev : g_bmEditPrev, h, m, wp, lp);
}
static void BmPopPaint(HDC dc, int w, int h) {
    RECT full{ 0, 0, w, h };
    POINT po{ 0, 0 };
    if (g_bmPop.h) MapWindowPoints(g_bmPop.h, g.main, &po, 1);
    SetBrushOrgEx(dc, -po.x, -po.y, nullptr);
    FillRect(dc, &full, GrainBrush(1));

    HPEN ep = CreatePen(PS_SOLID, 1, RGB(0x4a, 0x4a, 0x4a));
    HGDIOBJ op = SelectObject(dc, ep);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, 0, 0, w, h);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(ep);

    SetBkMode(dc, TRANSPARENT);
    Gdiplus::Graphics gx(dc);
    gx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    auto drawBox = [&](const RECT& rc, COLORREF bgCol, COLORREF edgeCol) {
        float rr = (float)(4 * g.dpi);
        float fx = (float)rc.left + 0.5f, fy = (float)rc.top + 0.5f;
        float fw = (float)(rc.right - rc.left) - 1.0f, fh = (float)(rc.bottom - rc.top) - 1.0f;
        Gdiplus::GraphicsPath bp;
        bp.AddArc(fx, fy, 2 * rr, 2 * rr, 180, 90);
        bp.AddArc(fx + fw - 2 * rr, fy, 2 * rr, 2 * rr, 270, 90);
        bp.AddArc(fx + fw - 2 * rr, fy + fh - 2 * rr, 2 * rr, 2 * rr, 0, 90);
        bp.AddArc(fx, fy + fh - 2 * rr, 2 * rr, 2 * rr, 90, 90);
        bp.CloseFigure();
        Gdiplus::SolidBrush fill(Gdiplus::Color(255, GetRValue(bgCol), GetGValue(bgCol), GetBValue(bgCol)));
        gx.FillPath(&fill, &bp);
        Gdiplus::Pen edge(Gdiplus::Color(255, GetRValue(edgeCol), GetGValue(edgeCol), GetBValue(edgeCol)), 1.0f);
        gx.DrawPath(&edge, &bp);
    };

    static HFONT fl = nullptr, fb = nullptr;
    if (!fl) fl = CreateFontW(-(int)std::lround(11 * g.dpi), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    if (!fb) fb = CreateFontW(-(int)std::lround(13 * g.dpi), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    int m = (int)(14 * g.dpi);
    SelectObject(dc, fl);
    SetTextColor(dc, wvb::InkDim);
    RECT lr{ m, (int)(10 * g.dpi), w - m, (int)(28 * g.dpi) };
    DrawTextW(dc, L"Name", -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT nameBox{ m, (int)(32 * g.dpi), w - m, (int)(32 * g.dpi) + (int)(28 * g.dpi) };
    drawBox(nameBox, RGB(0x10, 0x10, 0x10), RGB(0x4a, 0x4a, 0x4a));

    RECT fr = g_bmPop.folderR;
    RECT dr = g_bmPop.doneR, rr = g_bmPop.remR;
    bool fhot = g_bmPop.hot == 1;
    if (g_bmPop.newFolder) {
        drawBox(fr, RGB(0x10, 0x10, 0x10), RGB(0x4a, 0x4a, 0x4a));
    } else {
        COLORREF fc = fhot ? RGB(0x38, 0x38, 0x38) : RGB(0x22, 0x22, 0x22);
        drawBox(fr, fc, RGB(0x4a, 0x4a, 0x4a));
        SelectObject(dc, fb);
        SetTextColor(dc, wvb::Ink);
        RECT flr{ fr.left + (int)(10 * g.dpi), fr.top, fr.right - (int)(24 * g.dpi), fr.bottom };
        const wchar_t* fname = g_bmPop.folder.empty() ? L"Bookmarks bar" : g_bmPop.folder.c_str();
        DrawTextW(dc, fname, -1, &flr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, WebGlyphFont(9));
        SetTextColor(dc, wvb::InkDim);
        RECT cr{ fr.right - (int)(20 * g.dpi), fr.top, fr.right - (int)(4 * g.dpi), fr.bottom };
        DrawTextW(dc, L"\uE70D", -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    auto Btn = [&](const RECT& b, const wchar_t* label, bool accent, bool hot) {
        COLORREF bg = accent ? (hot ? RGB(0x2b, 0x93, 0xff) : wvb::Blue)
                             : (hot ? RGB(0x38, 0x38, 0x38) : RGB(0x22, 0x22, 0x22));
        COLORREF ed = accent ? bg : RGB(0x4a, 0x4a, 0x4a);
        drawBox(b, bg, ed);
        SelectObject(dc, fb);
        SetTextColor(dc, accent ? RGB(0xff, 0xff, 0xff) : wvb::Ink);
        RECT tr = b;
        tr.top -= 1; tr.bottom -= 1;
        DrawTextW(dc, label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    };
    Btn(dr, L"Done", true, g_bmPop.hot == 2);
    if (g_bmPop.target) Btn(rr, L"Remove", false, g_bmPop.hot == 3);
}
static LRESULT CALLBACK BmPopProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        if (r.right > 0 && r.bottom > 0) {
            EnsureBmPopBack(dc, r.right, r.bottom);
            BmPopPaint(g_bmpopdc, r.right, r.bottom);
            BitBlt(dc, 0, 0, r.right, r.bottom, g_bmpopdc, 0, 0, SRCCOPY);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hot = PtInRect(&g_bmPop.folderR, p) ? 1
                : PtInRect(&g_bmPop.doneR, p) ? 2
                : (g_bmPop.target && PtInRect(&g_bmPop.remR, p)) ? 3 : 0;
        if (hot != g_bmPop.hot) {
            g_bmPop.hot = hot;
            if (hot) TrackLeave(h);                  // the leave that clears the tile has to be asked for
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_bmPop.hot) { g_bmPop.hot = 0; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_SETFOCUS:
        if (g_bmPop.edit) {
            SetFocus(g_bmPop.edit);
            SendMessageW(g_bmPop.edit, EM_SETSEL, 0, -1);
        }
        return 0;
    case WM_LBUTTONUP: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (PtInRect(&g_bmPop.doneR, p)) { BmPopCommit(); return 0; }
        if (g_bmPop.target && PtInRect(&g_bmPop.remR, p)) {
            unsigned long long id = g_bmPop.target;
            BmPopDestroy();
            for (size_t i = 0; i < g_bm.size(); i++) if (g_bm[i].id == id) { BmRemoveAt((int)i); break; }
            return 0;
        }
        if (PtInRect(&g_bmPop.folderR, p) && !g_bmPop.newFolder) {   // the folder menu: the bar
            HMENU mm = CreatePopupMenu();                            // itself, every folder with
            if (mm) {                                                // its mark, and the new-folder road
                std::vector<std::wstring> fl = BmAllFolders();
                AppendMenuW(mm, MF_STRING | (g_bmPop.folder.empty() ? MF_CHECKED : 0), 1, L"Bookmarks bar");
                for (size_t i = 0; i < fl.size(); i++)
                    AppendMenuW(mm, MF_STRING | (g_bmPop.folder == fl[i] ? MF_CHECKED : 0),
                                10 + (UINT)i, fl[i].c_str());
                AppendMenuW(mm, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(mm, MF_STRING, 2, L"New folder\u2026");
                RECT fr = g_bmPop.folderR;       // the anchor is client geometry: read it before
                POINT a{ fr.left, fr.bottom };   // anything that could close the bubble under it
                ClientToScreen(h, &a);
                g_bmPop.menuUp = true;           // menuUp set BEFORE foreground change!
                SetForegroundWindow(h);
                int c = TrackPopupMenu(mm, TPM_RETURNCMD | TPM_RIGHTBUTTON, a.x, a.y, 0, h, nullptr);
                g_bmPop.menuUp = false;
                DestroyMenu(mm);
                if (c == 1) { g_bmPop.folder.clear(); InvalidateRect(h, nullptr, FALSE); }
                else if (c == 2) {
                    g_bmPop.newFolder = true;
                    int feh = (int)(20 * g.dpi);
                    int fey = g_bmPop.folderR.top + (g_bmPop.folderR.bottom - g_bmPop.folderR.top - feh) / 2;
                    int fex = g_bmPop.folderR.left + (int)(6 * g.dpi);
                    int few = g_bmPop.folderR.right - g_bmPop.folderR.left - (int)(12 * g.dpi);
                    g_bmPop.fedit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                                    fex, fey, few, feh,
                                                    h, nullptr, g.hinst, nullptr);
                    if (g_bmPop.fedit) {
                        SendMessageW(g_bmPop.fedit, WM_SETFONT, (WPARAM)g_webEditFont, TRUE);
                        SendMessageW(g_bmPop.fedit, EM_SETMARGIN, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                                     MAKELPARAM((int)(2 * g.dpi), (int)(2 * g.dpi)));
                        g_bmFEditPrev = (WNDPROC)SetWindowLongPtrW(g_bmPop.fedit, GWLP_WNDPROC,
                                                                   (LONG_PTR)BmEditProc);
                        SetFocus(g_bmPop.fedit);
                        InvalidateRect(h, nullptr, FALSE);
                    } else g_bmPop.newFolder = false;
                } else if (c >= 10 && (size_t)(c - 10) < fl.size()) {
                    g_bmPop.folder = fl[(size_t)(c - 10)];
                    InvalidateRect(h, nullptr, FALSE);
                }
                if (g_bmPop.h == h) SetForegroundWindow(h);
            }
            return 0;
        }
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        HDC cdc = (HDC)wp;
        SetTextColor(cdc, RGB(0xe0, 0xe0, 0xe0));
        SetBkColor(cdc, RGB(0x10, 0x10, 0x10));
        static HBRUSH b = CreateSolidBrush(RGB(0x10, 0x10, 0x10));
        return (LRESULT)b;
    }
    case WM_ACTIVATE:                              // a click anywhere outside saves, Chrome's way -
        if (LOWORD(wp) == WA_INACTIVE && g_bmPop.h == h && !g_bmPop.newFolder &&   // but never while
            !g_bmPop.menuUp) BmPopCommit();        // the bubble's own menu or a folder name is up
        return 0;
    case WM_CLOSE: BmPopDestroy(); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void BmBubbleOpen(unsigned long long id) {
    if (!g_webOn || !g_wstrip) return;
    BmPopDestroy();                                // a fresh bubble, whatever stood before
    g_bmPop.target = id;
    if (id) {
        for (const Bm& b : g_bm) if (b.id == id) {
            g_bmPop.url = b.url; g_bmPop.title = b.title; g_bmPop.folder = b.folder;
            break;
        }
        if (g_bmPop.url.empty()) return;           // the item vanished under its own menu
    } else {
        WebTab* t = WebCur();
        if (!t || t->url.empty() || g_webFail) return;
        g_bmPop.url = t->url; g_bmPop.title = t->title;
    }
    int W = (int)(320 * g.dpi), H = (int)(176 * g.dpi);
    POINT a{ g_wbR[WB_STAR].left, g_wbR[WB_STAR].bottom }, b{ g_wbR[WB_STAR].right, g_wbR[WB_STAR].top };
    ClientToScreen(g_wstrip, &a); ClientToScreen(g_wstrip, &b);
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(MonitorFromWindow(g_wstrip, MONITOR_DEFAULTTONEAREST), &mi);
    int x = std::clamp((int)b.x - W, (int)mi.rcWork.left, max((int)mi.rcWork.left, (int)mi.rcWork.right - W));
    int y = a.y + (int)(4 * g.dpi);
    if (y + H > mi.rcWork.bottom) y = max((int)mi.rcWork.top, (int)a.y - (int)(4 * g.dpi) - H);
    HWND hw = CreateWindowExW(WS_EX_TOOLWINDOW, L"DocsyBmPop", L"", WS_POPUP, x, y, W, H,
                              g.main, nullptr, g.hinst, nullptr);
    if (!hw) return;
    int m = (int)(14 * g.dpi), bh = (int)(30 * g.dpi);
    RECT nameBox{ m, (int)(32 * g.dpi), W - m, (int)(32 * g.dpi) + (int)(28 * g.dpi) };
    g_bmPop.folderR = { m, (int)(72 * g.dpi), W - m, (int)(72 * g.dpi) + bh };
    g_bmPop.doneR = { W - m - (int)(92 * g.dpi), H - m - bh, W - m, H - m };
    g_bmPop.remR = { m, H - m - bh, m + (int)(92 * g.dpi), H - m };
    g_bmPop.h = hw;
    int eh = (int)(20 * g.dpi);
    int ey = nameBox.top + (nameBox.bottom - nameBox.top - eh) / 2;
    int ex = nameBox.left + (int)(6 * g.dpi);
    int ew = nameBox.right - nameBox.left - (int)(12 * g.dpi);
    g_bmPop.edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                   ex, ey, ew, eh,
                                   hw, nullptr, g.hinst, nullptr);
    if (g_bmPop.edit) {
        SendMessageW(g_bmPop.edit, WM_SETFONT, (WPARAM)g_webEditFont, TRUE);
        SendMessageW(g_bmPop.edit, EM_SETMARGIN, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                     MAKELPARAM((int)(2 * g.dpi), (int)(2 * g.dpi)));
        g_bmEditPrev = (WNDPROC)SetWindowLongPtrW(g_bmPop.edit, GWLP_WNDPROC, (LONG_PTR)BmEditProc);
        if (g_bmPop.target)                           // an existing bookmark wears its OWN name:
            SetWindowTextW(g_bmPop.edit, g_bmPop.title.c_str());   // an icon-only row re-opens
        else                                          // with an empty field, never a host name
            SetWindowTextW(g_bmPop.edit,              // the click-away would write right back
                           (g_bmPop.title.empty() ? BmHostOf(g_bmPop.url) : g_bmPop.title).c_str());
    }
    ShowWindow(hw, SW_SHOW);
    if (g_bmPop.edit) {
        SetFocus(g_bmPop.edit);
        SendMessageW(g_bmPop.edit, EM_SETSEL, 0, -1);
    }
}

// ---- the star ------------------------------------------------------------

static void BmStarClick() {                        // saved page: bubble opens to edit or remove;
    WebTab* t = WebCur();                          // unsaved: the bubble opens, name prefilled
    if (!t || t->url.empty() || g_webFail) return;
    int i = BmFindUrl(t->url);
    if (i >= 0) BmBubbleOpen(g_bm[i].id);
    else BmBubbleOpen(0);
}
