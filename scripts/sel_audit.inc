// ---------------- sparse audit core (verbatim-portable raster math) ----------------
static bool TtLayerSparseRaster(const unsigned char* gray, int gw, int gh,
                                double pageW, double pageH,
                                const std::vector<TxtCell>& cells, int* holesOut) {
    if (holesOut) *holesOut = 0;
    if (!gray || gw < 32 || gh < 32 || pageW <= 1.0 || pageH <= 1.0) return false;
    long long sumG = 0;
    for (int i = 0, n = gw * gh; i < n; i++) sumG += gray[i];
    int thr = (int)(sumG / ((double)gw * gh)) - 60;   // adaptive: a light scan's text
    if (thr < 100) thr = 100;                         // still reads as ink, JPEG noise
    if (thr > 200) thr = 200;                         // on white still reads as paper
    // per-row coverage by the cells (cells live in the same render space the
    // raster does - TtNativeBuild rotated them there itself)
    std::vector<unsigned char> covered(gh, 0);
    double sy = (double)gh / pageH;
    for (const auto& c : cells) {
        if (c.r - c.l < 0.5f) continue;     // a degenerate box selects nothing
        int y0 = (int)(c.t * sy), y1 = (int)(c.b * sy);
        if (y0 < 0) y0 = 0;
        if (y1 > gh) y1 = gh;
        for (int y = y0; y < y1; y++) covered[y] = 1;
    }
    int inkRows = 0, holeRows = 0;
    const unsigned char* p = gray;          // the caller's raster, not a buffer:
                                            // no .data() on a raw pointer
    int inkThr = gw / 200 < 4 ? 4 : gw / 200;
    for (int y = 0; y < gh; y++) {
        const unsigned char* row = p + (size_t)y * gw;
        int dark = 0;
        for (int x = 0; x < gw; x += 2) if (row[x] < thr) dark++;   // stride 2: the
        if (dark * 2 < inkThr) continue;                            // bands, not the pixels
        inkRows++;
        if (!covered[y]) holeRows++;
    }
    if (holesOut) *holesOut = holeRows;
    // worth keeping sits on nearly everything; worth replacing leaves whole
    // line-bands bare (>= 10% of the ink rows, at least one text line's worth
    // of hole, and a page that carries real ink at all). The floors ride the
    // raster's height (a text line is roughly a hundredth of it), so the same
    // audit answers the same on the 480px raster and on ocrtest's full read.
    // The layer must also cover SOMETHING (two lines' worth): a layer that
    // touches no ink at all is the photo-with-caption shape, where an OCR
    // storm helps nobody.
    int lineRows = gh / 110 < 3 ? 3 : gh / 110;
    int coveredRows = inkRows - holeRows;
    return inkRows >= lineRows * 3 && coveredRows >= lineRows * 2 &&
           holeRows >= lineRows && holeRows * 20 >= inkRows;   // 5% of the ink
                                                               // rows, not 10: the
                                                               // publisher's scan-OCR
                                                               // misses the first and
                                                               // last lines of
                                                               // paragraphs - two dead
                                                               // lines in a served page
                                                               // are ~5% and were never
                                                               // caught at 10%; a lone
                                                               // dead footer (~2.5%)
                                                               // stays quiet, and a
                                                               // false positive only
                                                               // books one flight whose
                                                               // adopt comparison keeps
                                                               // the native layer
}

// ---------------- sparse audit app glue ----------------
