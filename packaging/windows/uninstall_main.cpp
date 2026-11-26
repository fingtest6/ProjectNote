#include "cute_ui.h"
#include <filesystem>

#include <shellapi.h>

#include <algorithm>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

enum UninstId {
    IDC_CHK_PURGE_DATA = 2001,
    IDC_BTN_UNINSTALL = 2002,
    IDC_BTN_CLOSE = 2003,
    IDC_BTN_WIN_MIN = 2004,
    IDC_BTN_WIN_CLOSE = 2005,
};

struct UninstOptions {
    bool silent = false;
    bool purgeUserData = false;
    bool allowShortcuts = true;
    bool allowReg = true;
};

bool deleteTreeRecursive(const std::wstring &dirPath)
{
    const std::wstring norm = pninst::trimTrailingBackslashes(dirPath);
    if (norm.empty())
        return false;
    const DWORD attrs = GetFileAttributesW(norm.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return true;
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY))
        return DeleteFileW(norm.c_str()) != FALSE;

    WIN32_FIND_DATAW fd{};
    const std::wstring pattern = pninst::joinPath(norm, L"*");
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..")
                continue;
            const std::wstring child = pninst::joinPath(norm, name);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                deleteTreeRecursive(child);
            else {
                SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }
    return RemoveDirectoryW(norm.c_str()) != FALSE;
}

std::wstring userNotesDataDir()
{
    const std::wstring docs = pninst::getKnownFolderPath(FOLDERID_Documents);
    if (docs.empty())
        return {};
    return pninst::joinPath(docs, L"ProjectNote\\StickyNotes");
}

void scheduleSelfDelete(const std::wstring &installDir, const std::wstring &uninstallExe)
{
    const std::wstring cmd = L"cmd.exe /C ping 127.0.0.1 -n 2 >NUL & del /F /Q \""
                             + uninstallExe + L"\" & rmdir \"" + installDir + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmd;
    // Run from %TEMP% so working directory doesn't lock installDir
    std::wstring tempDir(MAX_PATH, L'\0');
    const DWORD tn = GetTempPathW(MAX_PATH, tempDir.data());
    if (tn > 0 && tn < MAX_PATH)
        tempDir.resize(tn);
    else
        tempDir = L"C:\\";

    if (CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, tempDir.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

bool performUninstall(const UninstOptions &opts, bool &selfScheduled)
{
    selfScheduled = false;
    const std::wstring selfExe = pninst::currentExePath();
    const size_t slash = selfExe.find_last_of(L"\\/");
    if (slash == std::wstring::npos)
        return false;
    const std::wstring installDir = pninst::trimTrailingBackslashes(selfExe.substr(0, slash));

    pninst::terminateRunningProjectNote();

    // Remove installed files tracked in manifest
    const std::wstring manifestPath = pninst::joinPath(installDir, pninst::kManifestFileName);
    std::set<std::wstring> parentDirs;
    {
        std::ifstream in(std::filesystem::path(manifestPath), std::ios::binary);
        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
                line.pop_back();
            if (line.empty())
                continue;
            std::wstring rel = pninst::utf8ToWide(line);
            for (wchar_t &c : rel) {
                if (c == L'/')
                    c = L'\\';
            }
            if (!pninst::isSafeRelativePath(rel))
                continue;
            const std::wstring full = pninst::joinPath(installDir, rel);
            if (pninst::equalsIgnoreCase(full, selfExe))
                continue;
            SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(full.c_str());
            const size_t ds = full.find_last_of(L'\\');
            if (ds != std::wstring::npos)
                parentDirs.insert(full.substr(0, ds));
        }
    }
    SetFileAttributesW(manifestPath.c_str(), FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(manifestPath.c_str());

    // Prune deepest directories first
    std::vector<std::wstring> dirs(parentDirs.begin(), parentDirs.end());
    std::sort(dirs.begin(), dirs.end(), [](const std::wstring &a, const std::wstring &b) {
        return a.size() > b.size();
    });
    for (const std::wstring &d : dirs)
        pninst::removeDirectoryIfEmptyBottomUp(d, installDir);

    if (opts.allowShortcuts) {
        const std::wstring desk = pninst::getKnownFolderPath(FOLDERID_Desktop);
        if (!desk.empty())
            DeleteFileW(pninst::joinPath(desk, std::wstring(pninst::kAppName) + L".lnk").c_str());

        const std::wstring programs = pninst::getKnownFolderPath(FOLDERID_Programs);
        if (!programs.empty())
            deleteTreeRecursive(pninst::joinPath(programs, pninst::kAppName));
    }

    if (opts.allowReg)
        pninst::deleteUninstallRegistry();

    if (opts.purgeUserData) {
        const std::wstring notesDir = userNotesDataDir();
        if (!notesDir.empty()) {
            deleteTreeRecursive(notesDir);
            const size_t pSlash = notesDir.find_last_of(L'\\');
            if (pSlash != std::wstring::npos)
                RemoveDirectoryW(notesDir.substr(0, pSlash).c_str());
        }
    }

    scheduleSelfDelete(installDir, selfExe);
    selfScheduled = true;
    return true;
}

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

struct UninstUiState {
    UINT dpi = 96;
    HINSTANCE hInst = nullptr;
    std::unique_ptr<Gdiplus::Bitmap> mascotBmp;
    HFONT fontShowcaseTitle = nullptr;
    HFONT fontHeaderTitle = nullptr;
    HFONT fontBadge = nullptr;
    HFONT fontLabelBold = nullptr;
    HFONT fontBody = nullptr;
    HFONT fontSub = nullptr;
    HFONT fontTileSub = nullptr;
    HBRUSH bgBrush = nullptr;

    int leftPanelW = 0;
    RECT infoCardRc{};
    RECT pathPillRc{};
    RECT guardCardRc{};

    HWND btnWinMin = nullptr;
    HWND btnWinClose = nullptr;
    HWND chkPurge = nullptr;
    HWND btnUninstall = nullptr;
    HWND btnClose = nullptr;

    bool purgeChecked = false;
    UninstOptions opts;
    std::wstring installDir;
};

void rebuildUninstallResourcesAndLayout(HWND hwnd, UninstUiState *st, bool resizeAndCenter)
{
    if (!st)
        return;

    auto delFont = [](HFONT &f) {
        if (f) {
            DeleteObject(f);
            f = nullptr;
        }
    };
    delFont(st->fontShowcaseTitle);
    delFont(st->fontHeaderTitle);
    delFont(st->fontBadge);
    delFont(st->fontLabelBold);
    delFont(st->fontBody);
    delFont(st->fontSub);
    delFont(st->fontTileSub);

    st->fontShowcaseTitle = pninst::createUiFont(st->dpi, 15, FW_BOLD);
    st->fontHeaderTitle = pninst::createUiFont(st->dpi, 13, FW_BOLD);
    st->fontBadge = pninst::createUiFont(st->dpi, 8, FW_BOLD);
    st->fontLabelBold = pninst::createUiFont(st->dpi, 9, FW_BOLD);
    st->fontBody = pninst::createUiFont(st->dpi, 9, FW_NORMAL);
    st->fontSub = pninst::createUiFont(st->dpi, 9, FW_NORMAL);
    st->fontTileSub = pninst::createUiFont(st->dpi, 8, FW_NORMAL);
    if (!st->bgBrush)
        st->bgBrush = CreateSolidBrush(RGB(250, 252, 255));
    if (!st->mascotBmp)
        st->mascotBmp = pncute::loadPngResource(st->hInst, pninst::kResourceMascotPngId);

    auto S = [st](int px) { return pninst::scaleDpi(px, st->dpi); };
    const int winW = S(616);
    const int winH = S(366);
    st->leftPanelW = S(208);

    const int rightX = st->leftPanelW + S(24);
    const int contentW = winW - st->leftPanelW - S(48);

    auto place = [&](HWND ctrl, int x, int cyTop, int w, int h, HFONT font) {
        if (!ctrl)
            return;
        MoveWindow(ctrl, x, cyTop, w, h, TRUE);
        SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    };

    const int wcSize = S(28);
    place(st->btnWinMin, winW - S(14) - wcSize - S(8) - wcSize, S(12), wcSize, wcSize, st->fontBadge);
    place(st->btnWinClose, winW - S(14) - wcSize, S(12), wcSize, wcSize, st->fontBadge);

    st->infoCardRc = RECT{rightX, S(54), rightX + contentW, S(146)};
    st->pathPillRc = RECT{rightX + S(12), S(86), rightX + contentW - S(12), S(136)};
    st->guardCardRc = RECT{rightX, S(156), rightX + contentW, S(210)};

    place(st->chkPurge, rightX, S(222), contentW, S(56), st->fontBody);

    const int btnY = S(304);
    const int btnH = S(38);
    const int uninstW = S(120);
    const int closeW = S(118);
    place(st->btnUninstall, rightX + contentW - closeW - S(12) - uninstW, btnY, uninstW, btnH, st->fontLabelBold);
    place(st->btnClose, rightX + contentW - closeW, btnY, closeW, btnH, st->fontBody);

    if (resizeAndCenter)
        pninst::fitAndCenterWindow(hwnd, winW, winH, st->dpi, true);
}

LRESULT CALLBACK uninstWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto *st = reinterpret_cast<UninstUiState *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
        st = static_cast<UninstUiState *>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

        st->hInst = cs->hInstance;
        st->dpi = pninst::queryWindowDpi(hwnd);
        st->purgeChecked = st->opts.purgeUserData;

        pncute::applyModernRoundedWindow(hwnd);

        st->btnWinMin = CreateWindowW(L"BUTTON", L"-",
                                      WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                      0, 0, 10, 10,
                                      hwnd, reinterpret_cast<HMENU>(IDC_BTN_WIN_MIN), cs->hInstance, nullptr);
        pncute::attachHoverTracking(st->btnWinMin);

        st->btnWinClose = CreateWindowW(L"BUTTON", L"x",
                                        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                        0, 0, 10, 10,
                                        hwnd, reinterpret_cast<HMENU>(IDC_BTN_WIN_CLOSE), cs->hInstance, nullptr);
        pncute::attachHoverTracking(st->btnWinClose);

        st->chkPurge = CreateWindowW(
            L"BUTTON",
            L"\u540c\u65f6\u5f7b\u5e95\u5220\u9664\u672c\u5730\u4fbf\u7b7e\u548c\u56fe\u7247\u6570\u636e",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 10, 10,
            hwnd, reinterpret_cast<HMENU>(IDC_CHK_PURGE_DATA), cs->hInstance, nullptr);
        pncute::attachHoverTracking(st->chkPurge);

        st->btnUninstall = CreateWindowW(L"BUTTON", L"\u786e\u8ba4\u5378\u8f7d",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                         0, 0, 10, 10,
                                         hwnd, reinterpret_cast<HMENU>(IDC_BTN_UNINSTALL), cs->hInstance, nullptr);
        pncute::attachHoverTracking(st->btnUninstall);

        st->btnClose = CreateWindowW(L"BUTTON", L"\u518d\u7559\u4e00\u4f1a",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                     0, 0, 10, 10,
                                     hwnd, reinterpret_cast<HMENU>(IDC_BTN_CLOSE), cs->hInstance, nullptr);
        pncute::attachHoverTracking(st->btnClose);

        rebuildUninstallResourcesAndLayout(hwnd, st, true);
        return 0;
    }

    case WM_NCHITTEST: {
        if (st) {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            ScreenToClient(hwnd, &pt);
            const HWND interactive[] = {
                st->btnWinMin, st->btnWinClose,
                st->chkPurge, st->btnUninstall, st->btnClose
            };
            for (HWND child : interactive) {
                if (child && IsWindowVisible(child)) {
                    RECT cr{};
                    GetWindowRect(child, &cr);
                    MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT *>(&cr), 2);
                    if (PtInRect(&cr, pt))
                        return HTCLIENT;
                }
            }
            return HTCAPTION;
        }
        break;
    }

    case DM_GETDEFID:
        return MAKELRESULT(IDC_BTN_CLOSE, DC_HASDEFID);

    case WM_DPICHANGED: {
        if (st) {
            st->dpi = HIWORD(wParam);
            const RECT *suggested = reinterpret_cast<const RECT *>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            rebuildUninstallResourcesAndLayout(hwnd, st, false);
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (st) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = rc.right - rc.left;
            const int h = rc.bottom - rc.top;
            if (w > 0 && h > 0) {
                HDC memDc = CreateCompatibleDC(hdc);
                HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

                auto S = [st](int px) { return pninst::scaleDpi(px, st->dpi); };

                pncute::drawShowcasePanel(
                    memDc, st->leftPanelW, h, st->dpi, st->mascotBmp.get(),
                    st->fontShowcaseTitle, st->fontBadge, st->fontSub,
                    pninst::kAppName,
                    L"\u5378\u8f7d\u5c0f\u52a9\u624b",
                    L"\u8981\u548c\u4fbf\u7b7e\u5c0f\u52a9\u624b\u6682\u522b\u5417\uff1f",
                    L"\u968f\u65f6\u6b22\u8fce\u518d\u56de\u6765\u8bb0\u5f55\u7075\u611f~",
                    L"\u9ed8\u8ba4\u4fdd\u7559\u4fbf\u7b7e\u4e0e\u56fe\u7247",
                    true);

                pncute::drawRightWorkspaceFrame(memDc, st->leftPanelW, w, h, st->dpi);

                const int rightX = st->leftPanelW + S(24);
                {
                    Gdiplus::Graphics g(memDc);
                    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

                    // Top sparkle
                    pncute::drawFourPointSparkle(
                        g, static_cast<float>(rightX + S(6)), static_cast<float>(S(26)),
                        static_cast<float>(S(6)), Gdiplus::Color(255, 244, 114, 182));

                    // Info card + nested path pill
                    pncute::drawRoundedCard(
                        g, st->infoCardRc.left, st->infoCardRc.top,
                        st->infoCardRc.right - st->infoCardRc.left,
                        st->infoCardRc.bottom - st->infoCardRc.top,
                        static_cast<float>(S(12)));

                    pncute::drawMiniFolderIcon(
                        g, static_cast<float>(st->infoCardRc.left + S(12)), static_cast<float>(st->infoCardRc.top + S(11)),
                        static_cast<float>(S(14)), Gdiplus::Color(255, 244, 114, 182));

                    const Gdiplus::RectF pathRc(
                        static_cast<float>(st->pathPillRc.left),
                        static_cast<float>(st->pathPillRc.top),
                        static_cast<float>(st->pathPillRc.right - st->pathPillRc.left),
                        static_cast<float>(st->pathPillRc.bottom - st->pathPillRc.top));
                    Gdiplus::SolidBrush pathBr(Gdiplus::Color(255, 248, 250, 252));
                    pncute::fillRoundRect(g, pathRc, static_cast<float>(S(8)), pathBr);
                    pncute::strokeRoundRect(g, pathRc, static_cast<float>(S(8)), Gdiplus::Color(255, 226, 232, 240), 1.0f);

                    // Mint Safeguard banner card
                    pncute::drawRoundedCard(
                        g, st->guardCardRc.left, st->guardCardRc.top,
                        st->guardCardRc.right - st->guardCardRc.left,
                        st->guardCardRc.bottom - st->guardCardRc.top,
                        static_cast<float>(S(12)),
                        Gdiplus::Color(255, 236, 253, 245),
                        Gdiplus::Color(255, 167, 243, 208));

                    pncute::drawMiniShieldHeart(
                        g, static_cast<float>(st->guardCardRc.left + S(21)),
                        static_cast<float>((st->guardCardRc.top + st->guardCardRc.bottom) / 2),
                        static_cast<float>(S(18)), Gdiplus::Color(255, 16, 185, 129));
                }

                // ClearType typography
                SetBkMode(memDc, TRANSPARENT);
                HGDIOBJ oldF = SelectObject(memDc, st->fontHeaderTitle);
                SetTextColor(memDc, RGB(15, 23, 42));
                RECT hdrRc{rightX + S(18), S(12), w - S(92), S(40)};
                DrawTextW(memDc, L"\u5378\u8f7d\u5411\u5bfc \u00b7 \u544a\u522b\u786e\u8ba4", -1, &hdrRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                SelectObject(memDc, st->fontLabelBold);
                SetTextColor(memDc, RGB(51, 65, 85));
                RECT infoTitleRc{st->infoCardRc.left + S(32), st->infoCardRc.top + S(9), st->infoCardRc.right - S(12), st->infoCardRc.top + S(29)};
                DrawTextW(memDc, L"\u5373\u5c06\u79fb\u9664\u4ee5\u4e0b\u76ee\u5f55\u4e2d\u7684\u7a0b\u5e8f\u6587\u4ef6", -1, &infoTitleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                SelectObject(memDc, st->fontTileSub);
                SetTextColor(memDc, RGB(71, 85, 105));
                RECT pathTxtRc{st->pathPillRc.left + S(10), st->pathPillRc.top + S(4), st->pathPillRc.right - S(10), st->pathPillRc.bottom - S(4)};
                DrawTextW(memDc, st->installDir.c_str(), -1, &pathTxtRc, DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS);

                SelectObject(memDc, st->fontLabelBold);
                SetTextColor(memDc, RGB(6, 95, 70));
                RECT g1Rc{st->guardCardRc.left + S(38), st->guardCardRc.top + S(9), st->guardCardRc.right - S(12), st->guardCardRc.top + S(27)};
                DrawTextW(memDc, L"\u9ed8\u8ba4\u5b89\u5168\u4fdd\u7559\u60a8\u7684\u672c\u5730\u4fbf\u7b7e\u4e0e\u56fe\u7247\u6570\u636e", -1, &g1Rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                SelectObject(memDc, st->fontTileSub);
                SetTextColor(memDc, RGB(4, 120, 87));
                RECT g2Rc{st->guardCardRc.left + S(38), st->guardCardRc.top + S(28), st->guardCardRc.right - S(12), st->guardCardRc.top + S(45)};
                DrawTextW(memDc, L"\u6587\u6863\\ProjectNote\\StickyNotes\uff08\u4e0b\u6b21\u91cd\u88c5\u53ef\u76f4\u63a5\u7ee7\u7eed\u7528\u54e6~\uff09", -1, &g2Rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                SelectObject(memDc, oldF);

                BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
                SelectObject(memDc, oldBmp);
                DeleteObject(memBmp);
                DeleteDC(memDc);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_DRAWITEM: {
        if (!st)
            break;
        const auto *dis = reinterpret_cast<const DRAWITEMSTRUCT *>(lParam);
        if (!dis)
            break;
        const COLORREF canvasBg = RGB(250, 252, 255);
        switch (dis->CtlID) {
        case IDC_BTN_WIN_MIN:
            pncute::drawWindowControlButton(dis, st->dpi, false, canvasBg);
            return TRUE;
        case IDC_BTN_WIN_CLOSE:
            pncute::drawWindowControlButton(dis, st->dpi, true, canvasBg);
            return TRUE;
        case IDC_CHK_PURGE_DATA:
            pncute::drawOptionTile(dis, st->dpi, st->fontLabelBold, st->fontTileSub,
                                   L"\u540c\u65f6\u5f7b\u5e95\u5220\u9664\u672c\u5730\u4fbf\u7b7e\u548c\u56fe\u7247\u6570\u636e",
                                   L"\u614e\u9009\uff1a\u52fe\u9009\u540e\u5c06\u6c38\u4e45\u6e05\u7406\uff0c\u4e0d\u53ef\u6062\u590d",
                                   st->purgeChecked, pncute::TileTone::DangerRose, canvasBg);
            return TRUE;
        case IDC_BTN_UNINSTALL:
            pncute::drawPillButton(dis, st->dpi, st->fontLabelBold,
                                   {pncute::PillTone::DangerRose, canvasBg});
            return TRUE;
        case IDC_BTN_CLOSE:
            pncute::drawPillButton(dis, st->dpi, st->fontBody,
                                   {pncute::PillTone::SoftSecondary, canvasBg});
            return TRUE;
        default:
            break;
        }
        break;
    }

    case WM_COMMAND: {
        if (!st)
            break;
        const int id = LOWORD(wParam);
        const int code = HIWORD(wParam);
        if (code == BN_CLICKED) {
            if (id == IDC_BTN_WIN_MIN) {
                ShowWindow(hwnd, SW_MINIMIZE);
                return 0;
            }
            if (id == IDC_CHK_PURGE_DATA) {
                st->purgeChecked = !st->purgeChecked;
                InvalidateRect(st->chkPurge, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_BTN_CLOSE || id == IDC_BTN_WIN_CLOSE || id == IDCANCEL) {
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDC_BTN_UNINSTALL) {
                st->opts.purgeUserData = st->purgeChecked;
                if (st->opts.purgeUserData) {
                    const int ans = MessageBoxW(
                        hwnd,
                        L"\u786e\u5b9a\u8981\u6c38\u4e45\u5220\u9664\u6240\u6709\u672c\u5730\u4fbf\u7b7e\u548c\u56fe\u7247\u5417\uff1f\u6b64\u64cd\u4f5c\u4e0d\u53ef\u6062\u590d\uff01",
                        pninst::kAppName,
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
                    if (ans != IDYES)
                        return 0;
                }
                if (!pninst::isDirectoryWritable(st->installDir) && !pninst::isProcessElevated()) {
                    std::wstring args = st->opts.purgeUserData ? L"--autostart --purge-data" : L"--autostart";
                    const HINSTANCE hInst = ShellExecuteW(
                        hwnd, L"runas", pninst::currentExePath().c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
                    if (reinterpret_cast<INT_PTR>(hInst) > 32)
                        DestroyWindow(hwnd);
                    return 0;
                }
                bool selfScheduled = false;
                performUninstall(st->opts, selfScheduled);
                MessageBoxW(hwnd, L"\u300c\u9879\u76ee\u4fbf\u7b7e\u300d\u5df2\u5378\u8f7d\u5b8c\u6210\u3002", pninst::kAppName, MB_ICONINFORMATION);
                DestroyWindow(hwnd);
                return 0;
            }
        }
        if (id == IDCANCEL) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }

    case WM_DESTROY: {
        if (st) {
            st->mascotBmp.reset();
            auto delF = [](HFONT &f) { if (f) DeleteObject(f); f = nullptr; };
            delF(st->fontShowcaseTitle);
            delF(st->fontHeaderTitle);
            delF(st->fontBadge);
            delF(st->fontLabelBold);
            delF(st->fontBody);
            delF(st->fontSub);
            delF(st->fontTileSub);
            if (st->bgBrush)
                DeleteObject(st->bgBrush);
        }
        PostQuitMessage(0);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow)
{
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    UninstOptions opts;
    bool autoStart = false;
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring arg = argv[i];
            if (pninst::equalsIgnoreCase(arg, L"/S") || pninst::equalsIgnoreCase(arg, L"--silent"))
                opts.silent = true;
            else if (pninst::equalsIgnoreCase(arg, L"--purge-data"))
                opts.purgeUserData = true;
            else if (pninst::equalsIgnoreCase(arg, L"--no-shortcuts"))
                opts.allowShortcuts = false;
            else if (pninst::equalsIgnoreCase(arg, L"--no-reg"))
                opts.allowReg = false;
            else if (pninst::equalsIgnoreCase(arg, L"--autostart"))
                autoStart = true;
        }
        LocalFree(argv);
    }

    if (opts.silent || autoStart) {
        bool selfScheduled = false;
        const bool ok = performUninstall(opts, selfScheduled);
        if (autoStart && !opts.silent)
            MessageBoxW(nullptr, L"\u300c\u9879\u76ee\u4fbf\u7b7e\u300d\u5df2\u5378\u8f7d\u5b8c\u6210\u3002", pninst::kAppName, MB_ICONINFORMATION);
        if (SUCCEEDED(comHr))
            CoUninitialize();
        return ok ? 0 : 1;
    }

    pncute::GdiplusSession gdip;
    const std::wstring selfExe = pninst::currentExePath();
    const size_t slash = selfExe.find_last_of(L"\\/");
    auto st = std::make_unique<UninstUiState>();
    st->opts = opts;
    st->installDir = (slash != std::wstring::npos) ? selfExe.substr(0, slash) : L"";
    st->bgBrush = CreateSolidBrush(RGB(250, 252, 255));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = uninstWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(pninst::kResourceIconId),
                                             IMAGE_ICON, 0, 0, LR_DEFAULTSIZE));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(pninst::kResourceIconId),
                                               IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    wc.hbrBackground = st->bgBrush;
    wc.lpszClassName = L"ProjectNoteUninstWindowClass";
    RegisterClassExW(&wc);

    POINT cursorPt{0, 0};
    GetCursorPos(&cursorPt);
    const UINT screenDpi = pninst::queryPointDpi(cursorPt);
    const DWORD style = WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT winRect{0, 0, pninst::scaleDpi(616, screenDpi), pninst::scaleDpi(366, screenDpi)};
    pninst::adjustWindowRectDpi(&winRect, style, 0, screenDpi);
    const int w = winRect.right - winRect.left;
    const int h = winRect.bottom - winRect.top;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName,
        L"\u5378\u8f7d \u9879\u76ee\u4fbf\u7b7e",
        style,
        (GetSystemMetrics(SM_CXSCREEN) - w) / 2,
        (GetSystemMetrics(SM_CYSCREEN) - h) / 2,
        w, h, nullptr, nullptr, hInstance, st.get());
    if (!hwnd) {
        if (SUCCEEDED(comHr))
            CoUninitialize();
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (SUCCEEDED(comHr))
        CoUninitialize();
    return 0;
}
