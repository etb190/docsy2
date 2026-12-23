// Docsy - the Word editor's local AI relay (word_bridge.cpp).
//
// The editor mode loads the working Word app (the AI docs engine served from
// https://etb190.github.io/word/) inside the app's own WebView2. That app's AI
// runs on one fixed backend (NVIDIA Nemotron on NVIDIA's NIM gateway), and the
// gateway refuses browser calls from any origin outside NVIDIA's own - so this
// translation unit hosts the tiny loopback relay the page fetches instead
// (http://127.0.0.1:8791/v1/chat/completions, ports 8791-8799):
//
//   - the relay injects the API key (compiled in here, never shipped in the
//     web bundle; the NVIDIA_API_KEY environment variable overrides it at
//     startup, so the owner's own nvapi key can carry the bridge without
//     ever being written into a binary) and streams the upstream response
//     straight through
//   - the page probes /ai/health once and routes AI traffic to the bridge;
//     the health answer must say "bridge":"word" - that literal is what the
//     Word web app checks for (it is Word's own relay protocol)
//   - CORS + Chromium's private-network preflight are answered on every
//     request; loopback only, so nothing outside this machine can reach it
//
// The relay is a straight port of Word.exe's launcher (etb190/word), so the
// editor and the standalone Word share the exact same fixed backend.
//
// This is its own translation unit because winsock2.h must precede windows.h
// (winsock 1 conflict otherwise), and the app's main file owns its include
// order. Built alongside main.cpp; the only export is StartWordBridge().

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** the API key the bridge puts on the wire (never shipped in the web
 *  bundle; the page's own key field is a placeholder this ignores). The
 *  compiled-in guest key sat here alone until NVIDIA revoked it server-side
 *  (measured 2026-12-24: every call 403 Authorization failed while the
 *  string sat byte-identical - the second such revocation, and a fresh
 *  guest cannot be minted from this side of the wire), so the door now
 *  takes the owner's own key first: a NVIDIA_API_KEY variable in the
 *  environment, resolved once at StartWordBridge - before any connection
 *  thread can exist, so the cache is written once and only ever read after
 *  - and never compiled in (CI's self-test rides a repo secret through
 *  it). The guest key stays the fallback for the day its seat answers
 *  again. */
static const char NVIDIA_API_KEY[] =
    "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";

/** the environment's seat, folded once at startup; empty = guest rides */
static char g_bridgeKey[512];

static const char *bridgeApiKey(void) {
    return g_bridgeKey[0] ? g_bridgeKey : NVIDIA_API_KEY;
}

/** fold NVIDIA_API_KEY into the bridge's key seat - called once from
 *  StartWordBridge, before the first connection thread can read it */
static void bridgeResolveEnvKey(void) {
    wchar_t w[512];
    DWORD n = GetEnvironmentVariableW(L"NVIDIA_API_KEY", w, (DWORD)(sizeof w / sizeof w[0]));
    if (n == 0 || n >= sizeof w / sizeof w[0]) return;
    char u8[sizeof g_bridgeKey];
    int m = WideCharToMultiByte(CP_UTF8, 0, w, -1, u8, (int)sizeof u8, NULL, NULL);
    if (m <= 6 || strncmp(u8, "nvapi-", 6) != 0) return;   /* not a NIM key shape */
    int len = m - 1;                                        /* m counts the NUL */
    while (len > 6 && (u8[len - 1] == ' ' || u8[len - 1] == '"' || u8[len - 1] == '\r' ||
                       u8[len - 1] == '\n' || u8[len - 1] == '\t'))
        u8[--len] = '\0';                                   /* trim launcher quoting */
    memcpy(g_bridgeKey, u8, (size_t)len + 1);
}

/** the one fixed model (must match the ai-provider fixed config) */
static const char NVIDIA_MODEL[] = "nvidia/nemotron-3.5-super-vl-120b-a12b";

/** upstream gateway (OpenAI-compatible NIM endpoint) */
static const wchar_t NVIDIA_HOST[] = L"integrate.api.nvidia.com";
static const wchar_t NVIDIA_CHAT_PATH[] = L"/v1/chat/completions";

/* ports the web app probes (keep in sync with web-shim.ts AI_BRIDGE_PORTS) */
#define BRIDGE_PORT_FIRST 8791
#define BRIDGE_PORT_LAST 8799

/* request limits: AI turn bodies carry document context, allow generous space */
#define REQ_HEAD_MAX 32768
#define REQ_BODY_MAX (16u * 1024u * 1024u)
#define BRIDGE_MAX_CONNECTIONS 12

static volatile LONG g_bridgeConnections = 0;

/** send a full buffer, partial writes included */
static void sendAll(SOCKET s, const char *buf, int len) {
    while (len > 0) {
        int sent = send(s, buf, len, 0);
        if (sent == SOCKET_ERROR) return;
        buf += sent;
        len -= sent;
    }
}

static const char *statusTextOf(int status) {
    switch (status) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 413: return "Payload Too Large";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        case 504: return "Gateway Timeout";
        default: return "Error";
    }
}

/** CORS headers every response carries; the page origin is the GitHub
 *  Pages site and the bridge is loopback-only */
static const char BRIDGE_CORS_HEADERS[] =
    "Access-Control-Allow-Origin: *\r\n"
    "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
    "Access-Control-Allow-Headers: Authorization, Content-Type\r\n";

/** bounded response with a known length (health, models, errors) */
static void sendSimple(SOCKET s, int status, const char *contentType, const char *body,
                       size_t bodyLen) {
    char head[640];
    int n = snprintf(head, sizeof head,
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: %s\r\n"
                     "%s"
                     "Cache-Control: no-store\r\n"
                     "Connection: close\r\n"
                     "Content-Length: %lu\r\n"
                     "\r\n",
                     status, statusTextOf(status), contentType, BRIDGE_CORS_HEADERS,
                     (unsigned long)bodyLen);
    sendAll(s, head, n);
    if (body != NULL && bodyLen > 0) sendAll(s, body, (int)bodyLen);
}

/** streaming response head: no Content-Length - the body is close-delimited,
 *  so SSE chunks flow through as the upstream produces them */
static void sendStreamHead(SOCKET s, int status, const char *contentType) {
    char head[640];
    int n = snprintf(head, sizeof head,
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: %s\r\n"
                     "%s"
                     "Cache-Control: no-store\r\n"
                     "Connection: close\r\n"
                     "\r\n",
                     status, statusTextOf(status), contentType, BRIDGE_CORS_HEADERS);
    sendAll(s, head, n);
}

/**
 * Read one HTTP request: head (up to CRLFCRLF) plus a Content-Length body.
 * Returns 0 on success. The body is HeapAlloc'd; the caller frees it.
 */
static int readRequest(SOCKET s, char *method, size_t methodCap, char *target, size_t targetCap,
                       char **bodyOut, size_t *bodyLenOut) {
    char buf[REQ_HEAD_MAX + 1];
    size_t total = 0;
    char carry[REQ_HEAD_MAX];
    size_t carryLen = 0;
    unsigned long contentLen = 0;
    size_t headLen = 0;
    char *headEnd;
    char *sp, *sp2;
    const char *h;
    char *body;
    size_t have;

    *bodyOut = NULL;
    *bodyLenOut = 0;

    /* 1. receive until the head terminator shows up (keep any body bytes) */
    for (;;) {
        int n;
        if (total >= REQ_HEAD_MAX) return -1;
        n = recv(s, buf + total, (int)(REQ_HEAD_MAX - total), 0);
        if (n <= 0) return -1;
        total += (size_t)n;
        buf[total] = '\0';
        headEnd = strstr(buf, "\r\n\r\n");
        if (headEnd != NULL) break;
    }
    headLen = (size_t)(headEnd - buf) + 4;
    carryLen = total - headLen;
    memcpy(carry, buf + headLen, carryLen);
    buf[headLen] = '\0';

    /* 2. request line: METHOD SP TARGET SP VERSION */
    sp = strchr(buf, ' ');
    if (sp == NULL) return -1;
    if ((size_t)(sp - buf) >= methodCap) return -1;
    memcpy(method, buf, (size_t)(sp - buf));
    method[sp - buf] = '\0';
    sp2 = strchr(sp + 1, ' ');
    if (sp2 == NULL) return -1;
    if ((size_t)(sp2 - sp - 1) >= targetCap) return -1;
    memcpy(target, sp + 1, (size_t)(sp2 - sp - 1));
    target[sp2 - sp - 1] = '\0';

    /* 3. Content-Length (case-insensitive header scan) */
    for (h = buf; h != NULL && h < buf + headLen;) {
        const char *eol = strstr(h, "\r\n");
        if (eol == NULL) break;
        if (_strnicmp(h, "content-length:", 15) == 0) {
            contentLen = strtoul(h + 15, NULL, 10);
            break;
        }
        h = eol + 2;
    }
    if (contentLen > REQ_BODY_MAX) return -1;
    if (contentLen == 0) return 0;

    /* 4. assemble the body: buffered carry first, then recv the rest */
    body = (char *)HeapAlloc(GetProcessHeap(), 0, contentLen + 1);
    if (body == NULL) return -1;
    have = carryLen < contentLen ? carryLen : contentLen;
    memcpy(body, carry, have);
    while (have < contentLen) {
        int n = recv(s, body + have, (int)(contentLen - have), 0);
        if (n <= 0) {
            HeapFree(GetProcessHeap(), 0, body);
            return -1;
        }
        have += (size_t)n;
    }
    body[contentLen] = '\0';
    *bodyOut = body;
    *bodyLenOut = contentLen;
    return 0;
}

/** forward one chat-completions call upstream and stream the answer back */
static void proxyChat(SOCKET s, const char *body, size_t bodyLen) {
    HINTERNET session = NULL, connect = NULL, request = NULL;
    int responded = 0;
    char asciiHeaders[768];
    wchar_t wHeaders[768];
    wchar_t contentTypeW[128];
    DWORD ctSize = sizeof contentTypeW;
    char contentType[128] = "application/json";
    DWORD status = 0, statusSize = sizeof status;

    snprintf(asciiHeaders, sizeof asciiHeaders,
             "Content-Type: application/json\r\n"
             "Authorization: Bearer %s\r\n",
             bridgeApiKey());
    MultiByteToWideChar(CP_UTF8, 0, asciiHeaders, -1, wHeaders, (int)(sizeof wHeaders / sizeof(wchar_t)));

    /* honor the user's proxy setup when one is configured */
    session = WinHttpOpen(L"Docsy/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == NULL)
        session = WinHttpOpen(L"Docsy/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == NULL) goto fail;
    /* reasoning models think before answering and long generations stream for
       minutes; the receive budget has to survive both */
    WinHttpSetTimeouts(session, 15000, 15000, 120000, 600000);
    connect = WinHttpConnect(session, NVIDIA_HOST, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (connect == NULL) goto fail;
    request = WinHttpOpenRequest(connect, L"POST", NVIDIA_CHAT_PATH, NULL, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (request == NULL) goto fail;
    if (!WinHttpSendRequest(request, wHeaders, (DWORD)-1, (LPVOID)body, (DWORD)bodyLen,
                            (DWORD)bodyLen, 0))
        goto fail;
    if (!WinHttpReceiveResponse(request, NULL)) goto fail;
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL,
                             &status, &statusSize, NULL))
        goto fail;
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_TYPE, NULL, contentTypeW, &ctSize, NULL)) {
        WideCharToMultiByte(CP_UTF8, 0, contentTypeW, -1, contentType, (int)sizeof contentType,
                            NULL, NULL);
    }
    sendStreamHead(s, (int)status, contentType);
    responded = 1;
    for (;;) {
        DWORD available = 0, readBytes = 0, toRead;
        char chunk[16384];
        if (!WinHttpQueryDataAvailable(request, &available)) break;
        if (available == 0) break;
        toRead = available < sizeof chunk ? available : sizeof chunk;
        if (!WinHttpReadData(request, chunk, toRead, &readBytes) || readBytes == 0) break;
        sendAll(s, chunk, (int)readBytes);
    }
    goto done;

fail:
    if (!responded) {
        static const char errBody[] =
            "{\"error\":{\"message\":\"Docsy could not reach the AI service\",\"type\":\"bridge_error\"}}";
        sendSimple(s, 502, "application/json", errBody, sizeof errBody - 1);
    }
done:
    if (request != NULL) WinHttpCloseHandle(request);
    if (connect != NULL) WinHttpCloseHandle(connect);
    if (session != NULL) WinHttpCloseHandle(session);
}

/** one HTTP connection, one thread */
static void handleConnection(SOCKET s) {
    char method[16], target[1024];
    char *body = NULL;
    size_t bodyLen = 0;

    if (readRequest(s, method, sizeof method, target, sizeof target, &body, &bodyLen) == 0) {
        if (strcmp(method, "OPTIONS") == 0) {
            /* CORS preflight; also answers Chromium's private-network check */
            char head[] =
                "HTTP/1.1 204 No Content\r\n"
                "Access-Control-Allow-Origin: *\r\n"
                "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
                "Access-Control-Allow-Headers: Authorization, Content-Type\r\n"
                "Access-Control-Allow-Private-Network: true\r\n"
                "Access-Control-Max-Age: 86400\r\n"
                "Connection: close\r\n"
                "Content-Length: 0\r\n"
                "\r\n";
            sendAll(s, head, (int)sizeof head - 1);
        } else if (strcmp(method, "GET") == 0 && strcmp(target, "/ai/health") == 0) {
            char health[160];
            int n = snprintf(health, sizeof health,
                             "{\"ok\":true,\"bridge\":\"word\",\"model\":\"%s\"}", NVIDIA_MODEL);
            sendSimple(s, 200, "application/json", health, (size_t)n);
        } else if (strcmp(method, "GET") == 0 && strcmp(target, "/v1/models") == 0) {
            char catalog[256];
            int n = snprintf(catalog, sizeof catalog,
                             "{\"object\":\"list\",\"data\":[{\"id\":\"%s\",\"object\":\"model\","
                             "\"owned_by\":\"nvidia\"}]}",
                             NVIDIA_MODEL);
            sendSimple(s, 200, "application/json", catalog, (size_t)n);
        } else if (strcmp(method, "POST") == 0 && strcmp(target, "/v1/chat/completions") == 0) {
            if (body != NULL && bodyLen > 0) {
                proxyChat(s, body, bodyLen);
            } else {
                static const char errBody[] =
                    "{\"error\":{\"message\":\"empty request body\",\"type\":\"bridge_error\"}}";
                sendSimple(s, 400, "application/json", errBody, sizeof errBody - 1);
            }
        } else {
            static const char errBody[] = "{\"error\":{\"message\":\"not found\"}}";
            sendSimple(s, 404, "application/json", errBody, sizeof errBody - 1);
        }
    }
    if (body != NULL) HeapFree(GetProcessHeap(), 0, body);
    shutdown(s, SD_BOTH);
    closesocket(s);
}

typedef struct {
    SOCKET s;
} ConnArg;

static DWORD WINAPI connectionThread(LPVOID arg) {
    SOCKET s = ((ConnArg *)arg)->s;
    HeapFree(GetProcessHeap(), 0, arg);
    handleConnection(s);
    InterlockedDecrement(&g_bridgeConnections);
    return 0;
}

/** bind the first free port in the probe range, then serve forever */
static DWORD WINAPI bridgeThread(LPVOID arg) {
    WSADATA wsa;
    SOCKET listener = INVALID_SOCKET;
    int port;

    (void)arg;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 0;
    for (port = BRIDGE_PORT_FIRST; port <= BRIDGE_PORT_LAST; port++) {
        struct sockaddr_in addr;
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return 0;
        ZeroMemory(&addr, sizeof addr);
        addr.sin_family = AF_INET;
        /* loopback only: nothing outside this machine can reach the relay */
        addr.sin_addr.s_addr = htonl(0x7F000001ul);
        addr.sin_port = htons((u_short)port);
        if (bind(s, (struct sockaddr *)&addr, sizeof addr) == 0 && listen(s, 8) == 0) {
            listener = s;
            break;
        }
        closesocket(s);
    }
    if (listener == INVALID_SOCKET) return 0;

    for (;;) {
        ConnArg *conn;
        HANDLE thread;
        SOCKET client = accept(listener, NULL, NULL);
        if (client == INVALID_SOCKET) continue;
        if (InterlockedIncrement(&g_bridgeConnections) > BRIDGE_MAX_CONNECTIONS) {
            InterlockedDecrement(&g_bridgeConnections);
            closesocket(client);
            continue;
        }
        conn = (ConnArg *)HeapAlloc(GetProcessHeap(), 0, sizeof *conn);
        if (conn == NULL) {
            InterlockedDecrement(&g_bridgeConnections);
            closesocket(client);
            continue;
        }
        conn->s = client;
        thread = CreateThread(NULL, 0, connectionThread, conn, 0, NULL);
        if (thread == NULL) {
            InterlockedDecrement(&g_bridgeConnections);
            HeapFree(GetProcessHeap(), 0, conn);
            closesocket(client);
            continue;
        }
        CloseHandle(thread);
    }
}

/** start the relay once, for the whole process lifetime (fire and forget) */
void StartWordBridge(void) {
    /* the env seat takes the bridge's key before any thread can read it */
    bridgeResolveEnvKey();
    HANDLE thread = CreateThread(NULL, 0, bridgeThread, NULL, 0, NULL);
    if (thread != NULL) CloseHandle(thread);
}
