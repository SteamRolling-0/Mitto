// ===========================================================================
// Main window state
// ===========================================================================

enum HotId
{
    H_NONE, H_SEARCHBOX, H_ADD, H_NAV, H_SETTINGS, H_NOWPLAYING, H_SORT, H_SIZE, H_GRID_BG,
    H_CARD, H_CARD_PLAY, H_CARD_FAV, H_GRID_THUMB, H_PANEL_THUMB, H_EMPTY_ADD, H_CLEAR_SEARCH,
    H_P_COVER, H_P_PLAY, H_P_FAV, H_P_EDIT, H_P_FOLDER, H_P_SETCOVER, H_P_MORE, H_P_RECENT,
    H_OV_BG, H_OV_PANEL, H_OV_CLOSE, H_SET_ACCENT, H_SET_HUE, H_SET_THEME, H_SET_SIZE, H_SET_TOGGLE,
    H_SET_RESET, H_SET_DONE, H_CONF_CANCEL, H_CONF_OK, H_PANEL_TOGGLE, H_PANEL_CLOSE, H_SET_PANEL
};

struct Hot { RECT r, vis; int id, data; bool hand; };

static void PaintEditOverlay(Canvas& cv);
static void PositionEditOverlay();
static void CloseEditOverlay(bool save);
static void Select(unsigned uid);

enum Overlay { OV_NONE, OV_SETTINGS, OV_CONFIRM, OV_EDIT };

enum
{
    CMD_PLAY = 1000, CMD_EDIT, CMD_COVER, CMD_COVER_AUTO, CMD_FAV, CMD_FOLDER, CMD_COPY, CMD_REMOVE,
    CMD_ADD, CMD_SETTINGS, CMD_TOGGLE_PANEL, CMD_SORT_FIRST = 1100
};

static const UINT WM_APP_EXITED = WM_APP + 2;
static const UINT_PTR TIMER_TOAST = 1, TIMER_SCROLL = 2, TIMER_CLOCK = 3, TIMER_ANIM = 4, TIMER_COVERS = 6;

struct Scroller { float pos, target; int content, view; };

// ---- animation timing ------------------------------------------------------------------
// Animations used to advance by a fixed fraction per WM_TIMER message. WM_TIMER is low
// priority and gets delayed or coalesced, so motion sped up and slowed down with load. They
// now ease toward their target by a fraction that depends on the real time since the last
// step, which looks the same at 60 Hz, at 30 Hz, or after a stall.
static double NowMs()
{
    static LONGLONG freq = 0;
    if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart ? f.QuadPart : 1; }
    LARGE_INTEGER v;
    QueryPerformanceCounter(&v);
    return (double)v.QuadPart * 1000.0 / (double)freq;
}
// Milliseconds since `last` (updated). A first call, or one after the timer sat idle, counts
// as a single nominal frame rather than as a huge jump.
static float FrameDtMs(double& last)
{
    double n = NowMs();
    float dt = (last <= 0.0 || n - last > 100.0) ? 15.0f : (float)(n - last);
    last = n;
    return dt < 1.0f ? 1.0f : (dt > 100.0f ? 100.0f : dt);
}
// Fraction of the remaining distance to cover in dtMs for an exponential ease with time constant tauMs.
// Motion is off when the user chose "Reduce motion" in Mitto or turned animations off in
// Windows (Settings > Accessibility > Visual effects). Everything that animates then snaps.
static bool g_sysAnimations = true;
static void RefreshSystemAnimations()
{
    BOOL on = TRUE;
    if (SystemParametersInfoW(0x1042 /* SPI_GETCLIENTAREAANIMATION */, 0, &on, 0)) g_sysAnimations = on != FALSE;
}
static bool MotionOn() { return g_sysAnimations && !g_set.reduceMotion; }
static float EaseStep(float dtMs, float tauMs) { return MotionOn() ? 1.0f - std::exp(-dtMs / tauMs) : 1.0f; }
static double g_animLastMs = 0.0, g_scrollLastMs = 0.0;

// Per-card hover animation (0 = resting, 1 = raised). Entries exist only while a card is
// hovered or still easing back down.
static std::map<unsigned, float> g_cardHover;

// Selection ring (0 = hidden, 1 = shown) per card, eased the same way. Entries exist only
// while a card is gaining or losing the ring.
static std::map<unsigned, float> g_cardSel;
static unsigned g_selSeen = 0;            // the selection the animations have been told about
static DWORD g_panelFadeStart = 0;        // details panel content fades in after a selection change
static bool g_panelFadeOn = false;
static float PanelFadeEase()
{
    if (!g_panelFadeOn) return 1.0f;
    float t = (float)(GetTickCount() - g_panelFadeStart) / 200.0f;
    if (!MotionOn() || t >= 1.0f) return 1.0f;
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

// View transitions: when filter, sort or search change which cards are shown (or where),
// cards that were already visible slide from where they were to where they now belong, and
// new cards rise and fade in. Offsets are in content coordinates (independent of scroll).
struct ViewAnimEntry { float dx, dy; bool fresh; };
static std::map<unsigned, ViewAnimEntry> g_viewAnim;
static std::vector<unsigned> g_viewUids;          // uids of g_view in order, as of the last rebuild
static DWORD g_viewAnimStart = 0;
static float ViewAnimEase()
{
    if (g_viewAnim.empty() || !MotionOn()) return 1.0f;
    float t = (float)(GetTickCount() - g_viewAnimStart) / 240.0f;
    if (t >= 1.0f) return 1.0f;
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}
static void BeginViewTransition(const std::vector<unsigned>& prevUids);   // needs layout; defined below

struct RunningGame { unsigned uid; HANDLE proc; long long start; };

static HWND g_hMain = NULL, g_hSearch = NULL;
static void NotifyCoverReady() { if (g_hMain) PostMessageW(g_hMain, WM_APP_COVER, 0, 0); }
static WNDPROC g_oldSearchProc = NULL;
static RECT g_rcTitle, g_rcSide, g_rcGrid, g_rcPanel, g_rcSearch, g_rcMin, g_rcMax, g_rcClose;
static int  g_capHover = 0, g_capPressed = 0;
static std::vector<Hot> g_hots;
static int  g_hoverId = H_NONE, g_hoverData = -1, g_pressId = H_NONE, g_pressData = -1;
static float g_buttonHoverProgress = 0.0f;
static int g_buttonAnimId = H_NONE, g_buttonAnimData = -1;
static Scroller g_gridScroll = { 0, 0, 0, 0 }, g_panelScroll = { 0, 0, 0, 0 };
static int  g_drag = 0, g_dragY0 = 0;
static float g_dragPos0 = 0, g_dragScale[2] = { 1, 1 };
static int  g_overlay = OV_NONE;
static float g_overlayProgress = 1.0f;
static DWORD g_overlayStartTick = 0;
static bool  g_overlayClosing = false;     // fading out before the overlay is really closed
static DWORD g_overlayCloseTick = 0;
static float g_overlayCloseFrom = 1.0f;
static bool g_modalShade = false;
struct EditDlgState;
static EditDlgState* g_editDlg = NULL;
static WNDPROC g_oldDlgEditProc = NULL;
static unsigned g_confirmUid = 0, g_menuUid = 0;
static std::wstring g_toast;
static bool g_toastError = false;
static DWORD g_toastStart = 0;
static DWORD g_toastLife = 2800;
static std::wstring g_tipShown;           // tooltip text the fade-in is currently tracking
static DWORD g_tipSince = 0;
static bool g_fullscreen = false;
static WINDOWPLACEMENT g_wpPrev;
static bool g_minimizedForGame = false;
static int  g_gridCols = 1;
static std::vector<RunningGame> g_running;
static RECT g_accentSlider = { 0, 0, 0, 0 };
static bool g_accentDrag = false;
static int g_themeFade = 0;
static const int TOGGLE_COUNT = 5;
static float g_togglePosition[TOGGLE_COUNT] = { -1.0f, -1.0f, -1.0f, -1.0f, -1.0f };
static bool g_rail = false;        // sidebar collapsed to icons
static bool g_shortH = false;      // window too short for roomy sheets
static std::wstring g_tipText;     // tooltip for rail icons (painted last)
static RECT g_tipAnchor;

static bool IsRunning(unsigned uid)
{
    for (size_t i = 0; i < g_running.size(); ++i) if (g_running[i].uid == uid) return true;
    return false;
}

static long long RunningSince(unsigned uid)
{
    for (size_t i = 0; i < g_running.size(); ++i) if (g_running[i].uid == uid) return g_running[i].start;
    return 0;
}

static void ApplyTheme()
{
    g_set.theme = ClampI(g_set.theme, 0, 1);
    T = kThemes[g_set.theme];
    A = g_set.accent == ACCENT_COUNT ? FromDw((DWORD)g_set.customAccent) : kAccents[g_set.accent].color;
    double lum = (0.299 * GetRValue(A) + 0.587 * GetGValue(A) + 0.114 * GetBValue(A)) / 255.0;
    A_INK = lum > 0.62 ? RGB(0x14, 0x15, 0x18) : C_WHITE;
    if (g_brRaised) DeleteObject(g_brRaised);
    if (g_brBase) DeleteObject(g_brBase);
    g_brRaised = CreateSolidBrush(T.raised);
    g_brBase = CreateSolidBrush(T.base);
}

static void UpdateWindowIcon()
{
    // The logo only depends on the accent; most settings changes leave it alone.
    static COLORREF drawn = 0xFFFFFFFF;
    if (!g_hMain || drawn == A) return;
    drawn = A;
    HICON big = CreateLogoIcon(GetSystemMetrics(SM_CXICON));
    HICON sm = CreateLogoIcon(GetSystemMetrics(SM_CXSMICON));
    HICON oldBig = (HICON)SendMessageW(g_hMain, WM_SETICON, ICON_BIG, (LPARAM)big);
    HICON oldSm = (HICON)SendMessageW(g_hMain, WM_SETICON, ICON_SMALL, (LPARAM)sm);
    if (oldBig) DestroyIcon(oldBig);
    if (oldSm) DestroyIcon(oldSm);
}

static void SyncPanel();
static void Repaint()
{
    if (!g_hMain) return;
    SyncPanel();   // show/hide the details panel if the selection or mode changed
    InvalidateRect(g_hMain, NULL, FALSE);
}

static void RepaintRect(const RECT& r)
{
    if (IsRectEmpty(&r)) return;   // a region with no hover/press visuals (see kNoVisual)
    RECT x = r;
    InflateRect(&x, S(14), S(14));
    InvalidateRect(g_hMain, &x, FALSE);
}

static bool InFilter(const Game& g, int f)
{
    switch (f)
    {
    case F_FAV:      return g.favorite;
    case F_RECENT:   return g.lastPlayed > 0;
    case F_UNPLAYED: return g.playCount == 0;
    case F_MISSING:  return !CanLaunch(g);
    }
    return true;
}

static int CountFilter(int f)
{
    int n = 0;
    for (size_t i = 0; i < g_games.size(); ++i) if (InFilter(g_games[i], f)) ++n;
    return n;
}

// Case-insensitive substring test; `q` is already lower-case. Avoids the four lower-cased
// string copies per game that every keystroke in the search box used to make.
static inline wchar_t LowerCh(wchar_t c)
{
    return c < 128 ? (c >= L'A' && c <= L'Z' ? (wchar_t)(c + 32) : c)
                   : (wchar_t)(UINT_PTR)CharLowerW((LPWSTR)(UINT_PTR)c);
}
static bool ContainsLower(const std::wstring& hay, const std::wstring& q)
{
    const size_t n = hay.size(), m = q.size();
    if (m > n) return false;
    for (size_t i = 0; i + m <= n; ++i)
    {
        size_t k = 0;
        while (k < m && LowerCh(hay[i + k]) == q[k]) ++k;
        if (k == m) return true;
    }
    return false;
}

static bool Matches(const Game& g, const std::wstring& q)
{
    if (q.empty()) return true;
    return ContainsLower(g.name, q) || ContainsLower(g.genre, q) ||
           ContainsLower(g.developer, q) || ContainsLower(g.notes, q);
}

static void RebuildView()
{
    if (g_set.filter == F_MISSING && CountFilter(F_MISSING) == 0) g_set.filter = F_ALL;
    std::wstring q = Lower(Trim(GetText(g_hSearch)));
    std::vector<unsigned> prevUids;
    prevUids.swap(g_viewUids);
    g_view.clear();
    for (int i = 0; i < (int)g_games.size(); ++i)
        if (InFilter(g_games[i], g_set.filter) && Matches(g_games[i], q)) g_view.push_back(i);

    int mode = g_set.filter == F_RECENT ? SORT_RECENT : g_set.sortMode;
    std::sort(g_view.begin(), g_view.end(), [mode](int a, int b) -> bool
    {
        const Game& A1 = g_games[a];
        const Game& B1 = g_games[b];
        if (mode == SORT_RECENT && A1.lastPlayed != B1.lastPlayed) return A1.lastPlayed > B1.lastPlayed;
        if (mode == SORT_PLAYTIME && A1.playSeconds != B1.playSeconds) return A1.playSeconds > B1.playSeconds;
        if (mode == SORT_ADDED && A1.added != B1.added) return A1.added > B1.added;
        if (A1.favorite != B1.favorite && mode == SORT_NAME) return A1.favorite;   // favourites first
        int n = lstrcmpiW(A1.name.c_str(), B1.name.c_str());
        return n != 0 ? n < 0 : a < b;
    });
    if (FindGame(g_selUid) < 0) g_selUid = 0;
    g_viewUids.clear();
    for (size_t i = 0; i < g_view.size(); ++i) g_viewUids.push_back(g_games[g_view[i]].uid);
    BeginViewTransition(prevUids);
    Repaint();
}

// ===========================================================================
// Layout
// ===========================================================================

struct GridGeom { RECT view; int cw, ch, titleH, gapX, gapY, cols, cellW, cellH, contentH; };

static GridGeom ComputeGrid()
{
    GridGeom G;
    int side = g_rail ? S(22) : S(32);
    SetRect(&G.view, g_rcGrid.left + side, g_rcGrid.top + (g_shortH ? S(70) : S(86)), g_rcGrid.right - S(22), g_rcGrid.bottom);
    G.cw = S(kCoverSizes[g_set.coverSize][0]);
    G.ch = S(kCoverSizes[g_set.coverSize][1]);
    G.titleH = g_set.showTitles ? S(48) : 0;
    int minGap = S(24), vw = G.view.right - G.view.left;
    G.cols = std::max(1, (vw + minGap) / (G.cw + minGap));
    G.gapX = G.cols > 1 ? std::min(S(48), (vw - G.cols * G.cw) / (G.cols - 1)) : 0;
    G.gapY = S(26);
    G.cellW = G.cw + G.gapX;
    G.cellH = G.ch + G.titleH + G.gapY;
    int n = (int)g_view.size(), rows = (n + G.cols - 1) / G.cols;
    G.contentH = rows ? rows * G.cellH - G.gapY + S(8) + S(28) : 0;
    return G;
}

static RECT CardCoverRect(const GridGeom& G, int index, float scroll)
{
    int c = index % G.cols, r = index / G.cols;
    int x = G.view.left + c * G.cellW, y = G.view.top + S(8) + r * G.cellH - (int)scroll;
    RECT rc = { x, y, x + G.cw, y + G.ch };
    return rc;
}

static void BeginViewTransition(const std::vector<unsigned>& prevUids)
{
    g_viewAnim.clear();
    if (!MotionOn() || !g_hMain || prevUids == g_viewUids) return;
    const float prevE = ViewAnimEase();    // 1 here: the map was just cleared; kept for clarity
    (void)prevE;
    GridGeom G = ComputeGrid();
    std::map<unsigned, std::pair<float, float> > oldPos;     // uid -> where it was drawn (content coords)
    for (size_t i = 0; i < prevUids.size(); ++i)
    {
        RECT r = CardCoverRect(G, (int)i, 0.0f);
        oldPos[prevUids[i]] = std::make_pair((float)r.left, (float)r.top);
    }
    for (size_t i = 0; i < g_viewUids.size(); ++i)
    {
        RECT r = CardCoverRect(G, (int)i, 0.0f);
        std::map<unsigned, std::pair<float, float> >::iterator o = oldPos.find(g_viewUids[i]);
        ViewAnimEntry e;
        if (o == oldPos.end()) { e.dx = e.dy = 0.0f; e.fresh = true; }
        else
        {
            e.dx = o->second.first - r.left; e.dy = o->second.second - r.top; e.fresh = false;
            if (std::fabs(e.dx) < 1.0f && std::fabs(e.dy) < 1.0f) continue;      // didn't move
        }
        g_viewAnim[g_viewUids[i]] = e;
    }
    g_viewAnimStart = GetTickCount();
    if (!g_viewAnim.empty()) SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
}

static bool PanelVisible()
{
    return g_set.panelMode == PANEL_ALWAYS || (g_set.panelMode == PANEL_SELECTED && GameByUid(g_selUid) != NULL);
}

static void Layout(int W, int H)
{
    bool panel = PanelVisible();
    g_rail = W < S(panel ? WIDE_W : 760);   // without the panel there's room for the full sidebar sooner
    g_shortH = H < S(TALL_H);
    int sideW = g_rail ? S(RAIL_W) : S(SIDEBAR_W);
    int panelW = !panel ? 0 : (W < S(WIDE_W) ? S(PANEL_W_S) : S(PANEL_W));
    SetRect(&g_rcTitle, 0, 0, W, S(TITLE_H));
    SetRect(&g_rcSide, 0, S(TITLE_H), sideW, H);
    SetRect(&g_rcPanel, W - panelW, S(TITLE_H), W, H);
    SetRect(&g_rcGrid, g_rcSide.right, S(TITLE_H), g_rcPanel.left, H);

    int bw = S(46);
    SetRect(&g_rcClose, W - bw, 0, W, S(TITLE_H));
    SetRect(&g_rcMax, W - 2 * bw, 0, W - bw, S(TITLE_H));
    SetRect(&g_rcMin, W - 3 * bw, 0, W - 2 * bw, S(TITLE_H));

    int sh = S(34), sy = (S(TITLE_H) - sh) / 2;
    int sx = g_rcGrid.left + (g_rail ? S(20) : S(28));
    int sw = std::min(S(460), (int)g_rcMin.left - S(24) - sx);
    SetRect(&g_rcSearch, sx, sy, sx + sw, sy + sh);
    MoveWindow(g_hSearch, g_rcSearch.left + S(36), sy + (sh - g_bodyFontH) / 2,
               sw - S(36) - S(62), g_bodyFontH, FALSE);
}

static void Relayout()
{
    if (!g_hMain) return;
    RECT rc;
    GetClientRect(g_hMain, &rc);
    Layout(rc.right, rc.bottom);
    InvalidateRect(g_hMain, NULL, FALSE);
    if (g_hSearch) InvalidateRect(g_hSearch, NULL, TRUE);
}

static void SyncPanel()
{
    bool shown = g_rcPanel.right > g_rcPanel.left;
    if (shown != PanelVisible()) Relayout();
}

// ===========================================================================
// Hot regions (immediate-mode hit testing)
// ===========================================================================

// Pass as `vis` for regions that look the same hovered or pressed. Without it, moving the
// mouse through the gap between two cards repainted the entire grid, every frame of the
// hover animation included.
static const RECT kNoVisual = { 0, 0, 0, 0 };

static void AddHot(const RECT& r, int id, int data = 0, bool hand = true, const RECT* vis = NULL)
{
    Hot h;
    h.r = r;
    h.vis = vis ? *vis : r;
    h.id = id;
    h.data = data;
    h.hand = hand;
    g_hots.push_back(h);
}

static void AddHotClipped(const RECT& r, const RECT& clip, int id, int data = 0, bool hand = true, const RECT* vis = NULL)
{
    RECT x;
    if (IntersectRect(&x, &r, &clip)) AddHot(x, id, data, hand, vis ? vis : &r);
}

static const Hot* HotAt(POINT p)
{
    for (int i = (int)g_hots.size() - 1; i >= 0; --i)
        if (PtInRect(&g_hots[i].r, p)) return &g_hots[i];
    return NULL;
}

static bool Hovered(int id, int data = 0) { return g_hoverId == id && g_hoverData == data; }
static bool Pressed(int id, int data = 0) { return g_pressId == id && g_pressData == data && Hovered(id, data); }

// The launcher behind a sheet stops reacting to the mouse, so don't leave whatever opened
// the sheet frozen in its hovered look.
static bool g_syncHover = false;   // look up what is under the mouse again after the next paint
static void DropHover()
{
    g_hoverId = H_NONE;
    g_hoverData = -1;
}
