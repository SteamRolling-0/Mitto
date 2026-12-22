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