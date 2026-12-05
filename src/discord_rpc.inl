#pragma once
// ---------------- Discord Rich Presence ----------------
// Speaks Discord's local IPC named pipe (\\.\pipe\discord-ipc-0..9) directly
// with native Win32 pipes + WinHTTP (zero external SDK DLLs). Displays:
//   - PDF filename (details)
//   - Page X of Y (state)
//   - Elapsed reading time per open PDF (timestamps.start)
//   - Rendered page-1 square thumbnail uploaded over HTTPS & cached by file
//     identity (path + size + mtime) in %LocalAppData%\Docsy\AI\discord_thumbs.txt.

#include <atomic>
#include <chrono>
#include <ctime>

#ifndef DISCORD_APP_ID
#define DISCORD_APP_ID "1547881478774595705"
#endif

enum { DR_TIMER_DEBOUNCE = 4750, DR_TIMER_KEEPALIVE = 4751 };

struct DiscordWant {
    bool active = false;
    int docId = 0;
    int curPage = 1;
    int totalPages = 0;
    long long startEpoch = 0;
    std::wstring path;
    std::wstring name;
    std::string cacheKey;
    float pw0 = 612.f, ph0 = 792.f;
    int rot0 = 0, flip0 = 0;
    winrt::agile_ref<PdfDocument> doc{ nullptr };
};

struct DiscordUploadJob {
    std::string cacheKey;
    std::wstring path;
    float pw0 = 612.f, ph0 = 792.f;
    int rot0 = 0, flip0 = 0;
    winrt::agile_ref<PdfDocument> doc{ nullptr };
};

static std::mutex g_drM;
static std::condition_variable g_drCv;
static std::condition_variable g_duCv;
static bool g_drStarted = false;
static bool g_drQuit = false;
static bool g_drDirty = false;
static DiscordWant g_drWant;
static std::vector<DiscordUploadJob> g_duQ;
static std::unordered_map<std::string, std::string> g_drUrls;   // cacheKey -> https url
static std::set<std::string> g_duTried;                         // cacheKeys attempted this run
static std::string g_drSmallImg;                                // app art asset or icon URL
static std::string g_drSmallText = "Kindle";
static bool g_drCacheLoaded = false;
static HANDLE g_drThread = nullptr;
static HANDLE g_duThread = nullptr;

static std::mutex g_drHttpM;
static HINTERNET g_drHttpReq = nullptr;

// Truncates UTF-8 text on codepoint boundaries so Discord's 128-char limits
// are never exceeded or split mid-character; pads 1-char names to >= 2 chars.
static std::string DiscordClampUtf8(std::string s, size_t maxBytes = 120) {
    if (s.size() > maxBytes) {
        size_t cut = maxBytes > 3 ? maxBytes - 3 : maxBytes;
        while (cut > 0 && (((unsigned char)s[cut]) & 0xC0) == 0x80) cut--;
        s.resize(cut);
        if (maxBytes > 3) s += "...";
    }
    if (s.size() == 1) s += " ";
    return s;
}

static std::string DiscordCacheKey(const std::wstring& path) {
    if (path.empty()) return "";
    std::wstring low = path;
    for (wchar_t& c : low) c = (wchar_t)towlower(c);
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    unsigned long long sz = 0, mw = 0;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) {
        sz = ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        mw = ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
    }
    std::string raw = WxU(low) + "|" + std::to_string(sz) + "|" + std::to_string(mw);
    unsigned long long h = 14695981039346656037ULL;
    for (unsigned char c : raw) { h ^= c; h *= 1099511628211ULL; }
    char buf[24];
    snprintf(buf, sizeof buf, "%016llx", h);
    return buf;
}

static std::wstring DiscordCachePath() {
    return WxAppDataDir(L"AI") + L"\\discord_thumbs_v2.txt";
}

static void DiscordCacheLoadLocked() {
    if (g_drCacheLoaded) return;
    g_drCacheLoaded = true;
    HANDLE f = CreateFileW(DiscordCachePath().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz{};
    if (GetFileSizeEx(f, &sz) && sz.QuadPart > 0 && sz.QuadPart < (4LL << 20)) {
        std::string txt((size_t)sz.QuadPart, '\0');
        DWORD got = 0;
        if (ReadFile(f, txt.data(), (DWORD)txt.size(), &got, nullptr)) {
            txt.resize(got);
            size_t pos = 0;
            while (pos < txt.size()) {
                size_t nl = txt.find('\n', pos);
                if (nl == std::string::npos) nl = txt.size();
                std::string line = txt.substr(pos, nl - pos);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                size_t tab = line.find('\t');
                if (tab != std::string::npos && tab > 0 && tab + 1 < line.size()) {
                    std::string k = line.substr(0, tab);
                    std::string u = line.substr(tab + 1);
                    if (u.rfind("https://", 0) == 0) g_drUrls[k] = u;
                }
                pos = nl + 1;
            }
        }
    }
    CloseHandle(f);
}

static void DiscordCacheSaveLocked() {
    std::string out;
    size_t skip = g_drUrls.size() > 500 ? g_drUrls.size() - 500 : 0;
    size_t i = 0;
    for (auto& kv : g_drUrls) {
        if (i++ < skip) continue;
        out += kv.first + "\t" + kv.second + "\n";
    }
    HANDLE f = CreateFileW(DiscordCachePath().c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    if (!out.empty()) WriteFile(f, out.data(), (DWORD)out.size(), &wr, nullptr);
    CloseHandle(f);
}

// Renders page 0 zoomed-to-fill a 512x512 square (cover fit with an upper-third
// vertical bias so book titles near the top remain framed, zero dark bars).
static bool DiscordRenderCoverJpg(const DiscordUploadJob& job, std::vector<BYTE>& out) {
    out.clear();
    double rw0 = (job.rot0 & 1) ? job.ph0 : job.pw0;
    double rh0 = (job.rot0 & 1) ? job.pw0 : job.ph0;
    if (rw0 <= 0) rw0 = 612.0;
    if (rh0 <= 0) rh0 = 792.0;
    const int kCanvas = 512;
    double scale = (double)kCanvas / min(rw0, rh0);
    int pw = std::clamp((int)std::lround(rw0 * scale), kCanvas, 2048);
    int ph = std::clamp((int)std::lround(rh0 * scale), kCanvas, 2048);

    HBITMAP hb = RenderEx(job.path, job.doc, 0, pw, ph, job.rot0, job.flip0);
    if (!hb) return false;

    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), kCanvas, -kCanvas, 1, 32, BI_RGB };
    void* bits = nullptr;
    HDC tdc = GetDC(nullptr);
    HDC ddc = tdc ? CreateCompatibleDC(tdc) : nullptr;
    HDC sdc = tdc ? CreateCompatibleDC(tdc) : nullptr;
    HBITMAP dib = ddc ? CreateDIBSection(ddc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (tdc) ReleaseDC(nullptr, tdc);
    if (!ddc || !sdc || !dib || !bits) {
        if (dib) DeleteObject(dib);
        if (sdc) DeleteDC(sdc);
        if (ddc) DeleteDC(ddc);
        DeleteObject(hb);
        return false;
    }

    HGDIOBJ od = SelectObject(ddc, dib);
    HGDIOBJ osel = SelectObject(sdc, hb);
    int sx = max(0, (pw - kCanvas) / 2);
    int sy = max(0, (ph - kCanvas) / 3);
    BitBlt(ddc, 0, 0, kCanvas, kCanvas, sdc, sx, sy, SRCCOPY);
    SelectObject(sdc, osel); DeleteDC(sdc);
    DeleteObject(hb);

    CLSID jpg{}; bool haveJpg = false; UINT cnt = 0, bytes = 0;
    Gdiplus::GetImageEncodersSize(&cnt, &bytes);
    if (bytes) {
        std::vector<BYTE> ebuf(bytes);
        auto* enc = (Gdiplus::ImageCodecInfo*)ebuf.data();
        Gdiplus::GetImageEncoders(cnt, bytes, enc);
        for (UINT e = 0; e < cnt; e++)
            if (!lstrcmpW(enc[e].MimeType, L"image/jpeg")) { jpg = enc[e].Clsid; haveJpg = true; break; }
    }

    bool ok = false;
    IStream* os = nullptr;
    if (haveJpg && CreateStreamOnHGlobal(nullptr, TRUE, &os) == S_OK) {
        static const GUID kQuality = { 0x1d5be4b5, 0xfa4a, 0x452d, { 0x9c, 0xdd, 0x5d, 0xb3, 0x51, 0x05, 0xe7, 0xeb } };
        ULONG q = 90;
        Gdiplus::EncoderParameters ep{};
        ep.Count = 1;
        ep.Parameter[0].Guid = kQuality;
        ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
        ep.Parameter[0].NumberOfValues = 1;
        ep.Parameter[0].Value = &q;
        {
            Gdiplus::Bitmap bm(kCanvas, kCanvas, kCanvas * 4, PixelFormat32bppRGB, (BYTE*)bits);
            ok = bm.Save(os, &jpg, &ep) == Gdiplus::Ok;
        }
        if (ok) {
            LARGE_INTEGER z0{};
            os->Seek(z0, STREAM_SEEK_SET, nullptr);
            STATSTG st{};
            if (os->Stat(&st, STATFLAG_NONAME) == S_OK && st.cbSize.QuadPart > 0 && st.cbSize.QuadPart < (16ULL << 20)) {
                out.resize((size_t)st.cbSize.QuadPart);
                ULONG rd = 0;
                ok = os->Read(out.data(), (ULONG)out.size(), &rd) == S_OK && rd == out.size();
            } else ok = false;
        }
        os->Release();
    }

    SelectObject(ddc, od); DeleteDC(ddc); DeleteObject(dib);
    return ok && !out.empty();
}

static bool DiscordHttpMultipart(const wchar_t* host, const wchar_t* path,
                                 const std::vector<std::pair<std::string, std::string>>& fields,
                                 const char* fileField, const char* fileName, const char* mimeType,
                                 const std::vector<BYTE>& fileBytes, std::string& respBody) {
    respBody.clear();
    {
        std::lock_guard<std::mutex> lk(g_drM);
        if (g_drQuit) return false;
    }
    const std::string boundary = "----DocsyThumbBoundary8e3a1f9c";
    std::string body;
    body.reserve(fileBytes.size() + 1024);
    for (auto& f : fields) {
        body += "--" + boundary + "\r\n";
        body += "Content-Disposition: form-data; name=\"" + f.first + "\"\r\n\r\n";
        body += f.second + "\r\n";
    }
    body += "--" + boundary + "\r\n";
    body += std::string("Content-Disposition: form-data; name=\"") + fileField + "\"; filename=\"" + fileName + "\"\r\n";
    body += std::string("Content-Type: ") + mimeType + "\r\n\r\n";
    body.append((const char*)fileBytes.data(), fileBytes.size());
    body += "\r\n--" + boundary + "--\r\n";

    HINTERNET sess = WinHttpOpen(L"Docsy/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!sess) sess = WinHttpOpen(L"Docsy/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!sess) return false;
    WinHttpSetTimeouts(sess, 5000, 5000, 10000, 15000);

    HINTERNET conn = WinHttpConnect(sess, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"POST", path, nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (!req) {
        if (conn) WinHttpCloseHandle(conn);
        WinHttpCloseHandle(sess);
        return false;
    }

    {
        std::lock_guard<std::mutex> hl(g_drHttpM);
        std::lock_guard<std::mutex> ql(g_drM);
        if (g_drQuit) {
            WinHttpCloseHandle(req);
            WinHttpCloseHandle(conn);
            WinHttpCloseHandle(sess);
            return false;
        }
        g_drHttpReq = req;
    }

    std::wstring hdr = L"Content-Type: multipart/form-data; boundary=" + WxW(boundary) + L"\r\n";
    BOOL sent = WinHttpSendRequest(req, hdr.c_str(), (DWORD)hdr.size(),
                                   (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0);
    BOOL recvd = sent && WinHttpReceiveResponse(req, nullptr);
    DWORD status = 0, slen = sizeof status;
    if (recvd) WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                   WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
    if (recvd && status >= 200 && status < 300) {
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(req, &avail) && avail > 0) {
            size_t cur = respBody.size();
            if (cur + avail > (1 << 20)) break;
            respBody.resize(cur + avail);
            DWORD rd = 0;
            if (!WinHttpReadData(req, respBody.data() + cur, avail, &rd)) { respBody.resize(cur); break; }
            respBody.resize(cur + rd);
        }
    }

    HINTERNET closeMe = nullptr;
    {
        std::lock_guard<std::mutex> hl(g_drHttpM);
        closeMe = g_drHttpReq;
        g_drHttpReq = nullptr;
    }
    if (closeMe) WinHttpCloseHandle(closeMe);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(sess);
    return recvd && status >= 200 && status < 300 && !respBody.empty();
}

static bool DiscordValidHttpsUrl(const std::string& u) {
    if (u.rfind("https://", 0) != 0 || u.size() < 12 || u.size() > 256) return false;
    for (unsigned char c : u) if (c <= 0x20 || c == '<' || c == '>' || c == '"') return false;
    return true;
}

static std::string DiscordUploadCover(const std::vector<BYTE>& jpg) {
    std::string resp;
    if (DiscordHttpMultipart(L"catbox.moe", L"/user/api.php",
                             { { "reqtype", "fileupload" } },
                             "fileToUpload", "cover.jpg", "image/jpeg", jpg, resp)) {
        while (!resp.empty() && (resp.back() == '\r' || resp.back() == '\n' || resp.back() == ' ')) resp.pop_back();
        size_t s = 0;
        while (s < resp.size() && (resp[s] == ' ' || resp[s] == '\r' || resp[s] == '\n')) s++;
        if (s) resp.erase(0, s);
        if (DiscordValidHttpsUrl(resp)) return resp;
    }
    if (DiscordHttpMultipart(L"pomf.lain.la", L"/upload.php",
                             {},
                             "files[]", "cover.jpg", "image/jpeg", jpg, resp)) {
        crxk::J j;
        if (crxk::JParse(resp, j) && j.t == 'o') {
            const crxk::J* files = j.get("files");
            if (files && files->t == 'a' && !files->a.empty() && files->a[0].t == 'o') {
                const crxk::J* u = files->a[0].get("url");
                if (u && u->t == 's' && DiscordValidHttpsUrl(u->s)) return u->s;
            }
        }
    }
    return "";
}

static bool DiscordHttpGet(const wchar_t* host, const wchar_t* path, std::string& respBody) {
    respBody.clear();
    {
        std::lock_guard<std::mutex> lk(g_drM);
        if (g_drQuit) return false;
    }
    HINTERNET sess = WinHttpOpen(L"Docsy/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!sess) sess = WinHttpOpen(L"Docsy/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!sess) return false;
    WinHttpSetTimeouts(sess, 4000, 4000, 5000, 6000);
    HINTERNET conn = WinHttpConnect(sess, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (!req) {
        if (conn) WinHttpCloseHandle(conn);
        WinHttpCloseHandle(sess);
        return false;
    }
    {
        std::lock_guard<std::mutex> hl(g_drHttpM);
        std::lock_guard<std::mutex> ql(g_drM);
        if (g_drQuit) {
            WinHttpCloseHandle(req);
            WinHttpCloseHandle(conn);
            WinHttpCloseHandle(sess);
            return false;
        }
        g_drHttpReq = req;
    }
    BOOL sent = WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0);
    BOOL recvd = sent && WinHttpReceiveResponse(req, nullptr);
    DWORD status = 0, slen = sizeof status;
    if (recvd) WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                   WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
    if (recvd && status >= 200 && status < 300) {
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(req, &avail) && avail > 0) {
            size_t cur = respBody.size();
            if (cur + avail > (1 << 20)) break;
            respBody.resize(cur + avail);
            DWORD rd = 0;
            if (!WinHttpReadData(req, respBody.data() + cur, avail, &rd)) { respBody.resize(cur); break; }
            respBody.resize(cur + rd);
        }
    }
    HINTERNET closeMe = nullptr;
    {
        std::lock_guard<std::mutex> hl(g_drHttpM);
        closeMe = g_drHttpReq;
        g_drHttpReq = nullptr;
    }
    if (closeMe) WinHttpCloseHandle(closeMe);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(sess);
    return recvd && status >= 200 && status < 300 && !respBody.empty();
}

static void DiscordResolveAppAsset() {
    std::string img, name = "Kindle", resp;
    std::wstring appIdW = WxW(std::string(DISCORD_APP_ID));
    std::wstring pAssets = L"/api/v10/oauth2/applications/" + appIdW + L"/assets";
    std::wstring pRpc = L"/api/v10/applications/" + appIdW + L"/rpc";
    if (DiscordHttpGet(L"discord.com", pAssets.c_str(), resp)) {
        crxk::J j;
        if (crxk::JParse(resp, j) && j.t == 'a' && !j.a.empty() && j.a[0].t == 'o') {
            const crxk::J* nm = j.a[0].get("name");
            if (nm && nm->t == 's' && !nm->s.empty()) img = nm->s;
        }
    }
    if (DiscordHttpGet(L"discord.com", pRpc.c_str(), resp)) {
        crxk::J j;
        if (crxk::JParse(resp, j) && j.t == 'o') {
            const crxk::J* nm = j.get("name");
            if (nm && nm->t == 's' && !nm->s.empty()) name = nm->s;
            if (img.empty()) {
                const crxk::J* ic = j.get("icon");
                if (ic && ic->t == 's' && !ic->s.empty())
                    img = std::string("https://cdn.discordapp.com/app-icons/") +
                          DISCORD_APP_ID + "/" + ic->s + ".png";
            }
        }
    }
    if (!img.empty()) {
        std::lock_guard<std::mutex> lk(g_drM);
        g_drSmallImg = img;
        g_drSmallText = DiscordClampUtf8(name);
        g_drDirty = true;
        g_drCv.notify_one();
    }
}

static DWORD WINAPI DiscordUploadWorker(LPVOID) {
    try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
    DiscordResolveAppAsset();
    for (;;) {
        DiscordUploadJob job;
        {
            std::unique_lock<std::mutex> lk(g_drM);
            g_duCv.wait(lk, [] { return g_drQuit || !g_duQ.empty(); });
            if (g_drQuit) break;
            job = std::move(g_duQ.back());     // newest document first
            g_duQ.pop_back();
            if (g_drUrls.count(job.cacheKey)) continue;
        }
        std::vector<BYTE> jpg;
        if (!DiscordRenderCoverJpg(job, jpg)) continue;
        std::string url = DiscordUploadCover(jpg);
        if (url.empty()) continue;
        {
            std::lock_guard<std::mutex> lk(g_drM);
            if (g_drQuit) break;
            g_drUrls[job.cacheKey] = url;
            DiscordCacheSaveLocked();
            g_drDirty = true;
        }
        g_drCv.notify_one();
    }
    return 0;
}

static bool DiscordPipeWriteFrame(HANDLE pipe, uint32_t op, const std::string& json) {
    if (pipe == INVALID_HANDLE_VALUE) return false;
    uint32_t hdr[2] = { op, (uint32_t)json.size() };
    std::string pkt;
    pkt.reserve(8 + json.size());
    pkt.append((const char*)hdr, 8);
    pkt.append(json);
    DWORD sent = 0;
    while (sent < pkt.size()) {
        DWORD wr = 0;
        if (!WriteFile(pipe, pkt.data() + sent, (DWORD)(pkt.size() - sent), &wr, nullptr) || !wr)
            return false;
        sent += wr;
    }
    return true;
}

static bool DiscordPipeReadFrame(HANDLE pipe, uint32_t& op, std::string& out) {
    out.clear();
    uint32_t hdr[2]{};
    DWORD rd = 0;
    if (!ReadFile(pipe, hdr, 8, &rd, nullptr) || rd != 8) return false;
    op = hdr[0];
    uint32_t len = hdr[1];
    if (len > (1u << 20)) return false;
    out.resize(len);
    DWORD got = 0;
    while (got < len) {
        DWORD n = 0;
        if (!ReadFile(pipe, out.data() + got, len - got, &n, nullptr) || !n) return false;
        got += n;
    }
    return true;
}

static void DiscordPipeDrain(HANDLE& pipe) {
    while (pipe != INVALID_HANDLE_VALUE) {
        DWORD avail = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) {
            CloseHandle(pipe);
            pipe = INVALID_HANDLE_VALUE;
            return;
        }
        if (avail < 8) break;
        uint32_t op = 0;
        std::string body;
        if (!DiscordPipeReadFrame(pipe, op, body)) {
            CloseHandle(pipe);
            pipe = INVALID_HANDLE_VALUE;
            return;
        }
        if (op == 2) {   // CLOSE
            CloseHandle(pipe);
            pipe = INVALID_HANDLE_VALUE;
            return;
        }
        if (op == 3) {   // PING -> PONG
            if (!DiscordPipeWriteFrame(pipe, 4, body)) {
                CloseHandle(pipe);
                pipe = INVALID_HANDLE_VALUE;
                return;
            }
        }
    }
}

static HANDLE DiscordPipeConnect(const std::atomic<bool>& quit) {
    for (int slot = 0; slot < 10; slot++) {
        if (quit.load()) return INVALID_HANDLE_VALUE;
        wchar_t name[40];
        swprintf_s(name, L"\\\\.\\pipe\\discord-ipc-%d", slot);
        HANDLE p = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (p == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY) {
            if (WaitNamedPipeW(name, 150))
                p = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        }
        if (p == INVALID_HANDLE_VALUE) continue;
        std::string hs = std::string("{\"v\":1,\"client_id\":\"") + DISCORD_APP_ID + "\"}";
        if (!DiscordPipeWriteFrame(p, 0, hs)) { CloseHandle(p); continue; }
        bool ready = false;
        for (int ms = 0; ms < 1500 && !quit.load(); ms += 25) {
            DWORD avail = 0;
            if (!PeekNamedPipe(p, nullptr, 0, nullptr, &avail, nullptr)) break;
            if (avail >= 8) {
                uint32_t op = 0; std::string body;
                if (DiscordPipeReadFrame(p, op, body) && op == 1) {
                    crxk::J j;
                    if (crxk::JParse(body, j) && j.t == 'o') {
                        const crxk::J* evt = j.get("evt");
                        if (!evt || evt->t != 's' || evt->s != "ERROR") ready = true;
                    } else {
                        ready = true;
                    }
                }
                break;
            }
            Sleep(25);
        }
        if (ready) return p;
        CloseHandle(p);
    }
    return INVALID_HANDLE_VALUE;
}

static std::string DiscordBuildActivityJson(const DiscordWant& w, const std::string& thumbUrl,
                                            const std::string& smallImg, const std::string& smallText,
                                            unsigned long long nonce) {
    DWORD pid = GetCurrentProcessId();
    if (!w.active) {
        return "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(pid) +
               "},\"nonce\":\"" + std::to_string(nonce) + "\"}";
    }
    std::string details = DiscordClampUtf8(WxU(w.name.empty() ? std::wstring(L"PDF Document") : w.name));
    std::string state = "Page " + std::to_string(max(1, w.curPage)) + " of " + std::to_string(max(1, w.totalPages));
    std::string act = "{\"details\":" + WxJsonStr(details) +
                      ",\"state\":" + WxJsonStr(state);
    if (w.startEpoch > 0)
        act += ",\"timestamps\":{\"start\":" + std::to_string(w.startEpoch) + "}";
    std::string largeImg = !thumbUrl.empty() ? thumbUrl : smallImg;
    if (!largeImg.empty()) {
        std::string lt = DiscordClampUtf8(
            WxU(w.name.empty() ? std::wstring(L"PDF") : w.name) + " (" +
            std::to_string(w.totalPages) + (w.totalPages == 1 ? " page)" : " pages)"));
        act += ",\"assets\":{\"large_image\":" + WxJsonStr(largeImg) +
               ",\"large_text\":" + WxJsonStr(lt);
        if (!thumbUrl.empty() && !smallImg.empty()) {
            act += ",\"small_image\":" + WxJsonStr(smallImg) +
                   ",\"small_text\":" + WxJsonStr(smallText.empty() ? std::string("Kindle") : smallText);
        }
        act += "}";
    }
    act += "}";
    return "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(pid) +
           ",\"activity\":" + act + "},\"nonce\":\"" + std::to_string(nonce) + "\"}";
}

static std::atomic<bool> g_drQuitFast{ false };

static DWORD WINAPI DiscordIpcWorker(LPVOID) {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    std::string lastSig;
    unsigned long long nonce = 1;
    for (;;) {
        DiscordWant want;
        std::string thumbUrl, smallImg, smallText;
        bool shouldSend = false;
        bool quitting = false;
        {
            std::unique_lock<std::mutex> lk(g_drM);
            g_drCv.wait_for(lk, std::chrono::seconds(10), [] { return g_drQuit || g_drDirty; });
            quitting = g_drQuit;
            if (!quitting) {
                bool wasDirty = g_drDirty;
                if (wasDirty || (pipe == INVALID_HANDLE_VALUE && g_drWant.active)) {
                    g_drDirty = false;
                    want = g_drWant;
                    smallImg = g_drSmallImg;
                    smallText = g_drSmallText;
                    if (want.active && !want.cacheKey.empty()) {
                        auto it = g_drUrls.find(want.cacheKey);
                        if (it != g_drUrls.end()) thumbUrl = it->second;
                    }
                    shouldSend = wasDirty || want.active;
                }
            }
        }
        if (quitting) {
            if (pipe != INVALID_HANDLE_VALUE) {
                DiscordWant clr{};
                clr.active = false;
                DiscordPipeWriteFrame(pipe, 1, DiscordBuildActivityJson(clr, "", "", "", ++nonce));
                DiscordPipeWriteFrame(pipe, 2, "{}");
                CloseHandle(pipe);
                pipe = INVALID_HANDLE_VALUE;
            }
            break;
        }

        if (pipe != INVALID_HANDLE_VALUE) DiscordPipeDrain(pipe);
        if (pipe == INVALID_HANDLE_VALUE && (shouldSend || want.active)) {
            pipe = DiscordPipeConnect(g_drQuitFast);
            lastSig.clear();
            if (pipe != INVALID_HANDLE_VALUE && !shouldSend) {
                std::lock_guard<std::mutex> lk(g_drM);
                want = g_drWant;
                smallImg = g_drSmallImg;
                smallText = g_drSmallText;
                if (want.active && !want.cacheKey.empty()) {
                    auto it = g_drUrls.find(want.cacheKey);
                    if (it != g_drUrls.end()) thumbUrl = it->second;
                }
                shouldSend = want.active;
            }
        }
        if (shouldSend && pipe != INVALID_HANDLE_VALUE) {
            std::string sig = (want.active ? "1|" : "0|") + WxU(want.name) + "|" +
                              std::to_string(want.curPage) + "|" + std::to_string(want.totalPages) + "|" +
                              std::to_string(want.startEpoch) + "|" + thumbUrl + "|" + smallImg;
            if (sig != lastSig) {
                if (DiscordPipeWriteFrame(pipe, 1, DiscordBuildActivityJson(want, thumbUrl, smallImg, smallText, ++nonce))) {
                    lastSig = sig;
                    Sleep(15);
                    DiscordPipeDrain(pipe);
                } else {
                    CloseHandle(pipe);
                    pipe = INVALID_HANDLE_VALUE;
                    lastSig.clear();
                }
            }
        }
    }
    return 0;
}

static void DiscordPresenceFlush() {
    if (g.quiet || !g_drStarted) return;
    DiscordWant w;
    DocState& D = DVF();
    if (!g_webOn && !g_editOn && D.n > 0) {
        if (D.readStart == 0) D.readStart = (long long)_time64(nullptr);
        w.active = true;
        w.docId = D.id;
        w.curPage = (D.cur >= 0 && D.cur < D.n) ? (D.cur + 1) : 1;
        w.totalPages = D.n;
        w.startEpoch = D.readStart;
        w.path = D.path;
        w.name = D.name;
        w.cacheKey = DiscordCacheKey(D.path);
        w.pw0 = !D.pw.empty() ? D.pw[0] : 612.f;
        w.ph0 = !D.ph.empty() ? D.ph[0] : 792.f;
        w.rot0 = D.prot.count(0) ? D.prot[0] : 0;
        w.flip0 = D.pflip.count(0) ? D.pflip[0] : 0;
        if (D.doc) w.doc = winrt::make_agile(D.doc);
    }

    bool wakeUpload = false;
    {
        std::lock_guard<std::mutex> lk(g_drM);
        DiscordCacheLoadLocked();
        g_drWant = w;
        g_drDirty = true;
        if (w.active && !w.cacheKey.empty() && !g_drUrls.count(w.cacheKey) && !g_duTried.count(w.cacheKey)) {
            g_duTried.insert(w.cacheKey);
            g_duQ.push_back(DiscordUploadJob{ w.cacheKey, w.path, w.pw0, w.ph0, w.rot0, w.flip0, w.doc });
            wakeUpload = true;
        }
    }
    g_drCv.notify_one();
    if (wakeUpload) g_duCv.notify_one();
}

static void DiscordPresenceNotify() {
    if (g.quiet || !g_drStarted || !g.main) return;
    SetTimer(g.main, DR_TIMER_DEBOUNCE, 180, nullptr);
}

static void DiscordPresenceKeepAlive() {
    if (g.quiet || !g_drStarted) return;
    {
        std::lock_guard<std::mutex> lk(g_drM);
        g_drDirty = true;
    }
    g_drCv.notify_one();
}

static void DiscordPresenceStart() {
    if (g.quiet || g_drStarted) return;
    {
        std::lock_guard<std::mutex> lk(g_drM);
        DiscordCacheLoadLocked();
        g_drQuit = false;
    }
    g_drQuitFast = false;
    g_drStarted = true;
    g_drThread = CreateThread(nullptr, 0, DiscordIpcWorker, nullptr, 0, nullptr);
    g_duThread = CreateThread(nullptr, 0, DiscordUploadWorker, nullptr, 0, nullptr);
    if (g.main) SetTimer(g.main, DR_TIMER_KEEPALIVE, 15000, nullptr);
    DiscordPresenceNotify();
}

static void DiscordPresenceShutdown() {
    if (!g_drStarted) return;
    g_drStarted = false;
    g_drQuitFast = true;
    if (g.main) {
        KillTimer(g.main, DR_TIMER_DEBOUNCE);
        KillTimer(g.main, DR_TIMER_KEEPALIVE);
    }
    {
        std::lock_guard<std::mutex> lk(g_drM);
        g_drQuit = true;
        g_drWant = DiscordWant{};
    }
    g_drCv.notify_all();
    g_duCv.notify_all();
    {
        std::lock_guard<std::mutex> hl(g_drHttpM);
        if (g_drHttpReq) {
            WinHttpCloseHandle(g_drHttpReq);
            g_drHttpReq = nullptr;
        }
    }
    if (g_drThread) { WaitForSingleObject(g_drThread, 1500); CloseHandle(g_drThread); g_drThread = nullptr; }
    if (g_duThread) { WaitForSingleObject(g_duThread, 1500); CloseHandle(g_duThread); g_duThread = nullptr; }
}
