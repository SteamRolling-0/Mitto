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
