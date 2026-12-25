// SPDX-License-Identifier: MIT
// TT3VR Launcher - installs / updates / uninstalls the TT3 VR mod and edits common settings.
// Native Win32, no external runtime required. Build: scripts/build-release.sh
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <cstdio>
#include <cwchar>
#include <algorithm>

#define TT3VR_VERSION L"0.4.6"
static const wchar_t* kAppId = L"1924170";

enum {
    IDC_PATH = 100, IDC_BROWSE, IDC_REDETECT, IDC_STATUS, IDC_RUNTIME,
    IDC_INSTALL, IDC_UNINSTALL, IDC_LAUNCH, IDC_OPENFOLDER,
    IDC_PRESET_PERF, IDC_PRESET_BAL, IDC_PRESET_ULTRA, IDC_PRESET_PERF095,
    IDC_IPD, IDC_FOV, IDC_SEAT, IDC_SCALE, IDC_SHARP, IDC_HANDLEBAR, IDC_LEAN, IDC_OVERRIDE,
    IDC_LOAD, IDC_SAVE, IDC_PREFLIGHT, IDC_FIX_CONFIG, IDC_LOG
};

static HWND g_main;
static HFONT g_font;
static std::wstring g_exeDir;
static std::wstring g_payloadDir;
static std::wstring g_gameDir;
static std::vector<std::wstring> g_logLines;

// ---------------------------------------------------------------- helpers
static std::wstring Join(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (a.back() == L'\\' || a.back() == L'/') return a + b;
    return a + L"\\" + b;
}
static bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static std::wstring Lower(std::wstring s) { for (auto& c : s) c = towlower(c); return s; }

static void Log(const std::wstring& s) {
    g_logLines.push_back(s);
    if (g_logLines.size() > 200) g_logLines.erase(g_logLines.begin());
    std::wstring all;
    for (auto& l : g_logLines) { all += l; all += L"\r\n"; }
    HWND h = GetDlgItem(g_main, IDC_LOG);
    SetWindowTextW(h, all.c_str());
    SendMessageW(h, EM_LINESCROLL, 0, (LPARAM)g_logLines.size());
}

static bool ReadAllText(const std::wstring& path, std::string& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD sz = GetFileSize(f, nullptr), rd = 0;
    out.resize(sz);
    BOOL ok = ReadFile(f, &out[0], sz, &rd, nullptr);
    CloseHandle(f);
    out.resize(rd);
    return ok != 0;
}
static bool WriteAllText(const std::wstring& path, const std::string& s) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(f, s.data(), (DWORD)s.size(), &wr, nullptr);
    CloseHandle(f);
    return ok && wr == s.size();
}

static bool SameFile(const std::wstring& a, const std::wstring& b) {
    std::string x, y;
    if (!ReadAllText(a, x) || !ReadAllText(b, y)) return false;
    return x == y;
}

static bool RegReadString(HKEY root, const wchar_t* sub, const wchar_t* name, REGSAM extra, std::wstring& out) {
    HKEY k;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ | extra, &k) != ERROR_SUCCESS) return false;
    wchar_t buf[1024]; DWORD sz = sizeof(buf), type = 0;
    LONG r = RegQueryValueExW(k, name, nullptr, &type, (LPBYTE)buf, &sz);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return false;
    buf[(sizeof(buf) / sizeof(buf[0])) - 1] = 0;
    out = buf;
    for (auto& c : out) if (c == L'/') c = L'\\';
    return !out.empty();
}

// ---------------------------------------------------------------- game detection
static std::wstring GameConfigPath();
static bool IsGameDir(const std::wstring& d) { return !d.empty() && Exists(Join(d, L"TT3.exe")); }

// Extract quoted strings from a VDF line.
static std::vector<std::string> VdfStrings(const std::string& line) {
    std::vector<std::string> v;
    size_t i = 0;
    while (i < line.size()) {
        if (line[i] == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (line[i] == '"') {
            std::string s; i++;
            while (i < line.size() && line[i] != '"') {
                if (line[i] == '\\' && i + 1 < line.size()) { s += line[i + 1]; i += 2; }
                else s += line[i++];
            }
            i++;
            v.push_back(s);
        } else i++;
    }
    return v;
}
static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::wstring FindSteamRoot() {
    std::wstring p;
    if (RegReadString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", 0, p) && Exists(p)) return p;
    if (RegReadString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath", 0, p) && Exists(p)) return p;
    if (RegReadString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath", KEY_WOW64_64KEY, p) && Exists(p)) return p;
    return L"";
}

static std::wstring LibraryGameDir(const std::wstring& lib) {
    std::wstring manifest = Join(lib, L"steamapps\\appmanifest_1924170.acf");
    std::string txt;
    std::wstring installdir = L"TT3";
    bool haveManifest = ReadAllText(manifest, txt);
    if (haveManifest) {
        size_t pos = 0;
        while (pos < txt.size()) {
            size_t e = txt.find('\n', pos);
            if (e == std::string::npos) e = txt.size();
            auto v = VdfStrings(txt.substr(pos, e - pos));
            if (v.size() >= 2 && v[0] == "installdir") { installdir = Utf8ToWide(v[1]); break; }
            pos = e + 1;
        }
    }
    std::wstring d = Join(lib, L"steamapps\\common\\" + installdir);
    if (IsGameDir(d)) return d;
    d = Join(lib, L"steamapps\\common\\TT3");
    if (IsGameDir(d)) return d;
    return L"";
}

static std::wstring DetectGameDir(std::wstring& why) {
    // 1. Launcher placed inside the game folder.
    if (IsGameDir(g_exeDir)) { why = L"Launcher is in the game folder."; return g_exeDir; }
    std::wstring steam = FindSteamRoot();
    if (steam.empty()) { why = L"Steam not found in the registry. Use Browse to pick the TT3 folder."; return L""; }
    std::vector<std::wstring> libs{ steam };
    std::string vdf;
    if (ReadAllText(Join(steam, L"steamapps\\libraryfolders.vdf"), vdf)) {
        size_t pos = 0; int idx = 0;
        while (pos < vdf.size()) {
            size_t e = vdf.find('\n', pos);
            if (e == std::string::npos) e = vdf.size();
            auto v = VdfStrings(vdf.substr(pos, e - pos));
            if (v.size() >= 2 && (v[0] == "path" || (v[0].size() <= 3 && !v[0].empty() && isdigit((unsigned char)v[0][0]) && v[1].size() > 2 && v[1][1] == ':'))) {
                std::wstring lib = Utf8ToWide(v[1]);
                for (auto& c : lib) if (c == L'/') c = L'\\';
                if (std::find(libs.begin(), libs.end(), lib) == libs.end()) libs.push_back(lib);
            }
            pos = e + 1; idx++;
        }
    }
    for (auto& lib : libs) {
        std::wstring d = LibraryGameDir(lib);
        if (!d.empty()) { why = L"Found via Steam library: " + lib; return d; }
    }
    why = L"TT3 (Steam app 1924170) not found in any Steam library. Use Browse to pick the folder containing TT3.exe.";
    return L"";
}

static std::wstring RuntimeInfo(bool& ok) {
    std::wstring p;
    ok = false;
    if (RegReadString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Khronos\\OpenXR\\1", L"ActiveRuntime", KEY_WOW64_64KEY, p) ||
        RegReadString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Khronos\\OpenXR\\1", L"ActiveRuntime", 0, p)) {
        ok = Exists(p);
        std::wstring name = p.substr(p.find_last_of(L'\\') + 1);
        std::wstring lp = Lower(p);
        std::wstring friendly = name;
        if (lp.find(L"virtualdesktop") != std::wstring::npos || lp.find(L"virtual desktop") != std::wstring::npos) friendly = L"Virtual Desktop (VDXR)";
        else if (lp.find(L"steamvr") != std::wstring::npos) friendly = L"SteamVR";
        else if (lp.find(L"oculus") != std::wstring::npos || lp.find(L"meta") != std::wstring::npos) friendly = L"Meta Quest Link";
        else if (lp.find(L"mixedreality") != std::wstring::npos || lp.find(L"windowsmixedreality") != std::wstring::npos) friendly = L"Windows Mixed Reality";
        if (!ok) return L"OpenXR runtime registered but its file is missing: " + p;
        return L"OpenXR runtime: " + friendly + L"  (" + p + L")";
    }
    return L"WARNING: no OpenXR runtime is set (HKLM\\SOFTWARE\\Khronos\\OpenXR\\1\\ActiveRuntime missing). "
           L"Start Virtual Desktop / SteamVR / Quest Link and set it as the active OpenXR runtime.";
}

static bool GameRunning() {
    // Cheap check: try to open TT3VR.log exclusively? Better: look for the process via tasklist is heavy.
    // Use a named approach: try renaming nothing; check window title.
    HWND w = FindWindowW(nullptr, L"TT Isle of Man: Ride on the Edge 3");
    if (w) return true;
    // Fallback: open TT3.exe for exclusive write fails if it is running? Not reliable. Try the log file lock is not held.
    return false;
}

// ---------------------------------------------------------------- install state
static std::wstring IniPath() { return Join(g_gameDir, L"TT3VR.ini"); }
static std::wstring MarkerPath() { return Join(g_gameDir, L"TT3VR.install"); }
static std::wstring VerBackup() { return Join(g_gameDir, L"version.dll.tt3vr-bak"); }

static bool IsInstalled() { return !g_gameDir.empty() && Exists(Join(g_gameDir, L"TT3VR.asi")); }

static std::wstring GetText(int id) {
    wchar_t b[1024]; GetDlgItemTextW(g_main, id, b, 1024); return b;
}
static void RefreshStatus() {
    std::wstring s;
    if (g_gameDir.empty()) s = L"Status: game folder not set.";
    else if (!IsGameDir(g_gameDir)) s = L"Status: TT3.exe not found in this folder.";
    else if (IsInstalled()) {
        s = L"Status: TT3VR is installed";
        if (!Exists(Join(g_gameDir, L"version.dll"))) s += L" (WARNING: version.dll / ASI loader missing)";
        if (!Exists(Join(g_gameDir, L"openxr_loader.dll"))) s += L" (WARNING: openxr_loader.dll missing)";
        if (Exists(Join(g_gameDir, L"dxgi.dll"))) s += L". ReShade dxgi.dll present (compatible)";
        s += L".";
    } else s = L"Status: TT3 found, TT3VR is not installed.";
    SetDlgItemTextW(g_main, IDC_STATUS, s.c_str());
    bool ok;
    std::wstring r = RuntimeInfo(ok);
    SetDlgItemTextW(g_main, IDC_RUNTIME, r.c_str());
    BOOL can = IsGameDir(g_gameDir);
    for (int id : { IDC_INSTALL, IDC_UNINSTALL, IDC_PRESET_PERF, IDC_PRESET_BAL, IDC_PRESET_ULTRA, IDC_PRESET_PERF095, IDC_LOAD, IDC_SAVE, IDC_OPENFOLDER })
        EnableWindow(GetDlgItem(g_main, id), can);
}

// ---------------------------------------------------------------- ini helpers
static std::wstring FmtF(double v) { wchar_t b[32]; swprintf(b, 32, L"%.2f", v); return b; }
static void IniSet(const wchar_t* sec, const wchar_t* key, const std::wstring& val) {
    WritePrivateProfileStringW(sec, key, val.c_str(), IniPath().c_str());
}
static double IniGetF(const wchar_t* sec, const wchar_t* key, double def) {
    wchar_t b[64];
    GetPrivateProfileStringW(sec, key, L"", b, 64, IniPath().c_str());
    if (!b[0]) return def;
    return wcstod(b, nullptr);
}
static int IniGetI(const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, IniPath().c_str());
}

static void EnsureIni() {
    if (Exists(IniPath())) return;
    std::wstring src = Join(g_payloadDir, L"TT3VR.ini");
    if (Exists(src)) CopyFileW(src.c_str(), IniPath().c_str(), TRUE);
}

static void LoadSettingsToUi() {
    if (!IsGameDir(g_gameDir)) return;
    SetDlgItemTextW(g_main, IDC_IPD, FmtF(IniGetF(L"VR", L"IPDScale", 2.00)).c_str());
    SetDlgItemTextW(g_main, IDC_FOV, FmtF(IniGetF(L"VR", L"FovMultiplier", 0.98)).c_str());
    SetDlgItemTextW(g_main, IDC_SEAT, FmtF(IniGetF(L"VR", L"SeatOffsetForward", -0.06)).c_str());
    SetDlgItemTextW(g_main, IDC_SCALE, FmtF(IniGetF(L"VR", L"RenderScale", 1.0)).c_str());
    SetDlgItemTextW(g_main, IDC_SHARP, FmtF(IniGetF(L"VR", L"Sharpen", 0.25)).c_str());
    SendDlgItemMessageW(g_main, IDC_HANDLEBAR, BM_SETCHECK, IniGetI(L"Steering", L"HandlebarMode", 0) ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(g_main, IDC_LEAN, BM_SETCHECK, IniGetI(L"Steering", L"LeanToTurn", 0) ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(g_main, IDC_OVERRIDE, BM_SETCHECK, IniGetI(L"Controller", L"OverrideRealPad", 0) ? BST_CHECKED : BST_UNCHECKED, 0);
}

static double UiF(int id, double def, double lo, double hi) {
    std::wstring t = GetText(id);
    if (t.empty()) return def;
    double v = wcstod(t.c_str(), nullptr);
    return std::clamp(v, lo, hi);
}
static bool Checked(int id) { return SendDlgItemMessageW(g_main, id, BM_GETCHECK, 0, 0) == BST_CHECKED; }

static void SaveSettingsFromUi() {
    if (!IsGameDir(g_gameDir)) return;
    if (GameRunning()) { MessageBoxW(g_main, L"Close TT3 before changing settings (the mod writes TT3VR.ini when it exits).", L"TT3VR", MB_ICONWARNING); return; }
    EnsureIni();
    IniSet(L"VR", L"IPDScale", FmtF(UiF(IDC_IPD, 2.00, 0.2, 3.0)));
    IniSet(L"VR", L"FovMultiplier", FmtF(UiF(IDC_FOV, 0.98, 0.65, 1.35)));
    IniSet(L"VR", L"SeatOffsetForward", FmtF(UiF(IDC_SEAT, -0.06, -0.60, 0.60)));
    IniSet(L"VR", L"RenderScale", FmtF(UiF(IDC_SCALE, 1.0, 0.5, 1.5)));
    IniSet(L"VR", L"Sharpen", FmtF(UiF(IDC_SHARP, 0.25, 0.0, 1.0)));
    // A hand change in the launcher marks the setting as manual, so the ARMS switch stops following it.
    const int oldBar = IniGetI(L"Steering", L"HandlebarMode", 0) ? 1 : 0;
    const int oldLean = IniGetI(L"Steering", L"LeanToTurn", 0) ? 1 : 0;
    const int newBar = Checked(IDC_HANDLEBAR) ? 1 : 0;
    const int newLean = Checked(IDC_LEAN) ? 1 : 0;
    IniSet(L"Steering", L"HandlebarMode", newBar ? L"1" : L"0");
    IniSet(L"Steering", L"LeanToTurn", newLean ? L"1" : L"0");
    if (newBar != oldBar) IniSet(L"Steering", L"HandlebarModeManual", L"1");
    if (newLean != oldLean) IniSet(L"Steering", L"LeanToTurnManual", L"1");
    IniSet(L"Controller", L"OverrideRealPad", Checked(IDC_OVERRIDE) ? L"1" : L"0");
    Log(L"Settings saved to " + IniPath());
    LoadSettingsToUi();
}

struct Preset { const wchar_t* name; const wchar_t* scale; const wchar_t* fxaa; const wchar_t* sharpen; const wchar_t* stereo; const wchar_t* foveated; };
static void ApplyPreset(const Preset& p) {
    if (!IsGameDir(g_gameDir)) return;
    if (GameRunning()) { MessageBoxW(g_main, L"Close TT3 before changing settings.", L"TT3VR", MB_ICONWARNING); return; }
    EnsureIni();
    // Presets change only the keys they list: RenderScale, FXAA, Sharpen, StereoMode.
    IniSet(L"VR", L"RenderScale", p.scale);
    IniSet(L"VR", L"FXAA", p.fxaa);
    IniSet(L"VR", L"Sharpen", p.sharpen);
    IniSet(L"VR", L"StereoMode", p.stereo);
    (void)p.foveated;
    Log(std::wstring(L"Preset applied: ") + p.name + L" (RenderScale=" + p.scale + L", FXAA=" + p.fxaa + L", Sharpen=" + p.sharpen + L", StereoMode=" + p.stereo + L", Foveated=" + p.foveated + L")");
    LoadSettingsToUi();
}

// ---------------------------------------------------------------- install / uninstall
static void DoInstall() {
    if (!IsGameDir(g_gameDir)) return;
    if (GameRunning()) { MessageBoxW(g_main, L"TT3 appears to be running. Close the game first.", L"TT3VR", MB_ICONWARNING); return; }
    const wchar_t* files[] = { L"TT3VR.asi", L"openxr_loader.dll" };
    for (auto f : files) {
        if (!Exists(Join(g_payloadDir, f))) {
            MessageBoxW(g_main, (L"Payload file missing: " + Join(g_payloadDir, f) + L"\n\nExtract the whole zip / reinstall, keeping the 'payload' folder next to the launcher.").c_str(), L"TT3VR", MB_ICONERROR);
            return;
        }
    }
    std::wstring payloadVer = Join(g_payloadDir, L"version.dll");
    if (!Exists(payloadVer)) {
        MessageBoxW(g_main, (L"Payload file missing: " + payloadVer).c_str(), L"TT3VR", MB_ICONERROR);
        return;
    }
    bool update = IsInstalled();
    // version.dll (Ultimate ASI Loader): back up a pre-existing foreign copy once.
    std::wstring gameVer = Join(g_gameDir, L"version.dll");
    std::wstring marker = MarkerPath();
    bool ours = Exists(marker);
    if (Exists(gameVer) && !SameFile(gameVer, payloadVer)) {
        if (!Exists(VerBackup())) {
            if (!CopyFileW(gameVer.c_str(), VerBackup().c_str(), TRUE)) {
                MessageBoxW(g_main, L"Could not back up the existing version.dll.", L"TT3VR", MB_ICONERROR); return;
            }
            Log(L"Backed up existing version.dll -> version.dll.tt3vr-bak");
        }
    }
    if (!CopyFileW(payloadVer.c_str(), gameVer.c_str(), FALSE)) {
        MessageBoxW(g_main, L"Could not write version.dll (is the folder write-protected or the game running?).", L"TT3VR", MB_ICONERROR); return;
    }
    for (auto f : files) {
        if (!CopyFileW(Join(g_payloadDir, f).c_str(), Join(g_gameDir, f).c_str(), FALSE)) {
            MessageBoxW(g_main, (std::wstring(L"Could not write ") + f + L". Close the game and try again.").c_str(), L"TT3VR", MB_ICONERROR); return;
        }
    }
    if (Exists(IniPath())) Log(L"Kept existing TT3VR.ini (your settings are preserved).");
    else { EnsureIni(); Log(L"Wrote default TT3VR.ini"); }
    WriteAllText(marker, std::string("TT3VR ") + "0.4.6" + "\r\nversion.dll.tt3vr-bak = backup of a pre-existing version.dll (restored on uninstall)\r\n");
    (void)ours;
    Log(std::wstring(update ? L"Updated" : L"Installed") + L" TT3VR " TT3VR_VERSION L" in " + g_gameDir);
    RefreshStatus();
}

static void DoUninstall() {
    if (!IsGameDir(g_gameDir)) return;
    if (!IsInstalled()) { Log(L"TT3VR is not installed in this folder."); return; }
    if (GameRunning()) { MessageBoxW(g_main, L"TT3 appears to be running. Close the game first.", L"TT3VR", MB_ICONWARNING); return; }
    int r = MessageBoxW(g_main, L"Remove TT3VR from this folder?\n\nTT3VR.asi and openxr_loader.dll are removed. version.dll is restored from its backup if one was made, otherwise removed.\n\nYes = also delete TT3VR.ini (your settings)\nNo = keep TT3VR.ini\nCancel = do nothing",
                        L"Uninstall TT3VR", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return;
    DeleteFileW(Join(g_gameDir, L"TT3VR.asi").c_str());
    DeleteFileW(Join(g_gameDir, L"openxr_loader.dll").c_str());
    std::wstring gameVer = Join(g_gameDir, L"version.dll");
    if (Exists(VerBackup())) {
        DeleteFileW(gameVer.c_str());
        if (MoveFileW(VerBackup().c_str(), gameVer.c_str())) Log(L"Restored original version.dll from backup.");
    } else if (Exists(MarkerPath()) || SameFile(gameVer, Join(g_payloadDir, L"version.dll"))) {
        DeleteFileW(gameVer.c_str());
        Log(L"Removed version.dll (ASI loader installed by TT3VR).");
    } else {
        Log(L"Left version.dll in place (not installed by TT3VR).");
    }
    DeleteFileW(MarkerPath().c_str());
    if (r == IDYES) { DeleteFileW(IniPath().c_str()); Log(L"Deleted TT3VR.ini"); }
    {
        std::wstring cfgPath = GameConfigPath();
        std::wstring cfgBak = cfgPath + L".tt3vr-bak";
        if (!cfgPath.empty() && Exists(cfgBak)) {
            int rr = MessageBoxW(g_main, L"Restore the game's Config.json from the backup made before TT3VR changed it?", L"Uninstall TT3VR", MB_YESNO | MB_ICONQUESTION);
            if (rr == IDYES && CopyFileW(cfgBak.c_str(), cfgPath.c_str(), FALSE)) {
                DeleteFileW(cfgBak.c_str());
                Log(L"Restored Config.json from Config.json.tt3vr-bak");
            }
        }
    }
    Log(L"Uninstalled TT3VR from " + g_gameDir);
    RefreshStatus();
}

static void DoLaunch() {
    bool ok; std::wstring rt = RuntimeInfo(ok);
    if (!ok) {
        if (MessageBoxW(g_main, (rt + L"\n\nLaunch anyway?").c_str(), L"TT3VR", MB_YESNO | MB_ICONWARNING) != IDYES) return;
    }
    ShellExecuteW(g_main, L"open", (std::wstring(L"steam://rungameid/") + kAppId).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    Log(L"Launching TT3 through Steam. Start Virtual Desktop streaming first, and launch from inside the headset.");
}

static void Browse() {
    BROWSEINFOW bi{}; bi.hwndOwner = g_main; bi.lpszTitle = L"Select the TT3 folder (contains TT3.exe)";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t buf[MAX_PATH];
    if (SHGetPathFromIDListW(pidl, buf)) { g_gameDir = buf; SetDlgItemTextW(g_main, IDC_PATH, g_gameDir.c_str()); }
    CoTaskMemFree(pidl);
    if (!IsGameDir(g_gameDir)) Log(L"TT3.exe not found in " + g_gameDir);
    RefreshStatus(); LoadSettingsToUi();
}


// ---------------------------------------------------------------- Config.json pre-flight check
static std::wstring GameConfigPath() {
    wchar_t appdata[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, appdata))) {
        return std::wstring(appdata) + L"\\TT Isle of Man Ride on the Edge 3\\Config.json";
    }
    return L"";
}

static bool JsonFindValue(const std::string& json, const char* key, std::string& out_val, size_t* out_val_pos = nullptr, size_t* out_val_len = nullptr) {
    std::string needle = std::string("\"") + key + "\"";
    size_t k = json.find(needle);
    if (k == std::string::npos) return false;
    size_t c = json.find(':', k + needle.size());
    if (c == std::string::npos) return false;
    size_t p = c + 1;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
    if (p >= json.size()) return false;
    size_t start = p;
    if (json[p] == '"') {
        size_t e = json.find('"', p + 1);
        if (e == std::string::npos) return false;
        out_val = json.substr(p, e - p + 1);
        if (out_val_pos) *out_val_pos = start;
        if (out_val_len) *out_val_len = e - p + 1;
        return true;
    }
    size_t e = p;
    while (e < json.size() && json[e] != ',' && json[e] != '}' && json[e] != '\r' && json[e] != '\n' && json[e] != ' ' && json[e] != '\t') ++e;
    out_val = json.substr(p, e - p);
    if (out_val_pos) *out_val_pos = start;
    if (out_val_len) *out_val_len = e - p;
    return !out_val.empty();
}

static bool JsonReplaceKey(std::string& json, const char* key, const char* new_raw_val) {
    std::string cur;
    size_t pos = 0, len = 0;
    if (!JsonFindValue(json, key, cur, &pos, &len)) return false;
    if (cur == new_raw_val) return false;
    json.replace(pos, len, new_raw_val);
    return true;
}


// Config.json AntiAliasing value that matches TT3VR.ini GameAntiAliasing.
static std::string WantedConfigAa() {
    wchar_t gaaBuf[32]{};
    GetPrivateProfileStringW(L"VR", L"GameAntiAliasing", L"FXAA", gaaBuf, 32, IniPath().c_str());
    std::wstring gaa = Lower(gaaBuf);
    if (gaa == L"off" || gaa == L"0") return "\"Off\"";
    if (gaa == L"taa" || gaa == L"2") return "\"TAA\"";
    if (gaa == L"fxaa_taa" || gaa == L"fxaa+taa" || gaa == L"3") return "\"FXAA_TAA\"";
    return "\"FXAA\"";
}

static void CheckGameConfig(bool log_issues = false) {
    std::wstring path = GameConfigPath();
    if (path.empty() || !Exists(path)) {
        SetDlgItemTextW(g_main, IDC_PREFLIGHT, L"Game Config.json not found yet (launch TT3 once to generate it).");
        EnableWindow(GetDlgItem(g_main, IDC_FIX_CONFIG), FALSE);
        return;
    }
    std::string json; if (!ReadAllText(path, json)) return;
    std::vector<std::wstring> issues;
    std::string v;
    const std::string wantAaCheck = WantedConfigAa();
    if (JsonFindValue(json, "AntiAliasing", v) && v != wantAaCheck) issues.push_back(L"AntiAliasing differs from GameAntiAliasing in TT3VR.ini");
    if (JsonFindValue(json, "DynamicResolution", v) && v != "false") issues.push_back(L"DynamicResolution=true");
    if (JsonFindValue(json, "VSynch", v) && v != "0") issues.push_back(L"VSynch!=0");
    if (JsonFindValue(json, "WindowStyle", v) && v != "2") issues.push_back(L"WindowStyle!=Borderless");
    if (JsonFindValue(json, "MotionBlur", v) && v != "\"Off\"") issues.push_back(L"MotionBlur!=Off");
    if (JsonFindValue(json, "DepthOfField", v) && v != "false") issues.push_back(L"DepthOfField=true");

    if (issues.empty()) {
        SetDlgItemTextW(g_main, IDC_PREFLIGHT, L"OK: Config.json matches VR recommendations (FXAA, DynamicRes off, VSynch off, Borderless).");
        EnableWindow(GetDlgItem(g_main, IDC_FIX_CONFIG), FALSE);
    } else {
        std::wstring msg = L"WARNING: Config.json issues: ";
        for (size_t i = 0; i < issues.size(); ++i) {
            if (i) msg += L", ";
            msg += issues[i];
        }
        SetDlgItemTextW(g_main, IDC_PREFLIGHT, msg.c_str());
        EnableWindow(GetDlgItem(g_main, IDC_FIX_CONFIG), TRUE);
        if (log_issues) Log(msg);
    }
}

static void FixGameConfig() {
    std::wstring path = GameConfigPath();
    if (path.empty() || !Exists(path)) return;
    std::wstring bak = path + L".tt3vr-bak";
    // Back up only once, so the first (pre-mod) Config.json is kept for restore on uninstall.
    if (!CopyFileW(path.c_str(), bak.c_str(), TRUE) && GetLastError() != ERROR_FILE_EXISTS) {
        MessageBoxW(g_main, L"Could not back up Config.json before editing.", L"TT3VR", MB_ICONERROR);
        return;
    }
    std::string json; if (!ReadAllText(path, json)) return;
    int changed = 0;
    const std::string wantAa = WantedConfigAa();
    if (JsonReplaceKey(json, "AntiAliasing", wantAa.c_str())) ++changed;
    if (JsonReplaceKey(json, "DynamicResolution", "false")) ++changed;
    if (JsonReplaceKey(json, "VSynch", "0")) ++changed;
    if (JsonReplaceKey(json, "WindowStyle", "2")) ++changed;
    if (JsonReplaceKey(json, "MotionBlur", "\"Off\"")) ++changed;
    if (JsonReplaceKey(json, "DepthOfField", "false")) ++changed;
    if (changed > 0 && WriteAllText(path, json)) {
        Log(L"Fixed " + std::to_wstring(changed) + L" setting(s) in Config.json (backup saved to Config.json.tt3vr-bak).");
    } else if (changed == 0) {
        Log(L"Config.json already matched VR recommendations.");
    } else {
        MessageBoxW(g_main, L"Could not write Config.json (close TT3 first).", L"TT3VR", MB_ICONERROR);
    }
    CheckGameConfig(false);
}

// ---------------------------------------------------------------- window
static HWND Mk(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, DWORD ex = 0) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_main, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static void BuildUi() {
    Mk(L"STATIC", L"TT3 game folder:", 0, 12, 14, 110, 20, -1);
    Mk(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | ES_READONLY, 124, 11, 470, 23, IDC_PATH, WS_EX_CLIENTEDGE);
    Mk(L"BUTTON", L"Browse...", BS_PUSHBUTTON, 600, 10, 80, 25, IDC_BROWSE);
    Mk(L"BUTTON", L"Re-detect", BS_PUSHBUTTON, 686, 10, 80, 25, IDC_REDETECT);
    Mk(L"STATIC", L"", 0, 12, 42, 754, 20, IDC_STATUS);
    Mk(L"STATIC", L"", 0, 12, 64, 754, 34, IDC_RUNTIME);

    Mk(L"BUTTON", L"Mod", BS_GROUPBOX, 12, 102, 754, 58, -1);
    Mk(L"BUTTON", L"Install / Update mod", BS_PUSHBUTTON, 24, 122, 170, 28, IDC_INSTALL);
    Mk(L"BUTTON", L"Uninstall mod", BS_PUSHBUTTON, 202, 122, 140, 28, IDC_UNINSTALL);
    Mk(L"BUTTON", L"Launch TT3 via Steam", BS_DEFPUSHBUTTON, 350, 122, 170, 28, IDC_LAUNCH);
    Mk(L"BUTTON", L"Open game folder", BS_PUSHBUTTON, 528, 122, 150, 28, IDC_OPENFOLDER);

    Mk(L"BUTTON", L"Graphics presets (writes TT3VR.ini)", BS_GROUPBOX, 12, 168, 754, 58, -1);
    Mk(L"BUTTON", L"Performance", BS_PUSHBUTTON, 24, 188, 150, 28, IDC_PRESET_PERF);
    Mk(L"BUTTON", L"Balanced", BS_PUSHBUTTON, 184, 188, 150, 28, IDC_PRESET_BAL);
    Mk(L"BUTTON", L"Ultra Sharp", BS_PUSHBUTTON, 344, 188, 150, 28, IDC_PRESET_ULTRA);
    Mk(L"BUTTON", L"Performance 0.95", BS_PUSHBUTTON, 504, 188, 130, 28, IDC_PRESET_PERF095);
    Mk(L"STATIC", L"0.95x scale only", 0, 640, 194, 120, 20, -1);

    Mk(L"BUTTON", L"Common VR settings", BS_GROUPBOX, 12, 234, 754, 150, -1);
    struct { const wchar_t* label; int id; int col; int row; } f[] = {
        { L"Stereo depth (IPD scale 0.2-3.0):", IDC_IPD, 0, 0 },
        { L"FOV multiplier (0.65-1.35):", IDC_FOV, 1, 0 },
        { L"Seat forward/back, m (-0.6..0.6):", IDC_SEAT, 0, 1 },
        { L"Render scale (0.5-1.5):", IDC_SCALE, 1, 1 },
        { L"Sharpening (0.0-1.0):", IDC_SHARP, 0, 2 },
    };
    for (auto& e : f) {
        int x = 24 + e.col * 370, y = 256 + e.row * 30;
        Mk(L"STATIC", e.label, 0, x, y + 3, 240, 20, -1);
        Mk(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, x + 245, y, 80, 23, e.id, WS_EX_CLIENTEDGE);
    }
    Mk(L"BUTTON", L"Handlebar steering", BS_AUTOCHECKBOX, 394, 319, 170, 22, IDC_HANDLEBAR);
    Mk(L"BUTTON", L"Lean-to-turn", BS_AUTOCHECKBOX, 570, 319, 120, 22, IDC_LEAN);
    Mk(L"BUTTON", L"Override real gamepad (fix doubled inputs)", BS_AUTOCHECKBOX, 24, 349, 320, 22, IDC_OVERRIDE);
    Mk(L"BUTTON", L"Reload", BS_PUSHBUTTON, 500, 346, 110, 28, IDC_LOAD);
    Mk(L"BUTTON", L"Save settings", BS_PUSHBUTTON, 620, 346, 134, 28, IDC_SAVE);

    Mk(L"BUTTON", L"Game Config.json pre-flight check", BS_GROUPBOX, 12, 392, 754, 58, -1);
    Mk(L"STATIC", L"", 0, 24, 415, 578, 28, IDC_PREFLIGHT);
    Mk(L"BUTTON", L"Fix Config.json", BS_PUSHBUTTON, 610, 411, 144, 28, IDC_FIX_CONFIG);
    Mk(L"EDIT", L"", WS_BORDER | ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL, 12, 458, 754, 120, IDC_LOG, WS_EX_CLIENTEDGE);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE: {
        g_main = h;
        BuildUi();
        std::wstring why;
        g_gameDir = DetectGameDir(why);
        Log(why);
        SetDlgItemTextW(h, IDC_PATH, g_gameDir.c_str());
        Log(std::wstring(L"TT3VR Launcher ") + TT3VR_VERSION);
        RefreshStatus(); LoadSettingsToUi(); CheckGameConfig(true);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_BROWSE: Browse(); break;
        case IDC_REDETECT: { std::wstring why; g_gameDir = DetectGameDir(why); Log(why); SetDlgItemTextW(h, IDC_PATH, g_gameDir.c_str()); RefreshStatus(); LoadSettingsToUi(); break; }
        case IDC_INSTALL: DoInstall(); break;
        case IDC_UNINSTALL: DoUninstall(); break;
        case IDC_LAUNCH: DoLaunch(); break;
        case IDC_OPENFOLDER: if (!g_gameDir.empty()) ShellExecuteW(h, L"open", g_gameDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
        case IDC_PRESET_PERF:  ApplyPreset({ L"Performance", L"0.85", L"0", L"0.40", L"dual", L"off" }); break;
        case IDC_PRESET_BAL:   ApplyPreset({ L"Balanced", L"1.00", L"0", L"0.25", L"dual", L"off" }); break;
        case IDC_PRESET_ULTRA: ApplyPreset({ L"Ultra Sharp", L"1.25", L"0", L"0.55", L"dual", L"off" }); break;
        case IDC_PRESET_PERF095:
            if (IsGameDir(g_gameDir) && !GameRunning()) { EnsureIni(); IniSet(L"VR", L"RenderScale", L"0.95"); Log(L"Performance 0.95 applied: RenderScale=0.95 (no other setting changed)"); LoadSettingsToUi(); }
            else if (GameRunning()) MessageBoxW(g_main, L"Close TT3 before changing settings.", L"TT3VR", MB_ICONWARNING);
            break;
        case IDC_LOAD: LoadSettingsToUi(); Log(L"Settings reloaded from TT3VR.ini"); break;
        case IDC_SAVE: SaveSettingsFromUi(); break;
        case IDC_FIX_CONFIG: FixGameConfig(); break;
        }
        return 0;
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w;
        SetBkMode(dc, TRANSPARENT);
        if (((HWND)l == GetDlgItem(h, IDC_RUNTIME) || (HWND)l == GetDlgItem(h, IDC_PREFLIGHT)) && GetWindowTextLengthW((HWND)l) > 7) {
            wchar_t b[16]; GetWindowTextW((HWND)l, b, 8);
            if (wcscmp(b, L"WARNING") == 0) SetTextColor(dc, RGB(180, 0, 0));
        }
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR cmd, int show) {
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    g_exeDir = exe; g_exeDir = g_exeDir.substr(0, g_exeDir.find_last_of(L'\\'));
    g_payloadDir = Join(g_exeDir, L"payload");
    if (!Exists(Join(g_payloadDir, L"TT3VR.asi")) && Exists(Join(g_exeDir, L"TT3VR.asi")) && !IsGameDir(g_exeDir)) g_payloadDir = g_exeDir;

    INITCOMMONCONTROLSEX ic{ sizeof(ic), ICC_STANDARD_CLASSES }; InitCommonControlsEx(&ic);
    NONCLIENTMETRICSW ncm{ sizeof(ncm) }; SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);

    // Command-line automation (used for testing / scripted installs):
    //   TT3VR-Launcher.exe --install|--uninstall|--preset=performance|balanced|ultra [--gamedir=PATH] [--quiet]
    std::wstring cl = cmd ? cmd : L"";
    if (cl.find(L"--") != std::wstring::npos) {
        std::wstring gd;
        {
            int argc = 0;
            LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
            for (int i = 1; argv && i < argc; i++) {
                std::wstring a = argv[i];
                if (a.rfind(L"--gamedir=", 0) == 0) gd = a.substr(10);
                else if (a == L"--gamedir" && i + 1 < argc) gd = argv[++i];
            }
            if (argv) LocalFree(argv);
            while (!gd.empty() && (gd.back() == L'\\' || gd.back() == L' ')) gd.pop_back();
        }
        std::wstring why;
        g_gameDir = gd.empty() ? DetectGameDir(why) : gd;
        g_main = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hi, nullptr);
        bool quiet = cl.find(L"--quiet") != std::wstring::npos;
        int rc = IsGameDir(g_gameDir) ? 0 : 2;
        std::wstring action = L"none";
        if (rc == 0) {
            if (cl.find(L"--install") != std::wstring::npos) { action = L"install"; }
            if (cl.find(L"--uninstall") != std::wstring::npos) { action = L"uninstall"; }
        }
        // Silent variants of install/uninstall for CLI.
        if (action == L"install") {
            std::wstring payloadVer = Join(g_payloadDir, L"version.dll");
            std::wstring gameVer = Join(g_gameDir, L"version.dll");
            bool okAll = Exists(payloadVer) && Exists(Join(g_payloadDir, L"TT3VR.asi")) && Exists(Join(g_payloadDir, L"openxr_loader.dll"));
            if (okAll && Exists(gameVer) && !SameFile(gameVer, payloadVer) && !Exists(VerBackup())) okAll = CopyFileW(gameVer.c_str(), VerBackup().c_str(), TRUE);
            if (okAll) okAll = CopyFileW(payloadVer.c_str(), gameVer.c_str(), FALSE);
            if (okAll) okAll = CopyFileW(Join(g_payloadDir, L"TT3VR.asi").c_str(), Join(g_gameDir, L"TT3VR.asi").c_str(), FALSE);
            if (okAll) okAll = CopyFileW(Join(g_payloadDir, L"openxr_loader.dll").c_str(), Join(g_gameDir, L"openxr_loader.dll").c_str(), FALSE);
            if (okAll && !Exists(IniPath())) EnsureIni();
            if (okAll) WriteAllText(MarkerPath(), "TT3VR 0.4.6\r\n");
            rc = okAll ? 0 : 3;
        } else if (action == L"uninstall") {
            DeleteFileW(Join(g_gameDir, L"TT3VR.asi").c_str());
            DeleteFileW(Join(g_gameDir, L"openxr_loader.dll").c_str());
            std::wstring gameVer = Join(g_gameDir, L"version.dll");
            if (Exists(VerBackup())) { DeleteFileW(gameVer.c_str()); MoveFileW(VerBackup().c_str(), gameVer.c_str()); }
            else if (Exists(MarkerPath()) || SameFile(gameVer, Join(g_payloadDir, L"version.dll"))) DeleteFileW(gameVer.c_str());
            DeleteFileW(MarkerPath().c_str());
            if (cl.find(L"--remove-ini") != std::wstring::npos) DeleteFileW(IniPath().c_str());
        }
        if (rc == 0 && cl.find(L"--preset=") != std::wstring::npos) {
            EnsureIni();
            if (cl.find(L"--preset=performance") != std::wstring::npos) { IniSet(L"VR", L"RenderScale", L"0.85"); IniSet(L"VR", L"FXAA", L"0"); IniSet(L"VR", L"Sharpen", L"0.40"); IniSet(L"VR", L"StereoMode", L"dual"); }
            else if (cl.find(L"--preset=balanced") != std::wstring::npos) { IniSet(L"VR", L"RenderScale", L"1.00"); IniSet(L"VR", L"FXAA", L"0"); IniSet(L"VR", L"Sharpen", L"0.25"); IniSet(L"VR", L"StereoMode", L"dual"); }
            else if (cl.find(L"--preset=ultra") != std::wstring::npos) { IniSet(L"VR", L"RenderScale", L"1.25"); IniSet(L"VR", L"FXAA", L"0"); IniSet(L"VR", L"Sharpen", L"0.55"); IniSet(L"VR", L"StereoMode", L"dual"); }
        }
        if (cl.find(L"--detect") != std::wstring::npos) {
            bool ok; std::wstring rt = RuntimeInfo(ok);
            std::wstring msg = L"GameDir=" + g_gameDir + L"\r\n" + why + L"\r\n" + rt + L"\r\nInstalled=" + (IsInstalled() ? L"1" : L"0");
            // Write result next to exe for tests.
            std::string u; int n = WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, nullptr, 0, nullptr, nullptr); u.resize(n); WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, &u[0], n, nullptr, nullptr);
            WriteAllText(Join(g_exeDir, L"TT3VR-Launcher-detect.txt"), u);
        }
        (void)quiet;
        return rc;
    }

    WNDCLASSW wc{}; wc.lpfnWndProc = WndProc; wc.hInstance = hi; wc.lpszClassName = L"TT3VRLauncherWnd";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);
    RECT r{ 0, 0, 780, 590 }; AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"TT3 VR Launcher " TT3VR_VERSION, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, hi, nullptr);
    ShowWindow(h, show);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) { if (!IsDialogMessageW(h, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); } }
    return 0;
}
