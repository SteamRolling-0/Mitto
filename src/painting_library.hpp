// Painting: library grid
// ===========================================================================

static void PaintCard(Canvas& cv, const GridGeom& G, const RECT& cover, const Game& g, const RECT& clip, const RECT& vis,
                      float enter = 1.0f)   // enter < 1: card is fading in after a view change
{
    bool sel = g.uid == g_selUid;
    int uid = (int)g.uid;
    bool hov = g_hoverData == uid && (g_hoverId == H_CARD || g_hoverId == H_CARD_PLAY || g_hoverId == H_CARD_FAV);
    bool ok = CanLaunch(g);
    bool running = IsRunning(g.uid);
    float rad = Sf(12);

    // Hover is an eased 0..1 value per card (see TIMER_ANIM) instead of an on/off switch, so
    // the card glides up and its shadow, shading and buttons fade in rather than popping.
    float t = hov ? 1.0f : 0.0f;
    {
        std::map<unsigned, float>::iterator hi = g_cardHover.find(g.uid);
        if (hi != g_cardHover.end()) t = hi->second;
        else if (hov) g_cardHover[g.uid] = 1.0f;     // hovered without going through UpdateHover
    }
    const bool showUi = hov || t > 0.01f;
    RECT c = cover;
    if (t > 0.0f) OffsetRect(&c, 0, -(int)std::floor(S(3) * t + 0.5f));
    DropShadow(cv, c, rad, Sf(10.0f + 6.0f * t), S(5) + (int)std::floor(S(4) * t + 0.5f),
               (int)((76.0f + 56.0f * t) * enter + 0.5f));
    {
        // The ring eases in (fades and settles inward) and out instead of popping.
        float sp = sel ? 1.0f : 0.0f;
        std::map<unsigned, float>::iterator si = g_cardSel.find(g.uid);
        if (si != g_cardSel.end()) sp = si->second;
        if (sp > 0.01f)
        {
            RECT ring = c;
            const int infl = S(4) + (int)std::floor(S(6) * (1.0f - sp) + 0.5f);
            InflateRect(&ring, infl, infl);
            StrokeRoundRect(cv, ring, rad + infl, Sf(1.7f), A, (int)(255.0f * sp * enter + 0.5f));
        }
    }
    const CoverEntry& ce = GetCover(g, G.cw, G.ch);
    int dim = ok ? 0 : 70;
    if (ce.fading && !MotionOn()) ce.fading = false;
    if (ce.fading)
    {
        // A real cover just replaced its placeholder: let it come up from dark over ~250 ms.
        float p = (float)(GetTickCount() - ce.fadeStart) / 250.0f;
        if (p >= 1.0f) ce.fading = false;
        else
        {
            float q = 1.0f - p;
            dim = std::max(dim, (int)(130.0f * q * q));
            g_coverFade = true;        // ask for another frame, grid only (see WM_PAINT)
        }
    }
    if (enter < 1.0f) dim = std::max(dim, (int)(150.0f * (1.0f - enter)));
    DrawBitmap(cv, ce.img, c.left, c.top, rad, dim, ok ? 0.0f : 0.85f);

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
    if (showUi)
    {
        RECT fade = c;
        fade.top = c.top + (c.bottom - c.top) / 2;
        FadeRoundRect(cv, fade, rad, C_BLACK, 0, (int)(190.0f * t + 0.5f));
        FadeRoundRect(cv, c, rad, C_WHITE, (int)(10.0f * t + 0.5f), (int)(10.0f * t + 0.5f));
        if (ok)
        {
            int d = S(42);
            RECT pb = { c.left + S(10), c.bottom - S(10) - d, c.left + S(10) + d, c.bottom - S(10) };
            bool ph = Hovered(H_CARD_PLAY, uid);
            FillCircle(cv, (pb.left + pb.right) * 0.5f, (pb.top + pb.bottom) * 0.5f, d * 0.5f,
                       ph ? Mix(A, C_WHITE, 0.15) : A, (int)(255.0f * t + 0.5f));
            if (t > 0.35f)   // the glyph has no opacity control: blend its colour in instead
                GlyphPlay(cv, pb.left + d * 0.40f, (pb.top + pb.bottom) * 0.5f, d * 0.36f, Mix(A, A_INK, t));
            if (hov) AddHotClipped(pb, clip, H_CARD_PLAY, uid, true, &vis);
        }
        bool fh = Hovered(H_CARD_FAV, uid);
        const int favOp = (int)((g.favorite ? 130.0f : 0.0f) + ((fh ? 200.0f : 140.0f) - (g.favorite ? 130.0f : 0.0f)) * t + 0.5f);
        FillCircle(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f,
                   g.favorite ? S(13) + Sf(1.0f) * t : (float)S(14), C_BLACK, favOp);
        GlyphStar(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f + Sf(0.5f),
                  g.favorite ? Sf(7.5f + 0.5f * t) : Sf(8),
                  g.favorite ? C_GOLD : (fh ? C_WHITE : Mix(C_WHITE, C_BLACK, 0.3)),
                  g.favorite ? 255 : (int)(255.0f * t + 0.5f));
        if (hov) AddHotClipped(favR, clip, H_CARD_FAV, uid, true, &vis);
    }
    else if (g.favorite)
    {
        FillCircle(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f, S(13), C_BLACK, 130);
        GlyphStar(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f + Sf(0.5f), Sf(7.5f), C_GOLD);
    }

    if (G.titleH > 0)
    {
        RECT nr = { cover.left, cover.bottom + S(10), cover.right, cover.bottom + S(30) };
        COLORREF nameCol = sel ? T.text : Mix(Mix(T.text, T.base, 0.1), T.text, t);
        if (enter < 1.0f) nameCol = Mix(T.base, nameCol, enter);
        Text(cv, g.name, nr, g_fBodySemi, nameCol,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        std::wstring sub = running ? L"Playing now" : !ok ? L"Executable missing"
                         : g.lastPlayed > 0 ? FormatRelative(g.lastPlayed) : (!g.genre.empty() ? g.genre : L"Not played yet");
        RECT sr = { cover.left, cover.bottom + S(29), cover.right, cover.bottom + S(46) };
        COLORREF subCol = running ? C_GREEN : (!ok ? C_RED : T.faint);
        if (enter < 1.0f) subCol = Mix(T.base, subCol, enter);
        Text(cv, sub, sr, g_fSmall, subCol,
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
    if (g_gridScroll.pos > maxS + S(60)) g_gridScroll.pos = maxS + S(60);   // a little past the end is the overscroll bounce
    if (g_gridScroll.pos < -S(60)) g_gridScroll.pos = -S(60);
    if (g_gridScroll.pos > maxS || g_gridScroll.pos < 0.0f) SetTimer(g_hMain, TIMER_SCROLL, 15, NULL);   // ease back into range
    AddHot(clip, H_GRID_BG, 0, false, &kNoVisual);

    // Tell the animations about a selection change (any code path that changed g_selUid).
    if (g_selUid != g_selSeen)
    {
        if (MotionOn())
        {
            if (g_selSeen && g_cardSel.find(g_selSeen) == g_cardSel.end()) g_cardSel[g_selSeen] = 1.0f;
            if (g_selUid && g_cardSel.find(g_selUid) == g_cardSel.end()) g_cardSel[g_selUid] = 0.0f;
            g_panelFadeOn = g_selUid != 0;
            g_panelFadeStart = GetTickCount();
            SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
        }
        g_selSeen = g_selUid;
    }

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
    // Start at the row above the first visible one (its shadow can reach into view).
    const int first = std::max(0, (int)g_gridScroll.pos / G.cellH - 1) * G.cols;
    for (int i = first; i < (int)g_view.size(); ++i)
    {
        RECT cover = CardCoverRect(G, i, g_gridScroll.pos);
        RECT cell = { cover.left - S(8), cover.top - S(8), cover.right + S(8), cover.bottom + G.titleH + S(4) };
        if (cell.top > clip.bottom) break;
        if (cell.bottom + S(20) < clip.top) continue;
        const Game& g = g_games[g_view[i]];
        float enter = 1.0f;
        if (!g_viewAnim.empty())
        {
            std::map<unsigned, ViewAnimEntry>::const_iterator va = g_viewAnim.find(g.uid);
            if (va != g_viewAnim.end())
            {
                const float k = 1.0f - ViewAnimEase();
                int ox = 0, oy = 0;
                if (va->second.fresh) { oy = (int)std::floor(S(14) * k + 0.5f); enter = 1.0f - k; }
                else { ox = (int)std::floor(va->second.dx * k + 0.5f); oy = (int)std::floor(va->second.dy * k + 0.5f); }
                OffsetRect(&cover, ox, oy);
                OffsetRect(&cell, ox, oy);
            }
        }
        RECT hit = { cover.left, cover.top, cover.right, cover.bottom + G.titleH };
        // What a hover change can touch: the cell, plus the raised card's deeper shadow,
        // which reaches further down than the cell when titles are hidden.
        RECT vis = cell;
        vis.bottom = std::max(vis.bottom, cover.bottom + (LONG)S(10));
        AddHotClipped(hit, clip, H_CARD, (int)g.uid, true, &vis);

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
        PaintCard(cv, G, cover, g, clip, vis, enter);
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

// Word-wrapping the notes just to measure them is the slowest text call in the panel, and
// the answer only changes with the text, its font or the panel width.
struct TextHeightCache { HFONT font; int width, height; std::wstring text; };
static int CachedTextHeight(TextHeightCache& c, HDC dc, HFONT f, const std::wstring& t, int width, UINT fmt)
{
    if (c.font != f || c.width != width || c.text != t)
    {
        c.height = TextHeight(dc, f, t, width, fmt);
        c.font = f;
        c.width = width;
        c.text = t;
    }
    return c.height;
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

    static TextHeightCache nameH, notesH;
    int nh = std::min(S(64), CachedTextHeight(nameH, cv.dc, g_fH1, g.name, x1 - x0, DT_CENTER | DT_WORDBREAK));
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
    int th = CachedTextHeight(notesH, cv.dc, g_fSmall, notes, x1 - x0 - S(28), DT_WORDBREAK | DT_EDITCONTROL);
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
    std::partial_sort(recent.begin(), recent.begin() + std::min<size_t>(5, recent.size()), recent.end(),
                      [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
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
    if (g_panelFadeOn)
    {
        // Content fades up from the panel colour after the selection changes.
        float e = PanelFadeEase();
        if (e < 1.0f) FillRoundRect(cv, clip, 0.0f, T.side, (int)(215.0f * (1.0f - e) + 0.5f));
    }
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