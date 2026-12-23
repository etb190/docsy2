<p align="center"><img src="logo.png" width="128" alt="Docsy2"></p>

# Docsy2

Tiny, fast, native Windows PDF reader whose text editor **is Word**. Forked from
[docsy](https://github.com/etb190/docsy) with the old Quill text editor stripped out
and replaced by the working Word app - the AI-native word processor this project
split out of genoffice ([etb190/word](https://github.com/etb190/word)) - running
inside Docsy2's own window. One C++ app, no dependencies, portable single exe.

The PDF reader is docsy's, unchanged: the PDF engine built into Windows 10/11, film-grain
textured margins, virtualized thumbnail sidebar (F9) and a footer status bar (page counter,
paper size, view modes, zoom). Flowing text selection with copy in the document's own
languages (the KillerPDF-engine text layer: ToUnicode CMaps and standard encodings, so
English, Arabic, French and everything else a PDF carries is found, selected and copied;
scanned pages fall back to OS OCR), whole-document Find Text in KillerPDF's floating grain
bar (Ctrl+F or the title bar's magnifier button, draggable by its grip), a custom borderless
frame.

Keys: Ctrl+O open - drag & drop - wheel scroll (single view flips at the page edges) -
Ctrl+wheel zoom - PgUp/PgDn/Space - Home/End - +/- zoom - F or Ctrl+0 fit width - Ctrl+1 100% -
Ctrl+2 fit page - F5/F6/F7/F8 continuous/single/two-page/grid views - F9 thumbnails -
F11 full screen - Ctrl+F find (Enter/Shift+Enter or F3/Shift+F3 step, Alt+C match case,
Alt+W whole word, Esc closes) - drag on text to select, double-click for a word, click the
status line for the file size.

One instance: opening a PDF (or launching the exe again) while Docsy2 is already up hands the
file to the running window as a new tab instead of a second copy, and every document reopens
where it was last read - the page the pane sat on when it or the app closed, the thumbnail
rail landing there with it - and the window itself comes back at the size and spot it was
closed at, maximized included. Every PDF left open rides back in as its own tab when the app
starts, pane by pane with each pane's front tab and the split seated where they were, and the
reading stand follows too: the view mode (continuous, single, two-page, grid), the fit or
zoom, and the night lamp are the app's own answers, applied to every document and remembered
across runs. Saving is instant: the annotated write-out (every page composited to JPEG pages
in a minimal PDF) runs on its own thread while you keep working, the status line counts the
pages, and pages untouched since the last save ride back out of that file verbatim - only
what you changed renders again.


## The editor is Word

The toolbar **Word** button (or the browser's **Word** button) flips the window to the editor:
the full Word app opens in its own native stage - same build as
[Word.exe](https://github.com/etb190/word/releases/latest), served from
[etb190.github.io/word](https://etb190.github.io/word/) inside the app's WebView2. Word's own
ribbon, templates, recents, docx open/save (File System Access API), print/PDF export, themes
and its AI panel all ride the page itself; the host keeps the mode flip, the small toolbar
(Web / PDF / AI), the footer's zoom and the thumbnail rail, which photographs the live
Word surface. Documents open as tabs - the band above the ribbon is the reader's own tab
strip: every Word document is a tab with its own title and close x, the + opens the next
one, and a tab lives until you close it.

The AI is built in, nothing to configure: the exe runs Word's fixed backend relay
(one NVIDIA Nemotron model) on `127.0.0.1:8791-8799` for the whole process
lifetime, and the page probes that loopback bridge once and routes its AI traffic there - the
same protocol Word.exe speaks, so the standalone Word and Docsy2's editor share the exact
same fixed AI. The relay's key rides the environment first: set `NVIDIA_API_KEY` to your own
`nvapi-` key (build.nvidia.com hands them out free) and it carries every AI call - the reader's
sidechat, the recaps and the Word relay all - while the compiled-in guest key stays the
fallback (NVIDIA has revoked it server-side twice now, and a fresh guest cannot be minted
from this side of the wire, so out of the box the AI answers until the env key or the AI
settings' key field carries a working one; CI rides a repo secret through the same variable).
The editor starts from the web: offline, the window shows Word's own
"could not reach the internet" card with Try again - no browser is ever opened.

Docsy2 and Word.exe live side by side without getting in each other's way: different
profiles (`%LOCALAPPDATA%\Docsy2\`), different settings, and the AI relay binds the first
free port in its range (so two relays at once just split across ports).


## Browser extensions
The built-in browser (toolbar **Web** button) runs Chrome extensions through WebView2. Open
the Chrome Web Store from the puzzle button's menu, open an extension's page and press the
green **Add to Docsy2** button - Docsy2 downloads the package, unpacks it to
`%LOCALAPPDATA%\\Docsy2\\Extensions\\<id>`, keeps its real store ID and loads it before the
next page opens. Installed extensions with a popup get a toolbar icon (the popup opens in its
own window, sized to the page); the puzzle menu opens options pages, turns extensions off/on
and removes them. Content scripts and background workers run as in Chrome; popup UIs that
depend on Chrome-only APIs (tab management, for instance) may be limited by WebView2.
