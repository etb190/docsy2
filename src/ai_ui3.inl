// ---------------- docsy AI: the panel's message switch + the event pump ----------------
#pragma once
#include <fstream>

// ---- the connection test (AiSettingsViewModel.TestConnectionAsync) ----
static void AiRunTest(std::string settingsJson) {
    std::thread([settingsJson]() {
        // the worker's guard: an uncaught exception on a detached thread is
        // std::terminate - the test would take the whole app with it
        try {
        std::string out;
        auto finish = [&out](const std::string& line) {
            if (!out.empty()) out += "\n";
            out += line;
        };
        // a throwaway config from the panel's current fields
        AiCfg c;
        {
            crxk::J j;
            if (crxk::JParse(settingsJson, j) && j.t == 'o') {
                const crxk::J* p;
                if ((p = j.get("baseUrl")) && p->t == 's') c.baseUrl = WxW(p->s);
                if ((p = j.get("apiKey")) && p->t == 's') c.apiKey = WxW(p->s);
                if ((p = j.get("model")) && p->t == 's') c.model = WxW(p->s);
            }
        }
        // 1. the door probe (GET /models, 8s - IsAvailableAsync's availability check)
        {
            std::wstring root = c.baseUrl;
            while (!root.empty() && root.back() == L'/') root.pop_back();
            std::string resp; int status = 0;
            bool ok = AiHttpGetRaw(root + L"/models", c.apiKey, 8000, resp, status) &&
                      status >= 200 && status < 300;
            finish(ok ? "\xe2\x9c\x93 Provider reachable" :
                       ("\xe2\x9c\x97 Provider unreachable (HTTP " +
                        std::to_string(status) + ")"));
        }
        // 2. a real chat completion
        {
            AiError e;
            std::string content;
            bool ok = AiChatBuffered(c, "Reply with just 'OK'", {}, "test", 64, nullptr, false,
                                     content, e, nullptr, false) && !content.empty();
            finish(ok ? "\xe2\x9c\x93 Chat answered" :
                        ("\xe2\x9c\x97 Chat failed: " + WxU(e.Friendly())));
        }
        // 3. one embedding (a query-shaped probe: the sidechat's retrieval side)
        {
            std::vector<std::vector<float>> vecs;
            AiError e;
            bool ok = AiEmbedBatch(c, { "connection test" }, true, vecs, e, nullptr) &&
                      !vecs.empty() && !vecs[0].empty();
            finish(ok ? "\xe2\x9c\x93 Embeddings ready" :
                        ("\xe2\x9c\x97 Embeddings failed: " + WxU(e.Friendly())));
        }
        AiEv* ev = AiEvMake(AIEV_TEST_OUT);
        ev->a = out;
        AiPost(ev);
        } catch (...) {
            AiEv* ev = AiEvMake(AIEV_TEST_OUT);
            ev->a = "\xe2\x9c\x97 The test stopped after an internal error.";
            AiPost(ev);
        }
    }).detach();
}

// ---- the panel's message switch ----
static void AiPanelMessage(const wchar_t* json) {
    std::string u8 = WxU(json);
    crxk::J m;
    if (!crxk::JParse(u8, m) || m.t != 'o') return;
    const crxk::J* typ = m.get("type");
    if (!typ || typ->t != 's') return;
    std::string t = typ->s;
    if (t == "ready") {
        g_aiReady = true;
        AiBindContext();
    } else if (t == "close") {
        g_aiOn = false;
        LayoutMain();                        // the view takes its width back: the strip's
                                             // grain shows while the dock width is zeroed
    } else if (t == "newchat") {
        std::lock_guard<std::mutex> lk(g_aiMtx);
        auto it = g_aiCtx.find(g_aiCurKey);
        if (it != g_aiCtx.end() && !it->second.inflight) {
            // the swept conversation is archived, not destroyed
            AiCtxState& st = it->second;
            if (!st.msgs.empty()) {
                const char* kind = st.mode == 1 ? "web" : "doc";
                if (st.convId.empty())
                    st.convId = AiHistEnsure(kind, WxU(st.pathOrRef), WxU(st.title));
                AiHistUpsert(st.convId, kind, WxU(st.pathOrRef), WxU(st.title), st.msgs);
            }
            st.convId.clear();
            st.msgs.clear();
            st.pendingInput.clear();
            AiPanelSend("{\"cmd\":\"cleared\"}");
        }
    } else if (t == "send") {
        const crxk::J* tx = m.get("text");
        std::string input = tx && tx->t == 's' ? tx->s : "";
        // the page has already swept the input clean by the time this frame
        // lands: a silent drop here reads as "the message does not send" - the
        // composer emptied, nothing came back, no word of why. Every drop
        // speaks now.
        if (input.empty()) return;
        if (g_aiCurKey.empty()) {
            AiPanelSend("{\"cmd\":\"error\",\"text\":\"Open a PDF first, then ask me about it here.\"}");
            return;
        }
        AiCtxState* st = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(g_aiCurKey);
            if (it == g_aiCtx.end()) {
                AiPanelSend("{\"cmd\":\"error\",\"text\":\"Open a PDF first, then ask me about it here.\"}");
                return;
            }
            st = &it->second;
            if (st->inflight) {
                AiPanelSend("{\"cmd\":\"error\",\"text\":\"One answer is already on its way - let it finish or press the stop button.\"}");
                return;
            }
        }
        // the index gate serves BOTH doc faces now - the semantic pass runs
        // for every document answer (the citations never leave), so every
        // doc send queues behind the build the same way it always did
        if (st->mode == 0 && !g_aiIndexReady) {
            // queued behind the index build (or refused when the build failed)
            if (g_aiIndexing) {
                std::lock_guard<std::mutex> lk(g_aiMtx);
                st->pendingInput = input;
                st->msgs.push_back({ 0, input, (long long)GetTickCount64(), {} });
                st->loadingBubble = true;
                AiPanelSend("{\"cmd\":\"user\",\"text\":" + WxJsonStr(input) + "}");
                AiPanelSend("{\"cmd\":\"loading\",\"text\":\"Preparing document…\"}");
                return;
            }
            if (st->msgs.empty() && g_aiCtx[g_aiCurKey].pathOrRef.empty()) {
                AiPanelSend("{\"cmd\":\"error\",\"text\":\"Open a PDF first, then ask me about it here.\"}");
                return;
            }
            // not ready and NOT building: the build died (an abort, a strand).
            // The old fall-through answered from an EMPTY index - retrieval
            // found nothing, the model answered from the conversation history,
            // and its citation markers pointed at evidence that no longer
            // existed: every chip dead, no sources list. Kick the build first:
            // the kickoff loads the cache synchronously when one exists (ready
            // here means the answer runs now with real evidence) or reopens
            // the build, and the input queues behind it like any in-flight one.
            AiIndexKickoff(st->pathOrRef);
            if (g_aiIndexing) {
                std::lock_guard<std::mutex> lk(g_aiMtx);
                st->pendingInput = input;
                st->msgs.push_back({ 0, input, (long long)GetTickCount64(), {} });
                st->loadingBubble = true;
                AiPanelSend("{\"cmd\":\"user\",\"text\":" + WxJsonStr(input) + "}");
                AiPanelSend("{\"cmd\":\"loading\",\"text\":\"Preparing document…\"}");
                return;
            }
            if (!g_aiIndexReady) {
                AiPanelSend("{\"cmd\":\"error\",\"text\":\"The document index could not start - try reopening the PDF, then ask again.\"}");
                return;
            }
        }
        // the user bubble + the thinking box ride at once
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            st->msgs.push_back({ 0, input, (long long)GetTickCount64(), {} });
        }
        AiPanelSend("{\"cmd\":\"user\",\"text\":" + WxJsonStr(input) + "}");
        // the deep face's first pass works before anything streams - the
        // wait box names the work instead of a bare "Thinking…"
        AiPanelSend(std::string("{\"cmd\":\"loading\",\"text\":") +
                    (st->deepMode ? "\"Researching the book…\"}" : "\"Thinking…\"}"));
        st->loadingBubble = true;
        if (st->mode == 1) {
            // the live page: one fresh extraction per question - the pending
            // flag MUST ride here: the extraction's answer routes on it, and
            // an unarmed flag ate the question whole (the web sidechat's
            // "send and nothing happens" report)
            g_webAiPendingInput = input;
            g_webAiTextPending = true;
            AiWebExtract(++g_webAiCb);
        } else {
            AiStartReplyThread(g_aiCurKey, input);
        }
    } else if (t == "stop") {
        std::lock_guard<std::mutex> lk(g_aiMtx);
        auto it = g_aiCtx.find(g_aiCurKey);
        if (it != g_aiCtx.end()) it->second.cancel = true;
    } else if (t == "semantic") {
        AiSemanticToggle();
    } else if (t == "resend") {
        // the bubble's circle-arrow: answer the same question again. The last
        // user input of THIS conversation re-runs through the mode's own door
        // - no new user bubble (the question is already on the transcript),
        // the thinking box rides in like any send.
        std::string input;
        bool inflight = true, mode1 = false;
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(g_aiCurKey);
            if (it != g_aiCtx.end()) {
                AiCtxState* st = &it->second;
                inflight = st->inflight;
                mode1 = st->mode == 1;
                for (auto ri = st->msgs.rbegin(); ri != st->msgs.rend(); ++ri)
                    if (ri->role == 0) { input = ri->content; break; }
            }
        }
        if (input.empty()) {
            AiPanelSend("{\"cmd\":\"error\",\"text\":\"Nothing to ask again yet - say something first.\"}");
            return;
        }
        if (inflight) {
            AiPanelSend("{\"cmd\":\"error\",\"text\":\"One answer is already on its way - let it finish or press the stop button.\"}");
            return;
        }
        // the redo REPLACES: the old answer row dies with the press and the
        // new answer takes its seat, instead of stacking a second answer
        // under it. Everything after the last user bubble goes (the answer,
        // or every answer that followed it), the trimmed transcript
        // re-renders through the msgs frame, and persistence writes the
        // trimmed deck the moment the new answer lands (AiHistUpsert rides
        // AIEV_DONE). AiPanelSend never takes g_aiMtx, so the snapshot may
        // ride under the lock.
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(g_aiCurKey);
            if (it != g_aiCtx.end()) {
                AiCtxState* st = &it->second;
                size_t lastUser = st->msgs.size();
                for (size_t i = st->msgs.size(); i-- > 0; ) {
                    if (st->msgs[i].role == 0) { lastUser = i; break; }
                }
                if (lastUser < st->msgs.size()) {
                    st->msgs.resize(lastUser + 1);
                    AiSendSnapshot(*st);
                }
            }
        }
        // the deep face's first pass works before anything streams - the
        // wait box names the work instead of a bare "Thinking…"
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(g_aiCurKey);
            bool deep = it != g_aiCtx.end() && it->second.mode == 0 && it->second.deepMode;
            AiPanelSend(std::string("{\"cmd\":\"loading\",\"text\":") +
                        (deep ? "\"Researching the book…\"}" : "\"Thinking…\"}"));
            if (it != g_aiCtx.end()) it->second.loadingBubble = true;
        }
        if (mode1) {
            g_webAiPendingInput = input;
            g_webAiTextPending = true;
            AiWebExtract(++g_webAiCb);
        } else {
            AiStartReplyThread(g_aiCurKey, input);
        }
    } else if (t == "deepmode") {
        // the doc chat's depth picker above the composer (NORMAL | DEEP):
        // both faces retrieve and cite; this only arms the second pass. The
        // pick rides the live context and the store per document, so a
        // rebind or a restart keeps it.
        const crxk::J* on = m.get("on");
        bool deep = on && on->t == 'b' && on->b;
        std::lock_guard<std::mutex> lk(g_aiMtx);
        auto it = g_aiCtx.find(g_aiCurKey);
        if (it != g_aiCtx.end() && it->second.mode == 0) {
            it->second.deepMode = deep;
            AiSetSetting("airesearch." + g_aiCurKey, deep ? "1" : "0");
        }
    } else if (t == "settings-get") {
        AiPanelSend("{\"cmd\":\"settings\",\"settings\":" + AiSettingsJson() + "}");
    } else if (t == "settings-save") {
        const crxk::J* s = m.get("settings");
        if (s && s->t == 'o') {
            auto gs = [&](const char* k, std::wstring& v) {
                const crxk::J* p = s->get(k);
                if (p && p->t == 's') v = WxW(p->s);
            };
            auto gn = [&](const char* k, double& v) {
                const crxk::J* p = s->get(k);
                if (p && p->t == 'd') v = p->d;
            };
            auto gi = [&](const char* k, int& v) {
                const crxk::J* p = s->get(k);
                if (p && p->t == 'd') v = (int)p->d;
            };
            gs("baseUrl", g_aiCfg.baseUrl);
            gs("apiKey", g_aiCfg.apiKey);
            gs("model", g_aiCfg.model);
            gn("temperature", g_aiCfg.temperature);
            {
                double mt = g_aiCfg.maxTokens;
                gn("maxTokens", mt);
                g_aiCfg.maxTokens = (int)mt;
            }
            gn("topP", g_aiCfg.topP);
            gs("reasoningEffort", g_aiCfg.reasoningEffort);
            gs("embeddingModel", g_aiCfg.embeddingModel);
            gi("topK", g_aiCfg.topK);
            gi("evidenceBudget", g_aiCfg.evidenceBudget);
            gi("maxHistory", g_aiCfg.maxHistory);
            if (g_aiCfg.topK < 1) g_aiCfg.topK = 1;
            if (g_aiCfg.evidenceBudget < 1000) g_aiCfg.evidenceBudget = 1000;
            if (g_aiCfg.maxHistory < 2) g_aiCfg.maxHistory = 2;
            AiSaveSettings();
        }
    } else if (t == "settings-test") {
        const crxk::J* s = m.get("settings");
        if (s && s->t == 'o') {
            std::string sj;
            WxJsonEmit(*s, sj);
            AiRunTest(sj);
        }
    } else if (t == "prompts-get") {
        // the settings panel's prompt editor: every deck row, effective text
        // (store override where one exists) beside the built-in default
        AiPanelSend(std::string("{\"cmd\":\"prompts\",\"path\":") +
                    WxJsonStr(AiRootDir() + L"\\prompts.json") +
                    ",\"prompts\":" + AiPromptsGetJson() + "}");
    } else if (t == "prompts-save") {
        const crxk::J* ps = m.get("prompts");
        if (ps && ps->t == 'a') {
            AiPromptsApply(ps);
            AiPanelSend("{\"cmd\":\"prompts-saved\"}");
        }
    } else if (t == "history-open") {
        AiHistLoad();
        std::string curConv;
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(g_aiCurKey);
            if (it != g_aiCtx.end()) curConv = it->second.convId;
        }
        std::string j = "{\"cmd\":\"history\",\"entries\":[";
        // newest first
        std::vector<AiConv*> rows;
        for (auto& c : g_aiHist) rows.push_back(&c);
        std::sort(rows.begin(), rows.end(),
                  [](auto* a, auto* b) { return a->updatedAt > b->updatedAt; });
        for (size_t i = 0; i < rows.size(); i++) {
            auto* c = rows[i];
            if (i) j += ",";
            j += "{\"id\":" + WxJsonStr(WxU(c->id)) +
                 ",\"kind\":" + WxJsonStr(WxU(c->kind)) +
                 ",\"title\":" + WxJsonStr(WxU(c->title)) +
                 ",\"sourceRef\":" + WxJsonStr(WxU(c->sourceRef)) +
                 ",\"count\":" + std::to_string(c->msgs.size()) +
                 ",\"updated\":" + WxJsonStr(WxU(L"")) +
                 ",\"current\":" + (c->id == curConv ? "true" : "false") + "}";
        }
        j += "]}";
        AiPanelSend(j);
    } else if (t == "history-back") {
        // the live transcript rides again
        std::lock_guard<std::mutex> lk(g_aiMtx);
        auto it = g_aiCtx.find(g_aiCurKey);
        if (it != g_aiCtx.end()) AiSendSnapshot(it->second);
    } else if (t == "open-conv") {
        const crxk::J* id = m.get("id");
        if (id && id->t == 's') {
            AiConv* cv = AiHistById(id->s);
            if (cv) {
                std::lock_guard<std::mutex> lk(g_aiMtx);
                auto it = g_aiCtx.find(g_aiCurKey);
                if (it != g_aiCtx.end()) {
                    it->second.msgs = cv->msgs;
                    it->second.convId = cv->id;
                    AiSendSnapshot(it->second);
                }
            }
        }
    } else if (t == "del-conv") {
        const crxk::J* id = m.get("id");
        if (id && id->t == 's') {
            AiHistDelete(id->s);
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(g_aiCurKey);
            if (it != g_aiCtx.end() && it->second.convId == id->s) it->second.convId.clear();
        }
    } else if (t == "reopen") {
        // docsy has no external reopen path: the archive banner explains itself
    } else if (t == "page-gate") {
        // the page's blind-spot report: a frame PostWebMessageAsJson could
        // not parse arrives as a plain string, a non-object, or a page
        // exception. Without this line that entire failure class is
        // invisible to every diagnostic - the dead-citations saga lived
        // exactly here.
        const crxk::J* rs = m.get("reason"), * ln = m.get("len"),
                     * hd = m.get("head"), * mg = m.get("msg"), * at = m.get("at");
        {
            const char* tmp = std::getenv("TEMP");
            std::string dir = (tmp && *tmp) ? tmp : ".";
            std::ofstream db(dir + "\\docsy_inject.log", std::ios::app);
            if (db)
                db << "page-gate reason=" << (rs && rs->t == 's' ? rs->s : std::string("?"))
                   << " len=" << (ln && ln->t == 'd' ? (long)ln->d : -1)
                   << " head=" << (hd && hd->t == 's' ? hd->s : std::string("-"))
                   << " msg=" << (mg && mg->t == 's' ? mg->s : std::string("-"))
                   << " at=" << (at && at->t == 's' ? at->s : std::string("-"))
                   << "\n";
        }
    } else if (t == "cite-echo") {
        // the page's delivery receipt, logged the moment it answers: how
        // many chip markers the text carried, how many sources the frame
        // actually delivered, and their ids. When the reader reports dead
        // citations, this line beside author= separates "the host never
        // built them" (sources=0 there) from "the host built them but the
        // frame lost them" (author says chips>0, echo says sources=0).
        const crxk::J* tc = m.get("textChips"), * sc = m.get("sources"),
                     * lv = m.get("live"), * ids = m.get("ids"), * hh = m.get("hasH");
        {
            const char* tmp = std::getenv("TEMP");
            std::string dir = (tmp && *tmp) ? tmp : ".";
            std::ofstream db(dir + "\\docsy_inject.log", std::ios::app);
            if (db)
                db << "echo textChips=" << (tc && tc->t == 'd' ? (long)tc->d : -1)
                   << " sources=" << (sc && sc->t == 'd' ? (long)sc->d : -1)
                   << " live=" << (lv && lv->t == 'd' ? (long)lv->d : -1)
                   << " hasH=" << (hh && hh->t == 'b' ? (hh->b ? 1 : 0) : -1)
                   << " ids=" << (ids && ids->t == 's' ? ids->s : std::string("?"))
                   << "\n";
        }
        // the watchdog's receipt: the frame landed, the clock stops. Called
        // after the log line so "echo" and "ansdone ok" read in order.
        AiAnswerReceipt();
    } else if (t == "cite") {
        const crxk::J* id = m.get("id");
        if (id && id->t == 's') {
            AiCtxState* st = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_aiMtx);
                auto it = g_aiCtx.find(g_aiCurKey);
                if (it == g_aiCtx.end()) return;
                st = &it->second;
            }
            // find the source by its id across the assistant messages.
            // Exact match FIRST: ids are unique strings now (the flat
            // SOURCE_n era collided across answers - this search walked
            // newest-first and landed on a different chunk than the one the
            // chip's tooltip quoted). The numeric parse stays only as the
            // legacy fallback for restored transcripts whose ids a parse
            // once normalized; it must never shadow an exact id.
            AiSource* src = nullptr;
            for (auto it = st->msgs.rbegin(); it != st->msgs.rend() && !src; ++it)
                for (auto& s : it->sources)
                    if (s.id == id->s) { src = &s; break; }
            int n = src ? -1 : AiParseSourceId(id->s);
            if (!src && n >= 0)
                for (auto it = st->msgs.rbegin(); it != st->msgs.rend() && !src; ++it)
                    for (auto& s : it->sources)
                        if (AiParseSourceId(s.id) == n) { src = &s; break; }
            if (!src) return;
            if (st->mode == 1) {
                AiWebCiteJump(WxW(src->quote));
            } else if (st->mode == 0) {
                std::lock_guard<std::mutex> lk(g_aiMtx);
                // the cited page steers; the index only feeds the fallback
                if (src->pageIndex < 0) {
                    g.statusHoldText = L"The quoted passage could not be found in this document.";
                    g.statusHoldUntil = GetTickCount64() + 4000;
                    StatusRepaint();
                    return;
                }
                // the word-accurate roads first: the quote's own words against
                // the page's live text layer, one slim rect per line of quoted
                // words. The skeleton matcher carries the model's plain quote
                // onto the page's decorated Arabic (harakat, tatweel, hamza
                // carriers, alef maqsura), and the locator's gap and span
                // guards keep a needle of common words that scatters across
                // the page from lighting everything between its farthest two
                // matches - the unguarded subsequence walk was the second blob
                // the reader kept hitting. The cited page goes first, then its
                // neighbors: a passage walks over a page break and the chunk's
                // attribution lands where the chunk starts. The cross-page
                // road follows: a passage straddling the break matches no
                // single page, and the joined two-page stream is the only
                // reader that sees it whole.
                std::vector<FRect> rects, rects2;
                int navPage = -1, page2 = -1;
                // the passages road first: the cited chunk's OWN words per page
                // (the whole passage the answer drew from, word-sliced per page
                // at resolve time and persisted with the transcript), matched
                // against the page's live cells - word-accurate per-line rects
                // over the FULL passage. The roads below stay for the model's
                // precise short quotes and the transcripts that predate the
                // passages field.
                for (auto& pr : src->passages) {
                    if (pr.second.empty() || pr.first < 0 || pr.first >= DVF().n) continue;
                    std::vector<FRect> r;
                    if (!AiQuotePageRects(DVF(), pr.first, pr.second, r) || r.empty()) continue;
                    if (navPage < 0) { navPage = pr.first; rects = std::move(r); }
                    else if (page2 < 0) { page2 = pr.first; rects2 = std::move(r); break; }
                }
                if (navPage < 0 && !src->quote.empty()) {
                    int nearPages[3] = { src->pageIndex, src->pageIndex + 1, src->pageIndex - 1 };
                    for (int pi : nearPages) {
                        if (pi < 0 || pi >= DVF().n) continue;
                        if (AiQuotePageRects(DVF(), pi, src->quote, rects)) { navPage = pi; break; }
                    }
                    if (navPage < 0) {
                        int pairs[2] = { src->pageIndex, src->pageIndex - 1 };
                        for (int pi : pairs) {
                            if (pi < 0) continue;
                            if (AiQuoteRectsCross(DVF(), pi, src->quote, page2, rects, rects2)) {
                                navPage = pi; break;
                            }
                        }
                    }
                }
                // the geometric floor: the cited chunk's own words on the cited
                // page. The chunk's span box rides the source itself (recorded
                // at answer time from the index's own pages, persisted with the
                // transcript), intersected with the page's live cells into one
                // slim rect per cited line - a quote the model reshaped past the
                // matchers still lights the passage it came from, word-anchored,
                // with no index round-trip and no text matching. The span's raw
                // box is reserved for a page the text layer cannot carry (a scan
                // in flight, an engine nothing reads), where it is the only
                // geometry that exists.
                if (navPage < 0 && !src->rects.empty()) {
                    int sr = AiSpanPageRects(DVF(), src->pageIndex, src->rects[0], rects);
                    if (sr > 0) navPage = src->pageIndex;
                    else if (sr < 0) {
                        rects.push_back(src->rects[0]);
                        navPage = src->pageIndex;
                    }
                }
                if (navPage < 0) navPage = src->pageIndex;   // the page lands, no highlight
                AiNavigateToSource(navPage, page2, rects, rects2);
            }
        }
    }
}

// ---- the workers' event pump (the UI thread's side of the WM_APP channel) ----
static void AiHandleEvent(AiEv* e) {
    std::unique_ptr<AiEv> hold(e);
    switch (e->kind) {
    case AIEV_DELTA: {
        // the streaming paint: the visible answer behind the scaffolding
        if (e->key == g_aiCurKey && !e->a.empty())
            AiPanelSend("{\"cmd\":\"delta\",\"text\":" + WxJsonStr(e->a) + "}");
        break;
    }
    case AIEV_DONE: {
        AiCtxState* st = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(e->key);
            if (it == g_aiCtx.end()) break;
            st = &it->second;
            // the transcript row + persistence (the answer is saved the moment it lands)
            AiChatMsg m;
            m.role = 1;
            m.content = e->a;
            m.ts = (long long)GetTickCount64();
            m.durMs = (int)e->d;             // the footer's "took Xs" label
            // sources back into the transcript for the citation clicks
            crxk::J sb;
            if (crxk::JParse(e->b, sb) && sb.t == 'a')
                for (auto& s : sb.a) {
                    if (s.t != 'o') continue;
                    AiSource src;
                    const crxk::J* p;
                    if ((p = s.get("id")) && p->t == 's') src.id = p->s;
                    if ((p = s.get("page")) && p->t == 'd') src.page = (int)p->d;
                    if ((p = s.get("pageIndex")) && p->t == 'd') src.pageIndex = (int)p->d;
                    if ((p = s.get("quote")) && p->t == 's') src.quote = p->s;
                    if ((p = s.get("reason")) && p->t == 's') src.reason = p->s;
                    if ((p = s.get("verified")) && p->t == 'b') src.verified = p->b;
                    if ((p = s.get("location")) && p->t == 'd') src.location = (int)p->d;
                    // the cited span's box (the geometric floor's geometry) rides
                    // the answer blob so a click can light the chunk's words
                    const crxk::J* rr = s.get("rects");
                    if (rr && rr->t == 'a')
                        for (auto& rq : rr->a) {
                            if (rq.t != 'a' || rq.a.size() < 4) continue;
                            src.rects.push_back({ (float)rq.a[0].d, (float)rq.a[1].d,
                                                  (float)rq.a[2].d, (float)rq.a[3].d });
                        }
                    // the chunk's own words per page: the click's primary needle
                    // (the full passage, not the quote head)
                    const crxk::J* pp = s.get("passages");
                    if (pp && pp->t == 'a')
                        for (auto& pq : pp->a) {
                            if (pq.t != 'a' || pq.a.size() < 2) continue;
                            if (pq.a[0].t != 'd' || pq.a[1].t != 's') continue;
                            src.passages.push_back({ (int)pq.a[0].d, pq.a[1].s });
                        }
                    m.sources.push_back(std::move(src));
                }
            st->msgs.push_back(std::move(m));
            const char* kind = st->mode == 1 ? "web" : "doc";
            if (st->convId.empty())
                st->convId = AiHistEnsure(kind, WxU(st->pathOrRef), WxU(st->title));
            AiHistUpsert(st->convId, kind, WxU(st->pathOrRef), WxU(st->title), st->msgs);
            if (st->mode == 1 && !st->msgs.empty()) {
                // the notes tab's save-all rides the last assistant's cards? no:
                // g_aiNotesCards stays the notes feature's own state
            }
        }
        // the seam's own receipt: did the answer's key still match the
        // panel's current context, and did the frame actually leave the
        // host? Sent beside the blob so a field log can order the two ends.
        {
            const char* tmp = std::getenv("TEMP");
            std::string dir = (tmp && *tmp) ? tmp : ".";
            std::ofstream db(dir + "\\docsy_inject.log", std::ios::app);
            if (db)
                db << "done keyMatch=" << (e->key == g_aiCurKey ? 1 : 0)
                   << " answerSent=" << ((e->key == g_aiCurKey) ? 1 : 0)
                   << " blobBytes=" << (int)e->b.size()
                   << " textBytes=" << (int)e->a.size()
                   << " dur=" << (long)e->d
                   << "\n";
        }
        if (e->key == g_aiCurKey) {
            std::string j = "{\"cmd\":\"answer\",\"text\":" + WxJsonStr(e->a) +
                            ",\"sources\":" + e->b +
                            ",\"durMs\":" + std::to_string((int)e->d) +
                            ",\"duration\":\"" + AiFormatDuration((DWORD)e->d) + "\"" +
                            ",\"model\":" + WxJsonStr(g_aiCfg.model) + "}";
            AiPanelSend(j);
            // the watchdog: the 105 field log showed this exact post leaving
            // the host and never arriving (no echo, no page-gate) - the arm
            // starts the 700ms clock whose tick re-sends and, failing that,
            // delivers past the pipe. A healthy run sees only "ok".
            AiAnswerArm(j);
        }
        break;
    }
    case AIEV_ERROR: {
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(e->key);
            if (it != g_aiCtx.end()) it->second.loadingBubble = false;
        }
        if (e->key == g_aiCurKey)
            AiPanelSend("{\"cmd\":\"error\",\"text\":" + WxJsonStr(e->a) + "}");
        break;
    }
    case AIEV_CANCEL: {
        {
            std::lock_guard<std::mutex> lk(g_aiMtx);
            auto it = g_aiCtx.find(e->key);
            if (it != g_aiCtx.end()) it->second.loadingBubble = false;
        }
        if (e->key == g_aiCurKey) AiPanelSend("{\"cmd\":\"cancel\"}");
        break;
    }
    case AIEV_IDX_STATUS:
        AiPanelSend(WxW(AiStatusJson("status")));
        break;
    case AIEV_SEM_STATUS:
        g_aiSemStatus = WxW(e->a);
        if (!g_aiSemActive) g_aiSemReadyFlag = e->a.find("ready") != std::string::npos;
        AiPanelSend(WxW(AiStatusJson("status")));
        // every pass exit posts a status, so the pre-booked rebuild (the
        // second press during a drain) starts HERE on the UI thread - the
        // seat lock and the panel send both belong to this thread
        if (g_aiSemRestart && !g_aiSemActive) {
            g_aiSemRestart = false;
            AiSemanticStart();
        }
        break;
    case AIEV_SEM_INDEX: {
        // the embedding pass's handback: merge its vectors into the LIVE seat.
        // The old pass saved its file and dropped the memory - the live dim
        // stayed 0 and every answer in the session retrieved by keyword alone,
        // so the nemotron embeddings the user just paid for never spoke. A
        // merge only lands when the seat still holds the same document AND
        // the same chunk deck (a doc switch or a re-index between the copy
        // and the handback invalidates the ride: the next pass rebuilds).
        if (e->heavy && e->heavy->dim > 0 &&
            !e->heavy->vectors.empty() &&
            e->heavy->vectors.size() == e->heavy->chunks.size()) {
            std::lock_guard<std::mutex> lk(g_aiIdxMtx);
            if (e->heavy->docId == g_aiIndex.docId &&
                e->heavy->chunks.size() == g_aiIndex.chunks.size()) {
                g_aiIndex.dim = e->heavy->dim;
                // slot-wise, not a blind move: a FAILED or stopped pass also
                // hands back - its landed slots ride home while its gaps keep
                // whatever the seat already held, so a resume never un-lands
                // a vector the seat already had
                if (g_aiIndex.vectors.size() == g_aiIndex.chunks.size() &&
                    g_aiIndex.vectors.size() == e->heavy->vectors.size()) {
                    for (size_t i = 0; i < e->heavy->vectors.size(); i++)
                        if (!e->heavy->vectors[i].empty())
                            g_aiIndex.vectors[i] = std::move(e->heavy->vectors[i]);
                } else {
                    g_aiIndex.vectors = std::move(e->heavy->vectors);
                }
                if (e->heavy->semRefused.size() == g_aiIndex.chunks.size())
                    g_aiIndex.semRefused = e->heavy->semRefused;
                g_aiIndex.embModel = e->heavy->embModel;
                g_aiIndex.prefixKey = e->heavy->prefixKey;
                g_aiIndex.semComplete = e->heavy->semComplete;
            }
        }
        break;
    }
    case AIEV_NOTES_STATUS:
        // the cards report to the sidebar's notes seat, not the chat panel
        NotesPost("{\"cmd\":\"notes-status\",\"text\":" + WxJsonStr(e->a) +
                  ",\"busy\":" + (e->flag ? "true" : "false") + "}");
        break;
    case AIEV_NOTES_CARDS: {
        crxk::J sb;
        if (crxk::JParse(e->b, sb) && sb.t == 'a') {
            g_aiNotesCards.clear();
            for (auto& s : sb.a) {
                if (s.t != 'o') continue;
                AiNoteCard c;
                const crxk::J* p;
                if ((p = s.get("first")) && p->t == 'd') c.first = (int)p->d;
                if ((p = s.get("last")) && p->t == 'd') c.last = (int)p->d;
                if ((p = s.get("content")) && p->t == 's') c.content = p->s;
                g_aiNotesCards.push_back(std::move(c));
            }
        }
        NotesPost("{\"cmd\":\"notes-cards\",\"cards\":" + e->b +
                  ",\"busy\":" + (g_aiNotesBusy ? "true" : "false") + "}");
        break;
    }
    case AIEV_WEB_TEXT: {
        // the browser extraction's answer: store the snapshot, route the waiter
        std::lock_guard<std::mutex> lk(g_aiMtx);
        g_webAiText = e->a;
        if (g_webAiTextPending) {
            g_webAiTextPending = false;
            std::string input = g_webAiPendingInput;
            std::string key = g_aiCurKey;
            if (key.empty() || g_webAiText.empty() ||
                g_webAiText.find("\"ok\":true") == std::string::npos) {
                AiPanelSend("{\"cmd\":\"error\",\"text\":\"I can't read a page here. Open a web page in the browser tab and ask again.\"}");
                break;
            }
            AiStartReplyThread(key, input);
        } else if (g_sumWebPending != 0 && e->gen == g_sumWebPending) {
            // the web seat's extraction: the thread takes the page text. Every
            // state and post below belongs to SUM_WEB - the web navigator's
            // runs never touch the document seat's busy flag or window.
            if (g_webAiText.empty() ||
                g_webAiText.find("\"ok\":true") == std::string::npos) {
                SumPostSeat(SUM_WEB, "{\"cmd\":\"error\",\"gen\":" + std::to_string(e->gen) +
                        ",\"text\":\"I can't read a page here. Open a web page in the browser tab and try again.\"}");
                g_sumBusy[SUM_WEB] = false;
                g_sumWebPending = 0;
                break;
            }
            g_sumWebPending = 0;
            unsigned long long gen = e->gen;
            // the page IS the range: no [p. N] anchors
            crxk::J snap;
            std::wstring pageText;
            if (crxk::JParse(g_webAiText, snap) && snap.t == 'o') {
                const crxk::J* tx = snap.get("text");
                if (tx && tx->t == 's') pageText = WxW(tx->s);
            }
            // the start message's own dropdowns, parked when it fired - the
            // old road hardcoded English/1000/nonfiction here and the web
            // card's selects never reached the prompt
            int words = g_sumWebWords;
            std::string lang = g_sumWebLang, genre = g_sumWebGenre;
            std::string docId = "web_" + AiSha256Hex16(pageText);
            unsigned long long run = g_sumRun[SUM_WEB];   // this thread's owner token
            auto cancel = g_sumCancel[SUM_WEB];           // this run's own stop flag
            std::thread([gen, run, cancel, docId, pageText, words, lang, genre]() {
                // the worker's guard: an uncaught exception on a detached
                // thread is std::terminate - the run would take the app down
                try {
                    AiSumRun(gen, run, cancel, docId, pageText, 1, 1, words, lang, genre, false, SUM_WEB);
                } catch (...) {
                    if (run == g_sumRun[SUM_WEB]) g_sumBusy[SUM_WEB] = false;
                    AiEv* se = AiEvMake(AIEV_SUM_ERROR);
                    se->gen = gen;
                    se->a = WxU(L"The run stopped after an internal error.");
                    AiPost(se);
                }
            }).detach();
        }
        break;
    }
    case AIEV_ED_TEXT:
        // retired with the editor chat (2026-12): no page posts "aitext"
        // anymore, so an arrival here is a dead letter - accepted, dropped.
        break;
    case AIEV_EXTRACT_DONE: {
        int what = atoi(e->key.c_str());
        if (what == 1) {
            // notes: the text rides to the model thread
            std::wstring text = WxW(e->a);
            int first = g_range.first, last = g_range.last;
            AiNotesRunModel(text, first, last);
        } else if (what == 2) {
            // the beaker's range test: the tester probe answers what it saw.
            // The run token rides along like any summary thread: a Start
            // pressed mid-test redirects (bumps g_sumRun), and this probe's
            // completion must not un-busy the run that replaced it.
            unsigned long long gen = e->gen;
            unsigned long long run = g_sumRun[SUM_DOC];   // the beaker rides the doc seat
            std::wstring text = WxW(e->a);
            std::thread([gen, run, text]() {
                // the worker's guard: an uncaught exception on a detached
                // thread is std::terminate - the probe would take the app down
                try {
                    if (AiLetters(text) < 50) {
                        // the probe's verdict rides the pump like every other
                        // thread's word: a webview call from this thread died in
                        // the apartment wall and the beaker never reported
                        AiEv* te = AiEvMake(AIEV_SUM_TESTOUT);
                        te->gen = gen;
                        te->a = "The selected pages have no readable text to verify.";
                        te->flag = false;
                        AiPost(te);
                        if (run == g_sumRun[SUM_DOC]) g_sumBusy[SUM_DOC] = false;
                        return;
                    }
                    AiLoadSettings();
                    AiCfg cfg = g_aiCfg;
                    std::string sys = PromptBodyOf("tester_standard");
                    std::string content;
                    AiError err;
                    bool ok = AiChatBuffered(cfg, sys, {}, WxU(text), 2048,
                                             nullptr, true, content, err, nullptr);
                    std::string out = ok ? content : WxU(err.Friendly());
                    AiEv* te = AiEvMake(AIEV_SUM_TESTOUT);
                    te->gen = gen;
                    te->a = out;
                    te->flag = ok;
                    AiPost(te);
                    if (run == g_sumRun[SUM_DOC]) g_sumBusy[SUM_DOC] = false;
                } catch (...) {
                    AiEv* te = AiEvMake(AIEV_SUM_TESTOUT);
                    te->gen = gen;
                    te->a = "The probe stopped after an internal error.";
                    te->flag = false;
                    AiPost(te);
                    if (run == g_sumRun[SUM_DOC]) g_sumBusy[SUM_DOC] = false;
                }
            }).detach();
        } else if (what == 0) {
            // summary: the thread takes the text. The doc's cache key rides
            // the extraction job's own path - DVF() or the index pump's path
            // can point somewhere else by the time the extraction lands, and
            // a digest cached under the wrong document is a digest lost.
            unsigned long long gen = e->gen;
            std::wstring text = WxW(e->a);
            int first = g_range.first, last = g_range.last;
            int words = g_range.words;
            std::string lang = g_range.lang, genre = g_range.genre;
            bool bypass = g_range.bypass;
            std::string docId = AiDocSessionKey(g_range.path);
            unsigned long long run = g_sumRun[SUM_DOC]; // this thread's owner token
            auto cancel = g_sumCancel[SUM_DOC];         // this run's own stop flag
            std::thread([gen, run, cancel, docId, text, first, last, words, lang, genre, bypass]() {
                // the worker's guard: an uncaught exception on a detached thread is
                // std::terminate - the run would take the app down; the page hears
                // a plain error instead
                try {
                    AiSumRun(gen, run, cancel, docId, text, first, last, words, lang, genre, bypass, SUM_DOC);
                } catch (...) {
                    if (run == g_sumRun[SUM_DOC]) g_sumBusy[SUM_DOC] = false;
                    AiEv* se = AiEvMake(AIEV_SUM_ERROR);
                    se->gen = gen;
                    se->a = WxU(L"The run stopped after an internal error.");
                    AiPost(se);
                }
            }).detach();
        }
        break;
    }
    case AIEV_SUM_DELTA:
        SumPostSeat(SumOwnerOf(e->gen), "{\"cmd\":\"delta\",\"gen\":" + std::to_string(e->gen) +
                ",\"text\":" + WxJsonStr(e->a) + "}");
        break;
    case AIEV_SUM_DONE: {
        int owner = SumOwnerOf(e->gen);   // the gen names its window: the two seats
                                          // run side by side and never share a post
        int words = 0;
        for (size_t i = 0; i < e->a.size(); i++)
            if (!isspace((unsigned char)e->a[i])) {
                words++;
                while (i < e->a.size() && !isspace((unsigned char)e->a[i])) i++;
            }
        bool fromCache = e->b == "fromCache";
        // the counts ride ALWAYS - a cache hit still fills the page, the user
        // still wants to know how much text is on it; "from cache" shrinks to
        // a suffix and never replaces the numbers again
        std::string status = std::to_string(words) + " words · " +
                             std::to_string(e->a.size()) + " chars" +
                             (fromCache ? " · from cache" : "");
        // Ring natively regardless of popup fold state so the sound is always full
        // volume and reliable; pass ping:false so the page never double-rings.
        bool currentRun = e->gen == g_sumGen[owner];   // a superseded run's chime
                                                       // belongs to no one alive
        if (currentRun && AiGetSetting("summary.ping.enabled", "1") != "0")
            SumPingNative(false);
        SumPostSeat(owner, "{\"cmd\":\"done\",\"gen\":" + std::to_string(e->gen) +
                ",\"text\":" + WxJsonStr(e->a) +
                ",\"status\":" + WxJsonStr(status) +
                ",\"ping\":false" +
                ",\"model\":" + WxJsonStr(g_aiCfg.model) + "}");
        // the saved digest rides the CURRENT run's gen: a superseded run's
        // completion (its text already gen-gated away on the page) must not
        // overwrite the digest row with the old range. The document seat keys
        // by the open file; the web seat by the page's address.
        if (owner == SUM_DOC && e->gen == g_sumGen[SUM_DOC]) {
            DocState& D = DVF();
            if (!D.path.empty()) {
                std::string docId = AiDocSessionKey(D.path);
                int last = min(g_sumStart + g_sumRange - 1, D.n);
                AiSetSetting("summary.digest." + docId, e->a);
                AiSetSetting("summary.digest." + docId + ".first", std::to_string(g_sumStart));
                AiSetSetting("summary.digest." + docId + ".last", std::to_string(last));
                AiSetSetting("summary.digest." + docId + ".model", WxU(g_aiCfg.model));
                AiSetSetting("summary.start." + docId, std::to_string(g_sumStart));
            }
        } else if (owner == SUM_WEB && e->gen == g_sumGen[SUM_WEB]
                   && !g_sumWebDocId.empty()) {
            AiSetSetting("summary.digest." + g_sumWebDocId, e->a);
            AiSetSetting("summary.digest." + g_sumWebDocId + ".model", WxU(g_aiCfg.model));
        }
        break;
    }
    case AIEV_SUM_ERROR: {
        int owner = SumOwnerOf(e->gen);
        if (e->gen == g_sumGen[owner] && AiGetSetting("summary.ping.enabled", "1") != "0")
            SumPingNative(true);
        SumPostSeat(owner, "{\"cmd\":\"error\",\"gen\":" + std::to_string(e->gen) +
                ",\"text\":" + WxJsonStr(e->a) + "}");
        g_sumBusy[owner] = false;
        break;
    }
    case AIEV_SUM_NOTEXT: {
        int owner = SumOwnerOf(e->gen);
        if (e->gen == g_sumGen[owner] && AiGetSetting("summary.ping.enabled", "1") != "0")
            SumPingNative(true);
        SumPostSeat(owner, "{\"cmd\":\"notext\",\"gen\":" + std::to_string(e->gen) + "}");
        break;
    }
    case AIEV_SUM_PROGRESS:
        SumPostSeat(SumOwnerOf(e->gen), "{\"cmd\":\"progress\",\"gen\":" + std::to_string(e->gen) +
                ",\"text\":" + WxJsonStr(e->a) + "}");
        break;
    case AIEV_TEST_OUT:
        AiPanelSend("{\"cmd\":\"test\",\"text\":" + WxJsonStr(e->a) + "}");
        break;
    case AIEV_SUM_TESTOUT:   // the beaker's verdict, landed on the UI thread
                             // where the webview call can actually speak
        SumPost("{\"cmd\":\"test-out\",\"gen\":" + std::to_string(e->gen) +
                ",\"text\":" + WxJsonStr(e->a) +
                ",\"ok\":" + (e->flag ? "true" : "false") + "}");
        break;
    case AIEV_WORD_OUT: {    // the word plate's Define/Explain answer lands on
                             // the UI thread - the only ground a webview post
                             // can cross - and rides home to its own seat
        int seat = atoi(e->key.c_str());
        if (seat < 0 || seat >= SUM_SEATS) seat = SUM_DOC;
        SumPostSeat(seat, "{\"cmd\":\"word-answer\",\"action\":" + WxJsonStr(e->b) +
                ",\"text\":" + WxJsonStr(e->a) +
                ",\"ok\":" + (e->flag ? "true" : "false") + "}");
        break;
    }
    case AIEV_RECAP_OUT: {   // the recap's own distilled answer: the key names
                             // the digest it recaps, so the page can drop a
                             // stale pass's late landing itself
        int rseat = e->b.empty() ? SUM_DOC : atoi(e->b.c_str());
        if (rseat < 0 || rseat >= SUM_SEATS) rseat = SUM_DOC;
        SumPostSeat(rseat, "{\"cmd\":\"recap-answer\",\"key\":" + WxJsonStr(e->key) +
                ",\"text\":" + WxJsonStr(e->a) +
                ",\"ok\":" + (e->flag ? "true" : "false") + "}");
        break;
    }
    case AIEV_SUM_PREFETCH: {   // the buffer's fill: the thread's word comes
                                // home here, on the UI thread, before any
                                // webview hears it. Empty = the fill failed
                                // or found nothing - the page must hear that
                                // too, or its chip hangs on "generating".
                                // A key of "N:loading"/"N:delta" is the
                                // streaming fill's own progress: the fill
                                // generates the same way as the main
                                // summary, a loading box then deltas.
        std::string key = e->key;
        size_t colon = key.find(':');
        if (colon != std::string::npos) {
            int pf = atoi(key.c_str());
            std::string what = key.substr(colon + 1);
            if (what == "loading") {
                SumPost("{\"cmd\":\"prefetch-loading\",\"start\":" + std::to_string(pf) + "}");
            } else if (what == "delta" && !e->a.empty()) {
                SumPost("{\"cmd\":\"prefetch-delta\",\"start\":" + std::to_string(pf) +
                        ",\"text\":" + WxJsonStr(e->a) + "}");
            }
            break;
        }
        int first = atoi(e->key.c_str());
        if (!e->a.empty()) {
            if (AiGetSetting("summary.ping.enabled", "1") != "0" &&
                AiGetSetting("summary.buffer.enabled", "1") != "0")
                SumPingNative(false);
            SumPost("{\"cmd\":\"prefetch-ready\",\"start\":" + std::to_string(first) +
                    ",\"text\":" + WxJsonStr(e->a) +
                    ",\"ping\":false}");
        } else {
            SumPost("{\"cmd\":\"prefetch-fail\",\"start\":" + std::to_string(first) + "}");
        }
        break;
    }
    case AIEV_TTS_STATE: {   // the reader voice's state lands on the UI thread
                             // - the only ground a webview post can cross - and
                             // rides to both cards (either may have pressed
                             // Play). n is the text session's epoch (a new Play
                             // bumps it, a resume keeps it), done marks a read
                             // that reached the end - the card's walking light
                             // rebases on n and goes out on done. A comeback
                             // rides its own words along (a): a card whose map
                             // died rebuilds the light's ground from them.
        std::string j = std::string("{\"cmd\":\"tts-state\",\"playing\":")
                      + (e->flag ? "true" : "false")
                      + ",\"n\":" + std::to_string((long long)e->gen)
                      + ",\"done\":" + std::string(e->d > 0.5 ? "true" : "false");
        if (!e->a.empty()) j += ",\"text\":" + WxJsonStr(e->a);
        j += "}";
        SumPostSeat(SUM_DOC, j);
        SumPostSeat(SUM_WEB, j);
        break;
    }
    case AIEV_TTS_TOAST:     // the voice road's own words for the user: nothing
                             // to play, no resume point, an engine that could
                             // not be prepared - the card's toast says it
        SumPostSeat(SUM_DOC, "{\"cmd\":\"tts-toast\",\"msg\":" + WxJsonStr(e->a) + "}");
        SumPostSeat(SUM_WEB, "{\"cmd\":\"tts-toast\",\"msg\":" + WxJsonStr(e->a) + "}");
        break;
    default:
        break;
    }
}

// ---- the mode flip: the reader/editor/browser switches rebind the context ----
static void AiModeChanged() {
    if (!g_aiOn) return;
    AiBindContext();
}

