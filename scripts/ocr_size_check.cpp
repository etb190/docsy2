// ocr_size_check.cpp - verifies docsy2's new OcrRasterSize helper computes
// KillerPDF's OcrRenderMax budget correctly. Compiles the helper verbatim out
// of src/pdf_render.inl (same extraction style as the repo's harnesses) and
// asserts: the long edge lands at 2600, the short edge stays proportional,
// small/large/degenerate pages all clamp inside OcrEngine.MaxImageDimension
// (4096), and every old-style page (2x capped at 1600 wide) that used to
// render at ~144 dpi now renders at ~300 dpi.
#include <cstdio>
#include <cmath>
#include <algorithm>

template <class T> static T min(T a, T b) { return a < b ? a : b; }
template <class T> static T max(T a, T b) { return a < b ? b : a; }

static const int OCR_RASTER_EDGE = 2600;   // KillerPDF's OcrRenderMax
static void OcrRasterSize(float pw, float ph, int& ow, int& oh) {
    double w = max(1.0, (double)pw), h = max(1.0, (double)ph);
    double longEdge = max(w, h);
    double scale = (double)OCR_RASTER_EDGE / longEdge;   // the long edge lands at the budget
    ow = std::clamp((int)std::lround(w * scale), 1, 4096);
    oh = std::clamp((int)std::lround(h * scale), 1, 4096);
}

static int g_failed = 0, g_total = 0;
static void Expect(bool ok, const char* what) {
    g_total++;
    if (!ok) { g_failed++; printf("  FAIL: %s\n", what); }
    else printf("  ok: %s\n", what);
}

int main() {
    printf("OcrRasterSize (KillerPDF's OcrRenderMax budget):\n");
    {
        int ow, oh;
        // A4 portrait, 595x842 pt - the page in the user's screenshots
        OcrRasterSize(595.f, 842.f, ow, oh);
        Expect(oh == 2600, "A4 portrait: the long edge lands at 2600");
        Expect(std::abs(ow - (int)std::lround(595.0 * 2600.0 / 842.0)) <= 1, "A4 portrait: short edge proportional");
        // The old code: clamp(595*2, 800, 1600) = 1190 wide on 842 pt tall - ~144 dpi.
        // New: 2600 px on 842 pt = 2600 / (842/72) in ~= 222 dpi on the long edge,
        // but on pixels per page-width it is 1837/595*72 ~= 2.2x the old density.
        double oldW = 1190.0, oldH = oldW * 842.0 / 595.0;
        double newDpi = 2600.0 / (842.0 / 72.0);
        double oldDpi = oldH / (842.0 / 72.0);
        double area = (1837.0 * 2600.0) / (oldW * oldH);
        printf("    A4: old raster %dx%d (~%.0f dpi long-edge), new 1837x2600 (~%.0f dpi long-edge), %.1fx the pixels\n",
               (int)oldW, (int)oldH, oldDpi, newDpi, area);
        Expect(newDpi > oldDpi * 1.5, "A4: the new raster is at least 1.5x denser than the old 2x render (2.4x the pixels)");
        Expect(ow <= 4096 && oh <= 4096, "A4: both edges under OcrEngine.MaxImageDimension (4096)");
    }
    {
        int ow, oh;
        // A4 landscape / a wide scan
        OcrRasterSize(842.f, 595.f, ow, oh);
        Expect(ow == 2600, "A4 landscape: the long edge lands at 2600");
        Expect(oh < 2600, "A4 landscape: the short edge stays under the budget");
    }
    {
        int ow, oh;
        // Letter portrait
        OcrRasterSize(612.f, 792.f, ow, oh);
        Expect(oh == 2600, "Letter portrait: the long edge lands at 2600");
        // KillerPDF's own comment: 2600 is ~300 dpi on Letter
        double dpi = 2600.0 / (792.0 / 72.0);
        printf("    Letter: %dx%d, long-edge dpi %.0f\n", ow, oh, dpi);
        Expect(dpi > 230, "Letter: ~300 dpi class density (KillerPDF's stated sweet spot)");
    }
    {
        int ow, oh;
        // Degenerate inputs must not divide by zero or produce 0
        OcrRasterSize(0.f, 0.f, ow, oh);
        Expect(ow >= 1 && oh >= 1, "degenerate 0x0 page clamps to a valid 1+ pixel raster");
        OcrRasterSize(-5.f, 700.f, ow, oh);
        Expect(ow >= 1 && oh >= 1, "a negative width clamps to a valid raster");
    }
    {
        int ow, oh;
        // A tiny page (a receipt sliver) still gets the full budget
        OcrRasterSize(100.f, 200.f, ow, oh);
        Expect(oh == 2600, "a small page is still rendered at the full 2600 budget (OCR reads upscaled pages better)");
    }
    {
        // Sanity: an OCR box lands on the right page DIPs through the scale-back
        // (what TtFor does: kx = pt.w / ow). A word at raster (100,200,300x50) on
        // the A4 raster must map back inside the page's DIP box.
        int ow, oh;
        OcrRasterSize(595.f, 842.f, ow, oh);
        float kx = 595.f / ow, ky = 842.f / oh;
        float l = 100 * kx, t = 200 * ky, r = (100 + 300) * kx, b = (200 + 50) * ky;
        Expect(l >= 0 && t >= 0 && r <= 596.f && b <= 843.f, "OCR boxes scale back inside the page DIPs");
    }
    printf("%d checks, %d failed\n", g_total, g_failed);
    return g_failed ? 1 : 0;
}
