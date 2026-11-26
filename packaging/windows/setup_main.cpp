#include "cute_ui.h"
#include <algorithm>

#include <shellapi.h>
#include <zlib.h>

#include <atomic>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr UINT WM_APP_PROGRESS = WM_APP + 101;
constexpr UINT WM_APP_DONE = WM_APP + 102;

enum ControlId {
    IDC_EDIT_DIR = 1001,
    IDC_BTN_BROWSE = 1002,
    IDC_CHK_DESKTOP = 1003,
    IDC_CHK_STARTMENU = 1004,
    IDC_CHK_REG = 1005,
    IDC_CHK_LAUNCH = 1006,
    IDC_PROGRESS = 1007,
    IDC_STATUS = 1008,
    IDC_BTN_INSTALL = 1009,
    IDC_BTN_CANCEL = 1010,
    IDC_BTN_WIN_MIN = 1011,
    IDC_BTN_WIN_CLOSE = 1012,
};

struct InstallOptions {
    std::wstring targetDir;
    bool createDesktop = true;
    bool createStartMenu = true;
    bool registerUninstall = true;
    bool launchAfter = true;
    bool silent = false;
    bool autoStart = false;
    bool allowShortcuts = true;
    bool allowReg = true;
};

struct ProgressUpdate {
    int permille = 0;
    std::wstring statusText;
};

struct FinishUpdate {
    bool success = false;
    std::wstring message;
};

template <typename T>
bool readVal(const uint8_t *base, size_t size, size_t &offset, T &out)
{
    if (offset + sizeof(T) > size)
        return false;
    std::memcpy(&out, base + offset, sizeof(T));
    offset += sizeof(T);
    return true;
}

bool writeAllFileWithRetry(const std::wstring &path, const uint8_t *data, size_t size, std::wstring &errOut)
{
    for (int attempt = 0; attempt < 6; ++attempt) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            const DWORD err = GetLastError();
            if ((err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION) && attempt < 5) {
                Sleep(250);
                continue;
            }
            errOut = L"\u65e0\u6cd5\u5199\u5165\u6587\u4ef6\uff1a" + path + L" (\u9519\u8bef\u7801 " + std::to_wstring(err) + L")";
            return false;
        }
        pninst::ScopedHandle guard(h);
        size_t writtenTotal = 0;
        while (writtenTotal < size) {
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(size - writtenTotal, 4u * 1024u * 1024u));
            DWORD written = 0;
            if (!WriteFile(h, data + writtenTotal, chunk, &written, nullptr) || written == 0) {
                const DWORD err = GetLastError();
                errOut = L"\u5199\u5165\u6587\u4ef6\u5931\u8d25\uff1a" + path + L" (\u9519\u8bef\u7801 " + std::to_wstring(err) + L")";
                return false;
            }
            writtenTotal += written;
        }
        return true;
    }
    return false;
}

bool loadEmbeddedPayload(const uint8_t *&outData, size_t &outSize, std::wstring &errOut)
{
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(pninst::kResourcePayloadId), RT_RCDATA);
    if (!res) {
        errOut = L"\u672a\u627e\u5230\u5185\u5d4c\u5b89\u88c5\u5305\u8d44\u6e90\u3002"; // 未找到内嵌安装包资源。
        return false;
    }
    const DWORD sz = SizeofResource(nullptr, res);
    HGLOBAL loaded = LoadResource(nullptr, res);
    if (!loaded || sz < 20) {
        errOut = L"\u52a0\u8f7d\u5b89\u88c5\u5305\u8d44\u6e90\u5931\u8d25\u3002"; // 加载安装包资源失败。
        return false;
    }
    const void *ptr = LockResource(loaded);
    if (!ptr) {
        errOut = L"\u9501\u5b9a\u5b89\u88c5\u5305\u8d44\u6e90\u5931\u8d25\u3002"; // 锁定安装包资源失败。
        return false;
    }
    outData = static_cast<const uint8_t *>(ptr);
    outSize = static_cast<size_t>(sz);
    return true;
}

bool performInstallation(const InstallOptions &opts,
                         HWND notifyHwnd,
                         std::atomic<bool> *cancelFlag,
                         std::wstring &errOut)
{
    const uint8_t *payload = nullptr;
    size_t payloadSize = 0;
    if (!loadEmbeddedPayload(payload, payloadSize, errOut))
        return false;

    size_t offset = 0;
    uint32_t magic = 0, version = 0, fileCount = 0;
    uint64_t totalRawBytes = 0;
    if (!readVal(payload, payloadSize, offset, magic)
        || !readVal(payload, payloadSize, offset, version)
        || !readVal(payload, payloadSize, offset, fileCount)
        || !readVal(payload, payloadSize, offset, totalRawBytes)
        || magic != pninst::kPayloadMagic
        || version != pninst::kPayloadVersion
        || fileCount == 0) {
        errOut = L"\u5b89\u88c5\u5305\u6570\u636e\u683c\u5f0f\u65e0\u6548\u6216\u5df2\u635f\u574f\u3002"; // 安装包数据格式无效或已损坏。
        return false;
    }

    const std::wstring targetDir = pninst::trimTrailingBackslashes(opts.targetDir);
    DWORD dirErr = 0;
    if (!pninst::createDirectoryRecursive(targetDir, &dirErr)) {
        errOut = L"\u65e0\u6cd5\u521b\u5efa\u5b89\u88c5\u76ee\u5f55\uff1a" + targetDir + L" (\u9519\u8bef\u7801 " + std::to_wstring(dirErr) + L")";
        return false;
    }

    std::vector<std::string> manifestRelPaths;
    manifestRelPaths.reserve(fileCount);
    uint64_t doneBytes = 0;

    for (uint32_t i = 0; i < fileCount; ++i) {
        if (cancelFlag && cancelFlag->load()) {
            errOut = L"\u5b89\u88c5\u5df2\u88ab\u7528\u6237\u53d6\u6d88\u3002"; // 安装已被用户取消。
            return false;
        }

        uint32_t pathLen = 0;
        if (!readVal(payload, payloadSize, offset, pathLen) || pathLen == 0 || pathLen > 4096 || offset + pathLen > payloadSize) {
            errOut = L"\u5b89\u88c5\u5305\u6587\u4ef6\u5934\u635f\u574f\u3002";
            return false;
        }
        std::string relUtf8(reinterpret_cast<const char *>(payload + offset), pathLen);
        offset += pathLen;

        uint64_t rawSize = 0, compSize = 0;
        uint32_t expectedCrc = 0;
        if (!readVal(payload, payloadSize, offset, rawSize)
            || !readVal(payload, payloadSize, offset, compSize)
            || !readVal(payload, payloadSize, offset, expectedCrc)
            || offset + compSize > payloadSize
            || rawSize > 512ULL * 1024ULL * 1024ULL) {
            errOut = L"\u5b89\u88c5\u5305\u6761\u76ee\u5143\u6570\u636e\u635f\u574f\u3002";
            return false;
        }

        const uint8_t *compData = payload + offset;
        offset += static_cast<size_t>(compSize);

        std::wstring relWide = pninst::utf8ToWide(relUtf8);
        for (wchar_t &ch : relWide) {
            if (ch == L'/')
                ch = L'\\';
        }
        if (!pninst::isSafeRelativePath(relWide)) {
            errOut = L"\u68c0\u6d4b\u5230\u975e\u6cd5\u8def\u5f84\u6761\u76ee\u3002";
            return false;
        }

        if (notifyHwnd) {
            int permille = totalRawBytes > 0
                               ? static_cast<int>((doneBytes * 950ULL) / totalRawBytes)
                               : static_cast<int>(((i + 1) * 950ULL) / fileCount);
            auto *pu = new ProgressUpdate{
                permille,
                L"\u6b63\u5728\u91ca\u653e\uff1a" + relWide + L" (" + std::to_wstring(i + 1) + L"/" + std::to_wstring(fileCount) + L")"
            };
            PostMessageW(notifyHwnd, WM_APP_PROGRESS, 0, reinterpret_cast<LPARAM>(pu));
        }

        std::vector<uint8_t> raw(static_cast<size_t>(rawSize));
        if (rawSize > 0) {
            uLongf destLen = static_cast<uLongf>(rawSize);
            const int zrc = uncompress(raw.data(), &destLen, compData, static_cast<uLong>(compSize));
            if (zrc != Z_OK || destLen != rawSize) {
                errOut = L"\u89e3\u538b\u5931\u8d25\uff1a" + relWide;
                return false;
            }
        }
        const uint32_t actualCrc = static_cast<uint32_t>(
            crc32(0L, raw.empty() ? nullptr : raw.data(), static_cast<uInt>(raw.size())));
        if (actualCrc != expectedCrc) {
            errOut = L"\u6587\u4ef6\u6821\u9a8c\u5931\u8d25 (CRC32)\uff1a" + relWide;
            return false;
        }

        const std::wstring destFile = pninst::joinPath(targetDir, relWide);
        const size_t slash = destFile.find_last_of(L'\\');
        if (slash != std::wstring::npos) {
            DWORD subErr = 0;
            if (!pninst::createDirectoryRecursive(destFile.substr(0, slash), &subErr)) {
                errOut = L"\u521b\u5efa\u5b50\u76ee\u5f55\u5931\u8d25\uff1a" + destFile.substr(0, slash);
                return false;
            }
        }
        if (!writeAllFileWithRetry(destFile, raw.data(), raw.size(), errOut))
            return false;

        manifestRelPaths.push_back(pninst::wideToUtf8(relWide));
        doneBytes += rawSize;
    }

    // Write uninstall manifest so Uninstall.exe only removes ProjectNote's files
    {
        std::string manifestData;
        for (const std::string &r : manifestRelPaths) {
            manifestData += r;
            manifestData += "\r\n";
        }
        std::wstring manifestErr;
        writeAllFileWithRetry(pninst::joinPath(targetDir, pninst::kManifestFileName),
                              reinterpret_cast<const uint8_t *>(manifestData.data()),
                              manifestData.size(),
                              manifestErr);
    }

    if (notifyHwnd) {
        auto *pu = new ProgressUpdate{975, L"\u6b63\u5728\u914d\u7f6e\u5feb\u6377\u65b9\u5f0f\u4e0e\u7cfb\u7edf\u6ce8\u518c\u4fe1\u606f..."};
        PostMessageW(notifyHwnd, WM_APP_PROGRESS, 0, reinterpret_cast<LPARAM>(pu));
    }

    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const std::wstring exePath = pninst::joinPath(targetDir, pninst::kExeName);
    const std::wstring uninstPath = pninst::joinPath(targetDir, pninst::kUninstallExeName);

    if (opts.allowShortcuts) {
        if (opts.createDesktop) {
            const std::wstring desk = pninst::getKnownFolderPath(FOLDERID_Desktop);
            if (!desk.empty()) {
                pninst::createShellShortcut(
                    pninst::joinPath(desk, std::wstring(pninst::kAppName) + L".lnk"),
                    exePath, targetDir, exePath,
                    L"\u9879\u76ee\u4fbf\u7b7e - \u8f7b\u91cf\u672c\u5730\u4fbf\u7b7e\u4e0e\u9879\u76ee\u5f85\u529e\u770b\u677f");
            }
        }
        if (opts.createStartMenu) {
            const std::wstring programs = pninst::getKnownFolderPath(FOLDERID_Programs);
            if (!programs.empty()) {
                const std::wstring menuDir = pninst::joinPath(programs, pninst::kAppName);
                pninst::createShellShortcut(
                    pninst::joinPath(menuDir, std::wstring(pninst::kAppName) + L".lnk"),
                    exePath, targetDir, exePath,
                    L"\u9879\u76ee\u4fbf\u7b7e");
                pninst::createShellShortcut(
                    pninst::joinPath(menuDir, std::wstring(L"\u5378\u8f7d ") + pninst::kAppName + L".lnk"),
                    uninstPath, targetDir, uninstPath,
                    L"\u5378\u8f7d \u9879\u76ee\u4fbf\u7b7e");
            }
        }
    }

    if (opts.allowReg && opts.registerUninstall) {
        const HKEY regRoot = pninst::isProcessElevated() ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
        if (!pninst::writeUninstallRegistry(regRoot, targetDir, totalRawBytes) && regRoot != HKEY_CURRENT_USER)
            pninst::writeUninstallRegistry(HKEY_CURRENT_USER, targetDir, totalRawBytes);
    }

    if (SUCCEEDED(comHr))
        CoUninitialize();

    if (notifyHwnd) {
        auto *pu = new ProgressUpdate{1000, L"\u54d2\u54d2~ \u5b89\u88c5\u5b8c\u6210\u5566\uff01\u795d\u4f60\u5929\u5929\u90fd\u6709\u597d\u7075\u611f \u2726"};
        PostMessageW(notifyHwnd, WM_APP_PROGRESS, 0, reinterpret_cast<LPARAM>(pu));
    }
    return true;
}

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

struct SetupWindowState {
    UINT dpi = 96;
    HINSTANCE hInst = nullptr;
    std::unique_ptr<Gdiplus::Bitmap> mascotBmp;
    HFONT fontShowcaseTitle = nullptr;
    HFONT fontHeaderTitle = nullptr;
    HFONT fontBadge = nullptr;
    HFONT fontLabelBold = nullptr;
    HFONT fontSub = nullptr;
    HFONT fontBody = nullptr;
    HFONT fontTileSub = nullptr;
    HBRUSH bgBrush = nullptr;
    HBRUSH whiteBrush = nullptr;

    int leftPanelW = 0;
    RECT pathBoxRc{};

    HWND btnWinMin = nullptr;
    HWND btnWinClose = nullptr;
    HWND editDir = nullptr;
    HWND btnBrowse = nullptr;
    HWND chkDesktop = nullptr;
    HWND chkStartMenu = nullptr;
    HWND chkReg = nullptr;
    HWND chkLaunch = nullptr;
    HWND progress = nullptr;
    HWND status = nullptr;
    HWND btnInstall = nullptr;
    HWND btnCancel = nullptr;

    InstallOptions opts;
    bool checkStates[4] = {true, true, true, true};
    int progressPermille = 0;
    bool installing = false;
    bool finished = false;
    bool installFailed = false;
    std::atomic<bool> cancelRequested{false};
    HANDLE workerThread = nullptr;
};

struct WorkerParam {
    HWND hwnd = nullptr;
    InstallOptions opts;
    std::atomic<bool> *cancelFlag = nullptr;
};

DWORD WINAPI installWorkerThread(LPVOID lpParam)
{
    std::unique_ptr<WorkerParam> wp(static_cast<WorkerParam *>(lpParam));
    std::wstring err;
    const bool ok = performInstallation(wp->opts, wp->hwnd, wp->cancelFlag, err);
    auto *fin = new FinishUpdate{ok, ok ? L"\u54d2\u54d2~ \u5b89\u88c5\u5df2\u987a\u5229\u5b8c\u6210\uff0c\u53ef\u4ee5\u5f00\u59cb\u8bb0\u5f55\u4fbf\u7b7e\u5566 \u2726" : err};
    PostMessageW(wp->hwnd, WM_APP_DONE, 0, reinterpret_cast<LPARAM>(fin));
    return ok ? 0 : 1;
}

std::wstring getWindowTextString(HWND hw)
{
    const int len = GetWindowTextLengthW(hw);
    if (len <= 0)
        return {};
    std::wstring out(static_cast<size_t>(len + 1), L'\0');
    GetWindowTextW(hw, out.data(), len + 1);
    out.resize(static_cast<size_t>(len));
    return out;
}

std::wstring normalizePickedDir(std::wstring p)
{
    p = pninst::trimTrailingBackslashes(std::move(p));
    if (p.empty())
        return p;
    const size_t slash = p.find_last_of(L"\\/");
    const std::wstring leaf = (slash == std::wstring::npos) ? p : p.substr(slash + 1);
    if (!pninst::equalsIgnoreCase(leaf, L"ProjectNote") && leaf != pninst::kAppName)
        p = pninst::joinPath(p, L"ProjectNote");
    return p;
}

void launchInstalledApp(const std::wstring &targetDir)
{
    const std::wstring exePath = pninst::joinPath(targetDir, pninst::kExeName);
    ShellExecuteW(nullptr, L"open", exePath.c_str(), nullptr, targetDir.c_str(), SW_SHOWNORMAL);
}

void startInstallationFromUi(HWND hwnd, SetupWindowState *st)
{
    if (st->installing || st->finished)
        return;

    std::wstring targetDir = pninst::trimTrailingBackslashes(getWindowTextString(st->editDir));
    if (targetDir.empty()) {
        MessageBoxW(hwnd, L"\u8bf7\u9009\u62e9\u6709\u6548\u7684\u5b89\u88c5\u76ee\u5f55\u3002", pninst::kAppName, MB_ICONWARNING);
        return;
    }

    DWORD writeErr = 0;
    if (!pninst::isDirectoryWritable(targetDir, &writeErr)) {
        if ((writeErr == ERROR_ACCESS_DENIED || writeErr == ERROR_WRITE_PROTECT) && !pninst::isProcessElevated()) {
            const int choice = MessageBoxW(
                hwnd,
                L"\u6240\u9009\u76ee\u5f55\u9700\u8981\u7ba1\u7406\u5458\u6743\u9650\u624d\u80fd\u5199\u5165\u3002\n\u662f\u5426\u4ee5\u7ba1\u7406\u5458\u8eab\u4efd\u91cd\u65b0\u542f\u52a8\u5b89\u88c5\u5411\u5bfc\uff1f",
                pninst::kAppName,
                MB_YESNO | MB_ICONQUESTION);
            if (choice == IDYES) {
                std::wstring args = L"--autostart \"/D=" + targetDir + L"\"";
                if (!st->checkStates[0])
                    args += L" --no-desktop";
                if (!st->checkStates[1])
                    args += L" --no-startmenu";
                if (!st->checkStates[2])
                    args += L" --no-reg";
                const HINSTANCE hInst = ShellExecuteW(
                    hwnd, L"runas", pninst::currentExePath().c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
                if (reinterpret_cast<INT_PTR>(hInst) > 32)
                    DestroyWindow(hwnd);
            }
            return;
        }
        MessageBoxW(hwnd,
                    (L"\u6240\u9009\u76ee\u5f55\u65e0\u6cd5\u5199\u5165\uff1a\n" + targetDir).c_str(),
                    pninst::kAppName,
                    MB_ICONERROR);
        return;
    }

    if (!pninst::findRunningProjectNotePids().empty()) {
        const int closeAns = MessageBoxW(
            hwnd,
            L"\u68c0\u6d4b\u5230\u300c\u9879\u76ee\u4fbf\u7b7e\u300d\u6b63\u5728\u8fd0\u884c\uff0c\u9700\u8981\u5173\u95ed\u540e\u624d\u80fd\u8986\u76d6\u5b89\u88c5\u3002\n\u662f\u5426\u7acb\u5373\u5173\u95ed\u5e76\u7ee7\u7eed\uff1f",
            pninst::kAppName,
            MB_YESNO | MB_ICONQUESTION);
        if (closeAns != IDYES)
            return;
        if (!pninst::terminateRunningProjectNote()) {
            MessageBoxW(hwnd,
                        L"\u65e0\u6cd5\u5173\u95ed\u6b63\u5728\u8fd0\u884c\u7684\u300c\u9879\u76ee\u4fbf\u7b7e\u300d\uff0c\u8bf7\u624b\u52a8\u9000\u51fa\u540e\u91cd\u8bd5\u3002",
                        pninst::kAppName,
                        MB_ICONERROR);
            return;
        }
    }

    st->opts.targetDir = targetDir;
    st->opts.createDesktop = st->checkStates[0];
    st->opts.createStartMenu = st->checkStates[1];
    st->opts.registerUninstall = st->checkStates[2];
    st->opts.launchAfter = st->checkStates[3];

    st->installing = true;
    st->installFailed = false;
    st->progressPermille = 0;
    st->cancelRequested = false;
    EnableWindow(st->editDir, FALSE);
    EnableWindow(st->btnBrowse, FALSE);
    EnableWindow(st->chkDesktop, FALSE);
    EnableWindow(st->chkStartMenu, FALSE);
    EnableWindow(st->chkReg, FALSE);
    EnableWindow(st->btnInstall, FALSE);
    SetWindowTextW(st->btnInstall, L"\u6b63\u5728\u5b89\u88c5...");
    InvalidateRect(hwnd, nullptr, FALSE);
    InvalidateRect(st->progress, nullptr, FALSE);
    InvalidateRect(st->status, nullptr, FALSE);
    InvalidateRect(st->btnInstall, nullptr, FALSE);
    InvalidateRect(st->btnBrowse, nullptr, FALSE);
    InvalidateRect(st->chkDesktop, nullptr, FALSE);
    InvalidateRect(st->chkStartMenu, nullptr, FALSE);
    InvalidateRect(st->chkReg, nullptr, FALSE);

    auto *wp = new WorkerParam{hwnd, st->opts, &st->cancelRequested};
    st->workerThread = CreateThread(nullptr, 0, installWorkerThread, wp, 0, nullptr);
}

void rebuildSetupResourcesAndLayout(HWND hwnd, SetupWindowState *st, bool resizeAndCenter)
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
    delFont(st->fontSub);
    delFont(st->fontBody);
    delFont(st->fontTileSub);

    st->fontShowcaseTitle = pninst::createUiFont(st->dpi, 15, FW_BOLD);
    st->fontHeaderTitle = pninst::createUiFont(st->dpi, 13, FW_BOLD);
    st->fontBadge = pninst::createUiFont(st->dpi, 8, FW_BOLD);
    st->fontLabelBold = pninst::createUiFont(st->dpi, 9, FW_BOLD);
    st->fontSub = pninst::createUiFont(st->dpi, 9, FW_NORMAL);
    st->fontBody = pninst::createUiFont(st->dpi, 9, FW_NORMAL);
    st->fontTileSub = pninst::createUiFont(st->dpi, 8, FW_NORMAL);
    if (!st->bgBrush)
        st->bgBrush = CreateSolidBrush(RGB(250, 252, 255));
    if (!st->whiteBrush)
        st->whiteBrush = CreateSolidBrush(RGB(255, 255, 255));
    if (!st->mascotBmp)
        st->mascotBmp = pncute::loadPngResource(st->hInst, pninst::kResourceMascotPngId);

    auto S = [st](int px) { return pninst::scaleDpi(px, st->dpi); };
    const int winW = S(696);
    const int winH = S(452);
    st->leftPanelW = S(224);

    const int rightX = st->leftPanelW + S(24);
    const int contentW = winW - st->leftPanelW - S(48);

    auto place = [&](HWND ctrl, int x, int cyTop, int w, int h, HFONT font) {
        if (!ctrl)
            return;
        MoveWindow(ctrl, x, cyTop, w, h, TRUE);
        SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    };

    // Custom circular window controls at top-right (inside safe >=12px margin)
    const int wcSize = S(28);
    place(st->btnWinMin, winW - S(14) - wcSize - S(8) - wcSize, S(12), wcSize, wcSize, st->fontBadge);
    place(st->btnWinClose, winW - S(14) - wcSize, S(12), wcSize, wcSize, st->fontBadge);

    // Unified Path Input Pill Bar
    const int pathY = S(84);
    const int pathH = S(42);
    st->pathBoxRc = RECT{rightX, pathY, rightX + contentW, pathY + pathH};

    const int browseW = S(84);
    const int browseH = S(32);
    const int browseX = st->pathBoxRc.right - S(5) - browseW;
    place(st->editDir, st->pathBoxRc.left + S(12), pathY + S(11), browseX - (st->pathBoxRc.left + S(20)), S(20), st->fontBody);
    place(st->btnBrowse, browseX, pathY + (pathH - browseH) / 2, browseW, browseH, st->fontBody);

    // 2x2 Cute Option Cards Grid
    const int gridY = S(170);
    const int colGap = S(12);
    const int rowGap = S(10);
    const int tileW = (contentW - colGap) / 2;
    const int tileH = S(58);
    place(st->chkDesktop, rightX, gridY, tileW, tileH, st->fontBody);
    place(st->chkStartMenu, rightX + tileW + colGap, gridY, tileW, tileH, st->fontBody);
    place(st->chkReg, rightX, gridY + tileH + rowGap, tileW, tileH, st->fontBody);
    place(st->chkLaunch, rightX + tileW + colGap, gridY + tileH + rowGap, tileW, tileH, st->fontBody);

    // Bottom Progress & Action Deck
    const int statusY = S(322);
    place(st->status, rightX, statusY, contentW, S(20), st->fontSub);
    place(st->progress, rightX, statusY + S(28), contentW, S(20), st->fontBadge);

    const int btnY = S(388);
    const int btnH = S(38);
    const int installW = S(148);
    const int cancelW = S(94);
    place(st->btnCancel, rightX + contentW - installW - S(12) - cancelW, btnY, cancelW, btnH, st->fontBody);
    place(st->btnInstall, rightX + contentW - installW, btnY, installW, btnH, st->fontLabelBold);

    if (resizeAndCenter)
        pninst::fitAndCenterWindow(hwnd, winW, winH, st->dpi, true);
}

LRESULT CALLBACK setupWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto *st = reinterpret_cast<SetupWindowState *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
        st = static_cast<SetupWindowState *>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

        st->hInst = cs->hInstance;
        st->dpi = pninst::queryWindowDpi(hwnd);
        st->checkStates[0] = st->opts.createDesktop;
        st->checkStates[1] = st->opts.createStartMenu;
        st->checkStates[2] = st->opts.registerUninstall;
        st->checkStates[3] = st->opts.launchAfter;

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

        st->editDir = CreateWindowExW(0, L"EDIT", st->opts.targetDir.c_str(),
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                      0, 0, 10, 10,
                                      hwnd, reinterpret_cast<HMENU>(IDC_EDIT_DIR), cs->hInstance, nullptr);

        st->btnBrowse = CreateWindowW(L"BUTTON", L"\u66f4\u6362\u76ee\u5f55",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                      0, 0, 10, 10,
                                      hwnd, reinterpret_cast<HMENU>(IDC_BTN_BROWSE), cs->hInstance, nullptr);
        pncute::attachHoverTracking(st->btnBrowse);

        auto makeTile = [&](int id, const wchar_t *text) {
            HWND hw = CreateWindowW(L"BUTTON", text,
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                    0, 0, 10, 10,
                                    hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), cs->hInstance, nullptr);
            pncute::attachHoverTracking(hw);
            return hw;
        };

        st->chkDesktop = makeTile(IDC_CHK_DESKTOP, L"\u684c\u9762\u5feb\u6377\u65b9\u5f0f");
        st->chkStartMenu = makeTile(IDC_CHK_STARTMENU, L"\u5f00\u59cb\u83dc\u5355\u5165\u53e3");
        st->chkReg = makeTile(IDC_CHK_REG, L"\u6ce8\u518c\u5378\u8f7d\u4fe1\u606f");
        st->chkLaunch = makeTile(IDC_CHK_LAUNCH, L"\u5b89\u88c5\u540e\u7acb\u5373\u5f00\u542f");

        st->status = CreateWindowW(L"STATIC",
                                   L"\u51c6\u5907\u5c31\u7eea \u00b7 \u4fbf\u7b7e\u6570\u636e\u9ed8\u8ba4\u4fdd\u5b58\u5728\u300c\u6587\u6863\\ProjectNote\\StickyNotes\u300d",
                                   WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
                                   0, 0, 10, 10,
                                   hwnd, reinterpret_cast<HMENU>(IDC_STATUS), cs->hInstance, nullptr);

        st->progress = CreateWindowW(L"STATIC", L"",
                                     WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
                                     0, 0, 10, 10,
                                     hwnd, reinterpret_cast<HMENU>(IDC_PROGRESS), cs->hInstance, nullptr);

        st->btnInstall = CreateWindowW(L"BUTTON", L"\u2726 \u7acb\u5373\u5b89\u88c5",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       0, 0, 10, 10,
                                       hwnd, reinterpret_cast<HMENU>(IDC_BTN_INSTALL), cs->hInstance, nullptr);
        pncute::attachHoverTracking(st->btnInstall);

        st->btnCancel = CreateWindowW(L"BUTTON", L"\u53d6\u6d88",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                      0, 0, 10, 10,
                                      hwnd, reinterpret_cast<HMENU>(IDC_BTN_CANCEL), cs->hInstance, nullptr);
        pncute::attachHoverTracking(st->btnCancel);

        rebuildSetupResourcesAndLayout(hwnd, st, true);

        if (st->opts.autoStart)
            PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDC_BTN_INSTALL, BN_CLICKED), 0);
        return 0;
    }

    case WM_NCHITTEST: {
        if (st) {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            ScreenToClient(hwnd, &pt);
            const HWND interactive[] = {
                st->btnWinMin, st->btnWinClose,
                st->editDir, st->btnBrowse,
                st->chkDesktop, st->chkStartMenu, st->chkReg, st->chkLaunch,
                st->btnInstall, st->btnCancel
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

    case DM_GETDEFID: {
        if (st && !st->installing)
            return MAKELRESULT(IDC_BTN_INSTALL, DC_HASDEFID);
        return 0;
    }

    case WM_DPICHANGED: {
        if (st) {
            st->dpi = HIWORD(wParam);
            const RECT *suggested = reinterpret_cast<const RECT *>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            rebuildSetupResourcesAndLayout(hwnd, st, false);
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
                    L"v0.1.0 \u00b7 Win64",
                    L"\u628a\u7075\u611f\u3001\u5f85\u529e\u548c\u9879\u76ee\u5361\u7247",
                    L"\u6e29\u67d4\u8d34\u8fdb\u684c\u9762\u5c0f\u5929\u5730~",
                    L"\u672c\u5730\u5b58\u50a8 \u00b7 \u9690\u79c1\u5b89\u5fc3",
                    false);

                pncute::drawRightWorkspaceFrame(memDc, st->leftPanelW, w, h, st->dpi);

                const int rightX = st->leftPanelW + S(24);
                const int rightEnd = w - S(24);
                {
                    Gdiplus::Graphics g(memDc);
                    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

                    // Top step sparkle pill
                    pncute::drawFourPointSparkle(
                        g, static_cast<float>(rightX + S(6)), static_cast<float>(S(26)),
                        static_cast<float>(S(6)),
                        st->finished ? Gdiplus::Color(255, 16, 185, 129) : Gdiplus::Color(255, 59, 130, 246));

                    // Mini painted vector folder icon for Path section
                    pncute::drawMiniFolderIcon(
                        g, static_cast<float>(rightX), static_cast<float>(S(60)),
                        static_cast<float>(S(15)), Gdiplus::Color(255, 59, 130, 246));

                    // Mini painted sparkle for Options section
                    pncute::drawFourPointSparkle(
                        g, static_cast<float>(rightX + S(7)), static_cast<float>(S(153)),
                        static_cast<float>(S(6)), Gdiplus::Color(255, 244, 114, 182));

                    // Unified Path Input Pill Box
                    const Gdiplus::RectF boxRc(
                        static_cast<float>(st->pathBoxRc.left),
                        static_cast<float>(st->pathBoxRc.top),
                        static_cast<float>(st->pathBoxRc.right - st->pathBoxRc.left),
                        static_cast<float>(st->pathBoxRc.bottom - st->pathBoxRc.top));
                    const float boxRad = static_cast<float>(S(12));
                    const bool editFocused = (GetFocus() == st->editDir);
                    Gdiplus::SolidBrush shBr(Gdiplus::Color(12, 59, 130, 246));
                    pncute::fillRoundRect(g, Gdiplus::RectF(boxRc.X, boxRc.Y + 2.0f, boxRc.Width, boxRc.Height), boxRad, shBr);
                    Gdiplus::SolidBrush fillBr(Gdiplus::Color(255, 255, 255, 255));
                    pncute::fillRoundRect(g, boxRc, boxRad, fillBr);
                    pncute::strokeRoundRect(g, boxRc, boxRad,
                                            editFocused ? Gdiplus::Color(255, 59, 130, 246)
                                                        : Gdiplus::Color(255, 203, 224, 252),
                                            editFocused ? 1.5f : 1.0f);

                    // Soft divider above bottom action deck
                    Gdiplus::Pen divPen(Gdiplus::Color(255, 226, 236, 250), 1.0f);
                    g.DrawLine(&divPen, static_cast<float>(rightX), static_cast<float>(S(310)),
                               static_cast<float>(rightEnd), static_cast<float>(S(310)));
                }

                // Workspace typography (ClearType)
                SetBkMode(memDc, TRANSPARENT);
                HGDIOBJ oldF = SelectObject(memDc, st->fontHeaderTitle);
                SetTextColor(memDc, RGB(15, 23, 42));
                const wchar_t *headerTitle = st->finished
                                                 ? L"\u5b89\u5bb6\u5b8c\u6210\uff0c\u968f\u65f6\u53ef\u7528"
                                                 : (st->installing ? L"\u6b63\u5728\u5e03\u7f6e\u7a0b\u5e8f\u5c0f\u7a9d..." : L"\u5b89\u88c5\u5411\u5bfc \u00b7 \u6311\u9009\u5c0f\u7a9d");
                RECT hRc{rightX + S(18), S(12), w - S(92), S(40)};
                DrawTextW(memDc, headerTitle, -1, &hRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                SelectObject(memDc, st->fontLabelBold);
                SetTextColor(memDc, RGB(51, 65, 85));
                RECT sec1Rc{rightX + S(21), S(56), rightX + S(160), S(78)};
                DrawTextW(memDc, L"\u5b89\u88c5\u76ee\u5f55", -1, &sec1Rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                RECT sec2Rc{rightX + S(21), S(142), rightX + S(160), S(164)};
                DrawTextW(memDc, L"\u8d34\u5fc3\u8bbe\u7f6e", -1, &sec2Rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                SelectObject(memDc, st->fontTileSub);
                SetTextColor(memDc, RGB(148, 163, 184));
                RECT h1Rc{rightX + S(160), S(56), rightEnd, S(78)};
                DrawTextW(memDc, L"\u5efa\u8bae\u4fdd\u6301\u9ed8\u8ba4\u8def\u5f84", -1, &h1Rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

                RECT h2Rc{rightX + S(160), S(142), rightEnd, S(164)};
                DrawTextW(memDc, L"\u70b9\u51fb\u5361\u7247\u5373\u53ef\u5207\u6362", -1, &h2Rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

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
        case IDC_BTN_BROWSE:
            pncute::drawPillButton(dis, st->dpi, st->fontBody,
                                   {pncute::PillTone::SoftSecondary, RGB(255, 255, 255)});
            return TRUE;
        case IDC_CHK_DESKTOP:
            pncute::drawOptionTile(dis, st->dpi, st->fontLabelBold, st->fontTileSub,
                                   L"\u684c\u9762\u5feb\u6377\u65b9\u5f0f", L"\u5728\u684c\u9762\u751f\u6210\u542f\u52a8\u56fe\u6807",
                                   st->checkStates[0], pncute::TileTone::BlueSky, canvasBg);
            return TRUE;
        case IDC_CHK_STARTMENU:
            pncute::drawOptionTile(dis, st->dpi, st->fontLabelBold, st->fontTileSub,
                                   L"\u5f00\u59cb\u83dc\u5355\u5165\u53e3", L"\u6dfb\u52a0\u5230\u7cfb\u7edf\u5e94\u7528\u5217\u8868",
                                   st->checkStates[1], pncute::TileTone::BlueSky, canvasBg);
            return TRUE;
        case IDC_CHK_REG:
            pncute::drawOptionTile(dis, st->dpi, st->fontLabelBold, st->fontTileSub,
                                   L"\u6ce8\u518c\u5378\u8f7d\u4fe1\u606f", L"\u53ef\u5728\u7cfb\u7edf\u8bbe\u7f6e\u4e2d\u5378\u8f7d",
                                   st->checkStates[2], pncute::TileTone::BlueSky, canvasBg);
            return TRUE;
        case IDC_CHK_LAUNCH:
            pncute::drawOptionTile(dis, st->dpi, st->fontLabelBold, st->fontTileSub,
                                   L"\u5b89\u88c5\u540e\u7acb\u5373\u5f00\u542f", L"\u7acb\u523b\u5524\u9192\u9879\u76ee\u4fbf\u7b7e \u2726",
                                   st->checkStates[3], pncute::TileTone::BlueSky, canvasBg);
            return TRUE;
        case IDC_STATUS:
            pncute::drawCuteStatusLine(dis, st->dpi, st->fontTileSub, canvasBg,
                                       st->finished, st->installFailed);
            return TRUE;
        case IDC_PROGRESS:
            pncute::drawCuteProgressBar(dis, st->dpi, st->fontBadge, canvasBg,
                                        st->progressPermille, st->finished, st->installFailed);
            return TRUE;
        case IDC_BTN_INSTALL: {
            const pncute::PillTone tone = st->finished ? pncute::PillTone::SuccessMint : pncute::PillTone::PrimaryBlue;
            pncute::drawPillButton(dis, st->dpi, st->fontLabelBold, {tone, canvasBg});
            return TRUE;
        }
        case IDC_BTN_CANCEL:
            pncute::drawPillButton(dis, st->dpi, st->fontBody,
                                   {pncute::PillTone::SoftNeutral, canvasBg});
            return TRUE;
        default:
            break;
        }
        break;
    }

    case WM_CTLCOLOREDIT: {
        if (st && reinterpret_cast<HWND>(lParam) == st->editDir) {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetBkColor(hdc, RGB(255, 255, 255));
            SetTextColor(hdc, RGB(30, 41, 59));
            return reinterpret_cast<INT_PTR>(st->whiteBrush);
        }
        break;
    }

    case WM_COMMAND: {
        if (!st)
            break;
        const int id = LOWORD(wParam);
        const int code = HIWORD(wParam);
        if (id == IDC_EDIT_DIR && (code == EN_SETFOCUS || code == EN_KILLFOCUS)) {
            InvalidateRect(hwnd, &st->pathBoxRc, FALSE);
            return 0;
        }
        if (code == BN_CLICKED) {
            if (id == IDC_BTN_WIN_MIN) {
                ShowWindow(hwnd, SW_MINIMIZE);
                return 0;
            }
            if (id == IDC_BTN_WIN_CLOSE || id == IDC_BTN_CANCEL || id == IDCANCEL) {
                SendMessageW(hwnd, WM_CLOSE, 0, 0);
                return 0;
            }
            if (id == IDC_CHK_DESKTOP && !st->installing && !st->finished) {
                st->checkStates[0] = !st->checkStates[0];
                InvalidateRect(st->chkDesktop, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_CHK_STARTMENU && !st->installing && !st->finished) {
                st->checkStates[1] = !st->checkStates[1];
                InvalidateRect(st->chkStartMenu, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_CHK_REG && !st->installing && !st->finished) {
                st->checkStates[2] = !st->checkStates[2];
                InvalidateRect(st->chkReg, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_CHK_LAUNCH) {
                st->checkStates[3] = !st->checkStates[3];
                InvalidateRect(st->chkLaunch, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_BTN_BROWSE && !st->installing && !st->finished) {
                std::wstring picked;
                const std::wstring cur = getWindowTextString(st->editDir);
                if (pninst::browseForFolder(hwnd, cur, picked)) {
                    picked = normalizePickedDir(picked);
                    SetWindowTextW(st->editDir, picked.c_str());
                }
                return 0;
            }
            if (id == IDC_BTN_INSTALL) {
                if (st->finished) {
                    if (st->checkStates[3])
                        launchInstalledApp(st->opts.targetDir);
                    DestroyWindow(hwnd);
                    return 0;
                }
                startInstallationFromUi(hwnd, st);
                return 0;
            }
        }
        if (id == IDCANCEL) {
            SendMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        break;
    }

    case WM_APP_PROGRESS: {
        std::unique_ptr<ProgressUpdate> pu(reinterpret_cast<ProgressUpdate *>(lParam));
        if (st && pu) {
            st->progressPermille = pu->permille;
            InvalidateRect(st->progress, nullptr, FALSE);
            SetWindowTextW(st->status, pu->statusText.c_str());
            InvalidateRect(st->status, nullptr, FALSE);
        }
        return 0;
    }

    case WM_APP_DONE: {
        std::unique_ptr<FinishUpdate> fin(reinterpret_cast<FinishUpdate *>(lParam));
        if (st) {
            st->installing = false;
            if (st->workerThread) {
                WaitForSingleObject(st->workerThread, 3000);
                CloseHandle(st->workerThread);
                st->workerThread = nullptr;
            }
            if (fin && fin->success) {
                st->finished = true;
                st->installFailed = false;
                st->progressPermille = 1000;
                SetWindowTextW(st->status, fin->message.c_str());
                SetWindowTextW(st->btnInstall, L"\u7acb\u5373\u5f00\u542f \u2726");
                EnableWindow(st->btnInstall, TRUE);
                EnableWindow(st->btnCancel, FALSE);
                InvalidateRect(hwnd, nullptr, FALSE);
                InvalidateRect(st->progress, nullptr, FALSE);
                InvalidateRect(st->status, nullptr, FALSE);
                InvalidateRect(st->btnInstall, nullptr, FALSE);
                InvalidateRect(st->btnCancel, nullptr, FALSE);
                SetFocus(st->btnInstall);
            } else {
                st->installFailed = true;
                const std::wstring msgText = fin ? fin->message : L"\u5b89\u88c5\u8fc7\u7a0b\u53d1\u751f\u672a\u77e5\u9519\u8bef\u3002";
                SetWindowTextW(st->status, msgText.c_str());
                EnableWindow(st->editDir, TRUE);
                EnableWindow(st->btnBrowse, TRUE);
                EnableWindow(st->chkDesktop, TRUE);
                EnableWindow(st->chkStartMenu, TRUE);
                EnableWindow(st->chkReg, TRUE);
                EnableWindow(st->btnInstall, TRUE);
                SetWindowTextW(st->btnInstall, L"\u91cd\u65b0\u5b89\u88c5");
                InvalidateRect(hwnd, nullptr, FALSE);
                InvalidateRect(st->progress, nullptr, FALSE);
                InvalidateRect(st->status, nullptr, FALSE);
                InvalidateRect(st->btnBrowse, nullptr, FALSE);
                InvalidateRect(st->btnInstall, nullptr, FALSE);
                InvalidateRect(st->chkDesktop, nullptr, FALSE);
                InvalidateRect(st->chkStartMenu, nullptr, FALSE);
                InvalidateRect(st->chkReg, nullptr, FALSE);
                MessageBoxW(hwnd, msgText.c_str(), pninst::kAppName, MB_ICONERROR);
            }
        }
        return 0;
    }

    case WM_CLOSE: {
        if (st && st->installing) {
            const int ans = MessageBoxW(
                hwnd,
                L"\u6b63\u5728\u5b89\u88c5\u4e2d\uff0c\u786e\u5b9a\u8981\u53d6\u6d88\u5b89\u88c5\u5417\uff1f",
                pninst::kAppName,
                MB_YESNO | MB_ICONQUESTION);
            if (ans == IDYES) {
                st->cancelRequested = true;
                EnableWindow(st->btnCancel, FALSE);
                InvalidateRect(st->btnCancel, nullptr, FALSE);
            }
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    }

    case WM_DESTROY: {
        if (st) {
            if (st->workerThread) {
                st->cancelRequested = true;
                WaitForSingleObject(st->workerThread, 5000);
                CloseHandle(st->workerThread);
                st->workerThread = nullptr;
            }
            st->mascotBmp.reset();
            auto delF = [](HFONT &f) { if (f) DeleteObject(f); f = nullptr; };
            delF(st->fontShowcaseTitle);
            delF(st->fontHeaderTitle);
            delF(st->fontBadge);
            delF(st->fontLabelBold);
            delF(st->fontSub);
            delF(st->fontBody);
            delF(st->fontTileSub);
            if (st->bgBrush)
                DeleteObject(st->bgBrush);
            if (st->whiteBrush)
                DeleteObject(st->whiteBrush);
        }
        PostQuitMessage(0);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void parseArgs(InstallOptions &opts)
{
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv)
        return;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (pninst::equalsIgnoreCase(arg, L"/S") || pninst::equalsIgnoreCase(arg, L"--silent")) {
            opts.silent = true;
            opts.launchAfter = false;
        } else if (pninst::equalsIgnoreCase(arg, L"--autostart")) {
            opts.autoStart = true;
        } else if (pninst::equalsIgnoreCase(arg, L"--no-desktop")) {
            opts.createDesktop = false;
        } else if (pninst::equalsIgnoreCase(arg, L"--no-startmenu")) {
            opts.createStartMenu = false;
        } else if (pninst::equalsIgnoreCase(arg, L"--no-shortcuts")) {
            opts.allowShortcuts = false;
            opts.createDesktop = false;
            opts.createStartMenu = false;
        } else if (pninst::equalsIgnoreCase(arg, L"--no-reg")) {
            opts.allowReg = false;
            opts.registerUninstall = false;
        } else if (arg.size() > 3 && (arg.rfind(L"/D=", 0) == 0 || arg.rfind(L"/d=", 0) == 0)) {
            opts.targetDir = arg.substr(3);
        } else if (arg.size() > 5 && (arg.rfind(L"/DIR=", 0) == 0 || arg.rfind(L"/dir=", 0) == 0)) {
            opts.targetDir = arg.substr(5);
        } else if (arg.size() > 6 && arg.rfind(L"--dir=", 0) == 0) {
            opts.targetDir = arg.substr(6);
        }
    }
    LocalFree(argv);
    if (opts.targetDir.empty())
        opts.targetDir = pninst::defaultInstallDir();
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow)
{
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    InstallOptions opts;
    parseArgs(opts);

    if (opts.silent) {
        pninst::terminateRunningProjectNote();
        std::wstring err;
        const bool ok = performInstallation(opts, nullptr, nullptr, err);
        if (SUCCEEDED(comHr))
            CoUninitialize();
        return ok ? 0 : 1;
    }

    pncute::GdiplusSession gdip;
    auto state = std::make_unique<SetupWindowState>();
    state->opts = opts;
    state->bgBrush = CreateSolidBrush(RGB(250, 252, 255));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = setupWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(pninst::kResourceIconId),
                                             IMAGE_ICON, 0, 0, LR_DEFAULTSIZE));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(pninst::kResourceIconId),
                                               IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    wc.hbrBackground = state->bgBrush;
    wc.lpszClassName = L"ProjectNoteSetupWindowClass";
    RegisterClassExW(&wc);

    POINT cursorPt{0, 0};
    GetCursorPos(&cursorPt);
    const UINT screenDpi = pninst::queryPointDpi(cursorPt);
    const DWORD style = WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT winRect{0, 0, pninst::scaleDpi(696, screenDpi), pninst::scaleDpi(452, screenDpi)};
    pninst::adjustWindowRectDpi(&winRect, style, 0, screenDpi);

    const int w = winRect.right - winRect.left;
    const int h = winRect.bottom - winRect.top;
    const int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    const int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName,
        L"\u9879\u76ee\u4fbf\u7b7e v0.1.0 - \u5b89\u88c5\u5411\u5bfc",
        style, sx, sy, w, h, nullptr, nullptr, hInstance, state.get());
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
    return static_cast<int>(msg.wParam);
}
