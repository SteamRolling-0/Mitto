// ===========================================================================
// Actions
// ===========================================================================

static void ShowToast(const std::wstring& text, bool error)
{
    g_toast = text;
    g_toastError = error;
    g_toastStart = GetTickCount();
    g_toastLife = error ? 4200 : 2800;
    if (g_hMain)
    {
        SetTimer(g_hMain, TIMER_TOAST, g_toastLife, NULL);
        SetTimer(g_hMain, TIMER_ANIM, 15, NULL);      // drives the fade/slide in and out
        Repaint();
    }
}

static void StartScrollAnim() { SetTimer(g_hMain, TIMER_SCROLL, 15, NULL); }

static void ScrollTo(Scroller& s, float target)
{
    float maxS = (float)std::max(0, s.content - s.view);
    s.target = target < 0 ? 0 : (target > maxS ? maxS : target);
    StartScrollAnim();
}

static int ViewIndexOf(unsigned uid)
{
    for (size_t i = 0; i < g_view.size(); ++i) if (g_games[g_view[i]].uid == uid) return (int)i;
    return -1;
}

static void EnsureVisible(unsigned uid)
{
    int i = ViewIndexOf(uid);
    if (i < 0) return;
    GridGeom G = ComputeGrid();
    int rowTop = S(8) + (i / G.cols) * G.cellH;
    int rowBottom = rowTop + G.ch + G.titleH + S(8);
    int viewH = g_rcGrid.bottom - G.view.top;
    // ScrollTo() clamps to the scroll range. That was last set by a paint, i.e. before
    // whatever just changed the grid (a game added, a new cover size, the panel toggled).
    g_gridScroll.content = G.contentH;
    g_gridScroll.view = viewH;
    if (rowTop - S(8) < g_gridScroll.target) ScrollTo(g_gridScroll, (float)(rowTop - S(8)));
    else if (rowBottom > g_gridScroll.target + viewH) ScrollTo(g_gridScroll, (float)(rowBottom - viewH + S(16)));
}

static void Select(unsigned uid)
{
    if (g_selUid != uid)
    {
        g_selUid = uid;
        g_panelScroll.pos = g_panelScroll.target = 0;
    }
    SyncPanel();                 // the grid may have just got wider or narrower
    if (uid) EnsureVisible(uid);
    Repaint();
}

static DWORD WINAPI WaitForGameThread(LPVOID p)
{
    RunningGame* rg = (RunningGame*)p;
    WaitForSingleObject(rg->proc, INFINITE);
    PostMessageW(g_hMain, WM_APP_EXITED, rg->uid, 0);
    delete rg;
    return 0;
}

static void LaunchGame(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    g->launchState = -1;   // decide on a fresh look, not on a cached answer
    if (!CanLaunch(*g))
    {
        ShowToast(L"Can't find " + FileNameOf(g->exe) + L" - use Edit to fix the path.", true);
        return;
    }
    if (IsRunning(uid))
    {
        ShowToast(g->name + L" is already running.");
        return;
    }
    std::wstring dir = g->workDir;
    if (dir.empty() && !IsUri(g->exe)) dir = DirOf(g->exe);

    SHELLEXECUTEINFOW sei;
    ZeroMemory(&sei, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = g_hMain;
    sei.lpVerb = L"open";
    sei.lpFile = g->exe.c_str();
    sei.lpParameters = g->args.empty() ? NULL : g->args.c_str();
    sei.lpDirectory = dir.empty() ? NULL : dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei))
    {
        DWORD err = GetLastError();
        if (err == ERROR_CANCELLED) { ShowToast(L"Launch cancelled.", true); return; }
        wchar_t* msg = NULL;
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       NULL, err, 0, (LPWSTR)&msg, 0, NULL);
        std::wstring why = msg ? Trim(msg) : L"error " + ToWStr(err);
        if (msg) LocalFree(msg);
        ShowToast(L"Couldn't start " + g->name + L": " + why, true);
        return;
    }

    g->playCount++;
    g->lastPlayed = Now();
    if (sei.hProcess)
    {
        RunningGame rg = { uid, sei.hProcess, Now() };
        g_running.push_back(rg);
        RunningGame* copy = new RunningGame(rg);
        HANDLE th = CreateThread(NULL, 0, WaitForGameThread, copy, 0, NULL);
        if (th) CloseHandle(th);
        else delete copy;
        SetTimer(g_hMain, TIMER_CLOCK, 30000, NULL);
    }
    SaveGames();
    RebuildView();
    ShowToast(L"Launching " + g->name);
    if (g_set.minimizeOnPlay && sei.hProcess)
    {
        g_minimizedForGame = true;
        ShowWindow(g_hMain, SW_MINIMIZE);
    }
}

static void OnGameExited(unsigned uid)
{
    for (size_t i = 0; i < g_running.size(); ++i)
    {
        if (g_running[i].uid != uid) continue;
        long long secs = Now() - g_running[i].start;
        CloseHandle(g_running[i].proc);
        g_running.erase(g_running.begin() + i);
        Game* g = GameByUid(uid);
        if (g)
        {
            g->playSeconds += secs;
            SaveGames();
            ShowToast(L"Finished " + g->name + L"  |  played " + FormatDuration(secs));
        }
        break;
    }
    if (g_running.empty()) KillTimer(g_hMain, TIMER_CLOCK);
    if (g_minimizedForGame && g_running.empty())
    {
        g_minimizedForGame = false;
        // Already brought back by hand: SW_RESTORE would un-maximise it.
        if (IsIconic(g_hMain)) ShowWindow(g_hMain, SW_RESTORE);
        SetForegroundWindow(g_hMain);
    }
    Repaint();
}

static void AddGame(const std::wstring& exePath)
{
    Game g;
    if (!exePath.empty()) { g.exe = exePath; g.name = StemOf(exePath); }
    StartEditOverlay(g, true);
}

static void EditGame(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    StartEditOverlay(*g, false);
}

static void SetCoverFromFile(unsigned uid, const std::wstring& path)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    Bitmap32 test;
    if (!LoadImageCover(path, 20, 30, test)) { ShowToast(L"That image couldn't be opened. Try a JPG, PNG or BMP.", true); return; }
    std::wstring rel = CopyCoverIntoLibrary(path, g->name);
    if (rel.empty()) { ShowToast(L"Couldn't copy the image into the covers folder.", true); return; }
    DeleteOwnedCover(g->cover);
    g->cover = rel;
    PurgeCovers(uid);
    SaveGames();
    Repaint();
    ShowToast(L"Cover updated for " + g->name);
}

static void ChangeCover(unsigned uid)
{
    std::wstring path;
    if (GameByUid(uid) && PickImage(g_hMain, path)) SetCoverFromFile(uid, path);
}

static void UseAutoCover(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g || g->cover.empty()) return;
    DeleteOwnedCover(g->cover);
    g->cover.clear();
    PurgeCovers(uid);
    SaveGames();
    Repaint();
    ShowToast(L"Using the automatic cover");
}

static void ToggleFavorite(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    g->favorite = !g->favorite;
    SaveGames();
    std::wstring name = g->name;
    bool fav = g->favorite;
    RebuildView();
    ShowToast(fav ? L"Added " + name + L" to favorites" : L"Removed " + name + L" from favorites");
}

static void DoRemove(unsigned uid)
{
    int i = FindGame(uid);
    if (i < 0) return;
    std::wstring name = g_games[i].name;
    int vi = ViewIndexOf(uid);
    DeleteOwnedCover(g_games[i].cover);
    PurgeCovers(uid);
    PurgeIcons(g_games[i]);
    g_games.erase(g_games.begin() + i);
    SaveGames();
    if (g_selUid == uid) { g_selUid = 0; g_panelScroll.pos = g_panelScroll.target = 0; }
    RebuildView();
    if (vi >= 0 && !g_view.empty()) g_selUid = g_games[g_view[std::min(vi, (int)g_view.size() - 1)]].uid;
    ShowToast(L"Removed " + name);
}

static void RemoveGame(unsigned uid)
{
    if (!GameByUid(uid)) return;
    if (g_set.confirmRemove)
    {
        DropHover();
        g_confirmUid = uid;
        g_overlay = OV_CONFIRM;
        g_overlayProgress = 0.0f;
        g_overlayStartTick = GetTickCount(); g_overlayClosing = false;
        SetTimer(g_hMain, TIMER_ANIM, 10, NULL);
        ShowWindow(g_hSearch, SW_HIDE);
        SetFocus(g_hMain);
        Repaint();
    }
    else DoRemove(uid);
}

static void ShowInFolder(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    if (FileExists(g->exe))
    {
        std::wstring args = L"/select,\"" + g->exe + L"\"";
        ShellExecuteW(g_hMain, L"open", L"explorer.exe", args.c_str(), NULL, SW_SHOWNORMAL);
    }
    else if (DirExists(DirOf(g->exe)))
        ShellExecuteW(g_hMain, L"open", DirOf(g->exe).c_str(), NULL, NULL, SW_SHOWNORMAL);
    else
        ShowToast(L"The game's directory could not be found.", true);
}

static void CopyText(const std::wstring& s)
{
    if (!OpenClipboard(g_hMain)) return;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem)
    {
        void* p = GlobalLock(mem);
        if (p)
        {
            memcpy(p, s.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        }
        else GlobalFree(mem);
    }
    CloseClipboard();
}

static void ShowGameMenu(unsigned uid, POINT screen, bool full)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    g_menuUid = uid;
    HMENU m = CreatePopupMenu();
    if (full)
    {
        AppendMenuW(m, MF_STRING | (CanLaunch(*g) ? 0 : MF_GRAYED), CMD_PLAY, L"Play\tEnter");
        AppendMenuW(m, MF_STRING, CMD_EDIT, L"Edit details...\tF2");
        AppendMenuW(m, MF_STRING, CMD_FAV, g->favorite ? L"Remove from favorites\tF" : L"Add to favorites\tF");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        SetMenuDefaultItem(m, CMD_PLAY, FALSE);
    }
    AppendMenuW(m, MF_STRING, CMD_COVER, L"Change cover...");
    AppendMenuW(m, MF_STRING | (g->cover.empty() ? MF_GRAYED : 0), CMD_COVER_AUTO, L"Use automatic cover");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (IsUri(g->exe) ? MF_GRAYED : 0), CMD_FOLDER, L"Show in folder");
    AppendMenuW(m, MF_STRING, CMD_COPY, L"Copy executable path");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CMD_REMOVE, L"Remove from library...\tDel");
    TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON, screen.x, screen.y, 0, g_hMain, NULL);
    DestroyMenu(m);
}

static void ShowSortMenu(const RECT& anchor)
{
    POINT pt = { anchor.left, anchor.bottom + S(6) };
    ClientToScreen(g_hMain, &pt);
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < SORT_COUNT; ++i)
        AppendMenuW(m, MF_STRING | (i == g_set.sortMode ? MF_CHECKED : 0) | (g_set.filter == F_RECENT ? MF_GRAYED : 0),
                    CMD_SORT_FIRST + i, kSortNames[i]);
    TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, g_hMain, NULL);
    DestroyMenu(m);
}

static void OpenSettings()
{
    DropHover();
    g_overlay = OV_SETTINGS;
    g_overlayProgress = 0.0f;
    g_overlayStartTick = GetTickCount(); g_overlayClosing = false;
    SetTimer(g_hMain, TIMER_ANIM, 10, NULL);
    ShowWindow(g_hSearch, SW_HIDE);
    SetFocus(g_hMain);
    Repaint();
}

static void FinishCloseOverlay()
{
    g_overlayClosing = false;
    g_overlay = OV_NONE;
    g_confirmUid = 0;
    g_syncHover = true;
    UpdateSearchVisibility();
    Repaint();
}

// Settings and the remove-confirmation fade out (the Add/Edit dialog owns native controls and
// still closes immediately). Everything stays in place during the ~140 ms fade; clicks and keys
// are ignored because the overlay is still up.
static void CloseOverlay()
{
    if (g_overlayClosing) return;
    if (MotionOn() && (g_overlay == OV_SETTINGS || g_overlay == OV_CONFIRM) && g_overlayProgress > 0.0f)
    {
        g_overlayClosing = true;
        g_overlayCloseTick = GetTickCount();
        g_overlayCloseFrom = g_overlayProgress;
        SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
        return;
    }
    FinishCloseOverlay();
}

// Which cached covers a settings change makes stale. Covers are cached per size, so a new
// cover size needs nothing; images are only re-decoded when the card colour behind them changes.
enum StaleCovers { COVERS_KEEP, COVERS_GENERATED, COVERS_ALL };
static void SettingsChanged(StaleCovers stale)
{
    ApplyTheme();
    if (stale == COVERS_ALL) ClearCovers();
    else if (stale == COVERS_GENERATED) ClearAutoCovers();
    SaveSettings();
    UpdateWindowIcon();
    if (g_hSearch) InvalidateRect(g_hSearch, NULL, TRUE);
    Repaint();
}

// While the hue is being dragged. The taskbar icon and the generated covers follow in
// FinishHueDrag(); rebuilding the icon for every mouse move made the slider lag.
static void PreviewCustomAccent()
{
    ApplyTheme();
    if (g_hSearch) InvalidateRect(g_hSearch, NULL, TRUE);
    Repaint();
}
static void SetCustomHueAtX(int x)
{
    int width = g_accentSlider.right - g_accentSlider.left;
    if (width <= 1) return;
    int offset = ClampI(x - g_accentSlider.left, 0, width - 1);
    double hue = 360.0 * (double)offset / (double)width;
    int color = (int)ToDw(HueColor(hue));
    if (g_set.accent == ACCENT_COUNT && g_set.customAccent == color) return;
    g_set.customAccent = color;
    g_set.accent = ACCENT_COUNT;
    PreviewCustomAccent();
}
static void FinishHueDrag()
{
    g_accentDrag = false;
    SettingsChanged(COVERS_GENERATED);
}

static void ToggleFullscreen()
{
    DWORD style = GetWindowLongW(g_hMain, GWL_STYLE);
    if (!g_fullscreen)
    {
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        g_wpPrev.length = sizeof(g_wpPrev);
        if (GetWindowPlacement(g_hMain, &g_wpPrev) &&
            GetMonitorInfoW(MonitorFromWindow(g_hMain, MONITOR_DEFAULTTOPRIMARY), &mi))
        {
            g_fullscreen = true;
            SetWindowLongW(g_hMain, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(g_hMain, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    }
    else
    {
        g_fullscreen = false;
        SetWindowLongW(g_hMain, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(g_hMain, &g_wpPrev);
        SetWindowPos(g_hMain, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
}

// Header button / Ctrl+I: hide the panel, or bring it back in the mode it was in.
static void TogglePanel()
{
    if (PanelVisible())
    {
        if (g_set.panelMode != PANEL_HIDDEN) g_set.panelPrev = g_set.panelMode;
        g_set.panelMode = PANEL_HIDDEN;
    }
    else
    {
        g_set.panelMode = g_set.panelPrev == PANEL_ALWAYS ? PANEL_ALWAYS : PANEL_SELECTED;
        if (g_set.panelMode == PANEL_SELECTED && !GameByUid(g_selUid))
        {
            if (g_view.empty()) g_set.panelMode = PANEL_ALWAYS;   // nothing to select: show the overview
            else g_selUid = g_games[g_view[0]].uid;
        }
    }
    SaveSettings();
    Relayout();
    EnsureVisible(g_selUid);
}

static void OnClick(int id, int data, POINT pt)
{
    switch (id)
    {
    case H_ADD: case H_EMPTY_ADD: AddGame(L""); break;
    case H_NAV:
        g_set.filter = data;
        g_gridScroll.pos = g_gridScroll.target = 0;
        SaveSettings();
        RebuildView();
        break;
    case H_SETTINGS: OpenSettings(); break;
    case H_NOWPLAYING: Select((unsigned)data); break;
    case H_SORT:
    {
        for (size_t i = 0; i < g_hots.size(); ++i)
            if (g_hots[i].id == H_SORT) { ShowSortMenu(g_hots[i].r); break; }
        break;
    }
    case H_SIZE:
        if (g_set.coverSize != data) { g_set.coverSize = data; SettingsChanged(COVERS_KEEP); EnsureVisible(g_selUid); }
        break;
    case H_CARD: Select((unsigned)data); break;
    case H_CARD_PLAY: Select((unsigned)data); LaunchGame((unsigned)data); break;
    case H_CARD_FAV: ToggleFavorite((unsigned)data); break;
    case H_GRID_BG: Select(0); break;
    case H_CLEAR_SEARCH: SetWindowTextW(g_hSearch, L""); break;
    case H_P_PLAY: LaunchGame(g_selUid); break;
    case H_P_FAV: ToggleFavorite(g_selUid); break;
    case H_P_EDIT: EditGame(g_selUid); break;
    case H_P_FOLDER: ShowInFolder(g_selUid); break;
    case H_P_COVER: case H_P_SETCOVER: ChangeCover(g_selUid); break;
    case H_P_MORE:
    {
        POINT s = pt;
        ClientToScreen(g_hMain, &s);
        ShowGameMenu(g_selUid, s, false);
        break;
    }
    case H_P_RECENT: Select((unsigned)data); break;
    case H_PANEL_TOGGLE: TogglePanel(); break;
    case H_PANEL_CLOSE:
        if (g_set.panelMode == PANEL_SELECTED) Select(0);
        else TogglePanel();
        break;
    case H_SET_PANEL:
        g_set.panelMode = data;
        if (data != PANEL_HIDDEN) g_set.panelPrev = data;
        SettingsChanged(COVERS_KEEP);
        Relayout();
        break;
    case H_OV_BG: if (g_overlay == OV_SETTINGS || g_overlay == OV_CONFIRM) CloseOverlay(); break;
    case H_OV_CLOSE: case H_SET_DONE: CloseOverlay(); break;
    case H_SET_ACCENT: g_set.accent = data; SettingsChanged(COVERS_GENERATED); break;
    case H_SET_HUE:
    {
        int width = g_accentSlider.right - g_accentSlider.left;
        if (width > 0)
        {
            double hue = 360.0 * (double)ClampI(pt.x - g_accentSlider.left, 0, width) / width;
            g_set.customAccent = (int)ToDw(HueColor(hue));
            g_set.accent = ACCENT_COUNT;
            FinishHueDrag();
        }
        break;
    }
    case H_SET_THEME:
        if (g_set.theme != data) {
            g_set.theme = data; SettingsChanged(COVERS_ALL);
            g_themeFade = 150; SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
        }
        break;
    case H_SET_SIZE: g_set.coverSize = data; SettingsChanged(COVERS_KEEP); break;
    case H_SET_TOGGLE:
        if (data < 0 || data >= TOGGLE_COUNT) break;
        if (g_togglePosition[data] < 0.0f)
            g_togglePosition[data] = BehaviourToggleValue(data) ? 1.0f : 0.0f;
        SetBehaviourToggleValue(data, !BehaviourToggleValue(data));
        SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
        SettingsChanged(COVERS_KEEP);
        break;
    case H_SET_RESET:
    {
        Settings d;
        DefaultSettings(d);
        // Keep each switch aligned with the live value, then animate toward defaults.
        for (int i = 0; i < TOGGLE_COUNT; ++i)
            if (g_togglePosition[i] < 0.0f)
                g_togglePosition[i] = BehaviourToggleValue(i) ? 1.0f : 0.0f;
        d.winX = g_set.winX; d.winY = g_set.winY; d.winW = g_set.winW; d.winH = g_set.winH; d.winMax = g_set.winMax;
        d.filter = g_set.filter;
        g_set = d;
        SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
        SettingsChanged(COVERS_ALL);
        RebuildView();
        break;
    }
    case H_CONF_CANCEL: CloseOverlay(); break;
    case H_CONF_OK: { unsigned uid = g_confirmUid; CloseOverlay(); DoRemove(uid); break; }
    }
}
