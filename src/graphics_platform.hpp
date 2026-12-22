static void StyleBorderless(HWND h)
{
    static DwmSetAttrFn setAttr = NULL;
    static DwmExtendFn extend = NULL;
    static bool looked = false;
    if (!looked)
    {
        looked = true;
        HMODULE m = LoadLibraryW(L"dwmapi.dll");
        if (m)
        {
            FARPROC p1 = GetProcAddress(m, "DwmSetWindowAttribute");
            FARPROC p2 = GetProcAddress(m, "DwmExtendFrameIntoClientArea");
            setAttr = reinterpret_cast<DwmSetAttrFn>(reinterpret_cast<void*>(p1));
            extend = reinterpret_cast<DwmExtendFn>(reinterpret_cast<void*>(p2));
        }
    }
    if (extend)
    {
        int margins[4] = { 0, 0, 0, 1 };   // MARGINS: left, right, top, bottom
        extend(h, margins);
    }
    if (setAttr)
    {
        int corners = 2;                    // DWMWCP_ROUND
        setAttr(h, 33, &corners, sizeof(corners));
        BOOL dark = TRUE;
        setAttr(h, 20, &dark, sizeof(dark));   // DWMWA_USE_IMMERSIVE_DARK_MODE
    }
}

// Dark context menus on Windows 10 1809+ / 11 (undocumented uxtheme ordinals,
// only called on builds that have them).
static void EnableDarkMenus()
{
    typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW*);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (!nt) return;
    FARPROC pv = GetProcAddress(nt, "RtlGetVersion");
    RtlGetVersionFn getVer = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(pv));
    if (!getVer) return;
    OSVERSIONINFOW vi;
    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (getVer(&vi) != 0 || vi.dwMajorVersion < 10 || vi.dwBuildNumber < 17763) return;
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    typedef int (WINAPI *SetModeFn)(int);
    typedef void (WINAPI *FlushFn)(void);
    FARPROC p135 = GetProcAddress(ux, MAKEINTRESOURCEA(135));
    FARPROC p136 = GetProcAddress(ux, MAKEINTRESOURCEA(136));
    SetModeFn setMode = reinterpret_cast<SetModeFn>(reinterpret_cast<void*>(p135));
    FlushFn flush = reinterpret_cast<FlushFn>(reinterpret_cast<void*>(p136));
    if (setMode) setMode(2);   // ForceDark (on 1809 this is AllowDarkModeForApp(TRUE))
    if (flush) flush();
}

// ===========================================================================