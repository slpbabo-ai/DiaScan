import sys
with open("/home/user/win_exe_workspace/src/gui_stage1.cpp", "r", encoding="utf-8") as f:
    content = f.read()

# 1. Replace BeginInlineCharEdit and add BeginInlineServerEdit
old_char_edit = """void BeginInlineCharEdit(int row) {
    if (!g_app || !g_app->lvPhones) return;
    if (row < 0 || row >= (int)g_app->cfg.phones.size()) return;
    if (g_app->hwndInlineEdit) EndInlineCharEdit(true, false);

    SendMessageW(g_app->lvPhones, LVM_ENSUREVISIBLE, (WPARAM)row, FALSE);
    RECT subRc{};
    subRc.top = 2; // subitem index 2 = 캐릭명
    subRc.left = LVIR_BOUNDS;
    if (!SendMessageW(g_app->lvPhones, LVM_GETSUBITEMRECT, (WPARAM)row, (LPARAM)&subRc)) return;

    int w = std::max(80, (int)(subRc.right - subRc.left));
    int h = std::max(22, (int)(subRc.bottom - subRc.top));

    std::wstring curText = Utf8ToWide(g_app->cfg.phones[row].char_name);
    HWND hEd = CreateWindowExW(
        0, L"EDIT", curText.c_str(),
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
        subRc.left, subRc.top, w, h,
        g_app->lvPhones, (HMENU)IDC_INLINE_EDIT, g_app->hInst, nullptr
    );
    if (!hEd) return;

    SendMessageW(hEd, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);
    g_app->hwndInlineEdit = hEd;
    g_app->inlineEditRow = row;
    g_app->origEditProc = (WNDPROC)SetWindowLongPtrW(hEd, GWLP_WNDPROC, (LONG_PTR)InlineEditSubProc);

    SetFocus(hEd);
    SendMessageW(hEd, EM_SETSEL, 0, -1);

    if (SendMessageW(g_app->chkHiliteSel, BM_GETCHECK, 0, 0) == BST_CHECKED &&
        g_app->shotMode == GuiShotMode::None) {
        FlashScrcpyWindowForSerial(g_app->cfg.phones[row].serial, false, 3000);
    }
}

void EndInlineCharEdit(bool save, bool moveNext = false) {
    if (!g_app || !g_app->hwndInlineEdit) return;
    HWND hEd = g_app->hwndInlineEdit;
    int row = g_app->inlineEditRow;
    g_app->hwndInlineEdit = nullptr;
    g_app->inlineEditRow = -1;

    std::string newName = GetWndTextUtf8(hEd);
    DestroyWindow(hEd);

    if (save && row >= 0 && row < (int)g_app->cfg.phones.size()) {
        g_app->cfg.phones[row].char_name = newName;
        RefreshMainListRow(row);
        SaveConfigSilent();
        if (g_app->hwndDetail && g_app->detailRowIdx == row && g_app->detEdChar) {
            SetWindowTextW(g_app->detEdChar, Utf8ToWide(newName).c_str());
        }
        SetMainStatus("[" + g_app->cfg.phones[row].serial + "] 캐릭명 저장됨: " +
                      (newName.empty() ? "(비움)" : newName));
    }

    if (moveNext && row + 1 < (int)g_app->cfg.phones.size()) {
        LvSelectSingleRow(g_app->lvPhones, row + 1);
        BeginInlineCharEdit(row + 1);
    }
}

void EndInlineServerEdit(bool save) {
    if (!g_app || !g_app->hwndInlineServerEdit) return;
    HWND hEd = g_app->hwndInlineServerEdit;
    int row = g_app->inlineEditRow;
    g_app->hwndInlineServerEdit = nullptr;
    g_app->inlineEditRow = -1;

    std::string newServer = GetWndTextUtf8(hEd);
    DestroyWindow(hEd);

    if (save && row >= 0 && row < (int)g_app->cfg.phones.size()) {
        g_app->cfg.phones[row].server_name = newServer;
        RefreshMainListRow(row);
        SaveConfigSilent();
        SetMainStatus("[" + g_app->cfg.phones[row].serial + "] 서버명 저장됨: " +
                      (newServer.empty() ? "(비움)" : newServer));
    }
}\n\nLRESULT CALLBACK InlineEditSubProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {\n    if (msg == WM_KEYDOWN) {\n        if (wParam == VK_RETURN) {\n            EndInlineCharEdit(true, true); // Save & advance to next phone!\n            return 0;\n        }\n        if (wParam == VK_ESCAPE) {\n            EndInlineCharEdit(false, false);\n            return 0;\n        }\n    } else if (msg == WM_CHAR && (wParam == \'\\r\' || wParam == \'\\n\' || wParam == 27)) {\n        return 0;\n    } else if (msg == WM_KILLFOCUS) {\n        EndInlineCharEdit(true, false);\n        return 0;\n    }\n    return CallWindowProcW(g_app->origEditProc, hwnd, msg, wParam, lParam);\n}\n\nLRESULT CALLBACK InlineServerEditSubProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {\n    if (msg == WM_KEYDOWN) {\n        if (wParam == VK_RETURN) {\n            EndInlineServerEdit(true);\n            return 0;\n        }\n        if (wParam == VK_ESCAPE) {\n            EndInlineServerEdit(false);\n            return 0;\n        }\n    } else if (msg == WM_CHAR && (wParam == \'\\r\' || wParam == \'\\n\' || wParam == 27)) {\n        return 0;\n    } else if (msg == WM_KILLFOCUS) {\n        EndInlineServerEdit(true);\n        return 0;\n    }\n    return CallWindowProcW(g_app->origServerEditProc, hwnd, msg, wParam, lParam);\n}' /home/user/win_exe_workspace/src/gui_stage1.cpp
