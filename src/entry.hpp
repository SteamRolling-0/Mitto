// ===========================================================================
// Entry point
// ===========================================================================

static void EnableDpiAwareness()
{
    typedef BOOL (WINAPI *SetDpiAwareFn)(void);
    FARPROC p = GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDPIAware");
    SetDpiAwareFn fn = reinterpret_cast<SetDpiAwareFn>(reinterpret_cast<void*>(p));
    if (fn) fn();
}

static void CreateFonts()
{
    HDC dc = GetDC(NULL);
    g_dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    g_variableFont = FontExists(L"Segoe UI Variable Text") && FontExists(L"Segoe UI Variable Display");
    g_fBody      = MakeFont(10, FW_NORMAL);
    g_fBodySemi  = MakeFont(10, FW_SEMIBOLD);
    g_fSmall     = MakeFont(9, FW_NORMAL);
    g_fSmallSemi = MakeFont(9, FW_SEMIBOLD);
    g_fTiny      = MakeFont(7.5, FW_BOLD);
    g_fApp       = MakeFont(11, FW_SEMIBOLD, true);
    g_fH2        = MakeFont(13, FW_SEMIBOLD, true);
    g_fH1        = MakeFont(16, FW_BOLD, true);
    g_fTitle     = MakeFont(20, FW_BOLD, true);
    g_fStat      = MakeFont(14, FW_SEMIBOLD, true);
    g_fButton    = MakeFont(10.5, FW_SEMIBOLD);
    g_fTile      = MakeFont(12, FW_SEMIBOLD, true);
    dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, g_fBody);
    TEXTMETRICW tm;
    if (GetTextMetricsW(dc, &tm)) g_bodyFontH = tm.tmHeight;
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nShow)
{
    g_hInst = hInst;
    EnableDpiAwareness();

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    wchar_t exePath[MAX_PATH * 4] = L"";
    GetModuleFileNameW(NULL, exePath, MAX_PATH * 4);
    g_appDir = DirOf(exePath);
    g_dataPath = g_appDir + L"\\games.dat";
    g_iniPath = g_appDir + L"\\settings.ini";

    LoadSettings();
    RefreshSystemAnimations();
    CreateFonts();
    ApplyTheme();
    EnableDarkMenus();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = MainProc;
    wc.lpszClassName = L"GameLauncherMain";
    RegisterClassExW(&wc);
    // Restore the last window position if it's still on a screen.
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int w = std::min(S(1400), (int)(work.right - work.left) - S(40));
    int h = std::min(S(880), (int)(work.bottom - work.top) - S(40));
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;
    // Small screens (800x600, 1024x768): start maximised so nothing is wasted.
    bool smallScreen = (work.right - work.left) < S(1000) || (work.bottom - work.top) < S(700);
    bool maximise = g_set.winMax || (smallScreen && g_set.winW == 0);
    if (g_set.winW > 200 && g_set.winH > 200)
    {
        RECT saved = { g_set.winX, g_set.winY, g_set.winX + g_set.winW, g_set.winY + g_set.winH };
        if (MonitorFromRect(&saved, MONITOR_DEFAULTTONULL))
        {
            w = std::min(g_set.winW, (int)(work.right - work.left));
            h = std::min(g_set.winH, (int)(work.bottom - work.top));
        }
    }
    // Always open centred on the screen (keeping the last-used size).
    x = work.left + ((work.right - work.left) - w) / 2;
    y = work.top + ((work.bottom - work.top) - h) / 2;

    HWND hwnd = CreateWindowExW(0, L"GameLauncherMain", kAppTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                x, y, w, h, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;
    ShowWindow(hwnd, maximise ? SW_SHOWMAXIMIZED : nShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        if (msg.message == WM_KEYDOWN && GetActiveWindow() == hwnd)
        {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (msg.wParam == VK_F11) { ToggleFullscreen(); continue; }
            if (ctrl && msg.wParam == 'F' && g_overlay == OV_NONE)
            {
                ShowWindow(g_hSearch, SW_SHOW);
                SetFocus(g_hSearch);
                SendMessageW(g_hSearch, EM_SETSEL, 0, -1);
                InvalidateRect(hwnd, &g_rcTitle, FALSE);
                continue;
            }
            if (ctrl && msg.wParam == 'N') { PostMessageW(hwnd, WM_COMMAND, CMD_ADD, 0); continue; }
            if (ctrl && msg.wParam == VK_OEM_COMMA) { PostMessageW(hwnd, WM_COMMAND, CMD_SETTINGS, 0); continue; }
            if (ctrl && msg.wParam == 'I' && g_overlay == OV_NONE) { TogglePanel(); continue; }
            if (msg.wParam == VK_ESCAPE && g_overlay != OV_NONE)
            {
                if (g_editDlg) CloseEditOverlay(false);
                else CloseOverlay();
                continue;
            }
        }
        if (g_editDlg && IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
