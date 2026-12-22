// ===========================================================================
// Painting: widgets
// ===========================================================================

enum BtnStyle { BS_ACCENT, BS_SOFT, BS_GHOST, BS_DANGER };

static void Button(Canvas& cv, const RECT& r, const std::wstring& label, int style, int hotId, int data = 0,
                   HFONT font = NULL, float radius = -1, bool enabled = true, const RECT* clip = NULL)
{
    if (!font) font = g_fButton;
    bool hov = enabled && Hovered(hotId, data), prs = enabled && Pressed(hotId, data);
    float rad = radius < 0 ? Sf(10) : radius;
    COLORREF fill = T.raised, text = T.text;
    switch (style)
    {
    case BS_ACCENT:
        fill = !enabled ? T.raised : A;
        text = enabled ? A_INK : T.faint;
        break;
    case BS_SOFT:
        fill = prs ? Mix(T.raised, C_BLACK, 0.15) : hov ? Mix(T.raised, C_WHITE, 0.07) : T.raised;
        text = enabled ? T.text : T.faint;
        break;
    case BS_GHOST:
        fill = prs ? T.raised : hov ? Mix(T.raised, T.side, 0.3) : 0xFFFFFFFF;
        text = hov ? T.text : T.muted;
        break;
    case BS_DANGER:
        fill = prs ? Mix(C_RED, C_BLACK, 0.2) : hov ? Mix(C_RED, C_WHITE, 0.1) : C_RED;
        text = C_WHITE;
        break;
    }
    if (style == BS_ACCENT && enabled)
        AccentFill(cv, r, rad, hov, prs);
    else if (fill != 0xFFFFFFFF)
    {
        // Give every filled button a quiet vertical lift, while keeping the
        // accent action richer and more prominent than secondary controls.
        double highlight = prs ? 0.004 : (hov ? 0.016 : 0.006);
        double shade = prs ? 0.12 : (hov ? 0.075 : 0.09);
        COLORREF top = Mix(fill, C_WHITE, highlight);
        COLORREF bottom = Mix(fill, C_BLACK, shade);
        RECT visual = r;
        bool animatingThis = hotId == g_buttonAnimId && data == g_buttonAnimData;
        float lift = animatingThis ? g_buttonHoverProgress * Sf(1.0f) : 0.0f;
        if (prs) lift = -Sf(1.0f);
        if (lift != 0.0f) {
            InflateRect(&visual, (int)(lift * 0.45f), (int)(lift * 0.45f));
            OffsetRect(&visual, 0, (int)(-lift * 0.35f));
        }
        FillRoundRect(cv, visual, rad, top, 255, bottom, 2);
    }
    Text(cv, label, r, font, text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (hotId != H_NONE && enabled)
    {
        if (clip) AddHotClipped(r, *clip, hotId, data);
        else AddHot(r, hotId, data);
    }
}

static bool BehaviourToggleValue(int index)
{
    switch (index)
    {
    case 0: return g_set.showTitles;
    case 1: return g_set.minimizeOnPlay;
    case 2: return g_set.confirmRemove;
    case 3: return g_set.showSearch;
    }
    return false;
}

static void SetBehaviourToggleValue(int index, bool value)
{
    switch (index)
    {
    case 0: g_set.showTitles = value; break;
    case 1: g_set.minimizeOnPlay = value; break;
    case 2: g_set.confirmRemove = value; break;
    case 3: g_set.showSearch = value; break;
    }
}

static void Toggle(Canvas& cv, const RECT& r, bool on, bool hover, int animKey = -1)
{
    // One animated value drives the entire switch: track colour and knob position
    // can never disagree while a setting is transitioning.
    float t = on ? 1.0f : 0.0f;
    if (animKey >= 0 && animKey < 4)
    {
        if (g_togglePosition[animKey] < 0.0f)
            g_togglePosition[animKey] = t;
        t = (float)std::max(0.0, std::min(1.0, (double)g_togglePosition[animKey]));
    }

    float rad = (r.bottom - r.top) * 0.5f;
    COLORREF track = Mix(T.raised, A, t);
    if (hover) track = Mix(track, C_WHITE, 0.045);
    FillRoundRect(cv, r, rad, track);

    float d = (r.bottom - r.top) - Sf(6);
    float left = r.left + Sf(3) + d / 2, right = r.right - Sf(3) - d / 2;
    COLORREF knob = Mix(T.muted, A_INK, t);
    FillCircle(cv, left + (right - left) * t, (r.top + r.bottom) * 0.5f, d / 2, knob);
}

static void Scrollbar(Canvas& cv, const RECT& track, const Scroller& s, int hotId, int which)
{
    if (s.content <= s.view || s.view <= 0) return;
    int th = track.bottom - track.top;
    int thumbH = std::max(S(40), (int)((long long)th * s.view / s.content));
    float maxS = (float)(s.content - s.view);
    int thumbY = track.top + (int)((th - thumbH) * (s.pos / maxS));
    RECT thumb = { track.left, thumbY, track.right, thumbY + thumbH };
    bool hot = Hovered(hotId) || g_drag == which + 1;
    FillRoundRect(cv, thumb, (track.right - track.left) * 0.5f, Mix(T.text, T.base, hot ? 0.55 : 0.78));
    RECT hit = thumb;
    InflateRect(&hit, S(4), 0);
    AddHot(hit, hotId, 0, false);
    g_dragScale[which] = (th - thumbH) > 0 ? maxS / (th - thumbH) : 1.0f;
}

static void KeyChip(Canvas& cv, int x, int y, const std::wstring& key, int& outW)
{
    int w = TextWidth(cv.dc, g_fTiny, key) + S(14);
    RECT r = { x, y, x + w, y + S(20) };
    FillRoundRect(cv, r, Sf(5), T.raised);
    Text(cv, key, r, g_fTiny, T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    outW = w;
}

static bool SearchShown()
{
    return g_set.showSearch || GetFocus() == g_hSearch || GetWindowTextLengthW(g_hSearch) > 0;
}

static void UpdateSearchVisibility()
{
    ShowWindow(g_hSearch, SearchShown() && g_overlay == OV_NONE ? SW_SHOW : SW_HIDE);
    if (g_hMain) InvalidateRect(g_hMain, &g_rcTitle, FALSE);
}

// ===========================================================================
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
    AddHot(g_rcSearch, H_SEARCHBOX, 0, false);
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
    RECT v = { r.left, r.top - S(6), r.right + S(300), r.bottom + S(6) };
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
    if (g_tipText.empty() || g_overlay != OV_NONE) return;
    int w = TextWidth(cv.dc, g_fSmallSemi, g_tipText) + S(24), h = S(30);
    int x = g_tipAnchor.right + S(12), cy = (g_tipAnchor.top + g_tipAnchor.bottom) / 2;
    RECT r = { x, cy - h / 2, x + w, cy + h / 2 };
    DropShadow(cv, r, Sf(8), Sf(12), S(4), 150);
    FillRoundRect(cv, r, Sf(8), Mix(T.raised, C_WHITE, 0.05));
    StrokeRoundRect(cv, r, Sf(8), 1.0f, T.line);
    float arrow[6] = { (float)x + 1, cy - Sf(5), (float)x + 1, cy + Sf(5), (float)x - Sf(5), (float)cy };
    FillPolygon(cv, arrow, 3, Mix(T.raised, C_WHITE, 0.05));
    Text(cv, g_tipText, r, g_fSmallSemi, T.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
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
            bool ch = Hovered(H_NOWPLAYING);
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
// Painting: library grid
// ===========================================================================

static void PaintCard(Canvas& cv, const GridGeom& G, const RECT& cover, const Game& g, const RECT& clip)
{
    bool sel = g.uid == g_selUid;
    int uid = (int)g.uid;
    bool hov = g_hoverData == uid && (g_hoverId == H_CARD || g_hoverId == H_CARD_PLAY || g_hoverId == H_CARD_FAV);
    bool ok = CanLaunch(g);
    bool running = IsRunning(g.uid);
    float rad = Sf(12);

    RECT c = cover;
    if (hov) OffsetRect(&c, 0, -S(3));
    DropShadow(cv, c, rad, Sf(hov ? 16 : 10), S(hov ? 9 : 5), hov ? 132 : 76);
    if (sel)
    {
        RECT ring = c;
        InflateRect(&ring, S(4), S(4));
        StrokeRoundRect(cv, ring, rad + S(4), Sf(1.7f), A);
    }
    const CoverEntry& ce = GetCover(g, G.cw, G.ch);
    DrawBitmap(cv, ce.img, c.left, c.top, rad, ok ? 0 : 70, ok ? 0.0f : 0.85f);

    // badges
    int bx = c.left + S(8);
    if (running || !ok)
    {
        std::wstring b = running ? L"PLAYING" : L"MISSING";
        int w = TextWidth(cv.dc, g_fTiny, b) + S(16);
        RECT br = { bx, c.top + S(8), bx + w, c.top + S(28) };
        FillRoundRect(cv, br, Sf(10), running ? C_GREEN : C_RED);
        Text(cv, b, br, g_fTiny, running ? RGB(0x05, 0x2E, 0x16) : C_WHITE, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    RECT favR = { c.right - S(36), c.top + S(8), c.right - S(8), c.top + S(36) };
    if (hov)
    {
        RECT fade = c;
        fade.top = c.top + (c.bottom - c.top) / 2;
        FadeRoundRect(cv, fade, rad, C_BLACK, 0, 190);
        FadeRoundRect(cv, c, rad, C_WHITE, 10, 10);
        if (ok)
        {
            int d = S(42);
            RECT pb = { c.left + S(10), c.bottom - S(10) - d, c.left + S(10) + d, c.bottom - S(10) };
            bool ph = Hovered(H_CARD_PLAY, uid);
            FillCircle(cv, (pb.left + pb.right) * 0.5f, (pb.top + pb.bottom) * 0.5f, d * 0.5f,
                       ph ? Mix(A, C_WHITE, 0.15) : A);
            GlyphPlay(cv, pb.left + d * 0.40f, (pb.top + pb.bottom) * 0.5f, d * 0.36f, A_INK);
            AddHotClipped(pb, clip, H_CARD_PLAY, uid, true, &cover);
        }
        bool fh = Hovered(H_CARD_FAV, uid);
        FillCircle(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f, S(14), C_BLACK, fh ? 200 : 140);
        GlyphStar(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f + Sf(0.5f), Sf(8),
                  g.favorite ? C_GOLD : (fh ? C_WHITE : Mix(C_WHITE, C_BLACK, 0.3)));
        AddHotClipped(favR, clip, H_CARD_FAV, uid, true, &cover);
    }
    else if (g.favorite)
    {
        FillCircle(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f, S(13), C_BLACK, 130);
        GlyphStar(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f + Sf(0.5f), Sf(7.5f), C_GOLD);
    }

    if (G.titleH > 0)
    {
        RECT nr = { cover.left, cover.bottom + S(10), cover.right, cover.bottom + S(30) };
        Text(cv, g.name, nr, g_fBodySemi, sel || hov ? T.text : Mix(T.text, T.base, 0.1),
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        std::wstring sub = running ? L"Playing now" : !ok ? L"Executable missing"
                         : g.lastPlayed > 0 ? FormatRelative(g.lastPlayed) : (!g.genre.empty() ? g.genre : L"Not played yet");
        RECT sr = { cover.left, cover.bottom + S(29), cover.right, cover.bottom + S(46) };
        Text(cv, sub, sr, g_fSmall, running ? C_GREEN : (!ok ? C_RED : T.faint),
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

static void PaintGrid(Canvas& cv)
{
    FillRoundRect(cv, g_rcGrid, 0.0f, T.base);
    GridGeom G = ComputeGrid();
    g_gridCols = G.cols;

    // header: title + count, size switch and sort
    bool searching = GetWindowTextLengthW(g_hSearch) > 0;
    std::wstring title = searching ? L"Search results" : kFilterNames[g_set.filter];
    int hy = g_rcGrid.top + (g_shortH ? S(14) : S(20));
    bool narrow = (g_rcGrid.right - g_rcGrid.left) < S(560);

    int right = g_rcGrid.right - S(24);

    // details panel toggle
    RECT pt = { right - S(34), hy + S(3), right, hy + S(33) };
    bool pon = PanelVisible(), ph = Hovered(H_PANEL_TOGGLE);
    FillRoundRect(cv, pt, Sf(9), pon ? Mix(A, T.base, 0.78) : (ph ? Mix(T.raised, C_WHITE, 0.06) : T.raised));
    {
        COLORREF ic = pon ? A : (ph ? T.text : T.muted);
        float cx = (pt.left + pt.right) * 0.5f, cy = (pt.top + pt.bottom) * 0.5f;
        RECT frame = { (int)(cx - Sf(8)), (int)(cy - Sf(6.5f)), (int)(cx + Sf(8)) + 1, (int)(cy + Sf(6.5f)) + 1 };
        StrokeRoundRect(cv, frame, Sf(2.5f), Sf(1.5f), ic);
        RECT side = { (int)(cx + Sf(2)), frame.top, frame.right, frame.bottom };
        if (pon) FillRoundRect(cv, side, Sf(2.5f), ic);
        else VLine(cv, (int)(cx + Sf(2)), frame.top + 1, frame.bottom - 1, ic);
    }
    AddHot(pt, H_PANEL_TOGGLE);
    right = pt.left - S(8);

    RECT seg = { right - S(102), hy + S(3), right, hy + S(33) };
    FillRoundRect(cv, seg, Sf(9), T.raised);
    for (int i = 0; i < 3; ++i)
    {
        RECT b = { seg.left + S(3) + i * S(32), seg.top + S(3), seg.left + S(3) + i * S(32) + S(32), seg.bottom - S(3) };
        bool on = g_set.coverSize == i, h = Hovered(H_SIZE, i);
        if (on) FillRoundRect(cv, b, Sf(7), T.card);
        else if (h) FillRoundRect(cv, b, Sf(7), Mix(T.raised, T.card, 0.5));
        COLORREF ic = on ? T.text : (h ? T.text : T.faint);
        float cx = (b.left + b.right) * 0.5f, cy = (b.top + b.bottom) * 0.5f;
        int n = 3 - i;   // 3x3, 2x2, 1x1 squares
        float s = Sf(13), g = Sf(1.6f), q = (s - g * (n - 1)) / n;
        for (int yy = 0; yy < n; ++yy)
            for (int xx = 0; xx < n; ++xx)
            {
                float qx = cx - s / 2 + xx * (q + g), qy = cy - s / 2 + yy * (q + g);
                RECT sq = { (int)std::floor(qx + 0.5f), (int)std::floor(qy + 0.5f), (int)std::floor(qx + q + 0.5f), (int)std::floor(qy + q + 0.5f) };
                FillRoundRect(cv, sq, Sf(n == 1 ? 2.5f : 1.2f), ic);
            }
        AddHot(b, H_SIZE, i);
    }
    std::wstring sortLabel = std::wstring(narrow ? L"" : L"Sort: ") +
                             (g_set.filter == F_RECENT ? kSortNames[SORT_RECENT] : kSortNames[g_set.sortMode]);
    int sw = TextWidth(cv.dc, g_fSmallSemi, sortLabel) + S(44);
    RECT sb = { seg.left - S(10) - sw, seg.top, seg.left - S(10), seg.bottom };
    bool sh = Hovered(H_SORT);
    FillRoundRect(cv, sb, Sf(9), sh ? Mix(T.raised, C_WHITE, 0.06) : T.raised);
    RECT sl = { sb.left + S(14), sb.top, sb.right - S(26), sb.bottom };
    Text(cv, sortLabel, sl, g_fSmallSemi, sh ? T.text : T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    GlyphChevron(cv, sb.right - Sf(16), (sb.top + sb.bottom) * 0.5f + Sf(1), Sf(8), sh ? T.text : T.muted);
    AddHot(sb, H_SORT);

    // title + count take whatever room is left
    RECT tr = { g_rcGrid.left + (g_rail ? S(20) : S(28)), hy, sb.left - S(12), hy + S(36) };
    HFONT tf = narrow ? g_fH1 : g_fTitle;
    std::wstring count = ToWStr((long long)g_view.size());
    int countW = TextWidth(cv.dc, g_fH2, count) + S(10);
    RECT tt = tr;
    tt.right = std::max((int)tt.left, (int)tr.right - countW);
    Text(cv, title, tt, tf, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    int titleW = std::min(TextWidth(cv.dc, tf, title), (int)(tt.right - tt.left));
    RECT cr = { tr.left + titleW + S(10), tr.top + S(3), tr.right, tr.bottom };
    Text(cv, count, cr, g_fH2, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // grid viewport
    RECT clip = { g_rcGrid.left, G.view.top, g_rcGrid.right, g_rcGrid.bottom };
    g_gridScroll.content = G.contentH;
    g_gridScroll.view = clip.bottom - clip.top;
    float maxS = (float)std::max(0, g_gridScroll.content - g_gridScroll.view);
    if (g_gridScroll.target > maxS) g_gridScroll.target = maxS;
    if (g_gridScroll.pos > maxS) g_gridScroll.pos = maxS;
    AddHot(clip, H_GRID_BG, 0, false);

    if (g_view.empty())
    {
        int cx = (g_rcGrid.left + g_rcGrid.right) / 2, cy = (clip.top + clip.bottom) / 2 - S(30);
        if (g_games.empty())
        {
            int w = std::min(S(440), (int)(g_rcGrid.right - g_rcGrid.left) - S(56));
            RECT zone = { cx - w / 2, cy - S(150), cx + w / 2, cy + S(150) };
            FillRoundRect(cv, zone, Sf(18), Mix(T.card, T.base, 0.4));
            StrokeRoundRect(cv, zone, Sf(18), Sf(1.5f), T.line, 255, S(8));
            DrawLogo(cv, cx - S(30), zone.top + S(40), S(60));
            RECT t1 = { zone.left, zone.top + S(122), zone.right, zone.top + S(154) };
            Text(cv, L"Build your library", t1, g_fH1, T.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            RECT t2 = { zone.left + S(30), zone.top + S(156), zone.right - S(30), zone.top + S(198) };
            Text(cv, L"Add a game by dropping its executable here or browsing for it. Cover artwork is generated automatically.",
                 t2, g_fBody, T.muted, DT_CENTER | DT_WORDBREAK);
            RECT b = { cx - S(96), zone.top + S(214), cx + S(96), zone.top + S(256) };
            Button(cv, b, L"Browse for a game", BS_ACCENT, H_EMPTY_ADD);
        }
        else
        {
            FillCircle(cv, (float)cx, (float)cy - Sf(40), Sf(34), T.card);
            GlyphSearch(cv, (float)cx, (float)cy - Sf(40), Sf(26), T.faint);
            RECT t1 = { g_rcGrid.left + S(20), cy + S(8), g_rcGrid.right - S(20), cy + S(38) };
            Text(cv, searching ? L"No games match your search" : L"Nothing here yet", t1, g_fH1, T.text,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT t2 = { g_rcGrid.left + S(20), cy + S(40), g_rcGrid.right - S(20), cy + S(62) };
            Text(cv, searching ? L"Try another title, genre or developer." : L"Your games will appear here once they have been added to your library.",
                 t2, g_fBody, T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (searching)
            {
                RECT b = { cx - S(70), cy + S(78), cx + S(70), cy + S(114) };
                Button(cv, b, L"Clear search", BS_SOFT, H_CLEAR_SEARCH);
            }
        }
        return;
    }

    cv.PushClip(clip);
    for (int i = 0; i < (int)g_view.size(); ++i)
    {
        RECT cover = CardCoverRect(G, i, g_gridScroll.pos);
        RECT cell = { cover.left - S(8), cover.top - S(8), cover.right + S(8), cover.bottom + G.titleH + S(4) };
        if (cell.bottom < clip.top || cell.top > clip.bottom) continue;
        const Game& g = g_games[g_view[i]];
        RECT hit = { cover.left, cover.top, cover.right, cover.bottom + G.titleH };
        AddHotClipped(hit, clip, H_CARD, (int)g.uid, true, &cell);

        // A hover change only dirties one card, but the whole scene is walked on every
        // paint. Cards that cannot touch the dirty rectangle are skipped entirely: no
        // cover lookup, no shadow, no text measuring. (Their hot region is registered
        // above.) The hovered card is always painted because painting it is what
        // registers its play/favourite button regions.
        bool hovered = g_hoverData == (int)g.uid &&
                       (g_hoverId == H_CARD || g_hoverId == H_CARD_PLAY || g_hoverId == H_CARD_FAV);
        if (!hovered)
        {
            RECT reach = cell;
            InflateRect(&reach, S(40), S(40));   // shadow blur + offset extend past the cell
            RECT touch;
            if (!IntersectRect(&touch, &reach, &cv.clip)) continue;
        }
        PaintCard(cv, G, cover, g, clip);
    }
    cv.PopClip();

    RECT track = { g_rcGrid.right - S(10), clip.top + S(6), g_rcGrid.right - S(4), clip.bottom - S(6) };
    Scrollbar(cv, track, g_gridScroll, H_GRID_THUMB, 0);
}

// ===========================================================================
// Painting: right panel (selected game, or library overview)
// ===========================================================================

static void StatTile(Canvas& cv, const RECT& r, const wchar_t* label, const std::wstring& value, COLORREF valueColor)
{
    FillRoundRect(cv, r, Sf(12), T.card);
    RECT lr = { r.left + S(14), r.top + S(12), r.right - S(8), r.top + S(28) };
    Text(cv, label, lr, g_fTiny, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT vr = { r.left + S(14), r.top + S(30), r.right - S(8), r.bottom - S(10) };
    Text(cv, value, vr, g_fStat, valueColor, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void ActionTile(Canvas& cv, const RECT& r, int hotId, const wchar_t* label, int glyph, bool active, const RECT& clip,
                       bool showLabel)
{
    bool h = Hovered(hotId), p = Pressed(hotId);
    FillRoundRect(cv, r, Sf(12), p ? Mix(T.card, C_BLACK, 0.2) : h ? T.raised : T.card);
    float cx = (r.left + r.right) * 0.5f, cy = showLabel ? r.top + Sf(23) : (r.top + r.bottom) * 0.5f;
    COLORREF c = h ? T.text : T.muted;
    COLORREF bg = h ? T.raised : T.card;
    switch (glyph)
    {
    case 0: GlyphStar(cv, cx, cy, Sf(9), active ? C_GOLD : c); break;
    case 1: GlyphPencil(cv, cx, cy, Sf(17), c); break;
    case 2: GlyphFolder(cv, cx, cy, Sf(17), c); break;
    case 3: GlyphImage(cv, cx, cy, Sf(17), c); break;
    case 4: GlyphDots(cv, cx, cy, c); break;
    }
    (void)bg;
    if (showLabel)
    {
        RECT lr = { r.left, r.bottom - S(26), r.right, r.bottom - S(8) };
        Text(cv, label, lr, g_fTiny, h ? T.text : T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    AddHotClipped(r, clip, hotId);
}

static void SectionLabel(Canvas& cv, int x, int y, int x1, const wchar_t* text)
{
    RECT r = { x, y, x1, y + S(16) };
    Text(cv, text, r, g_fTiny, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

static int PaintGamePanel(Canvas& cv, const Game& g, int top, const RECT& clip)
{
    int x0 = g_rcPanel.left + S(24), x1 = g_rcPanel.right - S(24), y = top;
    bool ok = CanLaunch(g), running = IsRunning(g.uid);
    bool slim = (g_rcPanel.right - g_rcPanel.left) < S(330);
    int cw = slim ? S(168) : S(200), ch = slim ? S(207) : S(247);
    const CoverEntry& ce = GetCover(g, cw, ch);

    RECT back = { g_rcPanel.left, top - S(24), g_rcPanel.right, top + S(380) };
    DrawBackdrop(cv, ce.tiny, back, T.side);

    RECT cover = { (g_rcPanel.left + g_rcPanel.right - cw) / 2, y + S(8), 0, 0 };
    cover.right = cover.left + cw;
    cover.bottom = cover.top + ch;
    DropShadow(cv, cover, Sf(12), Sf(26), S(12), 170);
    DrawBitmap(cv, ce.img, cover.left, cover.top, Sf(12), ok ? 0 : 60, ok ? 0.0f : 0.8f);
    if (Hovered(H_P_COVER))
    {
        FadeRoundRect(cv, cover, Sf(12), C_BLACK, 120, 170);
        GlyphImage(cv, (cover.left + cover.right) * 0.5f, (cover.top + cover.bottom) * 0.5f - Sf(12), Sf(26), C_WHITE);
        RECT lr = { cover.left, (cover.top + cover.bottom) / 2 + S(10), cover.right, (cover.top + cover.bottom) / 2 + S(32) };
        Text(cv, L"Change cover", lr, g_fSmallSemi, C_WHITE, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    AddHotClipped(cover, clip, H_P_COVER);
    y = cover.bottom + S(20);

    int nh = std::min(S(64), TextHeight(cv.dc, g_fH1, g.name, x1 - x0, DT_CENTER | DT_WORDBREAK));
    RECT nr = { x0, y, x1, y + nh };
    Text(cv, g.name, nr, g_fH1, T.text, DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    y += nh + S(4);
    std::wstring meta = g.developer;
    if (!g.genre.empty()) meta += (meta.empty() ? L"" : L"  |  ") + g.genre;
    if (meta.empty()) meta = IsUri(g.exe) ? L"Link" : FileNameOf(g.exe);
    RECT mr = { x0, y, x1, y + S(20) };
    Text(cv, meta, mr, g_fSmall, T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += S(34);

    // play button
    RECT play = { x0, y, x1, y + S(50) };
    if (running)
    {
        FillRoundRect(cv, play, Sf(12), Mix(C_GREEN, T.side, 0.78));
        StrokeRoundRect(cv, play, Sf(12), 1.0f, Mix(C_GREEN, T.side, 0.4));
        FillCircle(cv, play.left + Sf(26), (play.top + play.bottom) * 0.5f, Sf(5), C_GREEN);
        std::wstring t = L"Playing  |  " + FormatDuration(Now() - RunningSince(g.uid));
        Text(cv, t, play, g_fButton, C_GREEN, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    else
    {
        bool h = ok && Hovered(H_P_PLAY), p = ok && Pressed(H_P_PLAY);
        FillRoundRect(cv, play, Sf(12), !ok ? T.raised : p ? Mix(A, C_BLACK, 0.2) : h ? Mix(A, C_WHITE, 0.12) : A);
        std::wstring t = ok ? L"Play" : L"Executable missing";
        int tw = TextWidth(cv.dc, g_fButton, t);
        float gx = (play.left + play.right - tw) * 0.5f - (ok ? Sf(12) : 0);
        if (ok) GlyphPlay(cv, gx - Sf(2), (play.top + play.bottom) * 0.5f, Sf(13), A_INK);
        RECT pt = { (int)(gx + (ok ? Sf(14) : 0)), play.top, play.right, play.bottom };
        Text(cv, t, pt, g_fButton, ok ? A_INK : T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (ok) AddHotClipped(play, clip, H_P_PLAY);
    }
    y = play.bottom + S(12);

    // action tiles
    int gap = S(8), tw = ((x1 - x0) - 4 * gap) / 5;
    const wchar_t* labels[5] = { g.favorite ? L"Starred" : L"Favorite", L"Edit", L"Folder", L"Cover", L"More" };
    int hotIds[5] = { H_P_FAV, H_P_EDIT, H_P_FOLDER, H_P_SETCOVER, H_P_MORE };
    bool showLabels = tw >= S(54);
    int tileH = showLabels ? S(64) : S(46);
    for (int i = 0; i < 5; ++i)
    {
        RECT r = { x0 + i * (tw + gap), y, x0 + i * (tw + gap) + tw, y + tileH };
        ActionTile(cv, r, hotIds[i], labels[i], i, i == 0 && g.favorite, clip, showLabels);
    }
    y += tileH + S(24);

    // stats
    SectionLabel(cv, x0, y, x1, L"STATS");
    y += S(22);
    int sw = ((x1 - x0) - S(10)) / 2;
    RECT s1 = { x0, y, x0 + sw, y + S(66) }, s2 = { x1 - sw, y, x1, y + S(66) };
    StatTile(cv, s1, L"PLAY TIME", FormatDuration(g.playSeconds), T.text);
    StatTile(cv, s2, L"SESSIONS", ToWStr(g.playCount), T.text);
    y += S(76);
    RECT s3 = { x0, y, x0 + sw, y + S(66) }, s4 = { x1 - sw, y, x1, y + S(66) };
    StatTile(cv, s3, L"LAST PLAYED", FormatRelative(g.lastPlayed), T.text);
    StatTile(cv, s4, L"ADDED", g.added > 0 ? FormatDate(g.added) : L"Unknown", T.text);
    y += S(66) + S(24);

    // launch settings
    SectionLabel(cv, x0, y, x1, L"LAUNCH SETTINGS");
    y += S(22);
    struct Row { const wchar_t* label; std::wstring value; bool warn; };
    Row rows[3] = {
        { L"Executable", g.exe, !ok },
        { L"Arguments", g.args.empty() ? std::wstring(L"None") : g.args, false },
        { L"Start in", g.workDir.empty() ? DirOf(g.exe) + L"  (exe folder)" : g.workDir, false },
    };
    RECT box = { x0, y, x1, y + 3 * S(50) + S(8) };
    FillRoundRect(cv, box, Sf(12), T.card);
    for (int i = 0; i < 3; ++i)
    {
        int ry = box.top + S(8) + i * S(50);
        if (i) HLine(cv, box.left + S(14), box.right - S(14), ry, T.line);
        RECT lr = { box.left + S(14), ry + S(7), box.right - S(14), ry + S(23) };
        Text(cv, rows[i].label, lr, g_fTiny, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT vr = { box.left + S(14), ry + S(24), box.right - S(14), ry + S(44) };
        Text(cv, rows[i].value, vr, g_fSmall, rows[i].warn ? C_RED : T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
    }
    y = box.bottom + S(24);

    // notes
    SectionLabel(cv, x0, y, x1, L"NOTES");
    y += S(22);
    std::wstring notes = g.notes.empty() ? L"No notes have been added. Edit this game to include helpful details, controls or mod information."
                                         : NormalizeNewlines(g.notes, true);
    int th = TextHeight(cv.dc, g_fSmall, notes, x1 - x0 - S(28), DT_WORDBREAK | DT_EDITCONTROL);
    RECT nb = { x0, y, x1, y + th + S(28) };
    FillRoundRect(cv, nb, Sf(12), T.card);
    RECT nt = { nb.left + S(14), nb.top + S(14), nb.right - S(14), nb.bottom - S(14) };
    Text(cv, notes, nt, g_fSmall, g.notes.empty() ? T.faint : T.text, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_EDITCONTROL);
    y = nb.bottom + S(28);
    return y - top;
}

static int PaintOverviewPanel(Canvas& cv, int top, const RECT& clip)
{
    int x0 = g_rcPanel.left + S(24), x1 = g_rcPanel.right - S(24), y = top + S(8);
    RECT t = { x0, y, x1, y + S(30) };
    Text(cv, L"Your library", t, g_fH1, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += S(30);
    RECT st = { x0, y, x1, y + S(20) };
    Text(cv, g_games.empty() ? L"Add a game to begin building your library." : L"Select a game to view its details and launch options.", st, g_fSmall, T.muted,
         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += S(36);

    long long total = 0, sessions = 0;
    for (size_t i = 0; i < g_games.size(); ++i) { total += g_games[i].playSeconds; sessions += g_games[i].playCount; }
    int sw = ((x1 - x0) - S(10)) / 2;
    RECT s1 = { x0, y, x0 + sw, y + S(66) }, s2 = { x1 - sw, y, x1, y + S(66) };
    StatTile(cv, s1, L"GAMES", ToWStr((long long)g_games.size()), T.text);
    StatTile(cv, s2, L"FAVORITES", ToWStr(CountFilter(F_FAV)), T.text);
    y += S(76);
    RECT s3 = { x0, y, x0 + sw, y + S(66) }, s4 = { x1 - sw, y, x1, y + S(66) };
    StatTile(cv, s3, L"TOTAL PLAY TIME", FormatDuration(total), T.text);
    StatTile(cv, s4, L"SESSIONS", ToWStr(sessions), T.text);
    y += S(66) + S(26);

    SectionLabel(cv, x0, y, x1, L"RECENTLY PLAYED");
    y += S(24);
    std::vector<int> recent;
    for (int i = 0; i < (int)g_games.size(); ++i) if (g_games[i].lastPlayed > 0) recent.push_back(i);
    std::sort(recent.begin(), recent.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
    if (recent.empty())
    {
        RECT r = { x0, y, x1, y + S(20) };
        Text(cv, L"No recent activity to display.", r, g_fSmall, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(30);
    }
    for (size_t k = 0; k < recent.size() && k < 5; ++k)
    {
        const Game& g = g_games[recent[k]];
        RECT row = { x0 - S(8), y, x1 + S(8), y + S(62) };
        if (Hovered(H_P_RECENT, (int)g.uid)) FillRoundRect(cv, row, Sf(10), T.card);
        const CoverEntry& ce = GetCover(g, S(36), S(44));
        DrawBitmap(cv, ce.img, x0, y + S(9), Sf(5));
        RECT nr = { x0 + S(50), y + S(12), x1, y + S(32) };
        Text(cv, g.name, nr, g_fBodySemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT dr = { x0 + S(50), y + S(32), x1, y + S(50) };
        Text(cv, FormatRelative(g.lastPlayed) + L"  |  " + FormatDuration(g.playSeconds), dr, g_fSmall, T.muted,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        AddHotClipped(row, clip, H_P_RECENT, (int)g.uid);
        y += S(64);
    }
    y += S(18);

    SectionLabel(cv, x0, y, x1, L"SHORTCUTS");
    y += S(24);
    const wchar_t* keys[][2] = { { L"Ctrl+F", L"Search" }, { L"Ctrl+N", L"Add a game" }, { L"Enter", L"Play selected" },
                                 { L"F2", L"Edit details" }, { L"F", L"Toggle favorite" }, { L"Del", L"Remove" },
                                 { L"F11", L"Fullscreen" }, { L"Ctrl+I", L"Show/hide this panel" }, { L"Ctrl+,", L"Settings" } };
    for (int i = 0; i < 9; ++i)
    {
        int kw = 0;
        KeyChip(cv, x0, y + S(2), keys[i][0], kw);
        RECT r = { x0 + S(70), y, x1, y + S(24) };
        Text(cv, keys[i][1], r, g_fSmall, T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(28);
    }
    return y + S(24) - top;
}

static void PaintPanel(Canvas& cv)
{
    if (g_rcPanel.right <= g_rcPanel.left) { g_panelScroll.content = g_panelScroll.view = 0; return; }
    FillSolid(cv, g_rcPanel, T.side);
    VLine(cv, g_rcPanel.left, g_rcPanel.top, g_rcPanel.bottom, Mix(T.line, T.side, 0.4));
    RECT clip = { g_rcPanel.left + 1, g_rcPanel.top, g_rcPanel.right, g_rcPanel.bottom };
    cv.PushClip(clip);
    int top = g_rcPanel.top + S(24) - (int)g_panelScroll.pos;
    const Game* g = GameByUid(g_selUid);
    int h = g ? PaintGamePanel(cv, *g, top, clip) : PaintOverviewPanel(cv, top, clip);
    cv.PopClip();

    // close button (top-right, stays put while the panel scrolls)
    RECT x = { g_rcPanel.right - S(46), g_rcPanel.top + S(12), g_rcPanel.right - S(14), g_rcPanel.top + S(44) };
    bool xh = Hovered(H_PANEL_CLOSE);
    FillCircle(cv, (x.left + x.right) * 0.5f, (x.top + x.bottom) * 0.5f, S(16), xh ? T.raised : C_BLACK, xh ? 255 : 90);
    GlyphClose(cv, (x.left + x.right) * 0.5f, (x.top + x.bottom) * 0.5f, Sf(10), xh ? T.text : Mix(T.text, T.side, 0.25), Sf(1.6f));
    AddHot(x, H_PANEL_CLOSE);

    g_panelScroll.content = h + S(24);
    g_panelScroll.view = g_rcPanel.bottom - g_rcPanel.top;
    RECT track = { g_rcPanel.right - S(8), g_rcPanel.top + S(6), g_rcPanel.right - S(3), g_rcPanel.bottom - S(6) };
    Scrollbar(cv, track, g_panelScroll, H_PANEL_THUMB, 1);
}

// ===========================================================================
// Painting: toast and modal sheets
// ===========================================================================

static void PaintToast(Canvas& cv)
{
    if (g_toast.empty()) return;
    int tw = TextWidth(cv.dc, g_fBodySemi, g_toast);
    int available = (int)(g_rcGrid.right - g_rcGrid.left) - S(40);
    int w = std::min(tw + S(g_toastError ? 100 : 68), available);
    int h = S(g_toastError ? 52 : 46);
    int cx = (g_rcGrid.left + g_rcGrid.right) / 2;
    RECT r = { cx - w / 2, g_rcGrid.bottom - S(28) - h, cx + w / 2, g_rcGrid.bottom - S(28) };
    float radius = h * 0.5f;
    DropShadow(cv, r, radius, Sf(20), S(8), 160);
    COLORREF surface = g_toastError ? Mix(T.raised, C_RED, 0.075) : Mix(T.raised, C_WHITE, 0.04);
    COLORREF outline = g_toastError ? Mix(T.line, C_RED, 0.30) : Mix(T.line, C_WHITE, 0.08);
    FillRoundRect(cv, r, radius, surface);
    StrokeRoundRect(cv, r, radius, 1.0f, outline);

    float icy = (r.top + r.bottom) * 0.5f;
    if (!g_toastError)
    {
        float icx = r.left + Sf(26);
        FillCircle(cv, icx, icy, Sf(10), A);
        GlyphCheck(cv, icx, icy, Sf(10), A_INK);
        RECT tr = { r.left + S(44), r.top + S(2), r.right - S(24), r.bottom - S(2) };
        Text(cv, g_toast, tr, g_fBodySemi, T.text,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    else
    {
        // Error messages have no leading icon, so their visual centre is the
        // exact centre of the toast rather than the centre of a shifted text area.
        RECT tr = { r.left + S(18), r.top + S(2), r.right - S(18), r.bottom - S(2) };
        Text(cv, g_toast, tr, g_fBodySemi, T.text,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

static RECT SheetRect(int w, int h)
{
    RECT c;
    GetClientRect(g_hMain, &c);
    float p = g_overlayProgress;
    if (p < 0.0f) p = 0.0f;
    if (p > 1.0f) p = 1.0f;
    // Keep every setting control at its final size; only the complete sheet
    // eases upward a few pixels while its contents fade in.
    float inv = 1.0f - p;
    float ease = 1.0f - inv * inv * inv;
    h = std::min(h, (int)(c.bottom - c.top) - S(40));
    int cx = (c.left + c.right) / 2;
    int cy = (c.top + c.bottom) / 2 + (int)((1.0f - ease) * S(8));
    RECT r = { cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2 };
    return r;
}

static void Sheet(Canvas& cv, const RECT& r)
{
    DropShadow(cv, r, Sf(16), Sf(34), S(14), 150);
    FillRoundRect(cv, r, Sf(18), Mix(T.card, C_BLACK, 0.08));
}

static void PaintSettings(Canvas& cv)
{
    // Compact variant for short windows (e.g. 800x600 screens): tighter spacing, no descriptions.
    const bool c = g_shortH;
    const int labelGap = c ? S(14) : S(19), sectionGap = c ? S(6) : S(12);
    RECT cl;
    GetClientRect(g_hMain, &cl);
    RECT r = SheetRect(std::min(S(700), (int)(cl.right - cl.left) - S(24)), c ? S(680) : S(940));
    Sheet(cv, r);
    AddHot(r, H_OV_PANEL, 0, false);
    int pad = c ? S(24) : S(34);
    int x0 = r.left + pad, x1 = r.right - pad, y = r.top + (c ? S(18) : S(26));

    RECT t = { x0, y, x1, y + S(30) };
    Text(cv, L"Settings", t, g_fH1, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT close = { r.right - S(52), y - S(2), r.right - S(18), y + S(32) };
    if (Hovered(H_OV_CLOSE)) FillRoundRect(cv, close, Sf(9), T.raised);
    GlyphClose(cv, (close.left + close.right) * 0.5f, (close.top + close.bottom) * 0.5f, Sf(11), T.muted, Sf(1.6f));
    AddHot(close, H_OV_CLOSE);
    y += c ? S(36) : S(46);

    // accent colour
    SectionLabel(cv, x0, y, x1, L"ACCENT COLOUR");
    y += labelGap;
    float step = (x1 - x0) / 9.0f;
    float sr = c ? Sf(12) : Sf(14);
    for (int i = 0; i < ACCENT_COUNT; ++i)
    {
        float cx = x0 + step * (i + 0.5f), cy = y + sr + Sf(3);
        bool sel = g_set.accent == i, h = Hovered(H_SET_ACCENT, i);
        if (sel || h) Ring(cv, cx, cy, sr + Sf(5), Sf(2), sel ? kAccents[i].color : T.line);
        FillCircle(cv, cx, cy, sr, kAccents[i].color);
        if (sel) GlyphCheck(cv, cx, cy, Sf(11), A_INK);
        RECT hit = { (int)(cx - sr - Sf(6)), (int)(cy - sr - Sf(6)), (int)(cx + sr + Sf(6)), (int)(cy + sr + Sf(6)) };
        AddHot(hit, H_SET_ACCENT, i);
    }
    {
        bool sel = g_set.accent == ACCENT_COUNT, h = Hovered(H_SET_ACCENT, ACCENT_COUNT);
        float cx = x0 + step * (ACCENT_COUNT + 0.5f), cy = y + sr + Sf(3);
        if (sel || h) Ring(cv, cx, cy, sr + Sf(5), Sf(2), sel ? A : T.line);
        FillCircle(cv, cx, cy, sr, FromDw((DWORD)g_set.customAccent));
        if (sel) GlyphCheck(cv, cx, cy, Sf(10), A_INK);
        RECT hit = { (int)(cx - sr - Sf(6)), (int)(cy - sr - Sf(6)), (int)(cx + sr + Sf(6)), (int)(cy + sr + Sf(6)) };
        AddHot(hit, H_SET_ACCENT, ACCENT_COUNT);
    }
    y += (int)(2 * sr) + S(5) + (c ? S(8) : S(11));

    // custom hue selector
    g_accentSlider.left = x0;
    g_accentSlider.right = x1;
    g_accentSlider.top = y;
    g_accentSlider.bottom = y + S(18);
    int hueWidth = g_accentSlider.right - g_accentSlider.left;
    float trackCy = (g_accentSlider.top + g_accentSlider.bottom) * 0.5f;
    float trackRadius = (g_accentSlider.bottom - g_accentSlider.top) * 0.5f;
    int capInset = (int)(trackRadius + 0.5f);
    int innerLeft = g_accentSlider.left + capInset;
    int innerRight = g_accentSlider.right - capInset;
    const int hueSteps = 180;
    int innerWidth = innerRight - innerLeft;
    // Keep square spectrum segments inside the end caps so the outer silhouette
    // is genuinely pill-shaped rather than being covered by circles afterward.
    for (int k = 0; k < hueSteps; ++k)
    {
        int segLeft = innerLeft + innerWidth * k / hueSteps;
        int segRight = innerLeft + innerWidth * (k + 1) / hueSteps + 1;
        RECT hr = { segLeft, g_accentSlider.top, segRight, g_accentSlider.bottom };
        double hueAt = 360.0 * (segLeft - g_accentSlider.left) / (double)hueWidth;
        FillSolid(cv, hr, HueColor(hueAt));
    }
    FillCircle(cv, (float)innerLeft, trackCy, trackRadius,
               HueColor(360.0 * capInset / (double)hueWidth));
    FillCircle(cv, (float)innerRight, trackCy, trackRadius,
               HueColor(360.0 * (hueWidth - capInset) / (double)hueWidth));
    COLORREF cc = FromDw((DWORD)g_set.customAccent);
    double hue = HueFromColor(cc);
    int markerOffset = (int)((g_accentSlider.right - g_accentSlider.left) * hue / 360.0 + 0.5);
    int markerX = g_accentSlider.left + ClampI(markerOffset, 0, g_accentSlider.right - g_accentSlider.left - 1);
    float markerY = (g_accentSlider.top + g_accentSlider.bottom) * 0.5f;
    FillCircle(cv, (float)markerX, markerY, Sf(10), Mix(T.base, C_BLACK, 0.35));
    FillCircle(cv, (float)markerX, markerY, Sf(8), C_WHITE);
    FillCircle(cv, (float)markerX, markerY, Sf(5), cc);
    RECT hueHit = { x0, y - S(7), x1, y + S(25) };
    AddHot(hueHit, H_SET_HUE);
    y += (c ? S(22) : S(29)) + sectionGap;

    SectionLabel(cv, x0, y, x1, L"APPEARANCE");
    y += labelGap;
    {
        RECT seg = { x0, y, x1, y + S(42) };
        FillRoundRect(cv, seg, Sf(11), T.raised);
        int half = (seg.right - seg.left - S(8)) / 2;
        for (int i = 0; i < 2; ++i) {
            RECT b = { seg.left + S(4) + i * half, seg.top + S(4),
                       seg.left + S(4) + (i + 1) * half, seg.bottom - S(4) };
            bool selected = g_set.theme == i, hot = Hovered(H_SET_THEME, i);
            if (selected) AccentFill(cv, b, Sf(8));
            else if (hot) FillRoundRect(cv, b, Sf(8), Mix(T.raised, C_WHITE, 0.07));
            Text(cv, i == 0 ? L"Midnight" : L"Light", b, g_fBodySemi,
                 selected ? A_INK : T.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            AddHot(b, H_SET_THEME, i);
        }
    }
    y += S(42) + sectionGap;

    // cover size  |  details panel  (side by side)
    int halfW = ((x1 - x0) - S(16)) / 2;
    int segH = c ? S(34) : S(38);
    for (int part = 0; part < 2; ++part)
    {
        int sx0 = x0 + part * (halfW + S(16)), sx1 = sx0 + halfW;
        SectionLabel(cv, sx0, y, sx1, part == 0 ? L"COVER SIZE" : L"DETAILS PANEL");
        RECT seg = { sx0, y + labelGap, sx1, y + labelGap + segH };
        FillRoundRect(cv, seg, Sf(10), T.raised);
        int segW = (seg.right - seg.left - S(8)) / 3;
        for (int i = 0; i < 3; ++i)
        {
            RECT b = { seg.left + S(4) + i * segW, seg.top + S(4), seg.left + S(4) + (i + 1) * segW, seg.bottom - S(4) };
            int hotId = part == 0 ? H_SET_SIZE : H_SET_PANEL;
            bool sel = (part == 0 ? g_set.coverSize : g_set.panelMode) == i, h = Hovered(hotId, i);
            if (sel) AccentFill(cv, b, Sf(8));
            else if (h) FillRoundRect(cv, b, Sf(8), Mix(T.raised, C_WHITE, 0.06));
            Text(cv, part == 0 ? kCoverSizeNames[i] : kPanelModeNames[i], b, g_fSmallSemi,
                 sel ? A_INK : (h ? T.text : T.muted), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            AddHot(b, hotId, i);
        }
    }
    y += labelGap + segH + sectionGap;

    // toggles
    SectionLabel(cv, x0, y, x1, L"BEHAVIOUR");
    y += c ? S(14) : S(18);
    int rowH = c ? S(25) : S(46);
    const wchar_t* names[4] = { L"Show titles under covers", L"Minimize while playing", L"Confirm before removing", L"Show search bar" };
    const wchar_t* descs[4] = { L"Display each game's title and last-played date beneath its cover",
                                L"Minimise Mitto when a game launches and restore it when the game closes",
                                L"Request confirmation before removing a game from your library",
                                L"Display the title-bar search field. Ctrl+F remains available when hidden" };
    bool vals[4] = { BehaviourToggleValue(0), BehaviourToggleValue(1), BehaviourToggleValue(2), BehaviourToggleValue(3) };
    for (int i = 0; i < 4; ++i)
    {
        RECT row = { x0 - S(10), y, x1 + S(10), y + rowH };
        bool h = Hovered(H_SET_TOGGLE, i);
        if (h) FillRoundRect(cv, row, Sf(10), Mix(T.raised, T.card, 0.5));
        if (c)
        {
            RECT nr = { x0, y, x1 - S(60), y + rowH };
            Text(cv, names[i], nr, g_fBodySemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        else
        {
            RECT nr = { x0, y + S(9), x1 - S(60), y + S(29) };
            Text(cv, names[i], nr, g_fBodySemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT dr = { x0, y + S(29), x1 - S(60), y + S(47) };
            Text(cv, descs[i], dr, g_fSmall, T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        RECT tg = { x1 - S(44), y + (rowH - S(22)) / 2, x1, y + (rowH - S(22)) / 2 + S(22) };
        Toggle(cv, tg, vals[i], h, i);
        AddHot(row, H_SET_TOGGLE, i);
        y += rowH + (c ? 0 : S(2));
    }

    // footer
    int fb = c ? S(12) : S(24), fh = c ? S(34) : S(40);
    RECT reset = { x0 - S(10), r.bottom - fb - fh, x0 + S(150), r.bottom - fb };
    Button(cv, reset, L"Reset to defaults", BS_GHOST, H_SET_RESET, 0, g_fSmallSemi);
    RECT done = { x1 - S(120), reset.top, x1, reset.bottom };
    Button(cv, done, L"Done", BS_ACCENT, H_SET_DONE);
}

static void PaintConfirm(Canvas& cv)
{
    const Game* g = GameByUid(g_confirmUid);
    if (!g) return;
    RECT r = SheetRect(S(440), S(190));
    Sheet(cv, r);
    AddHot(r, H_OV_PANEL, 0, false);
    int x0 = r.left + S(28), x1 = r.right - S(28);
    FillCircle(cv, x0 + Sf(20), r.top + Sf(48), Sf(20), Mix(C_RED, T.card, 0.8));
    GlyphWarning(cv, x0 + Sf(20), r.top + Sf(47), Sf(17), C_RED, Mix(C_RED, T.card, 0.8));
    RECT t = { x0 + S(54), r.top + S(30), x1, r.top + S(58) };
    Text(cv, L"Remove \"" + g->name + L"\"?", t, g_fH2, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT d = { x0 + S(54), r.top + S(60), x1, r.top + S(120) };
    Text(cv, L"This removes the entry from your Mitto library only. The game and its files will remain installed.",
         d, g_fSmall, T.muted, DT_LEFT | DT_WORDBREAK);
    RECT ok = { x1 - S(110), r.bottom - S(24) - S(40), x1, r.bottom - S(24) };
    RECT cancel = { ok.left - S(10) - S(100), ok.top, ok.left - S(10), ok.bottom };
    Button(cv, cancel, L"Cancel", BS_SOFT, H_CONF_CANCEL);
    Button(cv, ok, L"Remove", BS_DANGER, H_CONF_OK);
}

static void PaintScene(Canvas& cv)
{
    g_hots.clear();
    g_tipText.clear();
    PaintTitleBar(cv);
    PaintSidebar(cv);
    PaintGrid(cv);
    PaintPanel(cv);
    PaintToast(cv);
    PaintTip(cv);
    if (g_themeFade > 0) {
        RECT all; GetClientRect(g_hMain, &all);
        Shade(cv, all, g_set.theme == 0 ? C_WHITE : C_BLACK, g_themeFade / 5);
    }
    if (g_modalShade)
    {
        RECT all;
        GetClientRect(g_hMain, &all);
        Shade(cv, all, C_BLACK, 118);
    }
    if (g_overlay == OV_SETTINGS)
    {
        // Keep the launcher as the real backdrop. Shade it first, then draw
        // only the floating Settings sheet above it; do not composite a
        // full-window settings frame over the launcher.
        RECT all;
        GetClientRect(g_hMain, &all);
        float overlayInv = 1.0f - g_overlayProgress;
        float overlayEase = 1.0f - overlayInv * overlayInv * overlayInv;
        // Dim the launcher immediately, just like Add Game. Only the sheet
        // itself needs animation; fading the whole backdrop forces full-window
        // repainting on every animation tick.
        Shade(cv, all, C_BLACK, 118);
        g_hots.clear();
        g_tipText.clear();
        AddHot(all, H_OV_BG, 0, false);

        // Render the Settings sheet on every frame, exactly like the
        // Add/Edit panel. The entrance uses the same time-based fade/pop;
        // no retained bitmap cache or stale control image is involved.
        RECT client;
        GetClientRect(g_hMain, &client);
        const bool compact = g_shortH;
        int sheetW = std::min(S(700), (int)(client.right - client.left) - S(24));
        int sheetH = compact ? S(680) : S(940);
        RECT panel = SheetRect(sheetW, sheetH);
        RECT paintRect = {
            std::max<LONG>(client.left, (LONG)panel.left - (LONG)S(56)),
            std::max<LONG>(client.top, (LONG)panel.top - (LONG)S(56)),
            std::min<LONG>(client.right, (LONG)panel.right + (LONG)S(56)),
            std::min<LONG>(client.bottom, (LONG)panel.bottom + (LONG)S(56))
        };
        // Once the entrance animation has finished the sheet is fully opaque, so there is
        // nothing to composite: paint it straight onto the frame, clipped to the sheet's
        // area. This avoids allocating a sheet-sized canvas (a 700x940 DIB, copied from the
        // frame and blitted back) on every hover, toggle and scroll over the open sheet.
        if (g_overlayProgress >= 1.0f)
        {
            cv.PushClip(paintRect);
            PaintSettings(cv);
            cv.PopClip();
            return;
        }
        Canvas sheet(NULL, paintRect, 0, 0);
        if (cv.px && sheet.px)
        {
            RECT overlap = {
                std::max<LONG>(paintRect.left, (LONG)cv.ox),
                std::max<LONG>(paintRect.top, (LONG)cv.oy),
                std::min<LONG>(paintRect.right, (LONG)cv.ox + (LONG)cv.w),
                std::min<LONG>(paintRect.bottom, (LONG)cv.oy + (LONG)cv.h)
            };
            if (overlap.right > overlap.left && overlap.bottom > overlap.top)
            {
                for (int y = overlap.top; y < overlap.bottom; ++y)
                {
                    DWORD* dst = sheet.px + (size_t)(y - sheet.oy) * sheet.w + (overlap.left - sheet.ox);
                    DWORD* src = cv.px + (size_t)(y - cv.oy) * cv.w + (overlap.left - cv.ox);
                    memcpy(dst, src, (size_t)(overlap.right - overlap.left) * sizeof(DWORD));
                }
            }
            PaintSettings(sheet);
            int alpha = (int)(255.0f * overlayEase + 0.5f);
            const unsigned invAlpha = 255u - (unsigned)alpha;
            RECT blend = {
                std::max<LONG>(paintRect.left, (LONG)cv.ox),
                std::max<LONG>(paintRect.top, (LONG)cv.oy),
                std::min<LONG>(paintRect.right, (LONG)cv.ox + (LONG)cv.w),
                std::min<LONG>(paintRect.bottom, (LONG)cv.oy + (LONG)cv.h)
            };
            if (!BlendCanvases(cv, blend.left, blend.top,
                               blend.right - blend.left, blend.bottom - blend.top,
                               sheet, blend.left, blend.top, (BYTE)alpha))
            {
                for (int y = blend.top; y < blend.bottom; ++y)
                {
                    DWORD* dst = cv.px + (size_t)(y - cv.oy) * cv.w + (blend.left - cv.ox);
                    DWORD* src = sheet.px + (size_t)(y - sheet.oy) * sheet.w + (blend.left - sheet.ox);
                    for (int x = blend.left; x < blend.right; ++x, ++src, ++dst)
                    {
                        unsigned rb = (((*src & 0x00FF00FFu) * (unsigned)alpha) +
                                       ((*dst & 0x00FF00FFu) * invAlpha)) >> 8;
                        unsigned g = (((*src & 0x0000FF00u) * (unsigned)alpha) +
                                      ((*dst & 0x0000FF00u) * invAlpha)) >> 8;
                        *dst = (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
                    }
                }
            }
        }
    }
    else if (g_overlay == OV_EDIT)
    {
        PaintEditOverlay(cv);
    }
    else if (g_overlay != OV_NONE)
    {
        RECT all;
        GetClientRect(g_hMain, &all);
        Shade(cv, all, C_BLACK, (int)(150.0f * g_overlayProgress));
        AddHot(all, H_OV_BG, 0, false);
        PaintConfirm(cv);
    }
}
