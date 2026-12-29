// ===========================================================================
// Canvas: an off-screen 32-bit DIB we draw into with both GDI (text, icons)
// and our own anti-aliased shape routines. Coordinates are "logical"
// (window client coordinates), so a canvas can cover just the dirty part of
// a window, or exist purely off-screen (target == NULL).
// ===========================================================================

struct Bitmap32
{
    int w, h;
    std::vector<DWORD> px;   // 0x00RRGGBB
    Bitmap32() : w(0), h(0) {}
};

// The window's back buffer is kept between paints: allocating (and page-faulting in) a
// window-sized DIB for every frame cost more than drawing most of what goes into it.
// It only ever grows; a paint uses its top-left corner.
struct BackBuffer { HBITMAP bmp; DWORD* px; int w, h; bool busy; };
static BackBuffer g_backBuffer = { NULL, NULL, 0, 0, false };

static HBITMAP CreateCanvasBitmap(HDC dc, int w, int h, DWORD** px)
{
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    *px = (DWORD*)bits;
    return bmp;
}

struct Canvas
{
    HDC     target, dc;
    HBITMAP bmp;
    HGDIOBJ old;
    DWORD*  px;
    int     w, h, ox, oy, dx, dy;
    int     stride;             // DWORDs per row (the shared back buffer can be wider than w)
    bool    shared;             // bmp is g_backBuffer's
    RECT    clip;
    std::vector<RECT> clipStack;

    Canvas(HDC t, const RECT& logical, int dstX, int dstY)
        : target(t), dc(NULL), bmp(NULL), old(NULL), px(NULL),
          w(logical.right - logical.left), h(logical.bottom - logical.top),
          ox(logical.left), oy(logical.top), dx(dstX), dy(dstY), stride(0), shared(false)
    {
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        SetRect(&clip, ox, oy, ox + w, oy + h);
        BackBuffer& bb = g_backBuffer;
        if (t && !bb.busy)
        {
            if (!bb.px || bb.w < w || bb.h < h)
            {
                int nw = std::max(bb.w, w), nh = std::max(bb.h, h);
                if (bb.bmp) DeleteObject(bb.bmp);
                bb.bmp = CreateCanvasBitmap(t, nw, nh, &bb.px);
                bb.w = bb.px ? nw : 0;
                bb.h = bb.px ? nh : 0;
            }
            if (bb.px)
            {
                bmp = bb.bmp; px = bb.px; stride = bb.w; bb.busy = shared = true;
                // A freshly created DIB section is all zero; the reused one still holds the
                // previous frame. Clear the part this frame uses so a gap in the layout can't
                // show stale pixels.
                for (int yy = 0; yy < h; ++yy) ZeroMemory(px + (size_t)yy * stride, (size_t)w * sizeof(DWORD));
            }
        }
        if (!shared) { bmp = CreateCanvasBitmap(t, w, h, &px); stride = w; }
        dc = CreateCompatibleDC(t);
        old = SelectObject(dc, bmp);
        SetWindowOrgEx(dc, ox, oy, NULL);
        SetBkMode(dc, TRANSPARENT);
    }
    ~Canvas()
    {
        GdiFlush();
        if (target)
        {
            SetWindowOrgEx(dc, 0, 0, NULL);
            BitBlt(target, dx, dy, w, h, dc, 0, 0, SRCCOPY);
        }
        SelectObject(dc, old);
        if (shared) g_backBuffer.busy = false;
        else DeleteObject(bmp);
        DeleteDC(dc);
    }
    // Moves the coordinate origin to (x, y) so that content laid out from (0, 0) can be
    // drawn in place. Undo with the negated offset, at the same PushClip depth.
    void Shift(int x, int y)
    {
        ox -= x;
        oy -= y;
        OffsetRect(&clip, -x, -y);
        SetWindowOrgEx(dc, ox, oy, NULL);
    }
    void PushClip(const RECT& r)
    {
        clipStack.push_back(clip);
        RECT n;
        if (!IntersectRect(&n, &clip, &r)) SetRectEmpty(&n);
        clip = n;
        SaveDC(dc);
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
    }
    void PopClip()
    {
        if (clipStack.empty()) return;
        clip = clipStack.back();
        clipStack.pop_back();
        RestoreDC(dc, -1);
    }
};

typedef BOOL (WINAPI *AlphaBlendProc)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);

// Use the Windows GDI alpha compositor for panel fades instead of doing
// hundreds of thousands of per-pixel channel operations on the UI thread.
// (Plain per-pixel blend where msimg32 is unavailable.)
static void BlendCanvases(Canvas& dst, int dx, int dy, int w, int h,
                          Canvas& src, int sx, int sy, BYTE alpha)
{
    if (w <= 0 || h <= 0) return;
    if (alpha == 255 && BitBlt(dst.dc, dx, dy, w, h, src.dc, sx, sy, SRCCOPY)) return;
    static AlphaBlendProc blend = NULL;
    static bool looked = false;
    if (!looked)
    {
        looked = true;
        HMODULE module = LoadLibraryW(L"msimg32.dll");
        if (module)
            blend = reinterpret_cast<AlphaBlendProc>(
                reinterpret_cast<void*>(GetProcAddress(module, "AlphaBlend")));
    }
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat = 0;
    if (blend && blend(dst.dc, dx, dy, w, h, src.dc, sx, sy, w, h, bf)) return;

    GdiFlush();   // text drawn into either canvas may still be queued
    const unsigned a = alpha, ia = 255u - a;
    for (int y = 0; y < h; ++y)
    {
        const DWORD* s = src.px + (size_t)(sy + y - src.oy) * src.stride + (sx - src.ox);
        DWORD* d = dst.px + (size_t)(dy + y - dst.oy) * dst.stride + (dx - dst.ox);
        for (int x = 0; x < w; ++x, ++s, ++d)
        {
            unsigned rb = ((*s & 0x00FF00FFu) * a + (*d & 0x00FF00FFu) * ia) >> 8;
            unsigned g  = ((*s & 0x0000FF00u) * a + (*d & 0x0000FF00u) * ia) >> 8;
            *d = (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
        }
    }
}

// Seeds `sheet` with what is already on `frame` inside the screen rectangle `area`
// (whose top-left corner is the sheet's first pixel). Returns the part both cover.
static RECT CopyBackdrop(Canvas& sheet, const Canvas& frame, const RECT& area)
{
    RECT vis = { frame.ox, frame.oy, frame.ox + frame.w, frame.oy + frame.h }, r;
    if (!IntersectRect(&r, &area, &vis)) { SetRectEmpty(&r); return r; }
    GdiFlush();
    for (int y = r.top; y < r.bottom; ++y)
        memcpy(sheet.px + (size_t)(y - area.top) * sheet.stride + (r.left - area.left),
               frame.px + (size_t)(y - frame.oy) * frame.stride + (r.left - frame.ox),
               (size_t)(r.right - r.left) * sizeof(DWORD));
    return r;
}

static COLORREF Mix(COLORREF a, COLORREF b, double t)   // t = 0 -> a, 1 -> b
{
    return RGB((int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t + 0.5),
               (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t + 0.5),
               (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t + 0.5));
}

static inline DWORD ToDw(COLORREF c) { return (DWORD)((GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c)); }
static inline COLORREF FromDw(DWORD d) { return RGB((d >> 16) & 255, (d >> 8) & 255, d & 255); }

static COLORREF HueColor(double hue)
{
    while (hue < 0.0) hue += 360.0;
    while (hue >= 360.0) hue -= 360.0;
    const double sat = 0.78, val = 0.84;
    double chroma = val * sat, h = hue / 60.0;
    double x = chroma * (1.0 - fabs(fmod(h, 2.0) - 1.0));
    double rr = 0, gg = 0, bb = 0;
    if (h < 1) { rr = chroma; gg = x; }
    else if (h < 2) { rr = x; gg = chroma; }
    else if (h < 3) { gg = chroma; bb = x; }
    else if (h < 4) { gg = x; bb = chroma; }
    else if (h < 5) { rr = x; bb = chroma; }
    else { rr = chroma; bb = x; }
    double m = val - chroma;
    return RGB((int)((rr + m) * 255.0 + 0.5), (int)((gg + m) * 255.0 + 0.5), (int)((bb + m) * 255.0 + 0.5));
}
static double HueFromColor(COLORREF color)
{
    double r = GetRValue(color) / 255.0;
    double g = GetGValue(color) / 255.0;
    double b = GetBValue(color) / 255.0;
    double hi = std::max(r, std::max(g, b));
    double lo = std::min(r, std::min(g, b));
    double d = hi - lo;
    if (d < 0.000001) return 0.0;
    double h;
    if (hi == r) h = 60.0 * fmod((g - b) / d, 6.0);
    else if (hi == g) h = 60.0 * ((b - r) / d + 2.0);
    else h = 60.0 * ((r - g) / d + 4.0);
    if (h < 0.0) h += 360.0;
    return h;
}
static inline float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// Blend colour c over *p with strength a (0..256). Red+blue and green are blended
// as two packed lanes (each channel * 256 fits its 16-bit lane), with rounding so
// that repeated translucent layers don't drift darker (the old arithmetic shift
// always rounded towards -infinity).
static inline void BlendDw(DWORD* p, DWORD c, int a)   // a: 0..256
{
    if (a >= 256) { *p = c; return; }
    if (a <= 0) return;
    DWORD d = *p, ia = 256u - (DWORD)a, ua = (DWORD)a;
    DWORD rb = ((d & 0x00FF00FFu) * ia + (c & 0x00FF00FFu) * ua + 0x00800080u) >> 8;
    DWORD g  = ((d & 0x0000FF00u) * ia + (c & 0x0000FF00u) * ua + 0x00008000u) >> 8;
    *p = (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
}

static inline int Strength(float coverage, int opacity)
{
    return (int)(Clamp01(coverage) * opacity * 256.0f / 255.0f + 0.5f);
}

static bool ClipBox(const Canvas& cv, int& x0, int& y0, int& x1, int& y1)
{
    if (x0 < cv.clip.left) x0 = cv.clip.left;
    if (y0 < cv.clip.top) y0 = cv.clip.top;
    if (x1 > cv.clip.right) x1 = cv.clip.right;
    if (y1 > cv.clip.bottom) y1 = cv.clip.bottom;
    return cv.px && x0 < x1 && y0 < y1;
}

static inline DWORD* PixelAt(const Canvas& cv, int x, int y)
{
    return cv.px + (ptrdiff_t)(y - cv.oy) * cv.stride + (x - cv.ox);
}

static inline float SdRoundRect(float px, float py, const RECT& r, float rad)
{
    float cx = (r.left + r.right) * 0.5f, cy = (r.top + r.bottom) * 0.5f;
    float hw = (r.right - r.left) * 0.5f, hh = (r.bottom - r.top) * 0.5f;
    float qx = std::fabs(px - cx) - (hw - rad), qy = std::fabs(py - cy) - (hh - rad);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - rad;
}

static float ClampRadius(const RECT& r, float rad)
{
    float m = std::min(r.right - r.left, r.bottom - r.top) * 0.5f;
    return rad > m ? m : (rad < 0 ? 0 : rad);
}

static void FillSolid(Canvas& cv, const RECT& r, COLORREF c)
{
    SetDCBrushColor(cv.dc, c);
    FillRect(cv.dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void HLine(Canvas& cv, int x0, int x1, int y, COLORREF c)
{
    RECT r = { x0, y, x1, y + 1 };
    FillSolid(cv, r, c);
}

static void VLine(Canvas& cv, int x, int y0, int y1, COLORREF c)
{
    RECT r = { x, y0, x + 1, y1 };
    FillSolid(cv, r, c);
}

// Translucent rectangle (e.g. dimming behind a modal sheet).
static void Shade(Canvas& cv, const RECT& r, COLORREF c, int opacity)
{
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    int a = Strength(1.0f, opacity);
    if (a <= 0) return;
    if (a >= 256)
    {
        for (int y = y0; y < y1; ++y)
        {
            DWORD* p = PixelAt(cv, x0, y);
            std::fill(p, p + (x1 - x0), dc);
        }
        return;
    }
    // Constant colour and strength: hoist everything out of the pixel loop. This runs
    // over the whole window while a sheet is open, so it is worth keeping tight.
    const DWORD ia = 256u - (DWORD)a, ua = (DWORD)a;
    const DWORD crb = (dc & 0x00FF00FFu) * ua + 0x00800080u;
    const DWORD cg  = (dc & 0x0000FF00u) * ua + 0x00008000u;
    for (int y = y0; y < y1; ++y)
    {
        DWORD* p = PixelAt(cv, x0, y);
        for (int x = x0; x < x1; ++x, ++p)
        {
            DWORD d = *p;
            DWORD rb = ((d & 0x00FF00FFu) * ia + crb) >> 8;
            DWORD g  = ((d & 0x0000FF00u) * ia + cg) >> 8;
            *p = (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
        }
    }
}

// Filled rounded rectangle. gradient: 0 = solid c1, 1 = left->right, 2 = top->bottom.
static void FillRoundRect(Canvas& cv, const RECT& r, float rad, COLORREF c1, int opacity = 255,
                          COLORREF c2 = 0, int gradient = 0)
{
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    rad = ClampRadius(r, rad);
    int full = Strength(1.0f, opacity);
    float spanX = (float)std::max(1L, r.right - r.left - 1), spanY = (float)std::max(1L, r.bottom - r.top - 1);
    std::vector<DWORD> cols;
    if (gradient == 1)
    {
        cols.resize(x1 - x0);
        for (int x = x0; x < x1; ++x) cols[x - x0] = ToDw(Mix(c1, c2, (x - r.left) / spanX));
    }
    DWORD solid = ToDw(c1);
    for (int y = y0; y < y1; ++y)
    {
        DWORD rowColor = gradient == 2 ? ToDw(Mix(c1, c2, (y - r.top) / spanY)) : solid;
        float py = y + 0.5f;
        bool mid = py >= r.top + rad && py <= r.bottom - rad;
        DWORD* row = PixelAt(cv, x0, y);
        if (mid && full >= 256 && gradient != 1)
        {
            // Rows between the rounded corners are a plain opaque span.
            std::fill(row, row + (x1 - x0), rowColor);
            continue;
        }
        for (int x = x0; x < x1; ++x, ++row)
        {
            DWORD c = gradient == 1 ? cols[x - x0] : rowColor;
            float px = x + 0.5f;
            if (mid || (px >= r.left + rad && px <= r.right - rad)) { BlendDw(row, c, full); continue; }
            float d = SdRoundRect(px, py, r, rad);
            if (d >= 0.5f) continue;
            BlendDw(row, c, Strength(0.5f - d, opacity));
        }
    }
}

// Premium accent surface: a soft highlight at the top fading into a richer shade below.
static void AccentFill(Canvas& cv, const RECT& r, float rad, bool hover = false, bool pressed = false)
{
    // A richer, restrained gradient: brighter at the top, deeper toward the base.
    double highlight = pressed ? 0.24 : (hover ? 0.40 : 0.33);
    double shade = pressed ? 0.28 : (hover ? 0.15 : 0.21);
    COLORREF top = Mix(A, C_WHITE, highlight);
    COLORREF bottom = Mix(A, C_BLACK, shade);
    FillRoundRect(cv, r, rad, top, 255, bottom, 2);
}

// Vertical opacity ramp inside a rounded rectangle (cover overlays).
static void FadeRoundRect(Canvas& cv, const RECT& r, float rad, COLORREF c, int opTop, int opBottom)
{
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    rad = ClampRadius(r, rad);
    DWORD dc = ToDw(c);
    float span = (float)std::max(1L, r.bottom - r.top - 1);
    for (int y = y0; y < y1; ++y)
    {
        float t = (y - r.top) / span;
        int op = (int)(opTop + (opBottom - opTop) * t);
        float py = y + 0.5f;
        bool mid = py >= r.top + rad && py <= r.bottom - rad;
        DWORD* row = PixelAt(cv, x0, y);
        for (int x = x0; x < x1; ++x, ++row)
        {
            float px = x + 0.5f;
            float cov = 1.0f;
            if (!mid && !(px >= r.left + rad && px <= r.right - rad))
                cov = Clamp01(0.5f - SdRoundRect(px, py, r, rad));
            BlendDw(row, dc, Strength(cov, op));
        }
    }
}

static void StrokeRoundRect(Canvas& cv, const RECT& r, float rad, float width, COLORREF c,
                            int opacity = 255, int dash = 0)
{
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    rad = ClampRadius(r, rad);
    DWORD dc = ToDw(c);
    int band = (int)std::ceil(width) + 1;
    for (int y = y0; y < y1; ++y)
    {
        float py = y + 0.5f;
        bool mid = py >= r.top + rad && py <= r.bottom - rad;
        // Only rows at least a full stroke width away from the top/bottom edge can
        // skip their interior. (Using `mid` alone dropped part of the horizontal
        // edges whenever the corner radius was smaller than the stroke width.)
        // (The anti-aliased inner edge reaches width + 0.5 px in, so keep a 1px margin.)
        bool deep = py >= r.top + rad + width + 1.0f && py <= r.bottom - rad - width - 1.0f;
        for (int x = x0; x < x1; ++x)
        {
            if (deep && x >= r.left + band && x < r.right - band) { x = r.right - band - 1; continue; }
            float px = x + 0.5f;
            if (dash > 0)
            {
                bool horz = !mid && px >= r.left + rad && px <= r.right - rad;
                if (mid && ((int)(py - r.top) / dash) % 2 == 1) continue;
                if (horz && ((int)(px - r.left) / dash) % 2 == 1) continue;
            }
            float d = SdRoundRect(px, py, r, rad);
            float cov = Clamp01(0.5f - d) - Clamp01(0.5f - (d + width));
            if (cov <= 0) continue;
            BlendDw(PixelAt(cv, x, y), dc, Strength(cov, opacity));
        }
    }
}



// A shadow costs a signed-distance evaluation (with a sqrt) for every pixel of its
// blurred footprint. Every card in the grid casts the same shape, so the falloff is
// computed once per (size, radius, blur, offset) and kept as an 8-bit mask; drawing a
// shadow is then a table-driven blend of just its visible ring. The pixels hidden
// under the casting shape are stored as a per-row hole and never touched.
struct ShadowKey
{
    int w, h, rad, blur, off;   // rad and blur in 1/16 px
    bool operator<(const ShadowKey& o) const
    {
        if (w != o.w) return w < o.w;
        if (h != o.h) return h < o.h;
        if (rad != o.rad) return rad < o.rad;
        if (blur != o.blur) return blur < o.blur;
        return off < o.off;
    }
};

struct ShadowMask
{
    int w, h, b;                        // mask size and blur margin, in pixels
    std::vector<unsigned char> a;       // falloff (squared) 0..255
    std::vector<int> hole0, hole1;      // per row: [hole0, hole1) is hidden by the shape
};

static std::map<ShadowKey, ShadowMask> g_shadowMasks;

static const ShadowMask& GetShadowMask(int w, int h, float rad, float blur, int offsetY)
{
    ShadowKey key;
    key.w = w; key.h = h; key.off = offsetY;
    key.rad = (int)(rad * 16.0f + 0.5f);
    key.blur = (int)(blur * 16.0f + 0.5f);
    std::map<ShadowKey, ShadowMask>::iterator it = g_shadowMasks.find(key);
    if (it != g_shadowMasks.end()) return it->second;
    if (g_shadowMasks.size() >= 24) g_shadowMasks.clear();   // sheets resize with the window

    ShadowMask& m = g_shadowMasks[key];   // built in place: a sheet's mask is ~1 MB
    const int b = (int)std::ceil(blur);
    m.b = b;
    m.w = w + 2 * b;
    m.h = h + 2 * b;
    m.a.assign((size_t)m.w * m.h, 0);
    m.hole0.assign(m.h, m.w);
    m.hole1.assign(m.h, m.w);
    RECT s = { b, b, b + w, b + h };    // the shadow's own shape, in mask coordinates
    RECT shape = s;                     // the object casting it (offset back up)
    OffsetRect(&shape, 0, -offsetY);
    const float srad = ClampRadius(s, rad);
    for (int y = 0; y < m.h; ++y)
    {
        unsigned char* row = &m.a[(size_t)y * m.w];
        for (int x = 0; x < m.w; ++x)
        {
            if (x > shape.left && x < shape.right - 1 && y > shape.top && y < shape.bottom - 1 &&
                SdRoundRect(x + 0.5f, y + 0.5f, shape, srad) < -1.0f)
            {
                if (m.hole0[y] == m.w) m.hole0[y] = x;
                m.hole1[y] = x + 1;
                continue;
            }
            float d = SdRoundRect(x + 0.5f, y + 0.5f, s, srad);
            float t = d <= 0 ? 1.0f : 1.0f - Clamp01(d / blur);
            if (t <= 0) continue;
            row[x] = (unsigned char)(t * t * 255.0f + 0.5f);
        }
    }
    return m;
}

static void DropShadow(Canvas& cv, const RECT& r, float rad, float blur, int offsetY, int opacity)
{
    if (blur < 1.0f) blur = 1.0f;
    RECT s = r;
    OffsetRect(&s, 0, offsetY);
    int sw = s.right - s.left, sh = s.bottom - s.top;
    if (sw <= 0 || sh <= 0) return;
    int b = (int)std::ceil(blur);
    int x0 = s.left - b, y0 = s.top - b, x1 = s.right + b, y1 = s.bottom + b;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    const ShadowMask& m = GetShadowMask(sw, sh, rad, blur, offsetY);
    int lut[256];
    for (int i = 0; i < 256; ++i) lut[i] = Strength(i / 255.0f, opacity);
    const int mx0 = x0 - (s.left - b), mx1 = x1 - (s.left - b);
    for (int y = y0; y < y1; ++y)
    {
        const int my = y - (s.top - b);
        const unsigned char* row = &m.a[(size_t)my * m.w];
        DWORD* dst = PixelAt(cv, x0, y);
        const int aEnd = std::min(mx1, m.hole0[my]);
        for (int mx = mx0; mx < aEnd; ++mx)
            if (row[mx]) BlendDw(dst + (mx - mx0), 0, lut[row[mx]]);
        for (int mx = std::max(mx0, m.hole1[my]); mx < mx1; ++mx)
            if (row[mx]) BlendDw(dst + (mx - mx0), 0, lut[row[mx]]);
    }
}

static void FillCircle(Canvas& cv, float cx, float cy, float radius, COLORREF c, int opacity = 255,
                       const RECT* clip = NULL, float clipRad = 0)
{
    int x0 = (int)std::floor(cx - radius - 1), y0 = (int)std::floor(cy - radius - 1);
    int x1 = (int)std::ceil(cx + radius + 1), y1 = (int)std::ceil(cy + radius + 1);
    if (clip)
    {
        x0 = std::max(x0, (int)clip->left); y0 = std::max(y0, (int)clip->top);
        x1 = std::min(x1, (int)clip->right); y1 = std::min(y1, (int)clip->bottom);
        clipRad = ClampRadius(*clip, clipRad);
    }
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    if (clip)
    {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
            {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float cov = Clamp01(radius - std::sqrt(dx * dx + dy * dy) + 0.5f);
                cov = std::min(cov, Clamp01(0.5f - SdRoundRect(x + 0.5f, y + 0.5f, *clip, clipRad)));
                if (cov > 0) BlendDw(PixelAt(cv, x, y), dc, Strength(cov, opacity));
            }
        return;
    }

    // Unclipped: only a thin ring of pixels is partially covered. Rows are split into
    // [outside | anti-aliased edge | solid core | anti-aliased edge | outside], so the
    // sqrt-per-pixel coverage maths only runs on the edge, and the core is a plain span.
    // The 1e-3 margins keep this exactly equivalent to evaluating every pixel.
    const float ro = radius + 0.5f + 1e-3f, ri = radius - 0.5f - 1e-3f;
    const float ro2 = ro * ro, ri2 = ri > 0 ? ri * ri : -1.0f;
    const int solid = Strength(1.0f, opacity);
    for (int y = y0; y < y1; ++y)
    {
        float dy = y + 0.5f - cy, dy2 = dy * dy;
        if (dy2 >= ro2) continue;
        float oh = std::sqrt(ro2 - dy2);
        int xa = std::max(x0, (int)std::ceil(cx - oh - 0.5f) - 1);
        int xb = std::min(x1, (int)std::floor(cx + oh - 0.5f) + 2);
        int sa = xb, sb = xb;                       // solid core [sa, sb), empty by default
        if (ri2 > dy2)
        {
            float ih = std::sqrt(ri2 - dy2);
            sa = std::min(xb, std::max(xa, (int)std::ceil(cx - ih - 0.5f) + 1));
            sb = std::min(xb, std::max(sa, (int)std::floor(cx + ih - 0.5f)));
        }
        DWORD* row = PixelAt(cv, 0, y);   // row[x] is the pixel at logical x
        for (int x = xa; x < sa; ++x)
        {
            float dx = x + 0.5f - cx;
            float cov = Clamp01(radius - std::sqrt(dx * dx + dy2) + 0.5f);
            if (cov > 0) BlendDw(row + x, dc, Strength(cov, opacity));
        }
        if (sb > sa)
        {
            if (solid >= 256) std::fill(row + sa, row + sb, dc);
            else if (solid > 0) for (int x = sa; x < sb; ++x) BlendDw(row + x, dc, solid);
        }
        for (int x = std::max(sb, sa); x < xb; ++x)
        {
            float dx = x + 0.5f - cx;
            float cov = Clamp01(radius - std::sqrt(dx * dx + dy2) + 0.5f);
            if (cov > 0) BlendDw(row + x, dc, Strength(cov, opacity));
        }
    }
}

static void Ring(Canvas& cv, float cx, float cy, float radius, float width, COLORREF c, int opacity = 255)
{
    int x0 = (int)std::floor(cx - radius - width), y0 = (int)std::floor(cy - radius - width);
    int x1 = (int)std::ceil(cx + radius + width), y1 = (int)std::ceil(cy + radius + width);
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    // Coverage is non-zero only for radius - w/2 - 0.5 < dist < radius + w/2 + 0.5. Rows
    // skip everything outside the outer circle and the hole inside the inner one (for a
    // large ring that is most of the bounding box) without touching sqrt.
    const float ro = radius + width * 0.5f + 0.5f + 1e-3f;
    const float ri = radius - width * 0.5f - 0.5f - 1e-3f;
    const float ro2 = ro * ro, ri2 = ri > 0 ? ri * ri : -1.0f;
    for (int y = y0; y < y1; ++y)
    {
        float dy = y + 0.5f - cy, dy2 = dy * dy;
        if (dy2 >= ro2) continue;
        float oh = std::sqrt(ro2 - dy2);
        int xa = std::max(x0, (int)std::ceil(cx - oh - 0.5f) - 1);
        int xb = std::min(x1, (int)std::floor(cx + oh - 0.5f) + 2);
        int ha = xb, hb = xb;                       // hole [ha, hb) is known to be empty
        if (ri2 > dy2)
        {
            float ih = std::sqrt(ri2 - dy2);
            ha = std::min(xb, std::max(xa, (int)std::ceil(cx - ih - 0.5f) + 1));
            hb = std::min(xb, std::max(ha, (int)std::floor(cx + ih - 0.5f)));
        }
        for (int x = xa; x < xb; ++x)
        {
            if (x == ha && hb > ha) { x = hb - 1; continue; }
            float dx = x + 0.5f - cx;
            float d = std::fabs(std::sqrt(dx * dx + dy2) - radius) - width * 0.5f;
            float cov = Clamp01(0.5f - d);
            if (cov > 0) BlendDw(PixelAt(cv, x, y), dc, Strength(cov, opacity));
        }
    }
}

static void Line(Canvas& cv, float ax, float ay, float bx, float by, float width, COLORREF c, int opacity = 255)
{
    float hw = width * 0.5f;
    int x0 = (int)std::floor(std::min(ax, bx) - hw - 1), y0 = (int)std::floor(std::min(ay, by) - hw - 1);
    int x1 = (int)std::ceil(std::max(ax, bx) + hw + 1), y1 = (int)std::ceil(std::max(ay, by) + hw + 1);
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    float vx = bx - ax, vy = by - ay, len2 = vx * vx + vy * vy;
    // A diagonal line's bounding box is mostly empty: compare squared distances first and
    // only take the square root for the thin anti-aliased fringe.
    const float out = hw + 0.5f + 1e-3f, in = hw - 0.5f - 1e-3f;
    const float out2 = out * out, in2 = in > 0 ? in * in : -1.0f;
    const int solid = Strength(1.0f, opacity);
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
        {
            float px = x + 0.5f - ax, py = y + 0.5f - ay;
            float t = len2 > 0 ? Clamp01((px * vx + py * vy) / len2) : 0;
            float dx = px - vx * t, dy = py - vy * t;
            float d2 = dx * dx + dy * dy;
            if (d2 >= out2) continue;
            if (d2 <= in2) { BlendDw(PixelAt(cv, x, y), dc, solid); continue; }
            float cov = Clamp01(hw - std::sqrt(d2) + 0.5f);
            if (cov > 0) BlendDw(PixelAt(cv, x, y), dc, Strength(cov, opacity));
        }
}

// Any polygon, 4x4 supersampled (used for icons: stars, gear, folder...).
static void FillPolygon(Canvas& cv, const float* xy, int n, COLORREF c, int opacity = 255)
{
    if (n < 3) return;
    float minx = xy[0], maxx = xy[0], miny = xy[1], maxy = xy[1];
    for (int i = 1; i < n; ++i)
    {
        minx = std::min(minx, xy[2 * i]); maxx = std::max(maxx, xy[2 * i]);
        miny = std::min(miny, xy[2 * i + 1]); maxy = std::max(maxy, xy[2 * i + 1]);
    }
    int x0 = (int)std::floor(minx), y0 = (int)std::floor(miny), x1 = (int)std::ceil(maxx) + 1, y1 = (int)std::ceil(maxy) + 1;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    const int SS = 4;
    // Same 4x4 sample grid and even-odd rule as a per-sample point-in-polygon test,
    // but each sub-scanline intersects the edges once and then fills whole spans,
    // instead of re-testing every edge for every sample.
    const int W = x1 - x0;
    const int base = SS * x0;               // global index of this row's first sample column
    std::vector<int> cnt((size_t)W);
    float xs[128];
    for (int y = y0; y < y1; ++y)
    {
        std::fill(cnt.begin(), cnt.end(), 0);
        bool any = false;
        for (int sy = 0; sy < SS; ++sy)
        {
            float py = y + (sy + 0.5f) / SS;
            int m = 0;
            for (int i = 0, j = n - 1; i < n; j = i++)
            {
                float xi = xy[2 * i], yi = xy[2 * i + 1], xj = xy[2 * j], yj = xy[2 * j + 1];
                if (((yi > py) != (yj > py)) && m < 128)
                    xs[m++] = (xj - xi) * (py - yi) / (yj - yi) + xi;
            }
            for (int a = 1; a < m; ++a)     // tiny insertion sort
            {
                float v = xs[a];
                int k = a - 1;
                while (k >= 0 && xs[k] > v) { xs[k + 1] = xs[k]; --k; }
                xs[k + 1] = v;
            }
            for (int k = 0; k + 1 < m; k += 2)
            {
                // samples u with xs[k] <= (u + 0.5) / SS < xs[k + 1]
                int ua = (int)std::ceil(xs[k] * SS - 0.5f) - base;
                int ub = (int)std::ceil(xs[k + 1] * SS - 0.5f) - base;
                if (ua < 0) ua = 0;
                if (ub > SS * W) ub = SS * W;
                if (ua >= ub) continue;
                any = true;
                int pa = ua / SS, pb = (ub - 1) / SS;
                if (pa == pb) cnt[pa] += ub - ua;
                else
                {
                    cnt[pa] += SS - (ua % SS);
                    for (int p = pa + 1; p < pb; ++p) cnt[p] += SS;
                    cnt[pb] += (ub - 1) % SS + 1;
                }
            }
        }
        if (!any) continue;
        DWORD* row = PixelAt(cv, x0, y);
        for (int x = 0; x < W; ++x)
            if (cnt[x]) BlendDw(row + x, dc, Strength(cnt[x] / (float)(SS * SS), opacity));
    }
}

// Draws a bitmap with rounded corners. dim: 0..255 darkening, gray: 0..1 desaturation.
static void DrawBitmap(Canvas& cv, const Bitmap32& b, int x, int y, float rad, int dim = 0, float gray = 0)
{
    if (b.w <= 0 || b.h <= 0) return;
    RECT r = { x, y, x + b.w, y + b.h };
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    rad = ClampRadius(r, rad);
    bool plain = dim == 0 && gray <= 0;
    // Darkening is the same 256-entry function for every pixel; look it up instead of
    // two integer divisions per channel per pixel.
    unsigned char dimLut[256];
    if (dim > 0)
        for (int v = 0; v < 256; ++v) dimLut[v] = (unsigned char)(v * (255 - dim) / 255);
    for (int yy = y0; yy < y1; ++yy)
    {
        const DWORD* src = &b.px[(size_t)(yy - y) * b.w + (x0 - x)];
        DWORD* dst = PixelAt(cv, x0, yy);
        float py = yy + 0.5f;
        bool mid = py >= r.top + rad && py <= r.bottom - rad;
        if (mid && plain) { memcpy(dst, src, (x1 - x0) * sizeof(DWORD)); continue; }
        for (int xx = x0; xx < x1; ++xx, ++src, ++dst)
        {
            DWORD s = *src;
            if (!plain)
            {
                int rr = (s >> 16) & 255, gg = (s >> 8) & 255, bb = s & 255;
                if (gray > 0)
                {
                    int l = (rr * 30 + gg * 59 + bb * 11) / 100;
                    rr = (int)(rr + (l - rr) * gray); gg = (int)(gg + (l - gg) * gray); bb = (int)(bb + (l - bb) * gray);
                }
                if (dim > 0) { rr = dimLut[ClampI(rr, 0, 255)]; gg = dimLut[ClampI(gg, 0, 255)]; bb = dimLut[ClampI(bb, 0, 255)]; }
                s = (DWORD)((rr << 16) | (gg << 8) | bb);
            }
            float px = xx + 0.5f;
            if (mid || (px >= r.left + rad && px <= r.right - rad)) { *dst = s; continue; }
            float d = SdRoundRect(px, py, r, rad);
            if (d >= 0.5f) continue;
            BlendDw(dst, s, Strength(0.5f - d, 255));
        }
    }
}

// Renders local pixels [lx0,lx1) x [ly0,ly1) of a rw x rh backdrop into dst (dst[0] is the
// pixel at (lx0, ly0); `stride` is in DWORDs). Pure function of its arguments.
static void RenderBackdropRows(const Bitmap32& tiny, int rw, int rh, COLORREF fadeTo,
                               int lx0, int lx1, int ly0, int ly1, DWORD* dst, size_t stride)
{
    float rwf = (float)rw, rhf = (float)rh;
    float s = std::max(rwf / tiny.w, rhf / tiny.h);
    float offX = (rwf - tiny.w * s) * 0.5f, offY = (rhf - tiny.h * s) * 0.5f;
    int fr = GetRValue(fadeTo), fg = GetGValue(fadeTo), fb = GetBValue(fadeTo);
    // The horizontal sample positions and weights depend only on the column.
    const int W = lx1 - lx0;
    std::vector<int> colA((size_t)W), colB((size_t)W);
    std::vector<float> colF((size_t)W);
    for (int i = 0; i < W; ++i)
    {
        float u = ((lx0 + i) - offX) / s - 0.5f;
        int ux = (int)std::floor(u);
        colF[i] = u - ux;
        colA[i] = ClampI(ux, 0, tiny.w - 1);
        colB[i] = ClampI(ux + 1, 0, tiny.w - 1);
    }
    for (int ly = ly0; ly < ly1; ++ly, dst += stride)
    {
        float t = ly / rhf;
        float fade = 0.55f + 0.45f * Clamp01((t - 0.15f) / 0.85f);
        fade = fade * fade * (3 - 2 * fade);
        float v = (ly - offY) / s - 0.5f;
        int vy = (int)std::floor(v);
        float fy = v - vy;
        int ya = ClampI(vy, 0, tiny.h - 1), yb = ClampI(vy + 1, 0, tiny.h - 1);
        for (int i = 0; i < W; ++i)
        {
            float fx = colF[i];
            int xa = colA[i], xb = colB[i];
            DWORD p00 = tiny.px[ya * tiny.w + xa], p10 = tiny.px[ya * tiny.w + xb];
            DWORD p01 = tiny.px[yb * tiny.w + xa], p11 = tiny.px[yb * tiny.w + xb];
            float ch[3];
            for (int k = 0; k < 3; ++k)
            {
                int sh = 16 - 8 * k;
                float a = ((p00 >> sh) & 255) * (1 - fx) + ((p10 >> sh) & 255) * fx;
                float b = ((p01 >> sh) & 255) * (1 - fx) + ((p11 >> sh) & 255) * fx;
                ch[k] = a * (1 - fy) + b * fy;
            }
            int rr = (int)(ch[0] + (fr - ch[0]) * fade), gg = (int)(ch[1] + (fg - ch[1]) * fade),
                bb = (int)(ch[2] + (fb - ch[2]) * fade);
            dst[i] = (DWORD)((rr << 16) | (gg << 8) | bb);
        }
    }
}

// The details panel redraws this on every scroll tick and hover, yet it only changes when
// the cover, the panel size or the theme does. The last rendered backdrop is kept (keyed
// on a hash of the 10x15 source) and later paints are a row copy.
struct BackdropCache
{
    bool valid;
    unsigned hash;
    int w, h;
    COLORREF fade;
    std::vector<DWORD> px;
    BackdropCache() : valid(false), hash(0), w(0), h(0), fade(0) {}
};
static BackdropCache g_backdropCache;

static unsigned HashBitmap(const Bitmap32& b)
{
    unsigned hsh = 2166136261u ^ (unsigned)b.w;
    hsh = (hsh * 16777619u) ^ (unsigned)b.h;
    for (size_t i = 0; i < b.px.size(); ++i) hsh = (hsh * 16777619u) ^ b.px[i];
    return hsh;
}

// Blurry, darkened backdrop from a tiny bitmap, fading into `fadeTo` at the bottom.
static void DrawBackdrop(Canvas& cv, const Bitmap32& tiny, const RECT& r, COLORREF fadeTo)
{
    if (tiny.w < 2 || tiny.h < 2) return;
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    const int rw = r.right - r.left, rh = r.bottom - r.top;
    const int lx0 = x0 - r.left, lx1 = x1 - r.left, ly0 = y0 - r.top, ly1 = y1 - r.top;
    if ((long long)rw * rh > 1500000LL)       // unusually large: don't cache, just render what's visible
    {
        RenderBackdropRows(tiny, rw, rh, fadeTo, lx0, lx1, ly0, ly1, PixelAt(cv, x0, y0), (size_t)cv.stride);
        return;
    }
    BackdropCache& c = g_backdropCache;
    unsigned hsh = HashBitmap(tiny);
    if (!c.valid || c.hash != hsh || c.w != rw || c.h != rh || c.fade != fadeTo)
    {
        c.px.resize((size_t)rw * rh);
        RenderBackdropRows(tiny, rw, rh, fadeTo, 0, rw, 0, rh, &c.px[0], (size_t)rw);
        c.valid = true; c.hash = hsh; c.w = rw; c.h = rh; c.fade = fadeTo;
    }
    for (int y = y0; y < y1; ++y)
        memcpy(PixelAt(cv, x0, y), &c.px[(size_t)(y - r.top) * rw + lx0], (size_t)(x1 - x0) * sizeof(DWORD));
}
