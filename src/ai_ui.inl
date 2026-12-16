// ---------------- docsy AI: the panel, the chat VM and the workers ----------------
#include <fstream>
// The 380px overlay (Avalanche's AiChatOverlay) hosting ai_page.html, the
// per-context chat state machine (AiChatViewModel's context handling, send
// flow, streaming, citation resolution, history persistence) and the index /
// semantic / notes / summary workers. The network rides std::threads; the UI
// learns through a hidden message window's WM_APP pump, so the WebView2 and
// the GDI stay on the one thread they were born on.
#pragma once

// forward decls the earlier modules already call
static void AiChatToggle();
static void AiOverlayLayout(bool early);   // the default rides common.h's prototype
static void AiPaintPage(HDC dc, const DocState& D, int page, int px, int py);
static void AiModeChanged();          // browser/editor/reader flips rebind the context
static void AiPanelMessage(const wchar_t* json);   // defined in ai_ui2.inl
static void AiHandleEvent(AiEv* e);                // defined in ai_ui3.inl
static void AiIndexKickoff(const std::wstring& path);   // defined in ai_ui2.inl

// ---- the panel ----
static wrl::ComPtr<ICoreWebView2Controller> g_aiCtr;
static wrl::ComPtr<ICoreWebView2> g_aiWeb;
static bool g_aiBuilding = false, g_aiReady = false;
// g_aiOn lives in common.h: the layout reads it to reserve the strip

// ---- the per-context state (AiChatViewModel's world, one map) ----
struct AiCtxState {
    std::string key;                     // doc_ / wt_ / ed_ session key
    int mode = 0;                        // 0 doc, 1 web (2 was the editor chat,
                                         // retired 2026-12)
    std::wstring title;                  // ContextTitle
    std::wstring pathOrRef;              // book path / page URL / editor title
    std::vector<AiChatMsg> msgs;         // the live transcript (no error/loading rows)
    std::string convId;
    std::string pendingInput;            // queued behind the index build
    bool loadingBubble = false;          // the thinking box is on screen
    std::string streamingRaw;            // the reply's raw accumulation
    std::atomic<bool> cancel{ false };
    bool inflight = false;
    unsigned long long gen = 0;
    // web sidechat
    std::string pageTitle, pageUrl;
    // the doc chat's depth toggle: false = NORMAL (one pass, the semantic
    // answer that always was), true = DEEP (two passes - the normal answer
    // first, then the final reply with that result as context). BOTH faces
    // retrieve and cite; the sources never leave the answer. Rides the
    // context so a rebind keeps the reader's last pick, and rides the store
    // per document so a restart finds it.
    bool deepMode = false;
};
static std::map<std::string, AiCtxState> g_aiCtx;
static std::string g_aiCurKey;
static std::mutex g_aiMtx;               // guards the ctx map's structural edits

// ---- the document index lives here (one active book) ----
static AiDocIndex g_aiIndex;
static std::mutex g_aiIdxMtx;            // guards the index's STRUCTURE (reset,
                                         // replace, chunks-move, vector merge):
                                         // the reply thread reads the whole
                                         // index while the UI thread rebuilds
                                         // it - the unguarded reads were a
                                         // use-after-free class that fired
                                         // exactly while a reply was in flight
                                         // and the build's end landed
static bool g_aiIndexReady = false;
static bool g_aiIndexing = false;
static int g_aiIdxPage = 0;
static int g_aiIdxEmpty = 0;             // pages that contributed zero words this build
static int g_aiIdxStrand = 0;            // OCR flights the watchdog had to free for
                                         // THIS page: three strands park the page and
                                         // the pump moves on (a hung engine must not
                                         // freeze the whole build at one page)
static std::string g_aiIdxKey;
static std::wstring g_aiIdxPath;
static AiChunker* g_aiIdxChunk = nullptr;
static std::wstring g_aiSemStatus;       // the current doc's semantic line
static bool g_aiSemActive = false, g_aiSemReadyFlag = false;
static std::atomic<bool> g_aiSemCancel{ false };
static std::atomic<bool> g_aiSemRestart{ false };   // the second press during a drain
                                                    // pre-books the rebuild - the pump
                                                    // starts it when the pass lands
static bool g_aiSemWant = false;         // a beaker press DURING the chunk build
                                         // pre-books the pass: the landing starts it
static std::thread g_aiSemThread;
static std::set<std::string> g_aiSemRequested;
static std::string g_aiSemProbeKey;      // model|url the warm-up call already woke
                                         // this session - a rebuild that follows a
                                         // fresh wake skips the 10-second probe

// the reply thread
static std::thread g_aiReplyThread;
static unsigned long long g_aiReplyGen = 0;

// the notes / range extraction pump
static std::thread g_aiNotesThread;
static std::atomic<bool> g_aiNotesCancel{ false };
static bool g_aiNotesBusy = false;
static std::vector<AiNoteCard> g_aiNotesCards;
static std::wstring g_aiNotesDocPath;

// the summarizer windows: TWO seats, one per surface. Seat 0 is the reader's
// document navigator (the open PDF's pages); seat 1 is the browser's web
// navigator (the live page's own text). Two separate windows with two separate
// runs: summarizing a web page never folds or overwrites the book's digest,
// and both can stand open side by side.
enum { SUM_DOC = 0, SUM_WEB = 1, SUM_SEATS = 2 };
static bool g_sumShown[SUM_SEATS] = {};   // each seat's fold state - the popup is an
                                          // overlay of the main frame, not a window
                                          // of its own, so there is no HWND to ask
static RECT g_sumRect[SUM_SEATS] = {};    // each seat's card in the frame's CLIENT
                                          // coords (the overlay moves with the frame;
                                          // a resize just clamps it back inside)
static int g_sumDragMode[SUM_SEATS] = {}; // 0 still, 1 move, 2 resize - the low-level
                                          // hook carries the gesture, the pump applies
static std::vector<HWND> g_sumPre[SUM_SEATS];   // the frame's children before a seat's
                                                // build - static, not a stack local: the
                                                // completion is allowed to land long after
                                                // the builder returned, and a by-reference
                                                // capture of a stack vector is how a click
                                                // turns into a crash (build-245's lesson)
static HWND g_sumHwnd[SUM_SEATS] = {};    // each overlay's own surface window, caught at
                                          // controller birth - the frame's later webviews
                                          // (tabs, the editor) stack ABOVE a sibling born
                                          // earlier, so the unfold raises the card to the
                                          // top of the sibling order or the page buries it
static POINT g_sumDragOff[SUM_SEATS] = {}; // the grab's cursor offset from the card
static unsigned g_sumDragEdge[SUM_SEATS] = {};  // the grabbed resize edge(s): bit 1 N,
                                                // 2 S, 4 E, 8 W - the page's rim strip
                                                // names the edge, the tick moves only
                                                // those
static RECT g_sumDragRect[SUM_SEATS] = {}; // the card's rect when the resize began - every
                                           // edge delta rides the gesture's start, so a
                                           // mid-drag clamp never compounds into a runaway
static wrl::ComPtr<ICoreWebView2Controller> g_sumCtr[SUM_SEATS];
static wrl::ComPtr<ICoreWebView2> g_sumWeb[SUM_SEATS];
static bool g_sumBuilding[SUM_SEATS] = {}, g_sumReady[SUM_SEATS] = {};
static int g_sumMode[SUM_SEATS] = { 0, 1 };          // seat 0 doc, seat 1 web - fixed per seat
static std::wstring g_sumDocPath;
static int g_sumPageCount = 0, g_sumStart = 1, g_sumRange = 20;
static unsigned long long g_sumGen[SUM_SEATS] = {};  // per seat: the gen the page's last
                                                     // accepted start rode - a completion
                                                     // whose gen differs is stale and only
                                                     // its display is gen-gated away
static unsigned long long g_sumRun[SUM_SEATS] = {};  // bumped by every accepted start: the
                                                     // owner of the busy flag. A superseded
                                                     // run's dying thread sees its own run
                                                     // number gone and stands down instead of
                                                     // un-busying the run that replaced it
static unsigned long long g_sumWebPending = 0;       // the web seat waiting on its extraction
static std::string g_sumWebDocId;                    // the web seat's current page key: the
                                                     // digest settings ride the page's url
// the web seat's own dropdown ride: the start message's words/lang/genre are
// parked here for the extraction's landing - the old road dropped them and
// the thread below ran hardcoded English/1000/nonfiction no matter what the
// web card's selects said
static int g_sumWebWords = 1000;
static std::string g_sumWebLang = "English", g_sumWebGenre = "nonfiction_classic";
static std::shared_ptr<std::atomic<bool>> g_sumCancel[SUM_SEATS];
static bool g_sumBusy[SUM_SEATS] = {};
static std::wstring g_sumOwnerPanePath;  // the pane whose pages the window follows
// the web seat's gens live in their own numbering, so every completion finds
// its owner by the gen alone: seat 0 counts from 1, seat 1 from a base far
// above anything a document run could ever reach
static const unsigned long long kSumWebGenBase = 1000000000ULL;
static int SumOwnerOf(unsigned long long gen) {
    return gen >= kSumWebGenBase ? SUM_WEB : SUM_DOC;
}
static unsigned long long g_webAiCb = 0;   // the sidechat's extraction callback
                                          // token - an opaque id of its own,
                                          // never a summary run's gen

// editor text (the aitext round trip) - retired with the editor chat: the
// globals stayed only because the panel's send/resend switch and the event
// pump's AIEV_ED_TEXT still named them. Both roads are gone with the binding.

// web page text
static std::string g_webAiText;
static bool g_webAiTextPending = false;
static std::string g_webAiPendingInput;

// ---- small pushers (UI thread -> panel) ----
// The pre-send validator: PostWebMessageAsJson degrades invalid JSON to a
// plain string the page swallows in its !m.cmd gate - silent, total, and
// invisible to every log (the author= chips=5 / zero-echo signature). Every
// outgoing frame is strict-checked first; on failure the reason lands in
// the log beside author= so a field report names the culprit byte.
static bool AiFrameValid(const std::wstring& json) {
    const wchar_t* Bad[] = { L"nan", L"inf" };
    for (auto& tok : Bad) {
        size_t at = 0, tlen = wcslen(tok);
        while ((at = json.find(tok, at)) != std::wstring::npos) {
            // unescaped-quote parity before the hit decides string-literal membership
            size_t q = 0, i = 0;
            while (i < at) {
                if (json[i] == L'\\') { i += 2; continue; }
                if (json[i] == L'"') q++;
                i++;
            }
            bool inStr = (q % 2) != 0;
            bool wl = at == 0 || !iswalnum(json[at - 1]);
            bool wr = at + tlen >= json.size() || !iswalnum(json[at + tlen]);
            if (!inStr && wl && wr) return false;
            at++;
        }
    }
    return true;
}
static void AiPanelPost(const std::wstring& json) {
    if (!g_aiWeb) return;
    if (!AiFrameValid(json)) {
        const char* tmp = std::getenv("TEMP");
        std::string dir = (tmp && *tmp) ? tmp : ".";
        std::ofstream db(dir + "\\docsy_inject.log", std::ios::app);
        if (db) db << "frame INVALID (bare nan/inf token) len=" << json.size() << "\n";
    }
    // the last mile finally reports: the field's answer frame left the host
    // (answerSent=1, validator green) and the page never dispatched it (no
    // echo, no page-gate, deltas landed in the same run) - a drop inside
    // PostWebMessageAsJson was invisible to everything. The HRESULT is on
    // the record now; a failure the log can name is a failure we can fix.
    HRESULT phr = g_aiWeb->PostWebMessageAsJson(json.c_str());
    if (FAILED(phr)) {
        const char* tmp = std::getenv("TEMP");
        std::string dir = (tmp && *tmp) ? tmp : ".";
        std::ofstream db(dir + "\\docsy_inject.log", std::ios::app);
        if (db) db << "post hr=0x" << std::hex << (unsigned)phr << std::dec
                   << " len=" << json.size() << "\n";
    }
}
// A JSON-safe number: the blob's only raw-float slot is rects, and
// std::to_string(non-finite) emits bare nan/inf/-nan - invalid JSON. The
// answer frame then fails Chromium's strict parse inside PostWebMessageAsJson,
// which degrades it to a plain string the page's !m.cmd gate silently drops:
// the field log's signature (author=specialist chips=5, zero echo lines).
// Non-finite becomes 0; finite floats trim to 6 decimals.
static std::string AiJsonNum(double v) {
    if (!(v > -1e308 && v < 1e308)) return "0";     // NaN, inf, -inf (and the
    if (v == 0) return "0";                        // unsafe-compare NaN catch)
    char b[64];
    snprintf(b, sizeof b, "%.6g", v);
    return b;
}
static void AiPanelSend(const std::string& utf8json) {
    AiPanelPost(WxW(utf8json));
}
// ---- the answer frame's delivery watchdog -------------------------------
// The 105 field log: the host sent the answer (answerSent=1, validator
// green), the page never dispatched it (no cite-echo, no page-gate - the
// degraded-string trap stayed silent), while the deltas of the same flight
// landed. The frame died inside the message pipe itself, where nothing we
// shipped could see it. The watchdog makes delivery provable and heals it:
// 1. DONE's send arms a 700ms one-shot (timer 4725) holding the frame.
// 2. The page's cite-echo (already logged in 105) clears it on arrival.
// 3. The tick re-sends once through the pipe; if the echo still hasn't
//    come, the frame is delivered by ExecuteScript straight into the page's
//    dispatcher - bypassing the pipe entirely. The answer lands either way,
//    and the log names the hop that lost it.
static std::string g_aiAnsPending;          // the frame awaiting its receipt
static int g_aiAnsTries = 0;               // 0 idle; 1 first post; 2 the retry; 3 script fallback
static bool g_aiAnsByScript = false;       // true once the fallback delivered it
static void AiAnswerLog(const char* what) {
    const char* tmp = std::getenv("TEMP");
    std::string dir = (tmp && *tmp) ? tmp : ".";
    std::ofstream db(dir + "\\docsy_inject.log", std::ios::app);
    if (db) db << "ansdone " << what << " tries=" << g_aiAnsTries
               << " len=" << g_aiAnsPending.size() << "\n";
}
static void AiAnswerWatchTick();           // the 4725 body, below the includes it needs
static void AiPanelSend(const std::wstring& json) {          // the already-wide frames
    AiPanelPost(json);
}
static std::string AiStatusJson(const char* cmd) {
    // the status row block every paint carries
    std::string j = std::string("{\"cmd\":\"") + cmd + "\",\"indexing\":{\"on\":";
    j += g_aiIndexing ? "true" : "false";
    j += ",\"status\":" + WxJsonStr(g_aiIndexing ? std::wstring(L"Preparing document…")
                                       : (g_aiIndexReady ? std::wstring(L"Ready") : std::wstring()));
    j += ",\"progress\":" + std::to_string(g_aiIndexing && g_aiIndex.pageCount > 0
              ? (double)g_aiIdxPage / (double)g_aiIndex.pageCount : (g_aiIndexReady ? 1.0 : 0.0));
    j += "},\"semantic\":" + WxJsonStr(g_aiSemStatus);
    j += ",\"semActive\":" + std::string(g_aiSemActive ? "true" : "false");
    j += ",\"semReady\":" + std::string(g_aiSemReadyFlag ? "true" : "false");
    // semBuilt: the live seat actually holds a finished embedding deck - the
    // page's beaker reads it to ask before a rebuild discards the saved index
    bool semBuilt = false;
    {
        std::lock_guard<std::mutex> lk(g_aiIdxMtx);
        semBuilt = g_aiIndex.semComplete && !g_aiIndex.vectors.empty();
    }
    j += ",\"semBuilt\":" + std::string(semBuilt ? "true" : "false");
    j += "}";
    return j;
}
static std::string AiSettingsJson() {
    std::string j = "{";
    j += "\"baseUrl\":" + WxJsonStr(g_aiCfg.baseUrl);
    j += ",\"apiKey\":" + WxJsonStr(g_aiCfg.apiKey);
    j += ",\"model\":" + WxJsonStr(g_aiCfg.model);
    j += ",\"temperature\":" + std::to_string(g_aiCfg.temperature);
    j += ",\"maxTokens\":" + std::to_string(g_aiCfg.maxTokens);
    j += ",\"topP\":" + std::to_string(g_aiCfg.topP);
    j += ",\"reasoningEffort\":" + WxJsonStr(g_aiCfg.reasoningEffort);
    j += ",\"embeddingModel\":" + WxJsonStr(g_aiCfg.embeddingModel);
    j += ",\"topK\":" + std::to_string(g_aiCfg.topK);
    j += ",\"evidenceBudget\":" + std::to_string(g_aiCfg.evidenceBudget);
    j += ",\"maxHistory\":" + std::to_string(g_aiCfg.maxHistory);
    j += "}";
    return j;
}

// ---- the prompt blocks (the exact dialects the reference speaks) ----
static std::string AiSidechatSystem(const std::vector<AiRetrieved>& ev) {
    std::string s = PromptFirstBody("sidechat");
    s += "\n\nEVIDENCE FORMAT:\n[SOURCE_1] Page 147 (section: ...)\n<text>\n\nRETRIEVED EVIDENCE:\n\n";
    for (size_t i = 0; i < ev.size(); i++) {
        char b[64];
        int pg = ev[i].chunk->pages.empty() ? 0 : ev[i].chunk->pages.front().page + 1;
        snprintf(b, sizeof b, "[SOURCE_%zu] Page %d", i + 1, pg);
        s += b;
        if (!ev[i].chunk->heading.empty())
            s += " (section: " + ev[i].chunk->heading + ")";
        s += "\n";
        s += ev[i].chunk->text;
        s += "\n\n";
    }
    s += "INSTRUCTIONS:\n"
         "1. Answer based ONLY on the provided sources above.\n"
         "2. If sources don't contain the answer, say: 'The document does not contain information about this.'\n"
         // the sidechat rides the prose door (wantJson=false): demanding JSON
         // here while no grammar enforces it made literal-minded models
         // (nemotron) either wrap a broken JSON shell the parser must salvage
         // or drift into prose with NO structured sources at all. The
         // contract is prose-first: the app inserts every citation after the
         // answer is written, so the model's job is grounded prose, not
         // marker bookkeeping.
         "3. Write the answer as plain prose (markdown allowed). Do NOT wrap it in JSON.\n"
         "4. Do NOT write any citation markers yourself: no bracketed SOURCE markers, no bare digits in brackets, no circled numbers. The app inserts citations automatically - every sentence that draws on the evidence gets its citation added for you.\n"
         "5. Use the evidence's facts, names and numbers exactly (they are what the automatic matching anchors to), but write the sentences in your own natural prose - never copy long stretches of the evidence's text word for word.\n"
         "6. Distinguish the document's claims from your explanation.";
    return s;
}
// ---- the doc chat's two faces (the toggle above the composer) ----
// BOTH faces run the semantic pass - the sources ride every answer, no
// exceptions (the reader was burned by a citation-less face once; that face
// is gone for good). The faces differ in depth only:
//   NORMAL  - one pass: the question rides a semantic search, the passages
//             ride back as evidence, the answer carries [SOURCE_n] chips
//             that jump to the page.
//   DEEP    - two passes: the first works out what the question would
//             NORMALLY answer from the book (the same retrieval road, one
//             buffered call); the second writes the final reply with that
//             result as context, on top of the same evidence - so the
//             citations keep their numbers and jump exactly as before.
static std::string AiWebSystem(const std::string& pageText, const std::string& title,
                               const std::string& url, bool article, bool truncated) {
    std::string s = PromptFirstBody("websidechat");
    s += "\n\nPAGE:\nTITLE: " + (title.empty() ? "(untitled)" : title) + "\n";
    s += "URL: " + (url.empty() ? "(unknown)" : url) + "\n";
    if (!article) s += "NOTE: the page resisted article extraction, so the text below is everything visible on it (navigations and chrome included).\n";
    if (truncated) s += "NOTE: the page is long; only its beginning and end are shown.\n";
    s += "\nPAGE EVIDENCE:\n\n";
    std::vector<std::string> segs = AiSplitPageSegments(pageText);
    for (size_t i = 0; i < segs.size(); i++) {
        s += "[SOURCE_" + std::to_string(i + 1) + "]\n" + segs[i] + "\n\n";
    }
    s += "Return ONLY a JSON object in this exact shape:\n";
    s += "{\"answer\": \"<your full answer as plain prose>\"}\n";
    if (segs.empty()) {
        // an empty capture once flew this flight with the citation mandate
        // below it - the model answered from its own knowledge with invented
        // markers and every chip rendered dead. The mandate is gone; the
        // app authors all citations, and with no page text there is nothing
        // to cite at all.
        s += "The page's text could not be read, so answer from your own knowledge and the conversation.\n";
    } else {
        s += "There are " + std::to_string(segs.size()) + " numbered segments above. Use their facts, names and numbers exactly (they are what the automatic citation matching anchors to), but write the sentences in your own natural prose - never copy long stretches of the page's text word for word.\n";
        s += "Do NOT write any citation markers yourself: no bracketed SOURCE markers, no bare digits in brackets, no circled numbers. The app inserts citations automatically - every sentence that draws on the page text gets its citation added for you.";
    }
    return s;
}
// AiEditorSystem is retired with the editor chat (2026-12): the reader and
// the browser own the two side chats; Word carries none.

// ---- source id parsing + resolution (ResolveSources) ----
// AiParseSourceId and AiCanonicalSourceId live in ai_core.inl (the store's
// load path canonicalizes restored ids through the same door)
static std::vector<AiSource> AiResolveDocSources(const std::vector<AiModelSource>& in,
                                                 const std::string& answer,
                                                 const std::vector<AiRetrieved>& ev) {
    std::vector<AiSource> out;
    if (ev.empty()) return out;
    // 0-based shift: every id in range and at least one == 0
    int offset = 0;
    std::vector<int> ids;
    bool allInRange = !in.empty(), sawZero = false;
    for (auto& s : in) {
        int n = AiParseSourceId(s.id);
        ids.push_back(n);
        if (n < 0 || n >= (int)ev.size()) allInRange = false;
        if (n == 0) sawZero = true;
    }
    if (allInRange && sawZero) offset = 1;
    std::set<int> seen;
    for (size_t i = 0; i < in.size(); i++) {
        int n = ids[i] + offset;
        if (n < 1 || n > (int)ev.size()) continue;
        if (seen.count(n)) continue;
        seen.insert(n);
        const AiChunk& ch = *ev[n - 1].chunk;
        AiSource src;
        src.id = AiNextSourceId();   // unique across answers: a restored
                                     // transcript's flat ids never collide
                                     // with a second answer's fresh mint
        src.quote = in[i].quote;
        src.reason = in[i].reason;
        size_t ws = 0, we = 0;
        AiQuoteHit hit = AiLocateInText(ch.text, src.quote, ws, we);
        src.location = hit == AQH_EXACT ? AQL_EXACT : hit == AQH_APPROX ? AQL_APPROX : AQL_UNLOCATED;
        src.verified = hit != AQH_NONE || AiQuotePlausible(src.quote, ch.text);
        // the page whose span carries the located words (chunk-relative)
        int pageIdx = ch.pages.empty() ? -1 : ch.pages.front().page;
        if (hit != AQH_NONE) {
            for (auto& sp : ch.pages) {
                if (ws >= (size_t)sp.wordStart && we <= (size_t)sp.wordEnd) {
                    pageIdx = sp.page;
                    src.rects.push_back({ sp.l, sp.t, sp.r - sp.l, sp.b - sp.t });
                    break;
                }
            }
        }
        // the cited page's span box rides even when the quote never located:
        // the highlight's geometric floor reads it (the span's own words on
        // the page), so a quote the model reshaped past every matcher still
        // has its chunk's words to light
        if (src.rects.empty())
            for (auto& sp : ch.pages)
                if (sp.page == pageIdx) {
                    src.rects.push_back({ sp.l, sp.t, sp.r - sp.l, sp.b - sp.t });
                    break;
                }
        src.pageIndex = pageIdx;
        src.page = pageIdx + 1;
        // the cited chunk's own words per page: the highlight's primary needle
        // - the whole passage the answer drew from, sliced per page so a chunk
        // that walks over a break lights both halves word-accurately
        for (auto& sp : ch.pages)
            src.passages.push_back({ sp.page, AiSliceWords(ch.text, sp.wordStart, sp.wordEnd) });
        out.push_back(std::move(src));
    }
    // marker backfill: the sidechat rides prose (no json grammar), and a
    // model that answers in prose with inline [SOURCE_n] markers but skips
    // the structured sources array resolved to NOTHING - every chip in the
    // answer rendered dead and unclickable (the nemotron report). Web mode
    // has carried this backfill since its own dead-chip report; doc mode
    // gets the same door: every SOURCE_n (or bare [n]) marker the answer
    // text carries resolves against the retrieved evidence, quote filled
    // from the chunk head, verified by construction (the text IS the chunk's).
    // The page's chip renderer (CIT_RX) accepts FOUR marker families and the
    // backfill must speak every one of them - a family the renderer chips but
    // the resolver misses resolves to zero sources and renders the whole
    // answer's chips dead (the circled-marker report: the model cited ①⑩⑭,
    // the chips drew, the sources list came back empty, nothing clicked).
    // ①-⑳ = U+2460..U+2473 = exactly E2 91 A0..B3 in UTF-8; the escapes are
    // split into their own literals so no hex escape swallows a neighbour.
    // The [S12] family is deliberately NOT here: those are host-authored
    // chip ids, and their digits are a lost answer-scoped sequence, not a
    // unit number - binding one to unit 12 would silently light the wrong
    // chunk. A build-98 answer carries its sources, so the heal never
    // touches it; a truly lost one shows the dead-chip tooltip instead of a
    // wrong binding.
    std::regex rx(std::string("SOURCE[\\s_\\-]*(\\d{1,3})|\\[(\\d{1,3})\\](?!\\s*\\()|") +
                  "\xE2\x91" "[\xA0-\xB3]",
                  std::regex_constants::icase);
    auto begin = std::sregex_iterator(answer.begin(), answer.end(), rx);
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        std::string m0 = it->str();
        std::string digits;
        int n;
        if (m0.size() == 3 && (unsigned char)m0[0] == 0xE2) {
            // circled ①-⑳: one-based by construction, the same mapping the
            // chip renderer applies (charCode - 0x2460 + 1 -> SOURCE_n), so
            // the blob's id and the chip's data-src key land on one name
            n = (unsigned char)m0[2] - 0xA0 + 1;
            digits = std::to_string(n);
        } else {
            digits = (*it)[1].matched ? (*it)[1].str() : (*it)[2].str();
            n = atoi(digits.c_str()) + offset;
        }
        if (n < 1 || n > (int)ev.size()) continue;
        if (seen.count(n)) continue;
        seen.insert(n);
        const AiChunk& ch = *ev[n - 1].chunk;
        AiSource src;
        src.id = AiNextSourceId();   // unique: backfilled markers are their
                                     // own sources, not shared with another
                                     // answer's same-numbered chunk
        src.quote = AiSegmentHead(ch.text);
        src.location = AQL_EXACT;
        src.verified = true;
        int pageIdx = ch.pages.empty() ? -1 : ch.pages.front().page;
        src.pageIndex = pageIdx;
        src.page = pageIdx + 1;
        // the cited page's span box: the geometric floor's geometry (the
        // chunk's own words on the page), same as the structured path above
        for (auto& sp : ch.pages)
            if (sp.page == pageIdx) {
                src.rects.push_back({ sp.l, sp.t, sp.r - sp.l, sp.b - sp.t });
                break;
            }
        // the chunk's own words per page, same as the structured path: the
        // backfilled quote is the 120-byte head, and the head's words light
        // only a fragment - the full passage is what the reader came for
        for (auto& sp : ch.pages)
            src.passages.push_back({ sp.page, AiSliceWords(ch.text, sp.wordStart, sp.wordEnd) });
        out.push_back(std::move(src));
    }
    return out;
}
static std::vector<AiSource> AiResolveWebSources(const std::vector<AiModelSource>& in,
                                                 const std::string& answer,
                                                 const std::vector<std::string>& segs,
                                                 const std::string& pageText) {
    std::vector<AiSource> out;
    if (segs.empty()) return out;
    std::string pageNorm = AiNormalizeForMatch(pageText);
    int offset = 0;
    std::vector<int> ids;
    bool allInRange = !in.empty(), sawZero = false;
    for (auto& s : in) {
        int n = AiParseSourceId(s.id);
        ids.push_back(n);
        if (n < 0 || n >= (int)segs.size()) allInRange = false;
        if (n == 0) sawZero = true;
    }
    if (allInRange && sawZero) offset = 1;
    std::set<int> seen;
    auto keep = [&](int n, const std::string& id, const std::string& quote, const std::string& reason) {
        if (n < 1 || n > (int)segs.size()) return;
        if (seen.count(n)) return;
        seen.insert(n);
        AiSource src;
        src.id = AiNextSourceId();   // unique across answers, same as the
                                     // doc side's structured path
        src.reason = reason;
        src.pageIndex = -1;
        src.page = 0;
        std::string q = AiNormalizeForMatch(quote);
        if (q.size() >= 3 && !pageNorm.empty() && pageNorm.find(q) != std::string::npos) {
            src.quote = quote;
            src.verified = true;
            src.location = AQL_EXACT;
        } else {
            src.quote = AiSegmentHead(segs[n - 1]);
            src.verified = true;
            src.location = AQL_APPROX;
        }
        out.push_back(std::move(src));
    };
    for (size_t i = 0; i < in.size(); i++)
        keep(ids[i] + offset, in[i].id, in[i].quote, in[i].reason);
    // marker backfill: inline SOURCE_n the sources list never carried. The
    // doc mode's regex also catches bare [n] brackets - the web mode's older
    // backfill missed them, so a model that cited as [3] in text (the exact
    // shape the websidechat prompt's example teaches) rendered a dead chip
    // the click gate swallowed: the number was THERE and inert. Both marker
    // families resolve now, same as the doc side. Circled ①-⑳ ride too - the
    // chip renderer chips them, so the resolver must speak them (same
    // byte-exact family the doc backfill carries).
    std::regex rx(std::string("SOURCE[\\s_\\-]*(\\d{1,3})|\\[(\\d{1,3})\\](?!\\s*\\()|") +
                  "\xE2\x91" "[\xA0-\xB3]",
                  std::regex_constants::icase);
    auto begin = std::sregex_iterator(answer.begin(), answer.end(), rx);
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        std::string m0 = it->str();
        std::string digits;
        int n;
        if (m0.size() == 3 && (unsigned char)m0[0] == 0xE2) {
            n = (unsigned char)m0[2] - 0xA0 + 1;      // ①-⑳, one-based
            digits = std::to_string(n);
        } else {
            digits = (*it)[1].matched ? (*it)[1].str() : (*it)[2].str();
            n = atoi(digits.c_str()) + offset;
        }
        keep(n, "SOURCE_" + digits, "", "");
    }
    return out;
}

#include "ai_inject.inc"
#include "ai_cite.inc"
#include <cstdlib>

// ---- the answer watchdog's tick (needs AiPanelSend above and the panel) --
static void AiAnswerWatchTick() {
    if (g_aiAnsPending.empty()) return;         // cleared by the echo: landed
    if (g_aiAnsTries >= 3) {                    // the fallback already ran
        return;
    }
    const char* tmp = std::getenv("TEMP");
    std::string dir = (tmp && *tmp) ? tmp : ".";
    if (g_aiAnsTries == 1) {
        // the first post got no echo in 700ms - the pipe dropped it (or the
        // page never came up; the retry distinguishes nothing yet, but a
        // second silent loss is the evidence that condemns the pipe)
        g_aiAnsTries = 2;
        AiAnswerLog("resend");
        AiPanelSend(g_aiAnsPending);
        if (g.main) SetTimer(g.main, 4725, 700, nullptr);
        return;
    }
    if (g_aiAnsTries == 2) {
        // two posts, no echo: the pipe is convicted. Deliver past it through
        // the page's own __deliver hook (the page names its message handler
        // and exposes it; a healthy run never calls it). The page's REAL
        // answer-case echo then returns on the normal channel - so "ok"
        // after "script" is proof, from the page itself, that the drop
        // lived in the message pipe all along. No synthetic echo: a receipt
        // the page never sent would poison the very record we're keeping.
        g_aiAnsTries = 3;
        AiAnswerLog("script");
        g_aiAnsByScript = true;
        if (!g_aiWeb) { AiAnswerLog("no-web"); g_aiAnsPending.clear(); return; }
        // the parse failure this catch used to swallow was 106's last blind
        // spot: the fallback fired, JSON.parse threw on the same invalid
        // frame the post had rejected, and the log said nothing. Now the page
        // reports it - though with the 107 fix the frame parses, this is the
        // tripwire for whatever comes next.
        std::string js = "try{window.__deliver&&window.__deliver(JSON.parse(" +
                          WxJsonStr(g_aiAnsPending) + "));}"
                          "catch(e){window.__wv.postMessage({type:\"page-gate\","
                          "reason:\"script-parse\",msg:String(e).slice(0,160)});}";
        // a real completed handler, the pattern every ExecuteScript call in
        // this app rides (ai_ui2.inl) - a null one is not guaranteed legal
        auto done = Microsoft::WRL::Callback<
            ICoreWebView2ExecuteScriptCompletedHandler>(
                [](HRESULT, LPCWSTR) -> HRESULT { return S_OK; });
        g_aiWeb->ExecuteScript(WxW(js).c_str(), done.Get());
        // the frame's business is done either way; a late real echo still
        // logs "ok-script" through AiAnswerReceipt, closing the record
        g_aiAnsPending.clear();
        return;
    }
}
static void AiAnswerArm(const std::string& frameUtf8) {
    g_aiAnsPending = frameUtf8;
    g_aiAnsTries = 1;                          // the DONE post itself is try 1
    g_aiAnsByScript = false;
    // defense in depth: the frame's structure is checked HERE, before the
    // post can reject it namelessly. The orphan-] bug rode five builds
    // because nothing between the builder and the post ever verified
    // bracket parity; AiFrameValid only hunted bare nan/inf. If a future
    // edit reopens that seam, the field log names the byte and context -
    // a diagnosis that once cost five builds becomes one line.
    {
        int depthArr = 0, depthObj = 0;
        bool inStr = false, escNext = false;
        size_t badAt = std::string::npos;
        for (size_t i = 0; i < frameUtf8.size(); i++) {
            char c = frameUtf8[i];
            if (escNext) { escNext = false; continue; }
            if (inStr) {
                if (c == '\\') { escNext = true; continue; }
                if (c == '"') inStr = false;
                continue;
            }
            if (c == '"') { inStr = true; continue; }
            if (c == '[') depthArr++;
            else if (c == ']') { if (depthArr-- == 0) { badAt = i; break; } }
            else if (c == '{') depthObj++;
            else if (c == '}') { if (depthObj-- == 0) { badAt = i; break; } }
        }
        if (badAt != std::string::npos || depthArr != 0 || depthObj != 0 || inStr) {
            const char* tmp = std::getenv("TEMP");
            std::string dir = (tmp && *tmp) ? tmp : ".";
            std::ofstream db(dir + "\\docsy_inject.log", std::ios::app);
            size_t at = (badAt == std::string::npos) ? frameUtf8.size() : badAt;
            if (db)
                db << "frame STRUCTURAL at=" << (int)at << " arr=" << depthArr
                   << " obj=" << depthObj << " inStr=" << (inStr ? 1 : 0) << " ctx="
                   << frameUtf8.substr(at > 24 ? at - 24 : 0, 48)
                   << "\n";
        }
    }
    if (g.main) SetTimer(g.main, 4725, 700, nullptr);
}
static void AiAnswerReceipt() {                       // the page's cite-echo landed
    if (!g_aiAnsPending.empty() || g_aiAnsTries > 0) {
        AiAnswerLog(g_aiAnsByScript ? "ok-script" : "ok");
    }
    g_aiAnsPending.clear();
    g_aiAnsTries = 0;
    g_aiAnsByScript = false;
    if (g.main) KillTimer(g.main, 4725);
}

// the source each inserted chip's click lands on: the chunk's own fields,
// the same shape the marker backfill built (the jump and highlight
// machinery reads them unchanged)
static AiSource AiDocSourceForChunk(const std::vector<AiRetrieved>& ev, size_t idx1) {
    AiSource src;
    src.id = "SOURCE_" + std::to_string(idx1);
    const AiChunk& ch = *ev[idx1 - 1].chunk;
    src.quote = AiSegmentHead(ch.text);
    src.location = AQL_EXACT;
    src.verified = true;
    int pageIdx = ch.pages.empty() ? -1 : ch.pages.front().page;
    src.pageIndex = pageIdx;
    src.page = pageIdx + 1;
    for (auto& sp : ch.pages)
        if (sp.page == pageIdx) {
            src.rects.push_back({ sp.l, sp.t, sp.r - sp.l, sp.b - sp.t });
            break;
        }
    for (auto& sp : ch.pages)
        src.passages.push_back({ sp.page, AiSliceWords(ch.text, sp.wordStart, sp.wordEnd) });
    return src;
}
static AiSource AiWebSourceForSeg(const std::vector<std::string>& segs, size_t idx1) {
    AiSource src;
    src.id = "SOURCE_" + std::to_string(idx1);
    src.quote = AiSegmentHead(segs[idx1 - 1]);
    src.pageIndex = -1;
    src.page = 0;
    src.verified = true;
    src.location = AQL_APPROX;
    return src;
}

// AiHealDocMsgs: the store's answers from the builds that dropped a marker
// family (the circled-marker era, the prose answers before the backfill)
// were saved with EMPTY sources - a reloaded conversation relights only if
// the bind re-resolves the markers against the live deck. The query is the
// answer's own preceding user turn, retrieval rides keyword-only (the
// embedding flight would cost a network round trip per answer), and the
// resolution is the same one the live answer used. Returns how many answers
// healed: zero means the transcript needs no re-render.
static int AiHealDocMsgs(std::vector<AiChatMsg>& msgs) {
    if (!g_aiIndexReady) return 0;
    AiDocIndex snap;
    {
        // the snapshot rule: the heal must never read the live index across
        // a retrieval - same contract as the reply thread's
        std::lock_guard<std::mutex> lk(g_aiIdxMtx);
        snap = g_aiIndex;
    }
    if (snap.chunks.empty()) return 0;
    AiCfg cfg = g_aiCfg;
    int healed = 0, scanned = 0;
    for (size_t i = msgs.size(); i-- > 0 && scanned < 30; ) {
        AiChatMsg& m = msgs[i];
        if (m.role != 1) continue;
        scanned++;
        if (!m.sources.empty() || m.content.empty()) continue;
        std::string q = m.content;
        for (size_t k = i; k-- > 0; )
            if (msgs[k].role == 0) { q = msgs[k].content; break; }
        std::vector<AiRetrieved> ev = AiRetrieve(snap, q, nullptr,
                                                 cfg.topK, cfg.evidenceBudget);
        if (ev.empty()) continue;
        std::vector<AiSource> srcs = AiResolveDocSources({}, m.content, ev);
        if (!srcs.empty()) { m.sources = std::move(srcs); healed++; }
    }
    return healed;
}

// ---- the reply thread's body (GenerateReplyAsync) ----
static void AiPushHistoryWindow(std::vector<std::pair<std::string, std::string>>& hist,
                                const std::vector<AiChatMsg>& msgs, size_t maxN) {
    // roles != system, no loading/errored rows; assistant content stripped of markers
    std::vector<std::pair<std::string, std::string>> all;
    for (auto& m : msgs) {
        std::string c = m.content;
        // StripCitationMarkers: drop SOURCE_n tokens, the answer-scoped chip
        // ids [S12], and empty brackets
        c = std::regex_replace(c, std::regex(R"([\[(]\s*SOURCE\s*_\s*\d+\s*[\])])",
                                              std::regex_constants::icase), "");
        c = std::regex_replace(c, std::regex(R"(\[\s*S\d+\s*\])"), "");
        c = std::regex_replace(c, std::regex("\\[\u005cs*(,\u005cs*)*\\]"), "");
        all.push_back({ m.role == 0 ? "user" : "assistant", c });
    }
    // the current input was already appended by the caller
    size_t n = min(maxN, all.size() > 0 ? all.size() - 1 : 0);
    for (size_t i = all.size() - 1 - n; i < all.size() - 1; i++) hist.push_back(all[i]);
}
static bool AiLooksLikeFollowUp(const std::string& input) {
    static const char* openers[] = { "it","its","that","this","these","those","they","them",
        "their","he","she","his","her","so","and","but","because","then","also","more",
        "else","explain","continue" };
    std::string first;
    for (char c : input) {
        if (isspace((unsigned char)c)) break;
        if (isalpha((unsigned char)c)) first += (char)tolower((unsigned char)c);
    }
    for (const char* o : openers) if (first == o) return true;
    std::vector<std::string> terms;
    AiQueryTerms(input, terms);
    return terms.size() < 3;
}
static std::string AiBuildRetrievalQuery(const std::string& input,
                                         const std::vector<AiChatMsg>& msgs) {
    // the last User message before this input
    std::string prev;
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it)
        if (it->role == 0 && it->content != input) { prev = it->content; break; }
    if (prev.empty() || prev == input || !AiLooksLikeFollowUp(input)) return input;
    if (prev.size() > 200) prev.resize(200);
    std::string combined = prev + " " + input;
    while (combined.size() > 400 && prev.size() > 32) {
        prev.resize(prev.size() - 32);
        combined = prev + " " + input;
    }
    return combined;
}
static std::string AiFormatDuration(DWORD ms) {
    DWORD s = (ms + 999) / 1000;
    wchar_t b[64];
    if (s < 60) _snwprintf_s(b, _TRUNCATE, L"%us", s);
    else if (s % 60 == 0) _snwprintf_s(b, _TRUNCATE, L"%dm", s / 60);
    else _snwprintf_s(b, _TRUNCATE, L"%dm %us", s / 60, s % 60);
    return WxU(b);
}
static void AiStartReplyThread(const std::string& key, const std::string& input);

static void AiRunReply(const std::string& key, const std::string& input) {
    AiCtxState* st = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_aiMtx);
        auto it = g_aiCtx.find(key);
        if (it == g_aiCtx.end()) return;
        st = &it->second;
        st->inflight = true;
        st->streamingRaw.clear();
        st->cancel = false;
        st->gen++;
        g_aiReplyGen = st->gen;
    }
    unsigned long long gen = g_aiReplyGen;
    DWORD t0 = GetTickCount();
    AiCfg cfg = g_aiCfg;
    AiError err;
    std::string raw, system;
    std::vector<std::pair<std::string, std::string>> hist;
    std::vector<AiRetrieved> ev;
    std::vector<std::string> webSegs;
    std::string webPageText, webTitle, webUrl;
    std::vector<AiModelSource> msources;
    bool ok = false, delivered = false;
    int mode = 0;
    std::vector<AiChatMsg> msgsSnapshot;
    AiDocIndex snap;                     // the retrieval's private index copy -
                                         // ev's chunk pointers land inside it, so
                                         // it must outlive the block and die with
                                         // the function (finalize's source
                                         // resolution reads through those pointers)
    {
        std::lock_guard<std::mutex> lk(g_aiMtx);
        msgsSnapshot = st->msgs;
        mode = st->mode;
        webTitle = WxU(st->pageTitle);
        webUrl = WxU(st->pageUrl);
    }
    do {
        if (mode == 1) {   // web: the page snapshot from the browser
            std::string snap;
            bool readable = false;
            {
                std::lock_guard<std::mutex> lk(g_aiMtx);
                snap = g_webAiText;
            }
            // the snapshot's own truth: an unreadable page answers with the
            // reference's "no page" line, not an HTTP error
            crxk::J sj;
            if (crxk::JParse(snap, sj) && sj.t == 'o') {
                const crxk::J* okj = sj.get("ok");
                const crxk::J* tx = sj.get("text");
                readable = okj && okj->b && tx && tx->t == 's' && !tx->s.empty();
            }
            if (!readable) {
                AiEv* e = AiEvMake(AIEV_ERROR);
                e->key = key; e->a = WxU("I can't read a page here. Open a web page in the browser tab and ask again.");
                AiPost(e);
                ok = true; delivered = true;
                break;
            }
            std::string title, url, mode2;
            bool article = true;
            crxk::J sj2;
            if (crxk::JParse(snap, sj2) && sj2.t == 'o') {
                const crxk::J* p;
                if ((p = sj2.get("title")) && p->t == 's') title = p->s;
                if ((p = sj2.get("url"))) {
                    if (p->t == 's') url = p->s;
                }
                if ((p = sj2.get("mode")) && p->t == 's') { mode2 = p->s; article = (mode2 == "readability"); }
            }
            (void)mode2;
            const crxk::J* tx = sj2.get("text");
            bool tr = false;
            webPageText = AiClampPageText(tx && tx->t == 's' ? tx->s : std::string(), tr);
            // the page evidence rides EVERY turn (v1.19.95: endpoints are stateless)
            system = AiWebSystem(webPageText, title, url, article, tr);
            break;
        }
        // document: the semantic pass runs for BOTH faces - the evidence and
        // its citation chips ride every answer, no exceptions. The depth
        // toggle below only decides whether a second pass rides on top.
        ev.clear();
        {
            // the index rides a SNAPSHOT: the reply thread must never read the
            // live g_aiIndex across a network call - a kickoff's reset, a
            // build's end move or a merge landing while the query embedding
            // flies would free the chunks under the retriever's feet (the
            // "send, then the app dies" crash). One copy per send, then every
            // read below touches the snapshot only.
            {
                std::lock_guard<std::mutex> lk(g_aiIdxMtx);
                snap = g_aiIndex;
            }
            // the query embedding rides the same thread (network is free here)
            std::vector<float> qvec;
            std::string q = AiBuildRetrievalQuery(input, msgsSnapshot);
            // the query rides raw on the NIM dialect (input_type names the
            // side); Google's task prefix only fits Google's own door
            std::vector<std::string> one = {
                WxU(AiEmbIsNimModel(cfg.embeddingModel) ? std::wstring() : cfg.embQueryPrefix) +
                AiClipUtf8(q, 1200) };
            std::vector<std::vector<float>> vecs;
            AiError e2;
            if (snap.dim > 0 && snap.vectors.size() == snap.chunks.size() &&
                AiEmbedBatch(cfg, one, true, vecs, e2, nullptr) && vecs.size() == 1)
                qvec = vecs[0];
            ev = AiRetrieve(snap, q, qvec.empty() ? nullptr : &qvec,
                            cfg.topK, cfg.evidenceBudget);
        }
        if (ev.empty()) {
            AiEv* e = AiEvMake(AIEV_ERROR);
            e->key = key; e->a = WxU("I couldn't find any relevant passages in the document for your question.");
            AiPost(e);
            ok = true; delivered = true;   // delivered as its own message; no error surface
            raw = "";
        } else {
            system = AiSidechatSystem(ev);
        }
    } while (false);
    if (!ok && !system.empty()) {
        AiPushHistoryWindow(hist, msgsSnapshot, (size_t)max(2, cfg.maxHistory));
        std::string full;
        // the DEEP face's first pass: what this question would NORMALLY
        // answer from the book - the same retrieval system, one buffered
        // call, no stream. Its answer rides the second pass as context.
        // The NORMAL face skips straight to the one-pass stream below.
        bool deep = false;
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            deep = st->deepMode;
        }
        std::string research;
        if (deep && !st->cancel.load()) {
            AiError e1;
            std::string pass1;
            if (AiChatBuffered(cfg, system, hist, input, 0, nullptr, false,
                               pass1, e1, &st->cancel, false))
                research = AiStripThinkSpans(pass1);
        }
        // pass two's system: the same evidence, same SOURCE_n numbering (the
        // chips resolve against THIS list at finalize), with the research
        // result wedged in as context. An empty first pass (an error, a
        // cancel, a reasoning stub) degrades silently to the normal answer.
        std::string system2 = system;
        if (!research.empty())
            system2 += "\n\nSEMANTIC RESEARCH RESULT - what this question would normally"
                       " answer from this book:\n" + research +
                       "\n\nNow write the FINAL answer to the user's question. Use the research"
                       " result above as context: build on what it got right, correct what it"
                       " missed, and go beyond it with the numbered evidence above. Write"
                       " plain prose without any citation markers - the app inserts them"
                       " automatically.";
        // wantJson=false: the sidechat prompt asks for prose with [SOURCE_n]
        // markers - a json grammar here fights the prompt and, on a
        // thinking-default template, chokes the reply to a reasoning stub
        ok = AiChatStream(cfg, system2, hist, input, 0, nullptr, false,
                          [&](const std::string& piece) {
                              raw += piece;
                              AiEv* e = AiEvMake(AIEV_DELTA);
                              e->key = key; e->gen = gen;
                              e->a = WxU(AiExtractStreamingAnswer(raw));
                              AiPost(e);
                          }, full, err, &st->cancel, false);
        raw = full;
        if (ok) msources = AiParseStructured(AiStripThinkSpans(raw)).sources;
    }
    DWORD elapsed = GetTickCount() - t0;
    // finalize
    bool cancelled = st->cancel.load();
    if (cancelled) {
        AiEv* e = AiEvMake(AIEV_CANCEL);
        e->key = key; e->gen = gen;
        AiPost(e);
    } else if (ok && !raw.empty()) {
        std::string clean = AiStripThinkSpans(raw);
        AiModelReply parsed = AiParseStructured(clean);
        std::string body = parsed.answer.empty() ? clean : parsed.answer;
        std::vector<AiSource> sources;
        // the host authors the citations: the model's prose is matched
        // sentence by sentence against the very evidence the prompt fed,
        // chips go in where the words back them, and the sources array is
        // built from exactly those insertions - a chip without a backing
        // source is impossible by construction, which is the whole point
        // of the flip
        body = AiCollapseAnswerRuns(body);   // the model's own degeneration
                                             // guard: word runs no prose
                                             // contains collapse to one
        // PHASE 1 (already done): the answer streamed and landed clean - no
        // injection, no matcher, nothing between the model's prose and the
        // reader. PHASE 2 (here): an independent specialist pass reads the
        // FINISHED answer against the evidence and attaches the citations.
        // The two duties never share a process: the writer never decides
        // where its own chips go, and the mapper never writes prose.
        std::string text = body;
        const char* author = "none";
        std::vector<AiSource> unitSources;   // per unit, either face
        std::vector<std::string> units;
        if (mode == 1) {
            webSegs = AiSplitPageSegments(webPageText);
            units = webSegs;
            for (size_t u = 0; u < webSegs.size(); u++)
                unitSources.push_back(AiWebSourceForSeg(webSegs, u + 1));
        } else if (mode == 0 && !ev.empty()) {
            units.reserve(ev.size());
            for (auto& r : ev) units.push_back(r.chunk->text);
            for (size_t u = 0; u < ev.size(); u++)
                unitSources.push_back(AiDocSourceForChunk(ev, u + 1));
        }
        if (!units.empty()) {
            // the specialist flight: independent model call, strict JSON,
            // every mapping verified on both sides before a chip exists
            std::string mapped;
            AiError cerr;
            bool cok = AiChatBuffered(cfg, AiCiteSystem(units), {}, 
                                     "ANSWER TO MAP:\n" + body + "\n\nMAP IT NOW.",
                                     0, nullptr, false, mapped, cerr, &st->cancel, false);
            std::vector<AiCiteMap> maps = cok ? AiParseCiteMaps(mapped) : std::vector<AiCiteMap>();
            AiCiteResult cr = AiApplyCiteMaps(body, units, maps, unitSources);
            if (cr.ok) {
                text = cr.text;
                sources = std::move(cr.srcs);
                author = "specialist";
            }
            // the fallback: the specialist could not verify a single mapping
            // (network, JSON, or the answer genuinely draws on nothing) - the
            // local matcher takes the seat, same chips, same mint
            if (author[0] == 'n') {
                std::vector<int> ins;
                std::vector<std::string> chipIds;
                text = AiInjectCitations(body, units, ins, &chipIds);
                for (size_t i = 0; i < ins.size(); i++) {
                    AiSource s2 = (mode == 1)
                        ? AiWebSourceForSeg(webSegs, (size_t)ins[i])
                        : AiDocSourceForChunk(ev, (size_t)ins[i]);
                    if (i < chipIds.size()) s2.id = chipIds[i];
                    sources.push_back(std::move(s2));
                }
                author = ins.empty() ? "matcher0" : "matcher";
            }
        }
        // the injection's black-box flight recorder: a reader reporting "no
        // citations" without this line reports nothing usable - the log
        // states the evidence side (how many units, how much text), the
        // answer side (how many sentences) and what the matcher did with
        // the two, per answer, in one append-only line. evRun/bodyRun name
        // the longest identical-word run on each side: evRun high means the
        // evidence itself stuttered (the index guard and the extract stamp
        // answer that); bodyRun high with evRun low means the model loops
        // on its own and the answer guard is what stood between it and the
        // reader
        {
            size_t evRun = 0;
            if (mode == 1) for (auto& sg : webSegs) evRun = max(evRun, AiMaxWordRun(sg));
            else for (auto& r : ev) evRun = max(evRun, AiMaxWordRun(r.chunk->text));
            size_t bodyRun = AiMaxWordRun(body);
            std::string tmp;
            const char* t = std::getenv("TEMP");
            if (t && *t) tmp = t;
            else tmp = ".";
            std::ofstream db(tmp + "\\docsy_inject.log", std::ios::app);
            if (db) {
                db << "b=" << AI_BUILD_VER << " mode=" << mode << " units=" <<
                    (mode == 1 ? (int)webSegs.size() : (int)ev.size());
                size_t ub = 0;
                if (mode == 1) for (auto& sg : webSegs) ub += sg.size();
                else for (auto& r : ev) ub += r.chunk->text.size();
                db << " unitBytes=" << ub << " chips=" << (int)sources.size()
                   << " author=" << author
                   << " evRun=" << evRun << " bodyRun=" << bodyRun << "\n";
            }
        }
        AiEv* e = AiEvMake(AIEV_DONE);
        e->key = key; e->gen = gen;
        e->a = WxU(text);
        // sources blob
        std::string sb = "[";
        for (size_t i = 0; i < sources.size(); i++) {
            if (i) sb += ",";
            sb += "{\"id\":" + WxJsonStr(WxU(sources[i].id)) +
                  ",\"page\":" + std::to_string(sources[i].page) +
                  ",\"pageIndex\":" + std::to_string(sources[i].pageIndex) +
                  ",\"quote\":" + WxJsonStr(WxU(sources[i].quote)) +
                  ",\"reason\":" + WxJsonStr(WxU(sources[i].reason)) +
                  ",\"verified\":" + (sources[i].verified ? "true" : "false") +
                  ",\"location\":" + std::to_string(sources[i].location) +
                  ",\"rects\":[";
            for (size_t k = 0; k < sources[i].rects.size(); k++) {
                const FRect& r = sources[i].rects[k];
                if (k) sb += ",";
                sb += "[" + AiJsonNum(r.x) + "," + AiJsonNum(r.y) + "," +
                      AiJsonNum(r.w) + "," + AiJsonNum(r.h) + "]";
            }
            sb += "]";
            // the cited chunk's own words per page: the click's primary
            // highlight needle (the full passage, not the quote head) - rides
            // the answer blob into the transcript and the persisted history
            sb += ",\"passages\":[";
            for (size_t k = 0; k < sources[i].passages.size(); k++) {
                if (k) sb += ",";
                sb += "[" + std::to_string(sources[i].passages[k].first) + "," +
                      WxJsonStr(WxU(sources[i].passages[k].second)) + "]";
            }
            sb += "]";
            // the object closes here. The old line was "]}": one bracket too
            // many - passages (above) and rects (line ~1075) are already
            // closed, so that ] closed nothing, and with >=1 source the whole
            // blob was invalid JSON. PostWebMessageAsJson validates host-side
            // and rejected the answer frame with E_INVALIDARG (0x80070057) -
            // the field log's answerSent=1 with no echo and no page-gate, on
            // every build since passages rode the blob. With 0 sources the
            // blob was "[]" and valid: only cited answers ever died.
            sb += "}";
        }
        sb += "]";
        e->b = sb;
        e->d = (double)elapsed;
        AiPost(e);
    } else if (!ok) {
        if (!delivered) {
            AiEv* e = AiEvMake(AIEV_ERROR);
            e->key = key; e->gen = gen;
            e->a = WxU(err.Friendly());
            AiPost(e);
        }
    } else {
        if (!delivered) {          // empty reply, no error: a bad response
            AiEv* e = AiEvMake(AIEV_ERROR);
            e->key = key; e->gen = gen;
            e->a = WxU(AiError{ AI_ERR_BAD_RESPONSE }.Friendly());
            AiPost(e);
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_aiMtx);
        st->inflight = false;
        st->loadingBubble = false;
    }
}
static void AiStartReplyThread(const std::string& key, const std::string& input) {
    // detached: a background conversation's late finish must never hold the UI
    // thread hostage (the reply's state lives in the context map, the events
    // find their own way through the pump). The guard is the rule for every AI
    // worker: an uncaught exception on a detached thread is std::terminate -
    // the whole app dying five seconds after the user pressed send, with the
    // thinking box still spinning. The catch clears the flight's flags and
    // speaks through the pump, so the panel shows the failure instead of dying.
    std::thread([key, input]() {
        try {
            AiRunReply(key, input);
        } catch (...) {
            {
                std::lock_guard<std::mutex> lk(g_aiMtx);
                auto it = g_aiCtx.find(key);
                if (it != g_aiCtx.end()) {
                    it->second.inflight = false;
                    it->second.loadingBubble = false;
                }
            }
            AiEv* e = AiEvMake(AIEV_ERROR);
            e->key = key;
            e->a = WxU(L"The reply hit an internal error and was stopped. "
                       L"Nothing was harmed - ask again.");
            AiPost(e);
        }
    }).detach();
}

// ---- the AI panel HTML (resources 401) ----
static std::wstring AiPanelHtml() {
    HRSRC hs = FindResourceW(g.hinst, MAKEINTRESOURCEW(401), (LPCWSTR)RT_RCDATA);
    if (!hs) return L"";
    HGLOBAL hg = LoadResource(g.hinst, hs);
    if (!hg) return L"";
    const unsigned char* data = (const unsigned char*)LockResource(hg);
    DWORD len = SizeofResource(g.hinst, hs);
    if (!data || !len) return L"";
    std::vector<unsigned char> out;
    if (crxk::Inflate(data, len, out, 4 * 1024 * 1024) && !out.empty())
        return WxW(std::string((const char*)out.data(), out.size()));
    return WxW(std::string((const char*)data, len));
}
static std::wstring AiSumHtml() {
    HRSRC hs = FindResourceW(g.hinst, MAKEINTRESOURCEW(402), (LPCWSTR)RT_RCDATA);
    if (!hs) return L"";
    HGLOBAL hg = LoadResource(g.hinst, hs);
    if (!hg) return L"";
    const unsigned char* data = (const unsigned char*)LockResource(hg);
    DWORD len = SizeofResource(g.hinst, hs);
    if (!data || !len) return L"";
    std::vector<unsigned char> out;
    if (crxk::Inflate(data, len, out, 4 * 1024 * 1024) && !out.empty())
        return WxW(std::string((const char*)out.data(), out.size()));
    return WxW(std::string((const char*)data, len));
}

// ---- context binding (OpenAiChat's priority: editor, web, book) ----
static void AiSendSnapshot(AiCtxState& st) {
    // the transcript lands as one msgs frame
    std::string j = "{\"cmd\":\"msgs\",\"msgs\":[";
    for (size_t i = 0; i < st.msgs.size(); i++) {
        auto& m = st.msgs[i];
        if (i) j += ",";
        j += "{\"role\":" + std::string(m.role == 0 ? "\"user\"" : "\"bot\"") +
             ",\"content\":" + WxJsonStr(WxU(m.content)) +
             ",\"durMs\":" + std::to_string(m.durMs);
        // the sources ride the snapshot too: the old frame carried only role
        // and content, so a restored conversation's chips were all dead - the
        // page's chip map stayed empty, the click gate swallowed every cite,
        // and the jump-to-page promise died with the reopen
        if (!m.sources.empty()) {
            j += ",\"sources\":[";
            for (size_t s = 0; s < m.sources.size(); s++) {
                auto& src = m.sources[s];
                if (s) j += ",";
                j += "{\"id\":" + WxJsonStr(WxU(src.id)) +
                     ",\"page\":" + std::to_string(src.page) +
                     ",\"pageIndex\":" + std::to_string(src.pageIndex) +
                     ",\"quote\":" + WxJsonStr(WxU(src.quote)) +
                     ",\"reason\":" + WxJsonStr(WxU(src.reason)) +
                     ",\"verified\":" + (src.verified ? "true" : "false") +
                     ",\"location\":" + std::to_string(src.location) + "}";
            }
            j += "]";
        }
        j += "}";
    }
    j += "]}";
    AiPanelSend(j);
}
static void AiSendCtxFrame(AiCtxState& st) {
    const char* mode = st.mode == 1 ? "web" : "doc";
    std::string j = std::string("{\"cmd\":\"ctx\",\"mode\":\"") + mode + "\",\"title\":" +
                    WxJsonStr(st.title) +
                    ",\"deep\":" + std::string(st.deepMode ? "true" : "false") + "}";
    AiPanelSend(j);
    AiSendSnapshot(st);
    if (st.loadingBubble) AiPanelSend("{\"cmd\":\"loading\"}");
    AiPanelSend(WxW(AiStatusJson("status")));
}
static void AiBindContext() {
    std::string key;
    int mode = 0;
    std::wstring title, ref;
    // Word no longer carries a chat of its own: the panel binds ONLY the two
    // surfaces that own one - the browser (per-tab, the live page) and the
    // reader (per-book). The editor kept its binding only by seniority of the
    // old priority list; the reader asked for it gone, and its context (the
    // document text) is already reachable the way it always was: through the
    // document itself.
    if (g_editOn) {
        // Word mode: no chat binds here (2026-12). The panel may still stand
        // open from the reader's session - it shows the no-context face, the
        // same one a PDF-less reader shows, and binds the book again the
        // moment the reader takes the stage back.
        key = "";
    } else if (g_webOn) {
        mode = 1;
        WebTab* t = (g_wtCur >= 0 && g_wtCur < (int)g_wt.size()) ? &g_wt[g_wtCur] : nullptr;
        if (!t) return;
        wchar_t tb[32];
        _snwprintf_s(tb, _TRUNCATE, L"%llu", t->id);
        key = AiWebSessionKey(tb);
        title = t->title.empty() ? WebHostOf(t->url) : t->title;
        ref = t->url;
        std::lock_guard<std::mutex> lk(g_aiMtx);
        auto& st = g_aiCtx[key];
        st.pageTitle = WxU(t->title); st.pageUrl = WxU(t->url);
    } else {
        DocState& D = DVF();
        if (D.path.empty()) {
            // no book: the panel still opens (the VM answers "open a PDF first")
            key = "";
        } else {
            mode = 0;
            key = AiDocSessionKey(D.path);
            title = D.name;
            ref = D.path;
        }
    }
    // same key: the title may have drifted (a tab's load finished) but the
    // conversation must NOT reset - only the title line repaints
    if (key == g_aiCurKey && !key.empty()) {
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(key);
            if (it != g_aiCtx.end()) {
                it->second.title = title;
                AiPanelSend("{\"cmd\":\"title\",\"title\":" + WxJsonStr(title) + "}");
            }
        }
        // the rebind is the one event every panel return fires, so it owns
        // two heals a plain repaint never got: a build that died (the tick's
        // path-mismatch abort, a strand) must re-kick - the old early return
        // left it dead until the document CHANGED - and the strip must speak
        // the current truth, because the frame that froze it as "Preparing
        // document… 0%" may be the last status the page ever received. The
        // disk lock stays outside: the kickoff's cache load and file hash
        // ride their own mutex, not this one.
        if (mode == 0 && !g_aiIndexReady && !g_aiIndexing)
            AiIndexKickoff(DVF().path);
        AiPanelSend(WxW(AiStatusJson("status")));
        return;
    }
    auto resetDocIdx = [&]() {
        if (g_aiIndexing) {
            g_aiIndexing = false;
            g_aiSemWant = false;
            if (g.main) KillTimer(g.main, 4713);
            if (g_aiIdxChunk) { delete g_aiIdxChunk; g_aiIdxChunk = nullptr; }
        }
        g_aiIndexReady = false;
        g_aiSemReadyFlag = false;
        g_aiSemStatus.clear();
        {
            std::lock_guard<std::mutex> lk(g_aiIdxMtx);
            g_aiIndex = AiDocIndex();
        }
    };
    g_aiCurKey = key;
    if (key.empty()) {
        resetDocIdx();
        AiPanelSend("{\"cmd\":\"ctx\",\"mode\":\"doc\",\"title\":\"\"}");
        AiPanelSend(WxW(AiStatusJson("status")));
        return;
    }
    // the index rebind rides BEFORE the context frame now: the kickoff's
    // cache path arms the deck synchronously (ready the moment it returns),
    // and the restored transcript's dead-marker answers heal against that
    // deck before the snapshot frame flies - the old order sent the frame
    // first, so the heal always ran one bind too late (a restart showed the
    // conversation chipless until a SECOND bind, which never came)
    if (mode == 0) {
        std::string curId;
        {
            std::lock_guard<std::mutex> lk(g_aiIdxMtx);
            curId = g_aiIndex.docId;
        }
        // Rebind the live document index whenever the active PDF changes so a
        // newly opened PDF never inherits the previous book's vectors or
        // semComplete flag.
        if (curId != key) resetDocIdx();
        if (!g_aiIndexReady && !g_aiIndexing)
            AiIndexKickoff(DVF().path);
        else
            AiPanelSend(WxW(AiStatusJson("status")));
    }
    AiCtxState* st = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_aiMtx);
        st = &g_aiCtx[key];
        if (st->key.empty()) {
            st->key = key;
            st->mode = mode;
            st->title = title;
            st->pathOrRef = ref;
            // the doc chat's depth (NORMAL | DEEP) rides the store per
            // document: a restart and a rebind both find the reader's last
            // pick. The retired bookmode.* keys stay unread on purpose -
            // everyone lands on NORMAL, the face that always cites.
            if (mode == 0)
                st->deepMode = AiGetSetting("airesearch." + key, "0") == "1";
            // restore the newest conversation for this source (memory wins)
            AiConv* cv = AiHistLatest(mode == 1 ? "web" : "doc",
                                      WxU(st->pathOrRef));
            if (cv) { st->convId = cv->id; st->msgs = cv->msgs; }
        } else {
            st->mode = mode;
            st->title = title;
            if (mode == 0) st->pathOrRef = ref;
        }
        // the heal: the store's answers saved chipless (the marker families
        // the old resolvers dropped) re-resolve against the deck that is
        // armed by now - when the cache missed and a rebuild is RUNNING
        // instead, the build-finish path re-runs the heal and re-renders
        if (mode == 0 && !st->inflight) AiHealDocMsgs(st->msgs);
        AiSendCtxFrame(*st);
    }
}
static void AiIndexKickoff(const std::wstring& path);   // defined with the pump

// ---- the panel window host ----
// The panel is a DOCKED column, not an overlay: it parents on the main frame
// and lives in its own strip right of g.view (LayoutMain reserves the width),
// the same seat Avalanche's AiChatOverlay holds - the top edge under the
// toolbar row, the document pushed narrower instead of covered. The page
// paints its own opaque #1c1c1c sheet (the chrome tone): the earlier
// grain-through-transparent read broke in practice - a webview seat that
// moved onto pixels the book last painted showed those stale pixels straight
// through its transparent body.
static void AiPanelEnsure() {
    if (g_aiCtr || g_aiBuilding) return;
    WebEnsureEnv();
    if (!g_wvEnv) {
        // the engine warms up asynchronously: a silent bail here left the
        // panel's strip permanently empty (the dock reserved the width, the
        // parent's grain painted behind a webview that never came). The
        // summary's own cold-start knock (4722) covers its seat - this one
        // rings the panel's, and stands down the moment the runtime is
        // declared absent.
        if (!g_webFail && g.main) SetTimer(g.main, 4723, 250, nullptr);
        return;
    }
    if (g.main) KillTimer(g.main, 4723);
    g_aiBuilding = true;
    g_wvEnv->CreateCoreWebView2Controller(
        g.main,
        Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            [](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                g_aiBuilding = false;
                if (FAILED(hr) || !c) return S_OK;
                g_aiCtr = c;
                c->get_CoreWebView2(&g_aiWeb);
                wrl::ComPtr<ICoreWebView2Controller2> c2;
                if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2))) && c2)
                    c2->put_DefaultBackgroundColor({ 255, 0, 0, 0 });   // opaque: the
                                             // alpha-0 panel let whatever sat behind
                                             // the strip's pixels speak - a seat the
                                             // webview moved onto still carried the
                                             // book's last frame there, and the page's
                                             // own transparent body let it straight
                                             // through ("the background shows the
                                             // book and the app's background"). The
                                             // page paints its own #1c1c1c now; the
                                             // opaque handback only covers the load
                                             // flash
                EventRegistrationToken tk;
                g_aiWeb->add_WebMessageReceived(
                    Microsoft::WRL::Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                        [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                            LPWSTR msg = nullptr;
                            if (SUCCEEDED(a->get_WebMessageAsJson(&msg)) && msg) {
                                AiPanelMessage(msg);
                                CoTaskMemFree(msg);
                            }
                            return S_OK;
                        }).Get(), &tk);
                std::wstring html = AiPanelHtml();
                if (!html.empty()) g_aiWeb->NavigateToString(html.c_str());
                AiOverlayLayout();
                c->put_IsVisible(g_aiOn ? TRUE : FALSE);
                return S_OK;
            }).Get());
}
// the dock width the layout reserved this pass (LayoutMain owns the number;
// the panel just reads it, so every mode agrees on one strip)
static RECT g_aiLastBounds{ -1, -1, -1, -1 };
static void AiOverlayLayout(bool early) {   // the default rides common.h's prototype - a
                                            // default may be specified exactly once per scope
    if (!g.main || !g.view) return;
    if (!g_aiCtr) return;                    // the creation callback lays it out
    RECT vr; GetWindowRect(g.view, &vr);
    ScreenToClient(g.main, (POINT*)&vr);
    ScreenToClient(g.main, ((POINT*)&vr) + 1);
    RECT b{ 0, 0, 0, 0 };
    bool seat = g_aiDockW > 0 && vr.right > 0;
    if (seat) {
        // the right edge pins to the window, not to vr.right + dockW: the
        // view's own width grew by the card-gutter seam (LayoutMain), so the
        // panel's strip now carries those pixels - its left border pushes
        // right of the card's gutter, the page card's rounded corners draw
        // into the field, and the panel ends exactly at the window edge
        RECT mr; GetClientRect(g.main, &mr);
        b = { vr.right, vr.top, mr.right, vr.bottom };
    }
    // Hide before a move: a visible strip clips its own old rect out of every
    // repaint around it, and a moved strip would leave those holes stale
    // forever. A resize-drag only reseats when the strip actually moved, so
    // the steady drag stays flicker-free.
    if (early) {
        // LayoutMain's PRE-move call: the strip's final rect is not knowable
        // yet (the view has not moved), so all it does is hide - a visible
        // strip clips its own old rect out of the vacated-strip handout below.
        // The old code ran the full hide-move-show dance HERE, and Direct-
        // Composition ignores the flip's LockWindowUpdate: the panel visibly
        // jumped to a wrong intermediate rect, then again to the final one -
        // its own pace, the thing the flip lock was built to kill. The final
        // call (post-move) parks the real rect and shows.
        if (g_aiLastBounds.left >= 0 && g_aiLastBounds.right > g_aiLastBounds.left
            && !EqualRect(&g_aiLastBounds, &b))
            g_aiCtr->put_IsVisible(FALSE);     // seated (any rect) and about to change
                                               // (seat or unseat): hide before the moves
        return;
    }
    if (!EqualRect(&g_aiLastBounds, &b)) {
        g_aiCtr->put_IsVisible(FALSE);
        g_aiCtr->put_Bounds(b);
        g_aiLastBounds = b;
    }
    g_aiCtr->put_IsVisible(g_aiOn && seat ? TRUE : FALSE);
}
static void AiChatToggle() {
    FlipLock flip(g.main);                         // the dock's show/resize lands as ONE
                                                   // repaint: the panel and the re-flowed
                                                   // page change in the same frame
    g_aiOn = !g_aiOn;
    AiLoadSettings();
    // the workers' events ride g.main's own queue (ai_evt.inl) - no message-only
    // pump window, no per-surface dependency: a summary or notes opened before
    // the chat panel still hears its workers
    if (g_aiOn && !g_aiCtr) AiPanelEnsure();
    if (g_aiOn) AiBindContext();
    // the dock: the view gives the strip its width back and takes it again
    // here - LayoutMain reserves g_aiDockW and lays the panel out last
    LayoutMain();
    StatusRepaint();   // the footer's pane-shadow follows the card's right edge,
                       // which the dock just moved: the footer is its own child and
                       // does not ride the layout's repaints, so the stale falloff
                       // would drape over the bar until something else painted it
    AiSetSetting("app.aion", g_aiOn ? "1" : "0");   // the session remembers the panel
}
