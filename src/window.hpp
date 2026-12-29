// ===========================================================================
// Main window procedure
// ===========================================================================

// The area a settings / edit sheet (with its shadow) can touch. Used to invalidate just
// that region while the sheet animates instead of the whole window.
static bool OverlayDirtyRect(RECT& out)
{
    if (!g_hMain) return false;
    RECT client;
    GetClientRect(g_hMain, &client);
    RECT panel;
    const int margin = S(56);
    if (g_overlay == OV_EDIT && g_editDlg)
    {
        panel.left = g_editDlg->x;
        panel.top = g_editDlg->y;
        panel.right = panel.left + g_editDlg->width;
        panel.bottom = panel.top + g_editDlg->height;
    }
    else if (g_overlay == OV_SETTINGS)
    {
        panel = SheetRect(std::min(S(700), (int)(client.right - client.left) - S(24)),
                          g_shortH ? S(705) : S(988));
    }
    else return false;
    out.left   = std::max<LONG>(client.left,   (LONG)panel.left   - (LONG)margin);
    out.top    = std::max<LONG>(client.top,    (LONG)panel.top    - (LONG)margin);
    out.right  = std::min<LONG>(client.right,  (LONG)panel.right  + (LONG)margin);
    out.bottom = std::min<LONG>(client.bottom, (LONG)panel.bottom + (LONG)margin);
    return out.right > out.left && out.bottom > out.top;
}

static void UpdateHover(POINT p)
{
    const Hot* h = HotAt(p);
    int id = h ? h->id : H_NONE, data = h ? h->data : -1;
    if (id == g_hoverId && data == g_hoverData) return;
    for (size_t i = 0; i < g_hots.size(); ++i)
        if ((g_hots[i].id == g_hoverId && g_hots[i].data == g_hoverData) || (g_hots[i].id == id && g_hots[i].data == data))
            RepaintRect(g_hots[i].vis);
    g_hoverId = id;
    g_hoverData = data;
    if (id != H_NONE)
    {
        // Moving straight from one button to another used to leave the shared progress at 1,
        // so the new button snapped to fully lifted instead of easing in.
        if (id != g_buttonAnimId || data != g_buttonAnimData) g_buttonHoverProgress = 0.0f;
        g_buttonAnimId = id; g_buttonAnimData = data;
        if ((id == H_CARD || id == H_CARD_PLAY || id == H_CARD_FAV) && data >= 0 &&
            g_cardHover.find((unsigned)data) == g_cardHover.end())
            g_cardHover[(unsigned)data] = 0.0f;
    }
    SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
}

static void ClearHover()
{
    if (g_hoverId == H_NONE) return;
    for (size_t i = 0; i < g_hots.size(); ++i)
        if (g_hots[i].id == g_hoverId && g_hots[i].data == g_hoverData) RepaintRect(g_hots[i].vis);
    g_hoverId = H_NONE;
    g_hoverData = -1;
    SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
}

// Scrolling moves the content under a stationary mouse; without this the old card kept its
// hover highlight until the mouse moved.
static void SyncHoverToCursor()
{
    POINT p;
    if (g_drag || g_accentDrag || g_editDlg || GetCapture() || !GetCursorPos(&p) || WindowFromPoint(p) != g_hMain) return;
    ScreenToClient(g_hMain, &p);
    UpdateHover(p);
}

static void MoveSelection(int delta)
{
    if (g_view.empty()) return;
    int i = ViewIndexOf(g_selUid);
    int n = (int)g_view.size();
    if (i < 0) i = 0;
    else i = ClampI(i + delta, 0, n - 1);
    Select(g_games[g_view[i]].uid);
}

static void SetCaptionHover(int code)
{
    if (code == g_capHover) return;
    g_capHover = code;
    InvalidateRect(g_hMain, &g_rcTitle, FALSE);
}

static LRESULT CALLBACK SearchSubProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_KEYDOWN:
        if (wp == VK_DOWN || wp == VK_RETURN || wp == VK_TAB)
        {
            SetFocus(g_hMain);
            if (!g_view.empty() && (wp != VK_TAB || !g_selUid) && ViewIndexOf(g_selUid) < 0) Select(g_games[g_view[0]].uid);
            return 0;
        }
        if (wp == VK_ESCAPE)
        {
            if (GetWindowTextLengthW(h) > 0) SetWindowTextW(h, L"");
            else SetFocus(g_hMain);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wp == L'\r' || wp == 27 || wp == L'\t') return 0;   // no beep
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    {
        LRESULT r = CallWindowProcW(g_oldSearchProc, h, msg, wp, lp);
        InvalidateRect(h, NULL, TRUE);
        RepaintRect(g_rcSearch);
        if (msg == WM_KILLFOCUS && !g_set.showSearch && GetWindowTextLengthW(h) == 0) UpdateSearchVisibility();
        return r;
    }
    case WM_PAINT:
    {
        LRESULT r = CallWindowProcW(g_oldSearchProc, h, msg, wp, lp);
        if (GetWindowTextLengthW(h) == 0)
        {
            HDC dc = GetDC(h);
            RECT rc;
            GetClientRect(h, &rc);
            rc.left += 1;
            HGDIOBJ old = SelectObject(dc, g_fBody);
            SetTextColor(dc, T.faint);
            SetBkMode(dc, TRANSPARENT);
            DrawTextW(dc, L"Search your library", -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, old);
            ReleaseDC(h, dc);
        }
        return r;
    }
    }
    return CallWindowProcW(g_oldSearchProc, h, msg, wp, lp);
}

static LRESULT CALLBACK MainProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        g_hMain = h;
        StyleBorderless(h);
        g_hSearch = MakeEdit(h, 101, ES_AUTOHSCROLL);
        g_oldSearchProc = (WNDPROC)SetWindowLongPtrW(g_hSearch, GWLP_WNDPROC, (LONG_PTR)SearchSubProc);
        UpdateSearchVisibility();
        DragAcceptFiles(h, TRUE);
        LoadGames();
        RebuildView();
        UpdateWindowIcon();
        SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        return 0;
    }

    case WM_NCCALCSIZE:
        if (wp)
        {
            NCCALCSIZE_PARAMS* p = (NCCALCSIZE_PARAMS*)lp;
            if (IsZoomed(h) && !g_fullscreen)
            {
                int fx = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                int fy = GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                p->rgrc[0].left += fx;
                p->rgrc[0].right -= fx;
                p->rgrc[0].top += fy;
                p->rgrc[0].bottom -= fy;
            }
            return 0;
        }
        break;

    case WM_NCACTIVATE:
        return DefWindowProcW(h, msg, wp, -1);

    case WM_NCHITTEST:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &p);
        if (g_overlay == OV_EDIT) return HTCLIENT;
        RECT rc;
        GetClientRect(h, &rc);
        if (!IsZoomed(h) && !g_fullscreen)
        {
            int b = S(6);
            bool l = p.x < b, r = p.x >= rc.right - b, t = p.y < b, bt = p.y >= rc.bottom - b;
            if (t && l) return HTTOPLEFT;
            if (t && r) return HTTOPRIGHT;
            if (bt && l) return HTBOTTOMLEFT;
            if (bt && r) return HTBOTTOMRIGHT;
            if (l) return HTLEFT;
            if (r) return HTRIGHT;
            if (t) return HTTOP;
            if (bt) return HTBOTTOM;
        }
        if (PtInRect(&g_rcClose, p)) return HTCLOSE;
        if (PtInRect(&g_rcMax, p)) return HTMAXBUTTON;
        if (PtInRect(&g_rcMin, p)) return HTMINBUTTON;
        if (p.y < S(TITLE_H) && !(SearchShown() && PtInRect(&g_rcSearch, p)) && g_overlay == OV_NONE && !g_fullscreen) return HTCAPTION;
        return HTCLIENT;
    }

    case WM_NCMOUSEMOVE:
    {
        int code = (int)wp;
        SetCaptionHover(code == HTMINBUTTON || code == HTMAXBUTTON || code == HTCLOSE ? code : 0);
        ClearHover();
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE | TME_NONCLIENT, h, 0 };
        TrackMouseEvent(&t);
        if (g_capHover) return 0;
        break;
    }
    case WM_NCMOUSELEAVE:
        SetCaptionHover(0);
        g_capPressed = 0;
        return 0;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE)
        {
            g_capPressed = (int)wp;
            InvalidateRect(h, &g_rcTitle, FALSE);
            return 0;
        }
        break;
    case WM_NCLBUTTONUP:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE)
        {
            int code = (int)wp;
            bool fire = g_capPressed == code;
            g_capPressed = 0;
            InvalidateRect(h, &g_rcTitle, FALSE);
            if (fire)
            {
                if (code == HTMINBUTTON) ShowWindow(h, SW_MINIMIZE);
                else if (code == HTMAXBUTTON)
                {
                    if (g_fullscreen) ToggleFullscreen();
                    else ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
                }
                else PostMessageW(h, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        break;

    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
        {
            Layout(LOWORD(lp), HIWORD(lp));
            if (g_editDlg) PositionEditOverlay();
            Repaint();
            if (g_hSearch) InvalidateRect(g_hSearch, NULL, TRUE);
        }
        return 0;

    case WM_GETMINMAXINFO:
    {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(720);    // fits an 800x600 screen with room to spare
        mm->ptMinTrackSize.y = S(520);
        // Maximise exactly onto the work area (plus the hidden frame that WM_NCCALCSIZE
        // trims off), so the taskbar stays visible and nothing hangs off-screen.
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
        {
            int fx = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
            int fy = GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
            mm->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left - fx;
            mm->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top - fy;
            mm->ptMaxSize.x = (mi.rcWork.right - mi.rcWork.left) + 2 * fx;
            mm->ptMaxSize.y = (mi.rcWork.bottom - mi.rcWork.top) + 2 * fy;
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RefreshLaunchCache();
        ++g_coverClock;   // covers requested from here on are protected from eviction this frame
        BeginCoverBudget();
        g_coverPending = false;
        g_coverFade = false;
        {
            Canvas cv(hdc, ps.rcPaint, ps.rcPaint.left, ps.rcPaint.top);
            PaintScene(cv);
        }
        EndPaint(h, &ps);
        if (g_coverPending || g_coverFade) { g_coverNeedFull = g_coverPending; SetTimer(h, TIMER_COVERS, 16, NULL); }   // next frame of a deferred cover / fade
        if (g_syncHover) { g_syncHover = false; SyncHoverToCursor(); }
        return 0;
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hSearch)
        {
            SetTextColor((HDC)wp, T.text);
            SetBkColor((HDC)wp, T.raised);
            SetBkMode((HDC)wp, OPAQUE);
            return (LRESULT)g_brRaised;
        }
        if (g_editDlg)
        {
            // The edit controls are real child windows over a custom-painted
            // rounded field. Force an opaque, theme-matched background for
            // every native text-control paint so Windows cannot leave its
            // default/system-colour strips behind during repaint/focus changes.
            SetTextColor((HDC)wp, T.text);
            SetBkColor((HDC)wp, T.base);
            SetBkMode((HDC)wp, OPAQUE);
            return (LRESULT)g_brBase;
        }
        break;

    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == h)
        {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            if (g_editDlg)
            {
                POINT local = { p.x - g_editDlg->x, p.y - g_editDlg->y };
                SetCursor(LoadCursor(NULL, DlgButtonAt(g_editDlg, local) ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            const Hot* ht = HotAt(p);
            SetCursor(LoadCursor(NULL, ht && ht->hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_MOUSEMOVE:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        SetCaptionHover(0);
        if (g_editDlg)
        {
            DlgSetHover(g_editDlg, DlgButtonAt(g_editDlg, POINT{ p.x - g_editDlg->x, p.y - g_editDlg->y }));
            TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, h, 0 };
            TrackMouseEvent(&track);
            return 0;
        }
        if (g_accentDrag)
        {
            SetCustomHueAtX(p.x);
            return 0;
        }
        if (g_drag)
        {
            Scroller& s = g_drag == 1 ? g_gridScroll : g_panelScroll;
            float maxS = (float)std::max(0, s.content - s.view);
            float v = g_dragPos0 + (p.y - g_dragY0) * g_dragScale[g_drag - 1];
            s.pos = s.target = v < 0 ? 0 : (v > maxS ? maxS : v);
            InvalidateRect(h, g_drag == 1 ? &g_rcGrid : &g_rcPanel, FALSE);
            return 0;
        }
        UpdateHover(p);
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_editDlg) DlgSetHover(g_editDlg, 0);
        if (!g_drag) ClearHover();
        return 0;

    case WM_CAPTURECHANGED:
        // Capture taken away mid-drag or mid-click (Alt+Tab, a system dialog): the button-up
        // will never arrive, so end the gesture here. A normal release has already cleared these.
        if ((HWND)lp == h) return 0;
        if (g_accentDrag) FinishHueDrag();
        if (g_editDlg && g_editDlg->press) { InvalidateDlgItem(g_editDlg, g_editDlg->press); g_editDlg->press = 0; }
        if (g_drag || g_pressId != H_NONE)
        {
            g_drag = 0;
            g_pressId = H_NONE;
            g_pressData = -1;
            Repaint();
        }
        return 0;

    case WM_LBUTTONDOWN:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_editDlg)
        {
            EditDlgState* st = g_editDlg;
            POINT local = { p.x - st->x, p.y - st->y };
            st->press = DlgButtonAt(st, local);
            if (st->press) { SetCapture(h); InvalidateDlgItem(st, st->press); }
            for (size_t i = 0; i < st->fields.size(); ++i)
                if (PtInRect(&st->fields[i].box, local)) { SetFocus(st->fields[i].edit); break; }
            return 0;
        }
        if (SearchShown() && PtInRect(&g_rcSearch, p) && g_overlay == OV_NONE) { SetFocus(g_hSearch); return 0; }
        SetFocus(h);
        const Hot* ht = HotAt(p);
        if (!ht) return 0;
        if (ht->id == H_SET_HUE)
        {
            g_accentDrag = true;
            SetCapture(h);
            SetCustomHueAtX(p.x);
            return 0;
        }
        if (ht->id == H_GRID_THUMB || ht->id == H_PANEL_THUMB)
        {
            g_drag = ht->id == H_GRID_THUMB ? 1 : 2;
            g_dragY0 = p.y;
            g_dragPos0 = (g_drag == 1 ? g_gridScroll : g_panelScroll).pos;
            SetCapture(h);
            return 0;
        }
        g_pressId = ht->id;
        g_pressData = ht->data;
        SetCapture(h);
        RepaintRect(ht->vis);
        return 0;
    }
    case WM_LBUTTONUP:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_editDlg)
        {
            if (!g_editDlg->press) return 0;
            EditDlgState* st = g_editDlg;
            int id = st->press;
            st->press = 0;
            if (GetCapture() == h) ReleaseCapture();
            InvalidateDlgItem(st, id);
            POINT local = { p.x - st->x, p.y - st->y };
            if (DlgButtonAt(st, local) == id &&
                (id != DB_COVER_AUTO || !st->pendingCover.empty() || st->coverKind == COVER_CUSTOM))
                DlgCommand(h, st, id);   // may close the dialog: st is gone after this
            return 0;
        }
        if (g_accentDrag) { FinishHueDrag(); ReleaseCapture(); return 0; }
        if (g_drag) { g_drag = 0; ReleaseCapture(); Repaint(); return 0; }
        int id = g_pressId, data = g_pressData;
        g_pressId = H_NONE;
        g_pressData = -1;
        if (GetCapture() == h) ReleaseCapture();
        const Hot* ht = HotAt(p);
        if (id != H_NONE && ht && ht->id == id && ht->data == data) OnClick(id, data, p);
        Repaint();
        return 0;
    }
    case WM_LBUTTONDBLCLK:
    {
        if (g_editDlg) return 0;
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        const Hot* ht = HotAt(p);
        if (ht && ht->id == H_CARD) LaunchGame((unsigned)ht->data);
        else if (ht && ht->id == H_P_COVER) ChangeCover(g_selUid);
        else if (p.y < S(TITLE_H) && !PtInRect(&g_rcSearch, p)) ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
        else SendMessageW(h, WM_LBUTTONDOWN, wp, lp);
        return 0;
    }
    case WM_RBUTTONUP:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_overlay != OV_NONE) return 0;
        const Hot* ht = HotAt(p);
        unsigned uid = 0;
        if (ht && (ht->id == H_CARD || ht->id == H_CARD_PLAY || ht->id == H_CARD_FAV)) uid = (unsigned)ht->data;
        else if (PtInRect(&g_rcPanel, p)) uid = g_selUid;
        if (uid)
        {
            Select(uid);
            UpdateWindow(h);
            POINT s = p;
            ClientToScreen(h, &s);
            ShowGameMenu(uid, s, true);
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
    {
        if (g_overlay != OV_NONE) return 0;
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &p);
        float delta = -(float)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * S(110);
        Scroller& ws = PtInRect(&g_rcPanel, p) ? g_panelScroll : g_gridScroll;
        const float maxS = (float)std::max(0, ws.content - ws.view);
        const bool atTop = ws.target <= 0.5f && delta < 0, atEnd = ws.target >= maxS - 0.5f && delta > 0;
        if (MotionOn() && maxS > 0 && (atTop || atEnd))
        {
            // Still pushing against an end: stretch the content a little (rubber band) and let
            // the scroll timer ease it back.
            float pull = std::min((float)S(34), std::fabs(delta) * 0.22f) * (delta < 0 ? -1.0f : 1.0f);
            float lo = -(float)S(48), hi = maxS + S(48);
            ws.pos = std::max(lo, std::min(hi, ws.pos + pull));
            StartScrollAnim();
            InvalidateRect(h, &(&ws == &g_panelScroll ? g_rcPanel : g_rcGrid), FALSE);
        }
        else ScrollTo(ws, ws.target + delta);
        return 0;
    }

    case WM_KEYDOWN:
    {
        if (g_editDlg)
        {
            if (wp == VK_ESCAPE) CloseEditOverlay(false);
            else if (wp == VK_RETURN) DlgCommand(h, g_editDlg, DB_SAVE);
            return 0;
        }
        if (g_overlay != OV_NONE)
        {
            if (wp == VK_ESCAPE) CloseOverlay();
            else if (wp == VK_RETURN && g_overlay == OV_CONFIRM) { unsigned uid = g_confirmUid; CloseOverlay(); DoRemove(uid); }
            return 0;
        }
        switch (wp)
        {
        case VK_LEFT:  MoveSelection(-1); break;
        case VK_RIGHT: MoveSelection(1); break;
        case VK_UP:    MoveSelection(-g_gridCols); break;
        case VK_DOWN:  MoveSelection(g_gridCols); break;
        case VK_HOME:  if (!g_view.empty()) Select(g_games[g_view[0]].uid); break;
        case VK_END:   if (!g_view.empty()) Select(g_games[g_view.back()].uid); break;
        case VK_PRIOR: ScrollTo(g_gridScroll, g_gridScroll.target - g_gridScroll.view * 0.85f); break;
        case VK_NEXT:  ScrollTo(g_gridScroll, g_gridScroll.target + g_gridScroll.view * 0.85f); break;
        case VK_RETURN: LaunchGame(g_selUid); break;
        case VK_DELETE: RemoveGame(g_selUid); break;
        case VK_F2: case 'E': EditGame(g_selUid); break;
        case 'F': ToggleFavorite(g_selUid); break;
        case VK_TAB: SetFocus(g_hSearch); break;
        case VK_ESCAPE:
            if (GetWindowTextLengthW(g_hSearch) > 0) SetWindowTextW(g_hSearch, L"");
            else Select(0);
            break;
        }
        return 0;
    }

    case WM_COMMAND:
    {
        int id = LOWORD(wp);
        if (g_editDlg)
        {
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)
            {
                for (size_t i = 0; i < g_editDlg->fields.size(); ++i)
                    if (g_editDlg->fields[i].edit == (HWND)lp) InvalidateDlgRect(g_editDlg, g_editDlg->fields[i].box);
                return 0;
            }
            if (HIWORD(wp) == EN_CHANGE)
            {
                if (id == ID_EXE || id == ID_DIR) g_editDlg->missingConfirmed = false;
                if (!g_editDlg->error.empty())
                {
                    if (id == ID_EXE) g_editDlg->error.clear();
                    InvalidateDlgRect(g_editDlg, g_editDlg->footer);   // message text or colour
                }
                if (id == ID_NAME || id == ID_EXE || id == ID_GENRE || id == ID_DEV)
                    SetTimer(h, 5, 350, NULL);
                return 0;   // the EDIT control repaints itself
            }
            if (id == IDOK) { DlgCommand(h, g_editDlg, DB_SAVE); return 0; }
            if (id == IDCANCEL) { CloseEditOverlay(false); return 0; }
            return 0; // ignore launcher commands while the editor is modal
        }
        if (id == 101 && HIWORD(wp) == EN_CHANGE)
        {
            g_gridScroll.pos = g_gridScroll.target = 0;
            RebuildView();
            return 0;
        }
        if (id >= CMD_SORT_FIRST && id < CMD_SORT_FIRST + SORT_COUNT)
        {
            g_set.sortMode = id - CMD_SORT_FIRST;
            SaveSettings();
            RebuildView();
            return 0;
        }
        unsigned uid = g_menuUid ? g_menuUid : g_selUid;
        switch (id)
        {
        case CMD_PLAY: LaunchGame(uid); break;
        case CMD_EDIT: EditGame(g_selUid); break;     // also used by automation: edits the selection
        case CMD_COVER: ChangeCover(uid); break;
        case CMD_COVER_AUTO: UseAutoCover(uid); break;
        case CMD_FAV: ToggleFavorite(uid); break;
        case CMD_FOLDER: ShowInFolder(uid); break;
        case CMD_COPY:
        {
            Game* g = GameByUid(uid);
            if (g) { CopyText(g->exe); ShowToast(L"Path copied to clipboard"); }
            break;
        }
        case CMD_REMOVE: RemoveGame(uid); break;
        case CMD_ADD: AddGame(L""); break;
        case CMD_SETTINGS: OpenSettings(); break;
        case CMD_TOGGLE_PANEL: TogglePanel(); break;
        }
        g_menuUid = 0;
        return 0;
    }

    case WM_TIMER:
        if (wp == TIMER_COVERS)
        {
            KillTimer(h, TIMER_COVERS);
            if (g_coverNeedFull) InvalidateRect(h, NULL, FALSE);
            else InvalidateRect(h, &g_rcGrid, FALSE);      // a fade only touches the library grid
        }
        else if (wp == TIMER_TOAST)
        {
            KillTimer(h, TIMER_TOAST);
            g_toast.clear();
            Repaint();
        }
        else if (wp == TIMER_SCROLL)
        {
            bool moving = false;
            const float scrollK = EaseStep(FrameDtMs(g_scrollLastMs), 45.7f);   // = 0.28 per 15 ms frame
            Scroller* ss[2] = { &g_gridScroll, &g_panelScroll };
            for (int i = 0; i < 2; ++i)
            {
                Scroller& s = *ss[i];
                float d = s.target - s.pos;
                if (std::fabs(d) < 0.6f) { if (s.pos != s.target) { s.pos = s.target; InvalidateRect(h, i ? &g_rcPanel : &g_rcGrid, FALSE); } continue; }
                const int before = (int)s.pos;
                s.pos += d * scrollK;
                moving = true;
                if ((int)s.pos != before) InvalidateRect(h, i ? &g_rcPanel : &g_rcGrid, FALSE);
            }
            if (!moving)
            {
                KillTimer(h, TIMER_SCROLL);
                UpdateWindow(h);   // registers the hot regions where they ended up
                SyncHoverToCursor();
            }
        }
        else if (wp == TIMER_CLOCK) Repaint();
        else if (wp == 5 && g_editDlg)
        {
            KillTimer(h, 5);
            DlgSyncPreview(g_editDlg);
            RECT dirty;
            if (OverlayDirtyRect(dirty)) InvalidateRect(h, &dirty, FALSE);
        }
        else if (wp == TIMER_ANIM) {
            // Each tick used to end in Repaint(), i.e. a full-window invalidate, even for
            // a button hover that only moves one control by a pixel (about 7 full repaints
            // per hover change). Now every animation reports what it dirtied and only that
            // is invalidated.
            bool active = false, full = false, sheet = false, hoverAnim = false;
            const float dt = FrameDtMs(g_animLastMs);
            float hoverTarget = g_hoverId == H_NONE ? 0.0f : 1.0f;
            float hoverDelta = hoverTarget - g_buttonHoverProgress;
            if (std::fabs(hoverDelta) > 0.025f) {
                g_buttonHoverProgress += hoverDelta * EaseStep(dt, 22.9f);   // = 0.48 per 15 ms frame
                active = true;
                hoverAnim = true;
            } else if (g_buttonHoverProgress != hoverTarget) {
                g_buttonHoverProgress = hoverTarget;
                hoverAnim = true;      // one last frame at the settled value
            }
            if (g_themeFade > 0) { g_themeFade = std::max(0, g_themeFade - 18); active = true; full = true; }
            if (g_overlayClosing)
            {
                float t = MotionOn() ? (float)(GetTickCount() - g_overlayCloseTick) / 140.0f : 1.0f;
                if (t >= 1.0f) { FinishCloseOverlay(); full = true; }
                else
                {
                    g_overlayProgress = g_overlayCloseFrom * (1.0f - t);
                    if (g_overlay == OV_SETTINGS) sheet = true; else full = true;
                    active = true;
                }
            }
            else if (g_overlay != OV_NONE && g_overlayProgress < 1.0f) {
                if (g_overlay == OV_SETTINGS || g_overlay == OV_EDIT) sheet = true;
                else full = true;      // the confirm dialog fades the whole backdrop
                // Time-based easing stays smooth even when timer messages are delayed.
                float t = MotionOn() ? (float)(GetTickCount() - g_overlayStartTick) / 190.0f : 1.0f;
                if (t > 1.0f) t = 1.0f;
                g_overlayProgress = t;
                if (t >= 1.0f && g_editDlg && g_editDlg->animating) {
                    // Reveal editable controls only after the sheet is fully
                    // opaque, preventing the controls from floating above a
                    // partially faded dialog.
                    g_editDlg->animating = false;
                    for (size_t i = 0; i < g_editDlg->fields.size(); ++i) {
                        ShowWindow(g_editDlg->fields[i].edit, SW_SHOW);
                        UpdateWindow(g_editDlg->fields[i].edit);
                    }
                    SetFocus(g_editDlg->isNew && g_editDlg->working.exe.empty()
                             ? g_editDlg->hExe : g_editDlg->hName);
                }
                active = true;
            }
            for (int i = 0; i < TOGGLE_COUNT; ++i) if (g_togglePosition[i] >= 0.0f) {
                bool target = BehaviourToggleValue(i);
                float goal = target ? 1.0f : 0.0f;
                float d = goal - g_togglePosition[i];
                if (std::fabs(d) < 0.008f)
                {
                    if (g_togglePosition[i] != goal) { g_togglePosition[i] = goal; sheet = true; }
                }
                else { g_togglePosition[i] += d * EaseStep(dt, 36.1f); active = true; sheet = true; }   // = 0.34 per 15 ms
            }

            // Card hover: ease each card's lift toward raised (hovered) or resting.
            {
                const float k = EaseStep(dt, 45.0f);
                for (std::map<unsigned, float>::iterator ci = g_cardHover.begin(); ci != g_cardHover.end();)
                {
                    const unsigned uid = ci->first;
                    const bool on = g_hoverData == (int)uid &&
                                    (g_hoverId == H_CARD || g_hoverId == H_CARD_PLAY || g_hoverId == H_CARD_FAV);
                    const float goal = on ? 1.0f : 0.0f;
                    const float d = goal - ci->second;
                    bool moved = false;
                    if (std::fabs(d) < 0.015f) { if (ci->second != goal) { ci->second = goal; moved = true; } }
                    else { ci->second += d * k; moved = true; active = true; }
                    if (moved && !full)
                        for (size_t i = 0; i < g_hots.size(); ++i)
                            if (g_hots[i].id == H_CARD && g_hots[i].data == (int)uid) { RepaintRect(g_hots[i].vis); break; }
                    if (!on && ci->second == 0.0f) g_cardHover.erase(ci++);
                    else ++ci;
                }
            }

            // Selection ring easing.
            {
                const float ks = EaseStep(dt, 60.0f);
                for (std::map<unsigned, float>::iterator si = g_cardSel.begin(); si != g_cardSel.end();)
                {
                    const unsigned uid = si->first;
                    const bool on = uid == g_selUid;
                    const float goal = on ? 1.0f : 0.0f, d = goal - si->second;
                    bool moved = true;
                    if (std::fabs(d) < 0.02f) { moved = si->second != goal; si->second = goal; }
                    else { si->second += d * ks; active = true; }
                    if (moved && !full)
                        for (size_t i = 0; i < g_hots.size(); ++i)
                            if (g_hots[i].id == H_CARD && g_hots[i].data == (int)uid) { RepaintRect(g_hots[i].vis); break; }
                    if (si->second == goal) g_cardSel.erase(si++);     // settled: painting falls back to selected/not selected
                    else ++si;
                }
            }
            // Cards sliding / fading after a filter, sort or search change.
            if (!g_viewAnim.empty())
            {
                InvalidateRect(h, &g_rcGrid, FALSE);
                if (ViewAnimEase() >= 1.0f) g_viewAnim.clear(); else active = true;
            }
            // Details panel content fade after a selection change.
            if (g_panelFadeOn)
            {
                InvalidateRect(h, &g_rcPanel, FALSE);
                if (PanelFadeEase() >= 1.0f) g_panelFadeOn = false; else active = true;
            }

            // Toast: fade/slide in at the start and out at the end of its life (see PaintToast).
            if (!g_toast.empty())
            {
                DWORD age = GetTickCount() - g_toastStart;
                if (MotionOn() && (age < 200 || age + 240 > g_toastLife))
                {
                    RECT tr = g_rcGrid;
                    tr.top = tr.bottom - S(120);
                    InvalidateRect(h, &tr, FALSE);
                    active = true;
                }
            }
            // Tooltip: fades in a moment after it first appears.
            if (!g_tipShown.empty() && MotionOn() && GetTickCount() - g_tipSince < 160)
            {
                RECT tp = { g_tipAnchor.right, g_tipAnchor.top - S(12), g_tipAnchor.right + S(470), g_tipAnchor.bottom + S(12) };
                InvalidateRect(h, &tp, FALSE);
                active = true;
            }

            if (full) InvalidateRect(h, NULL, FALSE);
            else
            {
                RECT dirty;
                if (sheet && OverlayDirtyRect(dirty)) InvalidateRect(h, &dirty, FALSE);
                if (hoverAnim && HasHoverLift(g_buttonAnimId))
                    for (size_t i = 0; i < g_hots.size(); ++i)
                        if (g_hots[i].id == g_buttonAnimId && g_hots[i].data == g_buttonAnimData)
                            RepaintRect(g_hots[i].vis);
            }
            if (!active) KillTimer(h, TIMER_ANIM);
        }
        return 0;

    case WM_APP_EXITED:
        OnGameExited((unsigned)wp);
        return 0;

    case WM_APP_COVER:
        if (ApplyCoverResults()) InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_DROPFILES:
    {
        HDROP drop = (HDROP)wp;
        if (g_editDlg)
        {
            wchar_t path[MAX_PATH * 4] = L"";
            if (DragQueryFileW(drop, 0, path, MAX_PATH * 4))
            {
                std::wstring file = path;
                if (IsImageFile(file)) DlgSetCover(h, g_editDlg, file);
                else if (FileExists(file))
                {
                    SetWindowTextW(g_editDlg->hExe, file.c_str());
                    if (Trim(GetText(g_editDlg->hName)).empty())
                        SetWindowTextW(g_editDlg->hName, StemOf(file).c_str());
                    DlgSyncPreview(g_editDlg);
                }
            }
            DragFinish(drop);
            return 0;
        }
        POINT pt;
        DragQueryPoint(drop, &pt);
        std::vector<std::wstring> files;
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
        for (UINT i = 0; i < n; ++i)
        {
            wchar_t buf[MAX_PATH * 4];
            if (DragQueryFileW(drop, i, buf, MAX_PATH * 4) && FileExists(buf)) files.push_back(buf);
        }
        DragFinish(drop);
        const Hot* ht = HotAt(pt);
        unsigned target = 0;
        if (ht && (ht->id == H_CARD || ht->id == H_CARD_PLAY || ht->id == H_CARD_FAV)) target = (unsigned)ht->data;
        else if (PtInRect(&g_rcPanel, pt)) target = g_selUid;
        for (size_t i = 0; i < files.size(); ++i)
        {
            if (IsImageFile(files[i]))
            {
                if (target) SetCoverFromFile(target, files[i]);
                else ShowToast(L"Drop an image onto a game to set it as the cover artwork.", true);
            }
            else
            {
                AddGame(files[i]);
                break; // the in-app editor is modeless; open one dropped game at a time
            }
        }
        return 0;
    }

    case WM_SETTINGCHANGE:
        RefreshSystemAnimations();   // the user may have toggled Windows' animation setting
        break;

    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE) InvalidateLaunchCache(g_games);   // files may have moved while we were in the background
        if (g_editDlg)
        {
            // Come back to the field that was being edited; otherwise no control has the
            // focus and typing does nothing after Alt+Tab or a Browse dialog.
            HWND f = GetFocus();
            if (LOWORD(wp) == WA_INACTIVE) { if (f && f != g_hSearch && IsChild(h, f)) g_editDlg->lastFocus = f; }
            else if (!g_editDlg->animating) SetFocus(g_editDlg->lastFocus ? g_editDlg->lastFocus : g_editDlg->hName);
        }
        else if (LOWORD(wp) != WA_INACTIVE && GetFocus() != g_hSearch) SetFocus(h);
        Repaint();
        return 0;

    case WM_DESTROY:
    {
        if (g_editDlg) CloseEditOverlay(false);
        // credit play time for games still running, remember the window
        for (size_t i = 0; i < g_running.size(); ++i)
        {
            Game* g = GameByUid(g_running[i].uid);
            if (g) g->playSeconds += Now() - g_running[i].start;
        }
        if (!g_running.empty()) SaveGames();
        WINDOWPLACEMENT wp2;
        wp2.length = sizeof(wp2);
        if (g_fullscreen) wp2 = g_wpPrev;
        else GetWindowPlacement(h, &wp2);
        g_set.winX = wp2.rcNormalPosition.left;
        g_set.winY = wp2.rcNormalPosition.top;
        g_set.winW = wp2.rcNormalPosition.right - wp2.rcNormalPosition.left;
        g_set.winH = wp2.rcNormalPosition.bottom - wp2.rcNormalPosition.top;
        g_set.winMax = wp2.showCmd == SW_SHOWMAXIMIZED ||
                       (wp2.showCmd == SW_SHOWMINIMIZED && (wp2.flags & WPF_RESTORETOMAXIMIZED));
        SaveSettings();
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}
