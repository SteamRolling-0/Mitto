// Painting: title bar
// ===========================================================================

static void PaintTitleBar(Canvas& cv)
{
    FillRoundRect(cv, g_rcTitle, 0.0f, Mix(T.side, C_WHITE, g_set.theme == 0 ? 0.055 : 0.025),
                  255, T.side, 2);
    HLine(cv, g_rcTitle.left, g_rcTitle.right, g_rcTitle.bottom - 1,
          Mix(T.line, C_WHITE, g_set.theme == 0 ? 0.12 : 0.18));
    int logo = S(24);
    DrawLogo(cv, g_rail ? (g_rcSide.right - logo) / 2 : S(16), (S(TITLE_H) - logo) / 2, logo);
    if (!g_rail)
    {
        RECT t = { S(16) + logo + S(10), 0, g_rcSide.right, S(TITLE_H) };
        Text(cv, kAppTitle, t, g_fApp, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    // search field (can be hidden in settings; Ctrl+F still brings it up)
    bool focused = GetFocus() == g_hSearch;
    if (SearchShown())
    {
    if (focused)
    {
        RECT halo = g_rcSearch;
        InflateRect(&halo, S(3), S(3));
        FillRoundRect(cv, halo, Sf(12), Mix(A, T.side, 0.72));
    }
    FillRoundRect(cv, g_rcSearch, Sf(9), T.raised);
    if (focused) StrokeRoundRect(cv, g_rcSearch, Sf(9), 1.0f, A);
    GlyphSearch(cv, g_rcSearch.left + Sf(19), (g_rcSearch.top + g_rcSearch.bottom) * 0.5f, Sf(13), focused ? T.text : T.faint);
    if (!IsWindowVisible(g_hSearch) && GetWindowTextLengthW(g_hSearch) > 0)
    {
        RECT st = { g_rcSearch.left + S(36), g_rcSearch.top, g_rcSearch.right - S(62), g_rcSearch.bottom };
        Text(cv, GetText(g_hSearch), st, g_fBody, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    if (!focused && GetWindowTextLengthW(g_hSearch) == 0)
    {
        int kw = 0;
        KeyChip(cv, g_rcSearch.right - S(58), g_rcSearch.top + S(7), L"Ctrl+F", kw);
    }
    AddHot(g_rcSearch, H_SEARCHBOX, 0, false, &kNoVisual);
    }

    // caption buttons
    bool restore = IsZoomed(g_hMain) || g_fullscreen;
    RECT* rects[3] = { &g_rcMin, &g_rcMax, &g_rcClose };
    int codes[3] = { HTMINBUTTON, HTMAXBUTTON, HTCLOSE };
    for (int i = 0; i < 3; ++i)
    {
        bool hov = g_capHover == codes[i], prs = hov && g_capPressed == codes[i];
        if (hov)
            FillSolid(cv, *rects[i], i == 2 ? (prs ? RGB(0xC4, 0x2B, 0x1C) : RGB(0xE8, 0x11, 0x23))
                                            : Mix(T.side, C_WHITE, prs ? 0.14 : 0.08));
        COLORREF gc = hov ? (i == 2 ? C_WHITE : T.text) : T.muted;
        float cx = (rects[i]->left + rects[i]->right) * 0.5f, cy = (rects[i]->top + rects[i]->bottom) * 0.5f;
        float s = Sf(10);
        if (i == 0) Line(cv, cx - s / 2, cy, cx + s / 2, cy, Sf(1.1f), gc);
        else if (i == 2) GlyphClose(cv, cx, cy, s, gc, Sf(1.15f));
        else if (!restore)
        {
            RECT b = { (int)(cx - s / 2), (int)(cy - s / 2), (int)(cx + s / 2) + 1, (int)(cy + s / 2) + 1 };
            StrokeRoundRect(cv, b, Sf(1.5f), Sf(1.1f), gc);
        }
        else
        {
            float o = Sf(2.5f);
            RECT b = { (int)(cx - s / 2), (int)(cy - s / 2 + o), (int)(cx + s / 2 - o) + 1, (int)(cy + s / 2) + 1 };
            StrokeRoundRect(cv, b, Sf(1.5f), Sf(1.1f), gc);
            Line(cv, cx - s / 2 + o, cy - s / 2, cx + s / 2, cy - s / 2, Sf(1.1f), gc);
            Line(cv, cx + s / 2, cy - s / 2, cx + s / 2, cy + s / 2 - o, Sf(1.1f), gc);
        }
    }
}

// ===========================================================================
// Painting: sidebar
// ===========================================================================

static void NavIcon(Canvas& cv, int f, float cx, float cy, COLORREF c, COLORREF bg)
{
    float s = Sf(15);
    switch (f)
    {
    case F_ALL:      GlyphGrid(cv, cx, cy, s, c); break;
    case F_FAV:      GlyphStar(cv, cx, cy, s * 0.56f, c); break;
    case F_RECENT:   GlyphClock(cv, cx, cy, s, c); break;
    case F_UNPLAYED: GlyphSparkle(cv, cx, cy, s * 0.58f, c); break;
    case F_MISSING:  GlyphWarning(cv, cx, cy, s, c, bg); break;
    }
}

// Hot area that also covers the tooltip bubble to its right (so it repaints).
static RECT Tipped(const RECT& r)
{
    RECT v = { r.left, r.top - S(6), r.right + S(440), r.bottom + S(6) };
    return v;
}

static void SetTip(const RECT& anchor, const std::wstring& text)
{
    g_tipText = text;
    g_tipAnchor = anchor;
}

// Compact sidebar: icons only, with tooltips.
static void PaintRail(Canvas& cv)
{
    FillRoundRect(cv, g_rcSide, 0.0f, T.side, 255,
                  Mix(T.side, C_WHITE, g_set.theme == 0 ? 0.045 : 0.035), 2);
    int cx = (g_rcSide.left + g_rcSide.right) / 2;
    int y = g_rcSide.top + S(10);

    RECT add = { cx - S(22), y, cx + S(22), y + S(44) };
    bool hov = Hovered(H_ADD), prs = Pressed(H_ADD);
    AccentFill(cv, add, Sf(12), hov, prs);
    GlyphPlus(cv, (float)cx, (add.top + add.bottom) * 0.5f, Sf(14), A_INK);
    RECT vis = Tipped(add);
    AddHot(add, H_ADD, 0, true, &vis);
    if (hov) SetTip(add, L"Add game  (Ctrl+N)");
    y = add.bottom + S(16);
    HLine(cv, cx - S(16), cx + S(16), y, T.line);
    y += S(14);

    for (int f = 0; f < F_COUNT; ++f)
    {
        int count = f == F_ALL ? (int)g_games.size() : CountFilter(f);
        if (f == F_MISSING && count == 0) continue;
        RECT r = { cx - S(22), y, cx + S(22), y + S(44) };
        bool sel = g_set.filter == f, h = Hovered(H_NAV, f);
        COLORREF bg = sel ? Mix(A, T.side, 0.80) : h ? Mix(T.raised, T.side, 0.4) : T.side;
        if (sel || h) FillRoundRect(cv, r, Sf(12), bg);
        if (sel)
        {
            RECT bar = { g_rcSide.left, r.top + S(12), g_rcSide.left + S(3), r.bottom - S(12) };
            FillRoundRect(cv, bar, Sf(1.5f), A);
        }
        COLORREF ic = sel ? A : (f == F_MISSING ? C_RED : (h ? T.text : T.muted));
        NavIcon(cv, f, (float)cx, (r.top + r.bottom) * 0.5f, ic, bg);
        RECT v = Tipped(r);
        AddHot(r, H_NAV, f, true, &v);
        if (h) SetTip(r, std::wstring(kFilterNames[f]) + L"  |  " + ToWStr(count));
        y += S(50);
    }

    RECT set = { cx - S(22), g_rcSide.bottom - S(14) - S(44), cx + S(22), g_rcSide.bottom - S(14) };
    bool sh = Hovered(H_SETTINGS);
    COLORREF sbg = sh ? Mix(T.raised, T.side, 0.4) : T.side;
    if (sh) FillRoundRect(cv, set, Sf(12), sbg);
    GlyphGear(cv, (float)cx, (set.top + set.bottom) * 0.5f, Sf(17), sh ? T.text : T.muted, sbg);
    RECT sv = Tipped(set);
    AddHot(set, H_SETTINGS, 0, true, &sv);
    if (sh) SetTip(set, L"Settings  (Ctrl+,)");

    if (!g_running.empty())
    {
        const RunningGame& rg = g_running.back();
        const Game* g = GameByUid(rg.uid);
        if (g)
        {
            int tw = S(36), th = S(44);
            RECT t = { cx - tw / 2, set.top - S(16) - th, cx + tw / 2, set.top - S(16) };
            RECT ring = t;
            InflateRect(&ring, S(3), S(3));
            StrokeRoundRect(cv, ring, Sf(8), Sf(2), C_GREEN);
            DrawBitmap(cv, GetCover(*g, tw, th).img, t.left, t.top, Sf(5));
            RECT nv = Tipped(ring);
            AddHot(ring, H_NOWPLAYING, (int)rg.uid, true, &nv);
            if (Hovered(H_NOWPLAYING, (int)rg.uid))
                SetTip(ring, L"Now playing: " + g->name + L"  |  " + FormatDuration(Now() - rg.start));
        }
    }
}

static void PaintTip(Canvas& cv)
{
    if (g_tipText.empty() || g_overlay != OV_NONE) { g_tipShown.clear(); return; }
    if (g_tipText != g_tipShown) { g_tipShown = g_tipText; g_tipSince = GetTickCount(); }
    // Fade and slide in over ~150 ms after the tip first appears.
    float a = 1.0f;
    if (MotionOn())
    {
        a = std::min(1.0f, (float)(GetTickCount() - g_tipSince) / 150.0f);
        float inv = 1.0f - a;
        a = 1.0f - inv * inv * inv;
    }
    const int op = (int)(255.0f * a + 0.5f);
    if (op <= 0) return;
    // Stay inside the area Tipped() repaints, or long names leave pieces of the bubble behind.
    int w = std::min(TextWidth(cv.dc, g_fSmallSemi, g_tipText) + S(24), S(428)), h = S(30);
    int x = g_tipAnchor.right + S(12) - (int)std::floor(S(6) * (1.0f - a) + 0.5f), cy = (g_tipAnchor.top + g_tipAnchor.bottom) / 2;
    RECT r = { x, cy - h / 2, x + w, cy + h / 2 };
    DropShadow(cv, r, Sf(8), Sf(12), S(4), (int)(150.0f * a + 0.5f));
    const COLORREF bubble = Mix(T.raised, C_WHITE, 0.05);
    FillRoundRect(cv, r, Sf(8), bubble, op);
    StrokeRoundRect(cv, r, Sf(8), 1.0f, T.line, op);
    float arrow[6] = { (float)x + 1, cy - Sf(5), (float)x + 1, cy + Sf(5), (float)x - Sf(5), (float)cy };
    FillPolygon(cv, arrow, 3, bubble, op);
    RECT tr = { r.left + S(8), r.top, r.right - S(8), r.bottom };
    Text(cv, g_tipText, tr, g_fSmallSemi, a >= 1.0f ? T.text : Mix(bubble, T.text, a), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void PaintSidebar(Canvas& cv)
{
    if (g_rail) { PaintRail(cv); return; }
    FillSolid(cv, g_rcSide, T.side);
    int x0 = g_rcSide.left + S(14), x1 = g_rcSide.right - S(14);
    int y = g_rcSide.top + S(10);

    RECT add = { x0, y, x1, y + S(40) };
    bool hov = Hovered(H_ADD), prs = Pressed(H_ADD);
    AccentFill(cv, add, Sf(10), hov, prs);
    int tw = TextWidth(cv.dc, g_fButton, L"Add game");
    float gx = (add.left + add.right - tw) * 0.5f - Sf(12);
    GlyphPlus(cv, gx, (add.top + add.bottom) * 0.5f, Sf(11), A_INK);
    RECT at = { (int)(gx + Sf(12)), add.top, add.right, add.bottom };
    Text(cv, L"Add game", at, g_fButton, A_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    AddHot(add, H_ADD);
    y = add.bottom + S(22);

    RECT lbl = { x0 + S(8), y, x1, y + S(16) };
    Text(cv, L"LIBRARY", lbl, g_fTiny, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += S(24);

    for (int f = 0; f < F_COUNT; ++f)
    {
        int count = f == F_ALL ? (int)g_games.size() : CountFilter(f);
        if (f == F_MISSING && count == 0) continue;
        RECT r = { x0, y, x1, y + S(38) };
        bool sel = g_set.filter == f, h = Hovered(H_NAV, f);
        if (sel) FillRoundRect(cv, r, Sf(9), Mix(A, T.side, 0.80));
        else if (h) FillRoundRect(cv, r, Sf(9), Mix(T.raised, T.side, 0.4));
        if (sel)
        {
            RECT bar = { r.left, r.top + S(10), r.left + S(3), r.bottom - S(10) };
            FillRoundRect(cv, bar, Sf(1.5f), A);
        }
        COLORREF ic = sel ? A : (f == F_MISSING ? C_RED : (h ? T.text : T.muted));
        NavIcon(cv, f, r.left + Sf(22), (r.top + r.bottom) * 0.5f, ic, sel ? Mix(A, T.side, 0.80) : T.side);
        RECT tr = { r.left + S(42), r.top, r.right - S(40), r.bottom };
        Text(cv, kFilterNames[f], tr, sel ? g_fBodySemi : g_fBody, sel || h ? T.text : T.muted,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT cr = { r.right - S(44), r.top, r.right - S(12), r.bottom };
        Text(cv, ToWStr(count), cr, g_fSmall, sel ? T.text : T.faint, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        AddHot(r, H_NAV, f);
        y += S(40);
    }

    // bottom: now playing card + settings
    int by = g_rcSide.bottom - S(14);
    RECT set = { x0, by - S(38), x1, by };
    bool sh = Hovered(H_SETTINGS);
    if (sh) FillRoundRect(cv, set, Sf(9), Mix(T.raised, T.side, 0.4));
    GlyphGear(cv, set.left + Sf(22), (set.top + set.bottom) * 0.5f, Sf(15), sh ? T.text : T.muted,
              sh ? Mix(T.raised, T.side, 0.4) : T.side);
    RECT st = { set.left + S(42), set.top, set.right, set.bottom };
    Text(cv, L"Settings", st, g_fBody, sh ? T.text : T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    int kw = 0;
    KeyChip(cv, set.right - S(56), set.top + S(9), L"Ctrl+,", kw);
    AddHot(set, H_SETTINGS);
    HLine(cv, x0, x1, set.top - S(10), T.line);

    if (!g_running.empty())
    {
        const RunningGame& rg = g_running.back();
        const Game* g = GameByUid(rg.uid);
        if (g)
        {
            RECT card = { x0, set.top - S(22) - S(70), x1, set.top - S(22) };
            bool ch = Hovered(H_NOWPLAYING, (int)rg.uid);
            FillRoundRect(cv, card, Sf(12), ch ? Mix(T.card, C_WHITE, 0.04) : T.card);
            StrokeRoundRect(cv, card, Sf(12), 1.0f, Mix(C_GREEN, T.card, 0.6));
            const CoverEntry& ce = GetCover(*g, S(34), S(42));
            DrawBitmap(cv, ce.img, card.left + S(10), card.top + S(10), Sf(5));
            int tx = card.left + S(54);
            FillCircle(cv, tx + Sf(4), card.top + Sf(20), Sf(3.5f), C_GREEN);
            RECT l1 = { tx + S(12), card.top + S(11), card.right - S(8), card.top + S(29) };
            Text(cv, L"NOW PLAYING", l1, g_fTiny, C_GREEN, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            RECT l2 = { tx, card.top + S(29), card.right - S(10), card.top + S(47) };
            Text(cv, g->name, l2, g_fBodySemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT l3 = { tx, card.top + S(46), card.right - S(10), card.top + S(62) };
            Text(cv, L"for " + FormatDuration(Now() - rg.start), l3, g_fSmall, T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            AddHot(card, H_NOWPLAYING, (int)rg.uid);
        }
    }
}

// ===========================================================================