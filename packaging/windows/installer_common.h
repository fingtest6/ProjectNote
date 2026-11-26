#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <commctrl.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <cstdint>
#include <cwctype>
#include <string>
#include <vector>

namespace pninst {

constexpr const wchar_t *kAppName = L"\u9879\u76ee\u4fbf\u7b7e"; // 项目便签
constexpr const wchar_t *kAppDisplayName = L"\u9879\u76ee\u4fbf\u7b7e (ProjectNote)";
constexpr const wchar_t *kAppVersion = L"0.1.0";
constexpr const wchar_t *kAppPublisher = L"ProjectNote";
constexpr const wchar_t *kExeName = L"ProjectNote.exe";
constexpr const wchar_t *kUninstallExeName = L"Uninstall.exe";
constexpr const wchar_t *kManifestFileName = L".pn_installed_files.txt";
constexpr const wchar_t *kUninstallRegSubkey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\ProjectNote";

constexpr uint32_t kPayloadMagic = 0x4B504E50u; // "PNPK" little-endian
constexpr uint32_t kPayloadVersion = 1u;
constexpr int kResourcePayloadId = 201;
constexpr int kResourceMascotPngId = 202;
constexpr int kResourceIconId = 101;

struct ScopedHandle {
    HANDLE h = nullptr;
    explicit ScopedHandle(HANDLE handle = nullptr) : h(handle) {}
    ~ScopedHandle()
    {
        if (h && h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
    ScopedHandle(const ScopedHandle &) = delete;
    ScopedHandle &operator=(const ScopedHandle &) = delete;
    bool valid() const { return h && h != INVALID_HANDLE_VALUE; }
};

inline std::wstring utf8ToWide(const std::string &s)
{
    if (s.empty())
        return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0)
        return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

inline std::string wideToUtf8(const std::wstring &w)
{
    if (w.empty())
        return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0)
        return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

inline std::wstring trimTrailingBackslashes(std::wstring p)
{
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
        p.pop_back();
    if (p.size() == 2 && p[1] == L':')
        p.push_back(L'\\');
    return p;
}

inline std::wstring joinPath(const std::wstring &a, const std::wstring &b)
{
    if (a.empty())
        return b;
    if (b.empty())
        return a;
    std::wstring out = a;
    if (out.back() != L'\\' && out.back() != L'/')
        out.push_back(L'\\');
    out += b;
    return out;
}

inline bool isSafeRelativePath(const std::wstring &rel)
{
    if (rel.empty())
        return false;
    if (rel.front() == L'\\' || rel.front() == L'/')
        return false;
    if (rel.find(L':') != std::wstring::npos)
        return false;
    size_t start = 0;
    while (start <= rel.size()) {
        const size_t slash = rel.find_first_of(L"\\/", start);
        const std::wstring seg = (slash == std::wstring::npos)
                                     ? rel.substr(start)
                                     : rel.substr(start, slash - start);
        if (seg.empty() || seg == L"." || seg == L"..")
            return false;
        if (slash == std::wstring::npos)
            break;
        start = slash + 1;
    }
    return true;
}

inline bool createDirectoryRecursive(const std::wstring &dirPath, DWORD *outLastError = nullptr)
{
    const std::wstring norm = trimTrailingBackslashes(dirPath);
    if (norm.empty()) {
        if (outLastError)
            *outLastError = ERROR_INVALID_NAME;
        return false;
    }
    const DWORD attrs = GetFileAttributesW(norm.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY))
        return true;

    std::wstring acc;
    size_t idx = 0;
    if (norm.size() >= 2 && norm[1] == L':') {
        acc = norm.substr(0, 2);
        idx = 2;
        if (idx < norm.size() && (norm[idx] == L'\\' || norm[idx] == L'/')) {
            acc.push_back(L'\\');
            ++idx;
        }
    }
    while (idx <= norm.size()) {
        const size_t sep = norm.find_first_of(L"\\/", idx);
        const std::wstring part = (sep == std::wstring::npos)
                                      ? norm.substr(idx)
                                      : norm.substr(idx, sep - idx);
        if (!part.empty()) {
            if (!acc.empty() && acc.back() != L'\\')
                acc.push_back(L'\\');
            acc += part;
            if (!CreateDirectoryW(acc.c_str(), nullptr)) {
                const DWORD err = GetLastError();
                if (err != ERROR_ALREADY_EXISTS) {
                    if (outLastError)
                        *outLastError = err;
                    return false;
                }
            }
        }
        if (sep == std::wstring::npos)
            break;
        idx = sep + 1;
    }
    return true;
}

inline bool isDirectoryWritable(const std::wstring &dirPath, DWORD *outErr = nullptr)
{
    std::wstring probeDir = trimTrailingBackslashes(dirPath);
    // Find nearest existing ancestor to test write permission if dir doesn't exist yet
    std::wstring existing = probeDir;
    while (!existing.empty()) {
        const DWORD attrs = GetFileAttributesW(existing.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY))
            break;
        const size_t slash = existing.find_last_of(L"\\/");
        if (slash == std::wstring::npos || (slash == 2 && existing[1] == L':')) {
            if (existing.size() >= 3 && existing[1] == L':')
                existing = existing.substr(0, 3);
            else
                existing.clear();
            break;
        }
        existing.resize(slash);
    }
    if (existing.empty())
        existing = L".";

    const std::wstring testFile = joinPath(existing, L".pn_write_probe_" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    HANDLE h = CreateFileW(testFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr)
            *outErr = GetLastError();
        return false;
    }
    CloseHandle(h);
    return true;
}

inline std::wstring getKnownFolderPath(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &raw)) && raw) {
        out = raw;
        CoTaskMemFree(raw);
    }
    return out;
}

inline std::wstring defaultInstallDir()
{
    const std::wstring localApp = getKnownFolderPath(FOLDERID_LocalAppData);
    if (!localApp.empty())
        return joinPath(joinPath(localApp, L"Programs"), L"ProjectNote");
    return L"C:\\ProjectNote";
}

inline bool equalsIgnoreCase(const std::wstring &a, const std::wstring &b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i]))
            return false;
    }
    return true;
}

inline std::vector<DWORD> findRunningProjectNotePids()
{
    std::vector<DWORD> pids;
    ScopedHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap.valid())
        return pids;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap.h, &pe)) {
        do {
            if (equalsIgnoreCase(pe.szExeFile, kExeName) && pe.th32ProcessID != GetCurrentProcessId())
                pids.push_back(pe.th32ProcessID);
        } while (Process32NextW(snap.h, &pe));
    }
    return pids;
}

struct CloseWindowCtx {
    DWORD pid = 0;
};

inline BOOL CALLBACK enumClosePidWindowProc(HWND hwnd, LPARAM lParam)
{
    auto *ctx = reinterpret_cast<CloseWindowCtx *>(lParam);
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid == ctx->pid)
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    return TRUE;
}

inline bool terminateRunningProjectNote()
{
    const std::vector<DWORD> pids = findRunningProjectNotePids();
    if (pids.empty())
        return true;

    for (DWORD pid : pids) {
        CloseWindowCtx ctx{pid};
        EnumWindows(enumClosePidWindowProc, reinterpret_cast<LPARAM>(&ctx));
    }

    const DWORD deadline = GetTickCount() + 2500;
    while (GetTickCount() < deadline) {
        if (findRunningProjectNotePids().empty())
            return true;
        Sleep(100);
    }

    for (DWORD pid : findRunningProjectNotePids()) {
        ScopedHandle proc(OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid));
        if (proc.valid()) {
            TerminateProcess(proc.h, 0);
            WaitForSingleObject(proc.h, 2000);
        }
    }
    return findRunningProjectNotePids().empty();
}

inline bool createShellShortcut(const std::wstring &lnkPath,
                                const std::wstring &targetPath,
                                const std::wstring &workingDir,
                                const std::wstring &iconPath,
                                const std::wstring &description,
                                const std::wstring &args = L"")
{
    const size_t slash = lnkPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        if (!createDirectoryRecursive(lnkPath.substr(0, slash)))
            return false;
    }

    IShellLinkW *psl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, reinterpret_cast<void **>(&psl));
    if (FAILED(hr) || !psl)
        return false;

    psl->SetPath(targetPath.c_str());
    if (!workingDir.empty())
        psl->SetWorkingDirectory(workingDir.c_str());
    if (!iconPath.empty())
        psl->SetIconLocation(iconPath.c_str(), 0);
    if (!description.empty())
        psl->SetDescription(description.c_str());
    if (!args.empty())
        psl->SetArguments(args.c_str());

    IPersistFile *ppf = nullptr;
    hr = psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&ppf));
    bool ok = false;
    if (SUCCEEDED(hr) && ppf) {
        ok = SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

inline UINT queryWindowDpi(HWND hwnd)
{
    using GetDpiForWindowFn = UINT(WINAPI *)(HWND);
    static auto fn = reinterpret_cast<GetDpiForWindowFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (fn && hwnd) {
        const UINT d = fn(hwnd);
        if (d > 0)
            return d;
    }
    HDC hdc = GetDC(hwnd);
    const int d = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc)
        ReleaseDC(hwnd, hdc);
    return d > 0 ? static_cast<UINT>(d) : 96u;
}

inline UINT queryPointDpi(POINT pt)
{
    using GetDpiForMonitorFn = HRESULT(WINAPI *)(HMONITOR, int, UINT *, UINT *);
    static GetDpiForMonitorFn getDpiForMonitor = []() -> GetDpiForMonitorFn {
        HMODULE shcore = LoadLibraryW(L"shcore.dll");
        if (!shcore)
            return nullptr;
        return reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(shcore, "GetDpiForMonitor"));
    }();
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    if (getDpiForMonitor && mon) {
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(getDpiForMonitor(mon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx > 0)
            return dx;
    }
    return queryWindowDpi(nullptr);
}

inline void adjustWindowRectDpi(RECT *rc, DWORD style, DWORD exStyle, UINT dpi)
{
    using AdjustWindowRectExForDpiFn = BOOL(WINAPI *)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static auto fn = reinterpret_cast<AdjustWindowRectExForDpiFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    if (fn && dpi > 0) {
        if (fn(rc, style, FALSE, exStyle, dpi))
            return;
    }
    AdjustWindowRectEx(rc, style, FALSE, exStyle);
}

inline void fitAndCenterWindow(HWND hwnd, int clientW, int clientH, UINT dpi, bool centerOnMonitor)
{
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
    RECT rc{0, 0, clientW, clientH};
    adjustWindowRectDpi(&rc, style, exStyle, dpi);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;

    if (!centerOnMonitor) {
        SetWindowPos(hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (mon && GetMonitorInfoW(mon, &mi))
        work = mi.rcWork;

    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;
    if (x < work.left)
        x = work.left;
    if (y < work.top)
        y = work.top;
    SetWindowPos(hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

inline int scaleDpi(int px, UINT dpi)
{
    return MulDiv(px, static_cast<int>(dpi), 96);
}

inline HFONT createUiFont(UINT dpi, int pointSize, int weight = FW_NORMAL)
{
    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(pointSize, static_cast<int>(dpi), 72);
    lf.lfWeight = weight;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lstrcpynW(lf.lfFaceName, L"Microsoft YaHei UI", LF_FACESIZE);
    return CreateFontIndirectW(&lf);
}

inline bool writeUninstallRegistry(HKEY root,
                                   const std::wstring &installDir,
                                   uint64_t totalBytes)
{
    HKEY hKey = nullptr;
    const LONG rc = RegCreateKeyExW(root, kUninstallRegSubkey, 0, nullptr,
                                    REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY,
                                    nullptr, &hKey, nullptr);
    if (rc != ERROR_SUCCESS)
        return false;

    auto setStr = [&](const wchar_t *name, const std::wstring &val) {
        RegSetValueExW(hKey, name, 0, REG_SZ,
                       reinterpret_cast<const BYTE *>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    };
    auto setDword = [&](const wchar_t *name, DWORD val) {
        RegSetValueExW(hKey, name, 0, REG_DWORD,
                       reinterpret_cast<const BYTE *>(&val), sizeof(val));
    };

    const std::wstring exePath = joinPath(installDir, kExeName);
    const std::wstring uninstPath = joinPath(installDir, kUninstallExeName);
    setStr(L"DisplayName", kAppDisplayName);
    setStr(L"DisplayVersion", kAppVersion);
    setStr(L"Publisher", kAppPublisher);
    setStr(L"DisplayIcon", L"\"" + exePath + L"\",0");
    setStr(L"InstallLocation", installDir);
    setStr(L"UninstallString", L"\"" + uninstPath + L"\"");
    setStr(L"QuietUninstallString", L"\"" + uninstPath + L"\" /S");
    setDword(L"EstimatedSize", static_cast<DWORD>((totalBytes + 1023ULL) / 1024ULL));
    setDword(L"NoModify", 1);
    setDword(L"NoRepair", 1);

    RegCloseKey(hKey);
    return true;
}

inline void deleteUninstallRegistry()
{
    RegDeleteTreeW(HKEY_CURRENT_USER, kUninstallRegSubkey);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, kUninstallRegSubkey);
}

inline bool isProcessElevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    ScopedHandle guard(token);
    TOKEN_ELEVATION elev{};
    DWORD len = 0;
    if (GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &len))
        return elev.TokenIsElevated != 0;
    return false;
}

inline std::wstring currentExePath()
{
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0)
            return {};
        if (n < buf.size() - 1) {
            buf.resize(n);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

inline bool browseForFolder(HWND owner, const std::wstring &initialDir, std::wstring &outDir)
{
    IFileOpenDialog *pfd = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IFileOpenDialog, reinterpret_cast<void **>(&pfd));
    if (FAILED(hr) || !pfd)
        return false;

    DWORD opts = 0;
    if (SUCCEEDED(pfd->GetOptions(&opts)))
        pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    pfd->SetTitle(L"\u9009\u62e9\u5b89\u88c5\u76ee\u5f55"); // 选择安装目录

    if (!initialDir.empty()) {
        IShellItem *psi = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(initialDir.c_str(), nullptr,
                                                 IID_IShellItem, reinterpret_cast<void **>(&psi))) && psi) {
            pfd->SetFolder(psi);
            psi->Release();
        }
    }

    bool chosen = false;
    if (SUCCEEDED(pfd->Show(owner))) {
        IShellItem *res = nullptr;
        if (SUCCEEDED(pfd->GetResult(&res)) && res) {
            PWSTR path = nullptr;
            if (SUCCEEDED(res->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                outDir = path;
                CoTaskMemFree(path);
                chosen = !outDir.empty();
            }
            res->Release();
        }
    }
    pfd->Release();
    return chosen;
}

inline bool removeDirectoryIfEmptyBottomUp(const std::wstring &dirPath, const std::wstring &stopRoot)
{
    std::wstring cur = trimTrailingBackslashes(dirPath);
    const std::wstring root = trimTrailingBackslashes(stopRoot);
    while (!cur.empty() && !equalsIgnoreCase(cur, root)) {
        if (!RemoveDirectoryW(cur.c_str()))
            return false;
        const size_t slash = cur.find_last_of(L"\\/");
        if (slash == std::wstring::npos || (slash == 2 && cur[1] == L':'))
            break;
        cur.resize(slash);
    }
    return true;
}

} // namespace pninst
