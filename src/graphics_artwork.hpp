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
