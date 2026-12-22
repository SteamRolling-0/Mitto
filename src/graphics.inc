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

struct Canvas
{
    HDC     target, dc;
    HBITMAP bmp;
    HGDIOBJ old;
    DWORD*  px;
    int     w, h, ox, oy, dx, dy;
    RECT    clip;
    std::vector<RECT> clipStack;

    Canvas(HDC t, const RECT& logical, int dstX, int dstY)
        : target(t), dc(NULL), bmp(NULL), old(NULL), px(NULL),
          w(logical.right - logical.left), h(logical.bottom - logical.top),
          ox(logical.left), oy(logical.top), dx(dstX), dy(dstY)
    {
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        SetRect(&clip, ox, oy, ox + w, oy + h);
        BITMAPINFO bi;
        ZeroMemory(&bi, sizeof(bi));
        bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth       = w;
        bi.bmiHeader.biHeight      = -h;
        bi.bmiHeader.biPlanes      = 1;
        bi.bmiHeader.biBitCount    = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = NULL;
        bmp = CreateDIBSection(t, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        px = (DWORD*)bits;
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
        DeleteObject(bmp);
        DeleteDC(dc);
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
static bool BlendCanvases(Canvas& dst, int dx, int dy, int w, int h,
                          Canvas& src, int sx, int sy, BYTE alpha)
{
    if (w <= 0 || h <= 0) return true;
    if (alpha == 255)
        return BitBlt(dst.dc, dx, dy, w, h, src.dc, sx, sy, SRCCOPY) != FALSE;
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
    if (!blend) return false;
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat = 0;
    return blend(dst.dc, dx, dy, w, h, src.dc, sx, sy, w, h, bf) != FALSE;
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
    return cv.px + (size_t)(y - cv.oy) * cv.w + (x - cv.ox);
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

    ShadowMask m;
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
    return g_shadowMasks.insert(std::make_pair(key, m)).first->second;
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
        RenderBackdropRows(tiny, rw, rh, fadeTo, lx0, lx1, ly0, ly1, PixelAt(cv, x0, y0), (size_t)cv.w);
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

static void Text(Canvas& cv, const std::wstring& t, RECT r, HFONT f, COLORREF c, UINT fmt)
{
    // DrawText clips to its rectangle (nothing here uses DT_NOCLIP), so a rectangle that
    // misses the clip can't change a single pixel. A hover repaint is a tiny dirty rect
    // but walks ~100 Text calls; this skips the font selection and layout for all of the
    // ones that are not under it.
    RECT hit;
    if (t.empty() || !IntersectRect(&hit, &r, &cv.clip)) return;
    SelectObject(cv.dc, f);
    SetTextColor(cv.dc, c);
    DrawTextW(cv.dc, t.c_str(), (int)t.size(), &r, fmt | DT_NOPREFIX);
}

static int TextWidth(HDC dc, HFONT f, const std::wstring& t)
{
    HGDIOBJ old = SelectObject(dc, f);
    SIZE sz = { 0, 0 };
    GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
    SelectObject(dc, old);
    return sz.cx;
}

static int TextHeight(HDC dc, HFONT f, const std::wstring& t, int width, UINT fmt)
{
    RECT r = { 0, 0, width, 0 };
    HGDIOBJ old = SelectObject(dc, f);
    DrawTextW(dc, t.c_str(), (int)t.size(), &r, fmt | DT_CALCRECT | DT_NOPREFIX);
    SelectObject(dc, old);
    return r.bottom - r.top;
}

// ===========================================================================
// Glyphs (all vector, all anti-aliased)
// ===========================================================================

static void GlyphPlay(Canvas& cv, float x, float cy, float h, COLORREF c)
{
    float p[6] = { x, cy - h / 2, x, cy + h / 2, x + h * 0.86f, cy };
    FillPolygon(cv, p, 3, c);
}

static void GlyphPlus(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float w = Sf(2.0f);
    Line(cv, cx - s / 2, cy, cx + s / 2, cy, w, c);
    Line(cv, cx, cy - s / 2, cx, cy + s / 2, w, c);
}

static void GlyphClose(Canvas& cv, float cx, float cy, float s, COLORREF c, float w = 0)
{
    if (w <= 0) w = Sf(1.3f);
    Line(cv, cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2, w, c);
    Line(cv, cx - s / 2, cy + s / 2, cx + s / 2, cy - s / 2, w, c);
}

static void GlyphChevron(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float w = Sf(1.6f), h = s * 0.5f;
    Line(cv, cx - s / 2, cy - h / 2, cx, cy + h / 2, w, c);
    Line(cv, cx, cy + h / 2, cx + s / 2, cy - h / 2, w, c);
}

static void GlyphCheck(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float w = Sf(2.0f);
    Line(cv, cx - s * 0.45f, cy, cx - s * 0.12f, cy + s * 0.32f, w, c);
    Line(cv, cx - s * 0.12f, cy + s * 0.32f, cx + s * 0.48f, cy - s * 0.32f, w, c);
}

static void GlyphSearch(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float r = s * 0.36f;
    Ring(cv, cx - s * 0.08f, cy - s * 0.08f, r, Sf(1.7f), c);
    Line(cv, cx - s * 0.08f + r * 0.72f, cy - s * 0.08f + r * 0.72f, cx + s * 0.48f, cy + s * 0.48f, Sf(1.9f), c);
}

static void GlyphStar(Canvas& cv, float cx, float cy, float r, COLORREF c, int opacity = 255)
{
    float p[20];
    for (int i = 0; i < 10; ++i)
    {
        float a = -1.5707963f + i * 0.6283185f;
        float rr = (i % 2 == 0) ? r : r * 0.45f;
        p[2 * i] = cx + std::cos(a) * rr;
        p[2 * i + 1] = cy + std::sin(a) * rr;
    }
    FillPolygon(cv, p, 10, c, opacity);
}

static void GlyphSparkle(Canvas& cv, float cx, float cy, float r, COLORREF c)
{
    float p[16];
    for (int i = 0; i < 8; ++i)
    {
        float a = -1.5707963f + i * 0.7853982f;
        float rr = (i % 2 == 0) ? r : r * 0.3f;
        p[2 * i] = cx + std::cos(a) * rr;
        p[2 * i + 1] = cy + std::sin(a) * rr;
    }
    FillPolygon(cv, p, 8, c);
}

static void GlyphGrid(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float g = s * 0.12f, q = (s - g) / 2;
    for (int i = 0; i < 4; ++i)
    {
        float x = cx - s / 2 + (i % 2) * (q + g), y = cy - s / 2 + (i / 2) * (q + g);
        RECT r = { (int)std::floor(x + 0.5f), (int)std::floor(y + 0.5f), (int)std::floor(x + q + 0.5f), (int)std::floor(y + q + 0.5f) };
        FillRoundRect(cv, r, Sf(2), c);
    }
}

static void GlyphClock(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    Ring(cv, cx, cy, s * 0.44f, Sf(1.7f), c);
    Line(cv, cx, cy, cx, cy - s * 0.24f, Sf(1.7f), c);
    Line(cv, cx, cy, cx + s * 0.18f, cy + s * 0.08f, Sf(1.7f), c);
}

static void GlyphWarning(Canvas& cv, float cx, float cy, float s, COLORREF c, COLORREF bg)
{
    float p[6] = { cx, cy - s * 0.48f, cx + s * 0.52f, cy + s * 0.42f, cx - s * 0.52f, cy + s * 0.42f };
    FillPolygon(cv, p, 3, c);
    Line(cv, cx, cy - s * 0.14f, cx, cy + s * 0.12f, Sf(1.6f), bg);
    FillCircle(cv, cx, cy + s * 0.27f, Sf(1.1f), bg);
}

static void GlyphGear(Canvas& cv, float cx, float cy, float s, COLORREF c, COLORREF bg)
{
    const int teeth = 8;
    float p[teeth * 4 * 2];
    float ro = s * 0.5f, ri = s * 0.36f;
    for (int i = 0; i < teeth; ++i)
    {
        float a = i * 6.2831853f / teeth;
        float w1 = 0.20f, w2 = 0.28f;
        float pts[4][2] = { { ri, a - w2 }, { ro, a - w1 + 0.06f }, { ro, a + w1 - 0.06f }, { ri, a + w2 } };
        for (int k = 0; k < 4; ++k)
        {
            p[(i * 4 + k) * 2] = cx + std::cos(pts[k][1]) * pts[k][0];
            p[(i * 4 + k) * 2 + 1] = cy + std::sin(pts[k][1]) * pts[k][0];
        }
    }
    FillPolygon(cv, p, teeth * 4, c);
    FillCircle(cv, cx, cy, s * 0.15f, bg);
}

static void GlyphPencil(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float h = s * 0.13f;
    float ax = cx - s * 0.32f, ay = cy + s * 0.32f, bx = cx + s * 0.38f, by = cy - s * 0.38f;
    float nx = h, ny = h;   // perpendicular to the 45-degree axis
    float body[8] = { ax + s * 0.1f + nx, ay - s * 0.1f + ny, bx + nx, by + ny, bx - nx, by - ny, ax + s * 0.1f - nx, ay - s * 0.1f - ny };
    FillPolygon(cv, body, 4, c);
    float tip[6] = { ax + s * 0.1f + nx, ay - s * 0.1f + ny, ax + s * 0.1f - nx, ay - s * 0.1f - ny, ax - s * 0.06f, ay + s * 0.06f };
    FillPolygon(cv, tip, 3, c);
}

static void GlyphFolder(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float l = cx - s * 0.48f, r = cx + s * 0.48f, t = cy - s * 0.36f, b = cy + s * 0.38f;
    float p[14] = { l, t, l + s * 0.34f, t, l + s * 0.44f, t + s * 0.12f, r, t + s * 0.12f, r, b, l, b, l, t };
    FillPolygon(cv, p, 7, c);
}

static void GlyphImage(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    RECT r = { (int)(cx - s * 0.48f), (int)(cy - s * 0.38f), (int)(cx + s * 0.48f + 1), (int)(cy + s * 0.40f + 1) };
    StrokeRoundRect(cv, r, Sf(2.5f), Sf(1.6f), c);
    float m[8] = { cx - s * 0.36f, cy + s * 0.28f, cx - s * 0.08f, cy - s * 0.02f, cx + s * 0.08f, cy + s * 0.14f,
                   cx - s * 0.36f, cy + s * 0.28f };
    FillPolygon(cv, m, 3, c);
    float m2[6] = { cx - s * 0.02f, cy + s * 0.28f, cx + s * 0.18f, cy + s * 0.04f, cx + s * 0.38f, cy + s * 0.28f };
    FillPolygon(cv, m2, 3, c);
    FillCircle(cv, cx + s * 0.18f, cy - s * 0.16f, s * 0.08f, c);
}

static void GlyphDots(Canvas& cv, float cx, float cy, COLORREF c)
{
    for (int i = -1; i <= 1; ++i) FillCircle(cv, cx + i * Sf(6), cy, Sf(1.9f), c);
}

// Triangle with rounded corners: inset the corners by rad, then sweep a circle of
// radius rad around them (Minkowski sum). Vertices must be given clockwise on screen.
static void FillRoundTri(Canvas& cv, const float* v, float rad, COLORREF c, int opacity = 255)
{
    float in[6];
    for (int i = 0; i < 3; ++i)
    {
        // move each corner toward the incentre so the shape grows back to size after the sweep
        float ax = v[2 * ((i + 2) % 3)], ay = v[2 * ((i + 2) % 3) + 1];
        float bx = v[2 * i], by = v[2 * i + 1];
        float cx = v[2 * ((i + 1) % 3)], cy = v[2 * ((i + 1) % 3) + 1];
        float ux = ax - bx, uy = ay - by, wx = cx - bx, wy = cy - by;
        float ul = std::sqrt(ux * ux + uy * uy), wl = std::sqrt(wx * wx + wy * wy);
        ux /= ul; uy /= ul; wx /= wl; wy /= wl;
        float hx = ux + wx, hy = uy + wy, hl = std::sqrt(hx * hx + hy * hy);
        float half = std::acos(std::max(-1.0f, std::min(1.0f, ux * wx + uy * wy))) * 0.5f;
        float d = rad / std::sin(half);
        in[2 * i] = bx + hx / hl * d;
        in[2 * i + 1] = by + hy / hl * d;
    }
    const int ARC = 8;
    float pts[3 * (ARC + 1) * 2];
    int n = 0;
    for (int i = 0; i < 3; ++i)
    {
        // outward normals of the edge coming in and the edge going out
        float px = in[2 * ((i + 2) % 3)], py = in[2 * ((i + 2) % 3) + 1];
        float bx = in[2 * i], by = in[2 * i + 1];
        float qx = in[2 * ((i + 1) % 3)], qy = in[2 * ((i + 1) % 3) + 1];
        float a0 = std::atan2(-(bx - px), (by - py));
        float a1 = std::atan2(-(qx - bx), (qy - by));
        while (a1 < a0) a1 += 6.2831853f;
        for (int k = 0; k <= ARC; ++k)
        {
            float a = a0 + (a1 - a0) * k / ARC;
            pts[n++] = bx + std::cos(a) * rad;
            pts[n++] = by + std::sin(a) * rad;
        }
    }
    FillPolygon(cv, pts, n / 2, c, opacity);
}

// The app logo: a centred, exactly mirrored M with accent-derived shading.
static void DrawLogo(Canvas& cv, int x, int y, int size)
{
    const float s = (float)size;
    RECT tile = { x, y, x + size, y + size };

    // Keep the tile neutral so every accent remains legible.
    FillRoundRect(cv, tile, s * 0.23f,
                  RGB(0x0B,0x14,0x25), 255,
                  RGB(0x19,0x29,0x40), 2);
    StrokeRoundRect(cv, tile, s * 0.23f, std::max(1.0f, s * 0.012f),
                    Mix(A, RGB(0x52,0x69,0x87), 0.68), 52);

    // Every right-hand coordinate is the exact mirror of the left-hand
    // coordinate around x = 0.5. The shared centre points keep the M aligned.
    const float p[38] = {
        x+s*0.5000f, y+s*0.4414f,
        x+s*0.2539f, y+s*0.3018f,
        x+s*0.2393f, y+s*0.3164f,
        x+s*0.2393f, y+s*0.6621f,
        x+s*0.2520f, y+s*0.6729f,
        x+s*0.3447f, y+s*0.6152f,
        x+s*0.3545f, y+s*0.5977f,
        x+s*0.3545f, y+s*0.4883f,
        x+s*0.4883f, y+s*0.5713f,
        x+s*0.5000f, y+s*0.5791f,
        x+s*0.5117f, y+s*0.5713f,
        x+s*0.6455f, y+s*0.4883f,
        x+s*0.6455f, y+s*0.5977f,
        x+s*0.6553f, y+s*0.6152f,
        x+s*0.7480f, y+s*0.6729f,
        x+s*0.7607f, y+s*0.6621f,
        x+s*0.7607f, y+s*0.3164f,
        x+s*0.7461f, y+s*0.3018f,
        x+s*0.5000f, y+s*0.4414f
    };

    // Accent-derived tonal range. The hue follows the selected accent while
    // the light and dark mixes preserve the logo's folded, dimensional finish.
    const COLORREF face       = Mix(A, C_WHITE, 0.10);
    const COLORREF upper      = Mix(A, C_WHITE, 0.48);
    const COLORREF upperSoft  = Mix(A, C_WHITE, 0.29);
    const COLORREF lower      = Mix(A, C_BLACK, 0.34);
    const COLORREF deep       = Mix(A, C_BLACK, 0.52);
    const COLORREF edge       = Mix(A, C_BLACK, 0.42);

    float shadow[38];
    for (int i = 0; i < 38; i += 2)
    {
        shadow[i] = p[i] + s * 0.002f;
        shadow[i + 1] = p[i + 1] + s * 0.012f;
    }
    FillPolygon(cv, shadow, 19, RGB(0x02,0x07,0x12), 145);

    // Main M silhouette.
    FillPolygon(cv, p, 19, face);

    // Matching upper-left and upper-right lit faces.
    const float topFacet[14] = {
        x+s*0.2539f, y+s*0.3018f,
        x+s*0.4883f, y+s*0.4414f,
        x+s*0.5000f, y+s*0.4482f,
        x+s*0.5117f, y+s*0.4414f,
        x+s*0.7461f, y+s*0.3018f,
        x+s*0.5117f, y+s*0.4268f,
        x+s*0.5000f, y+s*0.4336f
    };
    FillPolygon(cv, topFacet, 7, upper, 105);

    // Lower outer legs, mirrored around the centre.
    const float leftLower[10] = {
        x+s*0.2393f, y+s*0.5000f,
        x+s*0.3545f, y+s*0.4883f,
        x+s*0.3545f, y+s*0.5977f,
        x+s*0.3447f, y+s*0.6152f,
        x+s*0.2520f, y+s*0.6729f
    };
    const float rightLower[10] = {
        x+s*0.7607f, y+s*0.5000f,
        x+s*0.6455f, y+s*0.4883f,
        x+s*0.6455f, y+s*0.5977f,
        x+s*0.6553f, y+s*0.6152f,
        x+s*0.7480f, y+s*0.6729f
    };
    FillPolygon(cv, leftLower, 5, lower, 68);
    FillPolygon(cv, rightLower, 5, lower, 68);

    // Recessed inner folds: same shape and opacity on both sides.
    const float leftFold[8] = {
        x+s*0.3545f, y+s*0.4883f,
        x+s*0.5000f, y+s*0.5791f,
        x+s*0.5000f, y+s*0.6070f,
        x+s*0.3545f, y+s*0.5230f
    };
    const float rightFold[8] = {
        x+s*0.6455f, y+s*0.4883f,
        x+s*0.5000f, y+s*0.5791f,
        x+s*0.5000f, y+s*0.6070f,
        x+s*0.6455f, y+s*0.5230f
    };
    FillPolygon(cv, leftFold, 4, deep, 58);
    FillPolygon(cv, rightFold, 4, deep, 58);

    // Subtle highlight along the upper ribbon, plus a restrained central
    // crease. Both details use the selected accent's tonal family.
    Line(cv, x+s*0.260f, y+s*0.309f, x+s*0.488f, y+s*0.444f,
         std::max(0.7f, s*0.010f), upperSoft, 105);
    Line(cv, x+s*0.764f, y+s*0.309f, x+s*0.512f, y+s*0.444f,
         std::max(0.7f, s*0.010f), upperSoft, 105);
    Line(cv, x+s*0.3545f, y+s*0.493f, x+s*0.500f, y+s*0.584f,
         std::max(0.7f, s*0.009f), edge, 72);
    Line(cv, x+s*0.6455f, y+s*0.493f, x+s*0.500f, y+s*0.584f,
         std::max(0.7f, s*0.009f), edge, 72);
}

static int CALLBACK FontFoundProc(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lp)
{
    *(bool*)lp = true;
    return 0;
}

static bool FontExists(const wchar_t* face)
{
    LOGFONTW lf;
    ZeroMemory(&lf, sizeof(lf));
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynW(lf.lfFaceName, face, LF_FACESIZE);
    bool found = false;
    HDC dc = GetDC(NULL);
    EnumFontFamiliesExW(dc, &lf, (FONTENUMPROCW)FontFoundProc, (LPARAM)&found, 0);
    ReleaseDC(NULL, dc);
    return found;
}

// Create a point-sized font using the current window DPI.
static HFONT MakeFontFace(double pt, int weight, const wchar_t* face)
{
    int dpi = (g_dpi > 0) ? g_dpi : 96;
    int height = -(int)(pt * dpi / 72.0 + 0.5);
    if (height == 0) height = -1;
    return CreateFontW(height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

static HFONT MakeFont(double pt, int weight, bool display = false)
{
    if (g_variableFont)
        return MakeFontFace(pt, weight, display ? L"Segoe UI Variable Display" : L"Segoe UI Variable Text");
    if (weight == FW_SEMIBOLD) return MakeFontFace(pt, FW_SEMIBOLD, L"Segoe UI Semibold");
    return MakeFontFace(pt, weight, L"Segoe UI");
}

// Pixel-sized font (for generated covers, which scale with the cover).
static HFONT MakeFontPx(int px, int weight)
{
    const wchar_t* face = g_variableFont ? L"Segoe UI Variable Display"
                        : (weight == FW_SEMIBOLD ? L"Segoe UI Semibold" : L"Segoe UI");
    return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

typedef HRESULT (WINAPI *DwmSetAttrFn)(HWND, DWORD, LPCVOID, DWORD);
typedef HRESULT (WINAPI *DwmExtendFn)(HWND, const void*);

// Shadow + rounded corners for our borderless windows (no-op where unsupported).
static void StyleBorderless(HWND h)
{
    static DwmSetAttrFn setAttr = NULL;
    static DwmExtendFn extend = NULL;
    static bool looked = false;
    if (!looked)
    {
        looked = true;
        HMODULE m = LoadLibraryW(L"dwmapi.dll");
        if (m)
        {
            FARPROC p1 = GetProcAddress(m, "DwmSetWindowAttribute");
            FARPROC p2 = GetProcAddress(m, "DwmExtendFrameIntoClientArea");
            setAttr = reinterpret_cast<DwmSetAttrFn>(reinterpret_cast<void*>(p1));
            extend = reinterpret_cast<DwmExtendFn>(reinterpret_cast<void*>(p2));
        }
    }
    if (extend)
    {
        int margins[4] = { 0, 0, 0, 1 };   // MARGINS: left, right, top, bottom
        extend(h, margins);
    }
    if (setAttr)
    {
        int corners = 2;                    // DWMWCP_ROUND
        setAttr(h, 33, &corners, sizeof(corners));
        BOOL dark = TRUE;
        setAttr(h, 20, &dark, sizeof(dark));   // DWMWA_USE_IMMERSIVE_DARK_MODE
    }
}

// Dark context menus on Windows 10 1809+ / 11 (undocumented uxtheme ordinals,
// only called on builds that have them).
static void EnableDarkMenus()
{
    typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW*);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (!nt) return;
    FARPROC pv = GetProcAddress(nt, "RtlGetVersion");
    RtlGetVersionFn getVer = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(pv));
    if (!getVer) return;
    OSVERSIONINFOW vi;
    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (getVer(&vi) != 0 || vi.dwMajorVersion < 10 || vi.dwBuildNumber < 17763) return;
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    typedef int (WINAPI *SetModeFn)(int);
    typedef void (WINAPI *FlushFn)(void);
    FARPROC p135 = GetProcAddress(ux, MAKEINTRESOURCEA(135));
    FARPROC p136 = GetProcAddress(ux, MAKEINTRESOURCEA(136));
    SetModeFn setMode = reinterpret_cast<SetModeFn>(reinterpret_cast<void*>(p135));
    FlushFn flush = reinterpret_cast<FlushFn>(reinterpret_cast<void*>(p136));
    if (setMode) setMode(2);   // ForceDark (on 1809 this is AllowDarkModeForApp(TRUE))
    if (flush) flush();
}

// ===========================================================================
// Icons and covers
// ===========================================================================

static bool InRoundRectD(double x, double y, double n, double r)
{
    if (x < 0 || y < 0 || x > n || y > n) return false;
    double cx = x < r ? r : (x > n - r ? n - r : x);
    double cy = y < r ? r : (y > n - r ? n - r : y);
    double dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

static bool InTriangleD(double px, double py, double ax, double ay, double bx, double by, double cx, double cy)
{
    double d1 = (px - bx) * (ay - by) - (ax - bx) * (py - by);
    double d2 = (px - cx) * (by - cy) - (bx - cx) * (py - cy);
    double d3 = (px - ax) * (cy - ay) - (cx - ax) * (py - ay);
    bool neg = d1 < 0 || d2 < 0 || d3 < 0;
    bool pos = d1 > 0 || d2 > 0 || d3 > 0;
    return !(neg && pos);
}

// Window/taskbar icon: the same DrawLogo artwork, rendered on black and on white
// so real alpha can be recovered (alpha = 1 - (white - black)).
static HICON CreateLogoIconOld(int n);
static HICON CreateLogoIcon(int n)
{
    RECT all = { 0, 0, n, n };
    Canvas onBlack(NULL, all, 0, 0), onWhite(NULL, all, 0, 0);
    if (!onBlack.px || !onWhite.px) return CreateLogoIconOld(n);
    FillSolid(onBlack, all, C_BLACK);
    FillSolid(onWhite, all, C_WHITE);
    DrawLogo(onBlack, 0, 0, n);
    DrawLogo(onWhite, 0, 0, n);
    GdiFlush();

    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HDC sdc = GetDC(NULL);
    HBITMAP color = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, sdc);
    if (!color || !bits) return CreateLogoIconOld(n);
    DWORD* out = (DWORD*)bits;
    for (int i = 0; i < n * n; ++i)
    {
        DWORD b = onBlack.px[i], w = onWhite.px[i];
        int a = 255 - (((int)((w >> 8) & 255)) - ((int)((b >> 8) & 255)));   // from the green channel
        a = ClampI(a, 0, 255);
        if (a == 0) { out[i] = 0; continue; }
        int r = std::min(255, (int)((b >> 16) & 255) * 255 / a);
        int g = std::min(255, (int)((b >> 8) & 255) * 255 / a);
        int bl = std::min(255, (int)(b & 255) * 255 / a);
        out[i] = ((DWORD)a << 24) | ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)bl;
    }
    std::vector<BYTE> zeros(((n + 15) / 16) * 2 * n, 0);
    HBITMAP mask = CreateBitmap(n, n, 1, 1, &zeros[0]);
    ICONINFO ii;
    ii.fIcon = TRUE;
    ii.xHotspot = ii.yHotspot = 0;
    ii.hbmMask = mask;
    ii.hbmColor = color;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(color);
    return icon;
}

static HICON CreateLogoIconOld(int n)
{
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HDC sdc = GetDC(NULL);
    HBITMAP color = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, sdc);
    if (!color || !bits) return NULL;
    DWORD* px = (DWORD*)bits;
    const int SS = 4;
    const double r = n * 0.26;
    const double ax = n * 0.39, ay = n * 0.29, bx = n * 0.39, by = n * 0.71, cx = n * 0.74, cy = n * 0.5;
    for (int y = 0; y < n; ++y)
    {
        COLORREF base = Mix(Mix(A, C_WHITE, 0.18), Mix(A, C_BLACK, 0.18), (double)y / n);
        for (int x = 0; x < n; ++x)
        {
            int inBox = 0, inTri = 0;
            for (int sy = 0; sy < SS; ++sy)
                for (int sx = 0; sx < SS; ++sx)
                {
                    double fx = x + (sx + 0.5) / SS, fy = y + (sy + 0.5) / SS;
                    if (InRoundRectD(fx, fy, n, r))
                    {
                        ++inBox;
                        if (InTriangleD(fx, fy, ax, ay, bx, by, cx, cy)) ++inTri;
                    }
                }
            if (inBox == 0) { px[y * n + x] = 0; continue; }
            COLORREF c = Mix(base, A_INK, (double)inTri / inBox);
            DWORD a = (DWORD)(255.0 * inBox / (SS * SS) + 0.5);
            px[y * n + x] = (a << 24) | ToDw(c);
        }
    }
    std::vector<BYTE> zeros(((n + 15) / 16) * 2 * n, 0);
    HBITMAP mask = CreateBitmap(n, n, 1, 1, &zeros[0]);
    ICONINFO ii;
    ii.fIcon = TRUE;
    ii.xHotspot = ii.yHotspot = 0;
    ii.hbmMask = mask;
    ii.hbmColor = color;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(color);
    return icon;
}

static COLORREF PaletteColor(const std::wstring& name)
{
    unsigned h = 0;
    for (wchar_t c : name) h = h * 31 + (unsigned)towlower(c);
    return kTilePalette[h % (sizeof(kTilePalette) / sizeof(kTilePalette[0]))];
}

struct IconSet { HICON row, huge; COLORREF accent; };
static std::map<std::wstring, IconSet> g_icons;

typedef UINT (WINAPI *PrivateExtractIconsFn)(LPCWSTR, int, int, int, HICON*, UINT*, UINT, UINT);

static HICON ExtractIconSized(const std::wstring& path, int size)
{
    static PrivateExtractIconsFn fn = NULL;
    static bool looked = false;
    if (!looked)
    {
        looked = true;
        FARPROC p = GetProcAddress(GetModuleHandleW(L"user32.dll"), "PrivateExtractIconsW");
        fn = reinterpret_cast<PrivateExtractIconsFn>(reinterpret_cast<void*>(p));
    }
    if (!fn) return NULL;
    HICON icon = NULL;
    UINT id = 0;
    UINT got = fn(path.c_str(), 0, size, size, &icon, &id, 1, 0);
    if (got == 0 || got == 0xFFFFFFFF) return NULL;
    return icon;
}

// Dominant colour of an icon, favouring saturated pixels.
static COLORREF IconAccent(HICON icon, COLORREF fallback)
{
    ICONINFO ii;
    if (!GetIconInfo(icon, &ii)) return fallback;
    COLORREF result = fallback;
    if (ii.hbmColor)
    {
        BITMAP bm;
        if (GetObject(ii.hbmColor, sizeof(bm), &bm) && bm.bmWidth > 0 && bm.bmHeight > 0)
        {
            int w = bm.bmWidth, h = bm.bmHeight;
            BITMAPINFO bi;
            ZeroMemory(&bi, sizeof(bi));
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = w;
            bi.bmiHeader.biHeight = -h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            std::vector<DWORD> px((size_t)w * h);
            HDC dc = GetDC(NULL);
            if (GetDIBits(dc, ii.hbmColor, 0, h, &px[0], &bi, DIB_RGB_COLORS) == h)
            {
                bool hasAlpha = false;
                for (size_t i = 0; i < px.size() && !hasAlpha; ++i) hasAlpha = (px[i] >> 24) != 0;
                double sr = 0, sg = 0, sb = 0, sw = 0;
                for (size_t i = 0; i < px.size(); ++i)
                {
                    DWORD p = px[i];
                    int a = hasAlpha ? (int)(p >> 24) : 255;
                    if (a < 128) continue;
                    int r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                    int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
                    if (mx < 30) continue;
                    double wgt = 1.0 + (mx - mn) * (mx - mn) / 64.0;
                    sr += r * wgt; sg += g * wgt; sb += b * wgt; sw += wgt;
                }
                if (sw > 0)
                {
                    COLORREF c = RGB((int)(sr / sw), (int)(sg / sw), (int)(sb / sw));
                    int mx = std::max((int)GetRValue(c), std::max((int)GetGValue(c), (int)GetBValue(c)));
                    int mn = std::min((int)GetRValue(c), std::min((int)GetGValue(c), (int)GetBValue(c)));
                    result = (mx - mn < 40) ? Mix(c, fallback, 0.6) : c;   // too grey: lean on palette
                }
            }
            ReleaseDC(NULL, dc);
        }
        DeleteObject(ii.hbmColor);
    }
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    return result;
}

static const IconSet& GetIcons(const Game& g)
{
    std::wstring key = Lower(g.exe) + L"|" + g.name;
    std::map<std::wstring, IconSet>::iterator it = g_icons.find(key);
    if (it != g_icons.end()) return it->second;
    IconSet s;
    s.row = s.huge = NULL;
    s.accent = PaletteColor(g.name);
    if (!IsUri(g.exe) && FileExists(g.exe))
    {
        s.huge = ExtractIconSized(g.exe, 128);
        s.row = ExtractIconSized(g.exe, S(32));
        if (!s.huge || !s.row)
        {
            HICON large = NULL;
            ExtractIconExW(g.exe.c_str(), 0, &large, NULL, 1);
            if (!s.huge) s.huge = large;
            if (!s.row) s.row = large;
        }
        if (s.huge) s.accent = IconAccent(s.huge, s.accent);
    }
    return g_icons.insert(std::make_pair(key, s)).first->second;
}

// ---- GDI+ (loaded at runtime) for decoding JPG / PNG / BMP / GIF ----------

namespace gdip
{
    typedef int (WINAPI *StartupFn)(ULONG_PTR*, const void*, void*);
    typedef int (WINAPI *FromFileFn)(const WCHAR*, void**);
    typedef int (WINAPI *GetDimFn)(void*, UINT*);
    typedef int (WINAPI *FromScan0Fn)(INT, INT, INT, INT, BYTE*, void**);
    typedef int (WINAPI *GetCtxFn)(void*, void**);
    typedef int (WINAPI *SetModeFn)(void*, int);
    typedef int (WINAPI *DrawFn)(void*, void*, INT, INT, INT, INT, INT, INT, INT, INT, int, void*, void*, void*);
    typedef int (WINAPI *DisposeFn)(void*);
    typedef int (WINAPI *CreateAttrFn)(void**);
    typedef int (WINAPI *WrapFn)(void*, int, DWORD, BOOL);

    static bool tried = false, ok = false;
    static FromFileFn fromFile; static GetDimFn width, height; static FromScan0Fn fromScan0;
    static GetCtxFn context; static SetModeFn interp, pixOffset; static DrawFn draw;
    static DisposeFn delGraphics, disposeImage, disposeAttr; static CreateAttrFn createAttr; static WrapFn wrap;

    template <class F> static F Load(HMODULE m, const char* name)
    {
        return reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name)));
    }

    static bool Init()
    {
        if (tried) return ok;
        tried = true;
        HMODULE m = LoadLibraryW(L"gdiplus.dll");
        if (!m) return false;
        StartupFn startup = Load<StartupFn>(m, "GdiplusStartup");
        fromFile     = Load<FromFileFn>(m, "GdipCreateBitmapFromFile");
        width        = Load<GetDimFn>(m, "GdipGetImageWidth");
        height       = Load<GetDimFn>(m, "GdipGetImageHeight");
        fromScan0    = Load<FromScan0Fn>(m, "GdipCreateBitmapFromScan0");
        context      = Load<GetCtxFn>(m, "GdipGetImageGraphicsContext");
        interp       = Load<SetModeFn>(m, "GdipSetInterpolationMode");
        pixOffset    = Load<SetModeFn>(m, "GdipSetPixelOffsetMode");
        draw         = Load<DrawFn>(m, "GdipDrawImageRectRectI");
        delGraphics  = Load<DisposeFn>(m, "GdipDeleteGraphics");
        disposeImage = Load<DisposeFn>(m, "GdipDisposeImage");
        createAttr   = Load<CreateAttrFn>(m, "GdipCreateImageAttributes");
        wrap         = Load<WrapFn>(m, "GdipSetImageAttributesWrapMode");
        disposeAttr  = Load<DisposeFn>(m, "GdipDisposeImageAttributes");
        if (!startup || !fromFile || !width || !height || !fromScan0 || !context || !interp ||
            !draw || !delGraphics || !disposeImage) return false;
        struct { UINT32 version; void* callback; BOOL noThread; BOOL noCodecs; } input = { 1, NULL, FALSE, FALSE };
        ULONG_PTR token = 0;
        ok = startup(&token, &input, NULL) == 0;
        return ok;
    }
}

// Loads an image file, centre-cropped and high-quality scaled to w x h.
static bool LoadImageCover(const std::wstring& path, int w, int h, Bitmap32& out)
{
    if (!gdip::Init() || w <= 0 || h <= 0) return false;
    void* img = NULL;
    if (gdip::fromFile(path.c_str(), &img) != 0 || !img) return false;
    UINT iw = 0, ih = 0;
    gdip::width(img, &iw);
    gdip::height(img, &ih);
    if (!iw || !ih) { gdip::disposeImage(img); return false; }

    double target = (double)w / h, src = (double)iw / ih;
    int sx = 0, sy = 0, sw = (int)iw, sh = (int)ih;
    if (src > target) { sw = (int)(ih * target); sx = ((int)iw - sw) / 2; }
    else { sh = (int)(iw / target); sy = ((int)ih - sh) / 2; }

    out.w = w;
    out.h = h;
    out.px.assign((size_t)w * h, ToDw(T.card));
    void* bmp = NULL;
    bool done = false;
    if (gdip::fromScan0(w, h, w * 4, 0x00022009 /* PixelFormat32bppRGB */, (BYTE*)&out.px[0], &bmp) == 0 && bmp)
    {
        void* g = NULL;
        if (gdip::context(bmp, &g) == 0 && g)
        {
            gdip::interp(g, 7);                  // HighQualityBicubic
            if (gdip::pixOffset) gdip::pixOffset(g, 4);   // HighQuality
            void* attr = NULL;
            if (gdip::createAttr && gdip::wrap && gdip::createAttr(&attr) == 0 && attr)
                gdip::wrap(attr, 3 /* TileFlipXY */, 0, FALSE);
            done = gdip::draw(g, img, 0, 0, w, h, sx, sy, sw, sh, 2 /* UnitPixel */, attr, NULL, NULL) == 0;
            if (attr && gdip::disposeAttr) gdip::disposeAttr(attr);
            gdip::delGraphics(g);
        }
        gdip::disposeImage(bmp);
    }
    gdip::disposeImage(img);
    return done;
}

// Draws an automatic cover for a game: tinted gradient, its icon and its name.
static void RenderAutoCover(Bitmap32& out, int w, int h, const Game& g)
{
    RECT all = { 0, 0, w, h };
    Canvas cv(NULL, all, 0, 0);
    if (!cv.px) return;
    const IconSet& ic = GetIcons(g);
    // Automatic cover backgrounds follow the launcher's selected accent;
    // the extracted game icon itself remains unchanged.
    COLORREF acc = A;

    COLORREF c1 = Mix(acc, C_BLACK, 0.25), c2 = Mix(acc, C_BLACK, 0.80);
    {
        // The two divisions per pixel only depend on the column or the row.
        std::vector<float> tx((size_t)w);
        for (int x = 0; x < w; ++x) tx[x] = x / (float)w * 0.35f;
        for (int y = 0; y < h; ++y)
        {
            const float ty = y / (float)h * 0.75f;
            DWORD* row = cv.px + (size_t)y * w;
            for (int x = 0; x < w; ++x) row[x] = ToDw(Mix(c1, c2, Clamp01(tx[x] + ty)));
        }
    }
    FillCircle(cv, w * 0.92f, h * 0.06f, w * 0.62f, Mix(acc, C_WHITE, 0.25), 46);
    FillCircle(cv, w * 0.05f, h * 0.98f, w * 0.50f, Mix(acc, C_WHITE, 0.10), 30);
    for (int k = 0; k < 6; ++k)   // faint diagonal light streaks
        Line(cv, -w * 0.2f + k * w * 0.28f, h * 0.0f, w * 0.3f + k * w * 0.28f, h * 0.45f, w * 0.05f, C_WHITE, 7);

    bool tiny = w < 90;   // thumbnails: just the icon, no text
    int is = (int)(w * (tiny ? 0.62f : 0.42f));
    float cx = w * 0.5f, cy = h * (tiny ? 0.5f : 0.37f);
    FillCircle(cv, cx, cy, is * 0.80f, C_WHITE, 16);
    FillCircle(cv, cx, cy, is * 0.64f, C_WHITE, 18);
    if (ic.huge)
        DrawIconEx(cv.dc, (int)(cx - is / 2), (int)(cy - is / 2), ic.huge, is, is, 0, NULL, DI_NORMAL);
    else
    {
        std::wstring letter = L"?";
        for (wchar_t ch : g.name)
            if (iswalnum(ch)) { letter = std::wstring(1, (wchar_t)towupper(ch)); break; }
        HFONT lf = MakeFontPx((int)(w * 0.36f), FW_BOLD);
        RECT lr = { 0, (int)(cy - is * 0.7f), w, (int)(cy + is * 0.7f) };
        Text(cv, letter, lr, lf, C_WHITE, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DeleteObject(lf);
    }

    if (tiny)
    {
        GdiFlush();
        out.w = w;
        out.h = h;
        out.px.assign(cv.px, cv.px + (size_t)w * h);
        return;
    }

    // darken the bottom so the title reads well
    GdiFlush();
    for (int y = (int)(h * 0.55f); y < h; ++y)
    {
        int op = (int)(170 * Clamp01((y - h * 0.55f) / (h * 0.45f)));
        const int st = Strength(1.0f, op);   // constant for the whole row
        for (int x = 0; x < w; ++x) BlendDw(&cv.px[y * w + x], 0, st);
    }

    HFONT tf = MakeFontPx(std::max(9, (int)(w * 0.105f)), FW_BOLD);
    HFONT sf = MakeFontPx(std::max(8, (int)(w * 0.062f)), FW_SEMIBOLD);
    int pad = (int)(w * 0.08f);
    std::wstring sub = !g.developer.empty() ? g.developer : g.genre;
    int subH = sub.empty() ? 0 : TextHeight(cv.dc, sf, sub, w - 2 * pad, DT_SINGLELINE);
    int titleH = std::min((int)(h * 0.26f), TextHeight(cv.dc, tf, g.name, w - 2 * pad, DT_CENTER | DT_WORDBREAK));
    int bottom = h - (int)(h * 0.07f);
    RECT sr = { pad, bottom - subH, w - pad, bottom };
    RECT tr = { pad, sr.top - (subH ? (int)(h * 0.015f) : 0) - titleH, w - pad, sr.top - (subH ? (int)(h * 0.015f) : 0) };
    Text(cv, g.name, tr, tf, C_WHITE, DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    if (!sub.empty()) Text(cv, sub, sr, sf, Mix(C_WHITE, acc, 0.35), DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DeleteObject(tf);
    DeleteObject(sf);

    GdiFlush();
    out.w = w;
    out.h = h;
    out.px.assign(cv.px, cv.px + (size_t)w * h);
}

enum CoverKind { COVER_AUTO, COVER_FOUND, COVER_CUSTOM };

// Where a game's cover comes from: a custom image, an image in the game folder, or nothing.
static std::wstring FindCoverSource(const Game& g, int& kind)
{
    kind = COVER_AUTO;
    if (!g.cover.empty())
    {
        std::wstring p = ResolveAppPath(g.cover);
        if (FileExists(p)) { kind = COVER_CUSTOM; return p; }
    }
    if (IsUri(g.exe) || g.exe.empty()) return std::wstring();
    std::wstring dir = DirOf(g.exe);
    const wchar_t* names[] = { L"cover", L"poster", L"boxart", L"box", L"library_600x900", L"library_1280x1580", L"capsule", L"folder", NULL };
    const wchar_t* exts[] = { L".jpg", L".jpeg", L".png", L".bmp", NULL };
    for (int e = 0; exts[e]; ++e)
    {
        std::wstring p = dir + L"\\" + StemOf(g.exe) + exts[e];
        if (FileExists(p)) { kind = COVER_FOUND; return p; }
    }
    for (int n = 0; names[n]; ++n)
        for (int e = 0; exts[e]; ++e)
        {
            std::wstring p = dir + L"\\" + names[n] + exts[e];
            if (FileExists(p)) { kind = COVER_FOUND; return p; }
        }
    return std::wstring();
}

struct CoverEntry
{
    Bitmap32 img, tiny;
    int kind;
    unsigned long long used;   // g_coverClock when this entry was last requested
    bool pending;              // placeholder shown while the real image waits for decode budget
    CoverEntry() : kind(COVER_AUTO), used(0), pending(false) {}
};

// Keyed by a plain struct: building a wstring key (several allocations) for every
// card on every paint was a measurable cost on its own.
struct CoverKey
{
    unsigned uid;
    int w, h;
    bool operator<(const CoverKey& o) const
    {
        if (uid != o.uid) return uid < o.uid;
        if (w != o.w) return w < o.w;
        return h < o.h;
    }
};

static std::map<CoverKey, CoverEntry> g_covers;
// Decoding a cover file is synchronous. Opening a big library used to decode every visible
// cover inside a single WM_PAINT, freezing the window. Each paint now gets a small time
// budget (always at least one decode, so progress is guaranteed); covers over budget are
// drawn as the generated placeholder and finished on the following frames.
static LONGLONG g_qpcFreq = 0, g_paintStart = 0;
static int g_paintDecodes = 0;
static bool g_coverPending = false;
static LONGLONG QpcNow() { LARGE_INTEGER v; QueryPerformanceCounter(&v); return v.QuadPart; }
static void BeginCoverBudget()
{
    if (!g_qpcFreq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_qpcFreq = f.QuadPart ? f.QuadPart : 1; }
    g_paintStart = QpcNow();
    g_paintDecodes = 0;
}
static bool DecodeBudgetLeft()
{
    if (g_paintDecodes == 0 || !g_qpcFreq) return true;
    return (QpcNow() - g_paintStart) * 1000 / g_qpcFreq < 12;
}
static unsigned long long g_coverClock = 1;          // advanced once per WM_PAINT
static size_t g_coverBytes = 0;
static const size_t kCoverBudget = 96u * 1024u * 1024u;

static size_t CoverBytes(const CoverEntry& e) { return (e.img.px.size() + e.tiny.px.size()) * sizeof(DWORD); }
static void ClearCovers() { g_covers.clear(); g_coverBytes = 0; }

static const CoverEntry& GetCover(const Game& g, int w, int h)
{
    CoverKey key;
    key.uid = g.uid; key.w = w; key.h = h;
    std::map<CoverKey, CoverEntry>::iterator it = g_covers.find(key);
    CoverEntry* ep;
    if (it != g_covers.end())
    {
        ep = &it->second;
        ep->used = g_coverClock;
        if (!ep->pending) return *ep;
        if (!DecodeBudgetLeft()) { g_coverPending = true; return *ep; }
        // Budget available: replace the placeholder in place (references stay valid).
        g_coverBytes -= CoverBytes(*ep);
        *ep = CoverEntry();
        ep->used = g_coverClock;
    }
    else
    {
        // Build straight into the cache slot so the (large) bitmaps are never copied.
        ep = &g_covers[key];
        ep->used = g_coverClock;
    }
    CoverEntry& e = *ep;
    int kind = COVER_AUTO;
    std::wstring src = FindCoverSource(g, kind);
    e.kind = COVER_AUTO;
    if (!src.empty() && !DecodeBudgetLeft())
    {
        e.pending = true;
        g_coverPending = true;
        RenderAutoCover(e.img, w, h, g);
    }
    else if (!src.empty() && (++g_paintDecodes, LoadImageCover(src, w, h, e.img))) e.kind = kind;
    else RenderAutoCover(e.img, w, h, g);

    // tiny blurred copy for backdrops: box-average down to 10 x 15
    if (e.img.w > 0)
    {
        e.tiny.w = 10;
        e.tiny.h = 15;
        e.tiny.px.resize(150);
        for (int ty = 0; ty < 15; ++ty)
            for (int tx = 0; tx < 10; ++tx)
            {
                int xa = tx * e.img.w / 10, xb = std::max(xa + 1, (tx + 1) * e.img.w / 10);
                int ya = ty * e.img.h / 15, yb = std::max(ya + 1, (ty + 1) * e.img.h / 15);
                long long sr = 0, sg = 0, sb = 0, n = 0;
                for (int y = ya; y < yb; y += 2)
                    for (int x = xa; x < xb; x += 2)
                    {
                        DWORD p = e.img.px[(size_t)y * e.img.w + x];
                        sr += (p >> 16) & 255; sg += (p >> 8) & 255; sb += p & 255; ++n;
                    }
                if (!n) n = 1;
                e.tiny.px[ty * 10 + tx] = (DWORD)(((sr / n) << 16) | ((sg / n) << 8) | (sb / n));
            }
    }
    g_coverBytes += CoverBytes(e);

    // Keep memory bounded by evicting the least recently used covers. The old code
    // threw the *whole* cache away past 600 entries, which made every visible card
    // re-decode its image (synchronously, on the UI thread) on the next frame.
    // Anything requested during the current frame is never evicted, so references
    // handed out earlier in the same paint stay valid.
    while (g_coverBytes > kCoverBudget)
    {
        std::map<CoverKey, CoverEntry>::iterator oldest = g_covers.end();
        for (it = g_covers.begin(); it != g_covers.end(); ++it)
            if (it->second.used < g_coverClock &&
                (oldest == g_covers.end() || it->second.used < oldest->second.used))
                oldest = it;
        if (oldest == g_covers.end()) break;
        g_coverBytes -= CoverBytes(oldest->second);
        g_covers.erase(oldest);
    }
    return e;
}

static void PurgeCovers(unsigned uid)
{
    for (std::map<CoverKey, CoverEntry>::iterator it = g_covers.begin(); it != g_covers.end();)
    {
        if (it->first.uid == uid) { g_coverBytes -= CoverBytes(it->second); g_covers.erase(it++); }
        else ++it;
    }
}

// Icons are GDI objects (the process-wide limit is ~10,000). They used to be dropped
// from the map without DestroyIcon, so every debounced preview refresh in the edit
// dialog leaked up to two handles.
static void PurgeIcons(const Game& g)
{
    std::map<std::wstring, IconSet>::iterator it = g_icons.find(Lower(g.exe) + L"|" + g.name);
    if (it == g_icons.end()) return;
    if (it->second.row) DestroyIcon(it->second.row);
    if (it->second.huge && it->second.huge != it->second.row) DestroyIcon(it->second.huge);
    g_icons.erase(it);
}

// Copies an image into the launcher's covers folder; returns the relative path.
static std::wstring CopyCoverIntoLibrary(const std::wstring& src, const std::wstring& gameName)
{
    std::wstring dir = g_appDir + L"\\covers";
    CreateDirectoryW(dir.c_str(), NULL);
    std::wstring safe;
    for (wchar_t c : gameName)
    {
        if (iswalnum(c)) safe += c;
        else if (c == L' ' || c == L'-' || c == L'_') safe += L'_';
        if (safe.size() >= 40) break;
    }
    if (safe.empty()) safe = L"game";
    std::wstring rel = L"covers\\" + safe + L"_" + ToWStr(Now()) + ExtOf(src);
    if (!CopyFileW(src.c_str(), (g_appDir + L"\\" + rel).c_str(), FALSE)) return std::wstring();
    return rel;
}

static void DeleteOwnedCover(const std::wstring& rel)
{
    if (rel.compare(0, 7, L"covers\\") == 0) DeleteFileW((g_appDir + L"\\" + rel).c_str());
}
