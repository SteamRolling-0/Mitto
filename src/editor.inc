// ===========================================================================
// Add / Edit game dialog (borderless, dark, with a cover picker)
// ===========================================================================

struct DlgField
{
    const wchar_t* label;
    const wchar_t* helper;
    bool required;
    RECT labelRc, box, helperRc;
    HWND edit;
};

enum { DB_BROWSE_EXE = 1, DB_BROWSE_DIR, DB_COVER, DB_COVER_AUTO, DB_CANCEL, DB_SAVE, DB_CLOSE, DB_COVER_IMG };

struct DlgBtn { RECT r; int id; std::wstring label; int style; };

enum { ID_NAME = 200, ID_EXE, ID_ARGS, ID_DIR, ID_GENRE, ID_DEV, ID_NOTES };

struct EditDlgState
{
    Game working;
    Game* game;
    unsigned originalUid;
    int x, y;
    Game  preview;           // copy used to render the live cover preview
    bool  isNew, ok, done, missingConfirmed, compact, animating;
    int   width, height, hover, press, animX, animY, animStartY;
    DWORD animStartTick;
    HWND  hName, hExe, hArgs, hDir, hGenre, hDev, hNotes;
    std::vector<DlgField> fields;
    std::vector<DlgBtn> buttons;
    RECT  coverRc, captionRc, footer;
    std::wstring pendingCover;   // newly chosen image (absolute path)
    bool  coverCleared;
    std::wstring error;

    EditDlgState() : game(&working), originalUid(0), x(0), y(0), isNew(false), ok(false), done(false), missingConfirmed(false), compact(false), animating(false),
                     width(0), height(0), hover(0), press(0), animX(0), animY(0), animStartY(0), animStartTick(0),
                     hName(NULL), hExe(NULL), hArgs(NULL), hDir(NULL), hGenre(NULL),
                     hDev(NULL), hNotes(NULL), coverCleared(false)
    {
        SetRectEmpty(&coverRc);
        SetRectEmpty(&captionRc);
        SetRectEmpty(&footer);
    }
};

static HWND MakeEdit(HWND parent, int id, DWORD style)
{
    // Keep the EDIT hidden until the overlay has assigned its final
    // position. Showing it at the temporary 10x10 creation rectangle causes
    // Windows to retain an initial stale paint when the control is moved.
    HWND e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | style,
                             0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
    SendMessageW(e, WM_SETFONT, (WPARAM)g_fBody, TRUE);
    SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(1, 1));
    return e;
}

static HWND AddDlgField(HWND h, EditDlgState* st, const wchar_t* label, bool required, const wchar_t* helper,
                        int x, int y, int w, int boxH, int id, bool multiline)
{
    DlgField f;
    f.label = label;
    f.helper = helper;
    f.required = required;
    SetRect(&f.labelRc, x, y, x + w, y + S(18));
    SetRect(&f.box, x, y + S(24), x + w, y + S(24) + boxH);
    SetRect(&f.helperRc, x, f.box.bottom + S(6), x + w + S(110), f.box.bottom + S(24));
    if (multiline)
    {
        f.edit = MakeEdit(h, id, ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN);
        MoveWindow(f.edit, x + S(12), f.box.top + S(10), w - S(24), boxH - S(20), FALSE);
    }
    else
    {
        f.edit = MakeEdit(h, id, ES_AUTOHSCROLL);
        // Let the native edit control occupy the full inset area of the
        // custom-drawn field. A font-height-only child leaves a narrow,
        // visibly rectangular paint strip behind the text on some Windows
        // themes/DPI settings.
        MoveWindow(f.edit, x + S(12), f.box.top + (boxH - g_bodyFontH) / 2,
                   w - S(24), g_bodyFontH, FALSE);
    }
    st->fields.push_back(f);
    return f.edit;
}

static void AddDlgBtn(EditDlgState* st, int id, int x, int y, int w, int h, const wchar_t* label, int style)
{
    DlgBtn b;
    SetRect(&b.r, x, y, x + w, y + h);
    b.id = id;
    b.label = label;
    b.style = style;
    st->buttons.push_back(b);
}

static void BuildEditDlg(HWND h, EditDlgState* st)
{
    // Compact variant for small screens (800x600): smaller cover, no helper lines, tighter rows.
    const bool c = st->compact;
    const int W = c ? S(740) : S(820), pad = c ? S(22) : S(28);
    const int coverW = c ? S(150) : S(208), coverH = c ? S(185) : S(257);
    const int fx = pad + coverW + (c ? S(22) : S(30)), fw = W - fx - pad, half = (fw - S(16)) / 2;
    const int boxH = c ? S(36) : S(40), browseW = S(92), gap = S(10);
    const int rowPlain = S(24) + boxH + (c ? S(12) : S(18)), rowHelp = c ? rowPlain : rowPlain + S(22);
    const int notesH = c ? S(64) : S(92), footerH = c ? S(96) : S(104);
    int top = c ? S(64) : S(76);

    SetRect(&st->coverRc, pad, top, pad + coverW, top + coverH);
    SetRect(&st->captionRc, pad, st->coverRc.bottom + S(10), pad + coverW, st->coverRc.bottom + S(30));
    AddDlgBtn(st, DB_COVER, pad, st->captionRc.bottom + S(10), coverW, S(38), L"Choose image...", BS_SOFT);
    AddDlgBtn(st, DB_COVER_AUTO, pad, st->captionRc.bottom + S(54), coverW, S(32), L"Use automatic cover", BS_GHOST);

    int y = top;
    st->hName = AddDlgField(h, st, L"Name", true, NULL, fx, y, fw, boxH, ID_NAME, false);
    y += rowPlain;
    st->hExe = AddDlgField(h, st, L"Executable", true, c ? NULL : L"The file or link used to launch the game (.exe, .bat or steam://)",
                           fx, y, fw - browseW - gap, boxH, ID_EXE, false);
    AddDlgBtn(st, DB_BROWSE_EXE, fx + fw - browseW, y + S(24), browseW, boxH, L"Browse", BS_SOFT);
    y += rowHelp;
    st->hArgs = AddDlgField(h, st, L"Launch arguments", false, c ? NULL : L"Optional, e.g. -windowed", fx, y, half, boxH, ID_ARGS, false);
    st->hDir = AddDlgField(h, st, c ? L"Start in (optional)" : L"Start in", false, c ? NULL : L"Optional. Defaults to the executable's directory.",
                           fx + half + S(16), y, half - browseW - gap, boxH, ID_DIR, false);
    AddDlgBtn(st, DB_BROWSE_DIR, fx + fw - browseW, y + S(24), browseW, boxH, L"Browse", BS_SOFT);
    y += rowHelp;
    st->hGenre = AddDlgField(h, st, L"Genre", false, NULL, fx, y, half, boxH, ID_GENRE, false);
    st->hDev = AddDlgField(h, st, L"Developer", false, NULL, fx + half + S(16), y, half, boxH, ID_DEV, false);
    y += rowPlain;
    st->hNotes = AddDlgField(h, st, L"Notes", false, NULL, fx, y, fw, notesH, ID_NOTES, true);
    y += S(24) + notesH + (c ? S(16) : S(26));
    y = std::max(y, (int)st->captionRc.bottom + S(100));

    SetRect(&st->footer, 0, y, W, y + footerH);
    int by = y + footerH - S(48);
    AddDlgBtn(st, DB_SAVE, W - pad - S(140), by, S(140), S(40), st->isNew ? L"Add to library" : L"Save changes", BS_ACCENT);
    AddDlgBtn(st, DB_CANCEL, W - pad - S(140) - S(10) - S(100), by, S(100), S(40), L"Cancel", BS_SOFT);
    AddDlgBtn(st, DB_CLOSE, W - S(52), S(18), S(34), S(34), L"", BS_GHOST);

    st->width = W;
    st->height = y + footerH;

    const Game& g = *st->game;
    SetWindowTextW(st->hName, g.name.c_str());
    SetWindowTextW(st->hExe, g.exe.c_str());
    SetWindowTextW(st->hArgs, g.args.c_str());
    SetWindowTextW(st->hDir, g.workDir.c_str());
    SetWindowTextW(st->hGenre, g.genre.c_str());
    SetWindowTextW(st->hDev, g.developer.c_str());
    SetWindowTextW(st->hNotes, NormalizeNewlines(g.notes, true).c_str());
}

static void PaintEditDlg(HWND h, EditDlgState* st, Canvas& cv)
{
    RECT all = { 0, 0, st->width, st->height };
    DropShadow(cv, all, Sf(16), Sf(34), S(14), 150);
    FillRoundRect(cv, all, Sf(18), T.card);
    StrokeRoundRect(cv, all, Sf(18), 1.0f, T.line);
    const int pad = S(28);
    RECT t = { pad, S(20), st->width - S(80), S(56) };
    Text(cv, st->isNew ? L"Add a game" : L"Edit game", t, g_fH1, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // cover preview
    int kind = COVER_AUTO;
    FindCoverSource(st->preview, kind);
    const CoverEntry& ce = GetCover(st->preview, st->coverRc.right - st->coverRc.left, st->coverRc.bottom - st->coverRc.top);
    DropShadow(cv, st->coverRc, Sf(12), Sf(18), S(8), 150);
    DrawBitmap(cv, ce.img, st->coverRc.left, st->coverRc.top, Sf(12));
    if (st->hover == DB_COVER_IMG)
    {
        FadeRoundRect(cv, st->coverRc, Sf(12), C_BLACK, 130, 170);
        GlyphImage(cv, (st->coverRc.left + st->coverRc.right) * 0.5f, (st->coverRc.top + st->coverRc.bottom) * 0.5f - Sf(12), Sf(26), C_WHITE);
        RECT lr = { st->coverRc.left, (st->coverRc.top + st->coverRc.bottom) / 2 + S(10), st->coverRc.right, (st->coverRc.top + st->coverRc.bottom) / 2 + S(32) };
        Text(cv, L"Choose or drop an image", lr, g_fSmallSemi, C_WHITE, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    bool c = st->compact;
    std::wstring caption = !st->pendingCover.empty() ? (c ? L"New image (unsaved)" : L"New image - saved when you press Save")
                         : kind == COVER_CUSTOM ? L"Custom cover"
                         : kind == COVER_FOUND ? (c ? L"From the game folder" : L"Found in the game's folder")
                         : (c ? L"Automatic cover" : L"Generated from the game's icon");
    Text(cv, caption, st->captionRc, g_fSmall, T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    HWND focus = GetFocus();
    for (size_t i = 0; i < st->fields.size(); ++i)
    {
        const DlgField& f = st->fields[i];
        Text(cv, f.label, f.labelRc, g_fSmallSemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (f.required)
        {
            RECT a = f.labelRc;
            a.left += TextWidth(cv.dc, g_fSmallSemi, f.label) + S(3);
            Text(cv, L"*", a, g_fSmallSemi, A, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        bool foc = focus == f.edit;
        if (foc)
        {
            RECT halo = f.box;
            InflateRect(&halo, S(3), S(3));
            FillRoundRect(cv, halo, Sf(12), Mix(A, T.card, 0.72));
        }
        FillRoundRect(cv, f.box, Sf(9), T.base);
        StrokeRoundRect(cv, f.box, Sf(9), 1.0f, foc ? A : T.line);
        if (f.helper)
            Text(cv, f.helper, f.helperRc, g_fSmall, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    FillSolid(cv, st->footer, Mix(T.card, C_BLACK, 0.18));
    HLine(cv, st->footer.left, st->footer.right, st->footer.top, T.line);
    if (!st->error.empty())
    {
        // Give the validation message its own full-width row above the buttons.
        // This keeps it centred in the dialog rather than in the leftover space
        // to the left of Cancel and Save.
        RECT er = { pad, st->footer.top + S(5), st->width - pad, st->footer.top + S(40) };
        Text(cv, st->error, er, g_fSmallSemi, st->missingConfirmed ? C_GOLD : C_RED,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    bool hasCustom = !st->pendingCover.empty() || (kind == COVER_CUSTOM);
    for (size_t i = 0; i < st->buttons.size(); ++i)
    {
        const DlgBtn& b = st->buttons[i];
        bool enabled = b.id != DB_COVER_AUTO || hasCustom;
        bool hov = enabled && st->hover == b.id, prs = hov && st->press == b.id;
        COLORREF fill = 0xFFFFFFFF, text = T.text;
        if (b.style == BS_ACCENT) { fill = prs ? Mix(A, C_BLACK, 0.2) : hov ? Mix(A, C_WHITE, 0.12) : A; text = A_INK; }
        else if (b.style == BS_SOFT) { fill = prs ? Mix(T.raised, C_BLACK, 0.15) : hov ? Mix(T.raised, C_WHITE, 0.07) : T.raised; }
        else { if (hov) fill = T.raised; text = !enabled ? T.faint : hov ? T.text : T.muted; }
        if (fill != 0xFFFFFFFF) if (b.style == BS_ACCENT && enabled)
        {
            COLORREF top = Mix(A, C_WHITE, prs ? 0.18 : (hov ? 0.34 : 0.25));
            COLORREF bottom = Mix(A, C_BLACK, prs ? 0.30 : (hov ? 0.14 : 0.22));
            FillRoundRect(cv, b.r, Sf(10), top, 255, bottom, 2);
        }
        else if (fill != 0xFFFFFFFF) FillRoundRect(cv, b.r, Sf(10), fill);
        if (b.id == DB_CLOSE)
            GlyphClose(cv, (b.r.left + b.r.right) * 0.5f, (b.r.top + b.r.bottom) * 0.5f, Sf(11), hov ? T.text : T.muted, Sf(1.6f));
        else
            Text(cv, b.label, b.r, b.style == BS_GHOST ? g_fSmallSemi : g_fButton, text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    (void)h;
}

static int DlgButtonAt(EditDlgState* st, POINT p)
{
    if (PtInRect(&st->coverRc, p)) return DB_COVER_IMG;
    for (size_t i = 0; i < st->buttons.size(); ++i)
        if (PtInRect(&st->buttons[i].r, p)) return st->buttons[i].id;
    return 0;
}

static void DlgSetCover(HWND h, EditDlgState* st, const std::wstring& path)
{
    Bitmap32 test;
    if (!LoadImageCover(path, 20, 30, test))
    {
        st->error = L"The image could not be opened. Choose a JPG, PNG or BMP file.";
        InvalidateRect(h, NULL, FALSE);
        return;
    }
    st->pendingCover = path;
    st->coverCleared = false;
    st->preview.cover = path;
    st->error.clear();
    PurgeCovers(st->preview.uid);
    InvalidateRect(h, NULL, FALSE);
}

static bool PickImage(HWND owner, std::wstring& path)
{
    wchar_t buf[MAX_PATH * 4] = L"";
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Images (*.jpg;*.jpeg;*.png;*.bmp;*.gif)\0*.jpg;*.jpeg;*.png;*.bmp;*.gif\0All files (*.*)\0*.*\0\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrTitle = L"Select cover artwork (portrait images are recommended)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return false;
    path = buf;
    return true;
}

static bool BrowseForExe(HWND owner, std::wstring& path)
{
    wchar_t buf[MAX_PATH * 4] = L"";
    lstrcpynW(buf, path.c_str(), MAX_PATH * 4);
    std::wstring initialDir = DirOf(path);
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Programs (*.exe;*.bat;*.cmd)\0*.exe;*.bat;*.cmd\0All files (*.*)\0*.*\0\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrInitialDir = initialDir.empty() ? NULL : initialDir.c_str();
    ofn.lpstrTitle = L"Select the game's executable";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return false;
    path = buf;
    return true;
}

static bool BrowseForFolder(HWND owner, std::wstring& path)
{
    BROWSEINFOW bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = owner;
    bi.lpszTitle = L"Select the working directory for this game:";
    bi.ulFlags = BIF_RETURNONLYFSDIRS;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t buf[MAX_PATH] = L"";
    bool ok = SHGetPathFromIDListW(pidl, buf) != FALSE;
    IMalloc* m = NULL;
    if (SUCCEEDED(SHGetMalloc(&m)) && m) { m->Free(pidl); m->Release(); }
    if (ok) path = buf;
    return ok;
}

static void DlgSyncPreview(EditDlgState* st)
{
    std::wstring name = Trim(GetText(st->hName)), exe = CleanPath(GetText(st->hExe));
    st->preview.name = name.empty() ? StemOf(exe) : name;
    st->preview.exe = exe;
    st->preview.genre = Trim(GetText(st->hGenre));
    st->preview.developer = Trim(GetText(st->hDev));
    PurgeCovers(st->preview.uid);
    PurgeIcons(st->preview);
}

static bool AcceptEditDlg(HWND h, EditDlgState* st)
{
    std::wstring name = Trim(GetText(st->hName));
    std::wstring exe = CleanPath(GetText(st->hExe));
    std::wstring dir = CleanPath(GetText(st->hDir));

    if (exe.empty())
    {
        st->error = L"Choose the game's executable first.";
        SetFocus(st->hExe);
        InvalidateRect(h, NULL, FALSE);
        return false;
    }
    if (name.empty()) name = StemOf(exe);
    if (!st->missingConfirmed && ((!IsUri(exe) && !FileExists(exe)) || (!dir.empty() && !DirExists(dir))))
    {
        st->error = (!IsUri(exe) && !FileExists(exe)) ? L"The selected executable could not be found. Select Save again to keep this path."
                                                      : L"The selected working directory could not be found. Select Save again to keep this path.";
        st->missingConfirmed = true;
        InvalidateRect(h, NULL, FALSE);
        return false;
    }

    Game& g = *st->game;
    if (!st->pendingCover.empty())
    {
        std::wstring rel = CopyCoverIntoLibrary(st->pendingCover, name);
        if (rel.empty())
        {
            st->error = L"Couldn't copy the image into the launcher's covers folder.";
            InvalidateRect(h, NULL, FALSE);
            return false;
        }
        DeleteOwnedCover(g.cover);
        g.cover = rel;
    }
    else if (st->coverCleared)
    {
        DeleteOwnedCover(g.cover);
        g.cover.clear();
    }
    g.name = name;
    g.exe = exe;
    g.args = Trim(GetText(st->hArgs));
    g.workDir = dir;
    g.genre = Trim(GetText(st->hGenre));
    g.developer = Trim(GetText(st->hDev));
    g.notes = Trim(NormalizeNewlines(GetText(st->hNotes), false));
    return true;
}

static void DlgCommand(HWND h, EditDlgState* st, int id)
{
    switch (id)
    {
    case DB_BROWSE_EXE:
    {
        std::wstring path = CleanPath(GetText(st->hExe));
        if (BrowseForExe(h, path))
        {
            SetWindowTextW(st->hExe, path.c_str());
            if (Trim(GetText(st->hName)).empty()) SetWindowTextW(st->hName, StemOf(path).c_str());
            DlgSyncPreview(st);
            InvalidateRect(h, NULL, FALSE);
        }
        break;
    }
    case DB_BROWSE_DIR:
    {
        std::wstring path;
        if (BrowseForFolder(h, path)) SetWindowTextW(st->hDir, path.c_str());
        break;
    }
    case DB_COVER:
    case DB_COVER_IMG:
    {
        std::wstring path;
        if (PickImage(h, path)) DlgSetCover(h, st, path);
        break;
    }
    case DB_COVER_AUTO:
        st->pendingCover.clear();
        st->coverCleared = true;
        st->preview.cover.clear();
        PurgeCovers(st->preview.uid);
        InvalidateRect(h, NULL, FALSE);
        break;
    case DB_SAVE:
        if (AcceptEditDlg(h, st)) { st->ok = true; CloseEditOverlay(true); }
        break;
    case DB_CANCEL:
    case DB_CLOSE:
        CloseEditOverlay(false);
        break;
    }
}

static void PositionEditOverlay()
{
    if (!g_editDlg || !g_hMain) return;
    EditDlgState* st = g_editDlg;
    RECT rc;
    GetClientRect(g_hMain, &rc);
    st->x = (rc.right - st->width) / 2;
    int finalY = (rc.bottom - st->height) / 2;
    if (st->x < S(12)) st->x = S(12);
    if (finalY < S(12)) finalY = S(12);
    // Settings keeps its sheet stationary and fades it in. Do the same
    // here: moving this panel while invalidating only its current bounds leaves
    // the previous frame exposed underneath, producing visible trails/flicker.
    st->y = finalY;
    for (size_t i = 0; i < st->fields.size(); ++i)
    {
        DlgField& f = st->fields[i];
        int editX = st->x + f.box.left + S(12);
        int editY = st->y + f.box.top + (f.edit == st->hNotes ? S(10) : S(5));
        int editW = (f.box.right - f.box.left) - S(24);
        int editH = f.edit == st->hNotes ? (f.box.bottom - f.box.top) - S(20)
                                         : (f.box.bottom - f.box.top) - S(10);
        // Repaint the native EDIT immediately whenever its animated position
        // changes. Moving it with repaint disabled leaves stale pixels from its
        // previous location until focus or typing causes another paint.
        // Give EDIT enough vertical room for its complete font metrics and
        // native internal leading; a font-height-sized window clips its erase
        // and text bands on some Windows builds.
        if (f.edit != st->hNotes)
            editH = (f.box.bottom - f.box.top) - S(10);
        MoveWindow(f.edit, editX, editY, editW, editH, TRUE);
    }
}

static void PaintEditOverlay(Canvas& cv)
{
    if (!g_editDlg) return;
    EditDlgState* st = g_editDlg;
    RECT all = { cv.ox, cv.oy, cv.ox + cv.w, cv.oy + cv.h };
    Shade(cv, all, C_BLACK, 118);
    const int margin = S(56);
    RECT local = { -margin, -margin, st->width + margin, st->height + margin };
    Canvas sheet(NULL, local, st->x - margin, st->y - margin);
    if (!sheet.px || !cv.px) return;
    // Seed the off-screen sheet with the already-dimmed launcher pixels so
    // rounded corners and the shadow blend cleanly into the real backdrop.
    RECT sheetScreen = { st->x - margin, st->y - margin,
                         st->x + st->width + margin, st->y + st->height + margin };
    RECT overlap = {
        std::max<LONG>(sheetScreen.left, (LONG)cv.ox),
        std::max<LONG>(sheetScreen.top, (LONG)cv.oy),
        std::min<LONG>(sheetScreen.right, (LONG)cv.ox + (LONG)cv.w),
        std::min<LONG>(sheetScreen.bottom, (LONG)cv.oy + (LONG)cv.h)
    };
    if (overlap.right > overlap.left && overlap.bottom > overlap.top)
    {
        for (int y = overlap.top; y < overlap.bottom; ++y)
        {
            DWORD* dst = sheet.px + (size_t)(y - sheetScreen.top) * sheet.w + (overlap.left - sheetScreen.left);
            DWORD* src = cv.px + (size_t)(y - cv.oy) * cv.w + (overlap.left - cv.ox);
            memcpy(dst, src, (size_t)(overlap.right - overlap.left) * sizeof(DWORD));
        }
    }
    PaintEditDlg(g_hMain, st, sheet);
    RECT dst = {
        std::max<LONG>(sheetScreen.left, (LONG)cv.ox),
        std::max<LONG>(sheetScreen.top, (LONG)cv.oy),
        std::min<LONG>(sheetScreen.right, (LONG)cv.ox + (LONG)cv.w),
        std::min<LONG>(sheetScreen.bottom, (LONG)cv.oy + (LONG)cv.h)
    };
    if (dst.right <= dst.left || dst.bottom <= dst.top) return;
    float t = g_overlayProgress;
    float inv = 1.0f - t;
    float ease = 1.0f - inv * inv * inv;
    int alpha = (int)(255.0f * ease + 0.5f);
    unsigned invAlpha = 255u - (unsigned)alpha;
    if (!BlendCanvases(cv, dst.left, dst.top, dst.right - dst.left, dst.bottom - dst.top,
                       sheet, dst.left - st->x, dst.top - st->y, (BYTE)alpha))
    {
        for (int y = dst.top; y < dst.bottom; ++y)
        {
            DWORD* src = sheet.px + (size_t)(y - sheetScreen.top) * sheet.w + (dst.left - sheetScreen.left);
            DWORD* out = cv.px + (size_t)(y - cv.oy) * cv.w + (dst.left - cv.ox);
            for (int x = dst.left; x < dst.right; ++x, ++src, ++out)
            {
                unsigned rb = (((*src & 0x00FF00FFu) * (unsigned)alpha) +
                               ((*out & 0x00FF00FFu) * invAlpha)) >> 8;
                unsigned gg = (((*src & 0x0000FF00u) * (unsigned)alpha) +
                               ((*out & 0x0000FF00u) * invAlpha)) >> 8;
                *out = (rb & 0x00FF00FFu) | (gg & 0x0000FF00u);
            }
        }
    }
}

static void CloseEditOverlay(bool save)
{
    if (!g_editDlg) return;
    EditDlgState* st = g_editDlg;
    KillTimer(g_hMain, 5);
    if (save && st->ok)
    {
        if (st->isNew)
        {
            st->working.uid = g_nextUid++;
            st->working.added = Now();
            g_games.push_back(st->working);
            SaveGames();
            SetWindowTextW(g_hSearch, L"");
            if (!InFilter(st->working, g_set.filter)) g_set.filter = F_ALL;
            RebuildView();
            Select(st->working.uid);
            ShowToast(L"Added " + st->working.name + L" to your library", false);
        }
        else
        {
            Game* original = GameByUid(st->originalUid);
            if (original)
            {
                PurgeIcons(*original);
                *original = st->working;
                original->launchState = -1;   // the path may have changed
                PurgeCovers(st->originalUid);
                SaveGames();
                RebuildView();
                ShowToast(L"Changes saved", false);
            }
        }
    }
    for (size_t i = 0; i < st->fields.size(); ++i)
        if (st->fields[i].edit) DestroyWindow(st->fields[i].edit);
    PurgeCovers(st->preview.uid);
    delete st;
    g_editDlg = NULL;
    g_overlay = OV_NONE;
    g_overlayProgress = 1.0f;
    UpdateSearchVisibility();
    Repaint();
}

static LRESULT CALLBACK EditControlSubProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    // Native EDIT controls can leave themed/transparent erase bands behind
    // when hosted over the alpha-composited custom dialog. Paint their entire
    // client area ourselves with the exact field colour before every text paint.
    if (msg == WM_ERASEBKGND)
    {
        HDC dc = (HDC)wp;
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, g_brBase ? g_brBase : (HBRUSH)GetStockObject(BLACK_BRUSH));
        return 1;
    }
    if (msg == WM_KEYDOWN && g_editDlg)
    {
        int id = GetDlgCtrlID(h);
        if (wp == VK_ESCAPE) { CloseEditOverlay(false); return 0; }
        if (wp == VK_RETURN && id != ID_NOTES)
        {
            DlgCommand(g_hMain, g_editDlg, DB_SAVE);
            return 0;
        }
    }
    return CallWindowProcW(g_oldDlgEditProc, h, msg, wp, lp);
}

static void StartEditOverlay(const Game& source, bool isNew)
{
    if (g_editDlg) CloseEditOverlay(false);
    EditDlgState* st = new EditDlgState();
    st->working = source;
    st->game = &st->working;
    st->originalUid = isNew ? 0 : source.uid;
    st->isNew = isNew;
    st->preview = source;
    st->preview.uid = g_nextUid++;
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    RECT client;
    GetClientRect(g_hMain, &client);
    st->compact = (client.bottom - client.top) < S(740) || (client.right - client.left) < S(880);
    g_editDlg = st;
    BuildEditDlg(g_hMain, st);
    for (size_t i = 0; i < st->fields.size(); ++i)
    {
        if (!g_oldDlgEditProc)
            g_oldDlgEditProc = (WNDPROC)GetWindowLongPtrW(st->fields[i].edit, GWLP_WNDPROC);
        SetWindowLongPtrW(st->fields[i].edit, GWLP_WNDPROC, (LONG_PTR)EditControlSubProc);
    }
    g_overlay = OV_EDIT;
    g_overlayProgress = 0.0f;
    PositionEditOverlay();
    // Native EDIT children cannot be alpha blended with the GDI+ sheet.
    // Keep them hidden until the sheet completes the same fade/pop as Settings.
    st->animating = true;
    g_overlayStartTick = GetTickCount();
    SetTimer(g_hMain, TIMER_ANIM, 10, NULL);
    ShowWindow(g_hSearch, SW_HIDE);
    Repaint();
    // Paint the parent overlay and every child EDIT immediately. This avoids
    // leaving the controls' pre-layout/creation pixels visible on first show.
    RedrawWindow(g_hMain, NULL, NULL,
                 RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    // Focus is assigned after the entrance animation reveals the controls.
}
