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
        // The lift used to be ~1 px scaled by 0.45/0.35 and then truncated to int, which is 0 at
        // 100% display scaling: the hover and press motion never showed. Scale it up and round.
        float lift = animatingThis ? g_buttonHoverProgress * Sf(3.0f) : 0.0f;
        if (prs) lift = -Sf(3.0f);
        if (lift != 0.0f) {
            const int grow = (int)std::floor(lift * 0.45f + 0.5f);
            InflateRect(&visual, grow, grow);
            OffsetRect(&visual, 0, (int)std::floor(-lift * 0.35f + 0.5f));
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

// The controls Button() draws with a hover lift (accent buttons and everything that is not
// a Button() have no in-between hover state, so there is nothing to repaint for them).
static bool HasHoverLift(int hotId)
{
    return hotId == H_CLEAR_SEARCH || hotId == H_SET_RESET || hotId == H_CONF_CANCEL || hotId == H_CONF_OK;
}

static bool BehaviourToggleValue(int index)
{
    switch (index)
    {
    case 0: return g_set.showTitles;
    case 1: return g_set.minimizeOnPlay;
    case 2: return g_set.confirmRemove;
    case 3: return g_set.showSearch;
    case 4: return g_set.reduceMotion;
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
    case 4: g_set.reduceMotion = value; break;
    }
}

static void Toggle(Canvas& cv, const RECT& r, bool on, bool hover, int animKey = -1)
{
    // One animated value drives the entire switch: track colour and knob position
    // can never disagree while a setting is transitioning.
    float t = on ? 1.0f : 0.0f;
    if (animKey >= 0 && animKey < TOGGLE_COUNT)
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
    float frac = s.pos / maxS;                       // the overscroll bounce can briefly leave 0..1
    if (frac < 0.0f) frac = 0.0f; else if (frac > 1.0f) frac = 1.0f;
    int thumbY = track.top + (int)((th - thumbH) * frac);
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