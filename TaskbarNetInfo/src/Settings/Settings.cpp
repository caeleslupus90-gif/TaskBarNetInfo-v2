#include "Settings.h"

#include <windows.h>

#include <algorithm>

namespace {

const wchar_t kSection[] = L"TaskbarNetInfo";
const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t kRunValue[] = L"TaskbarNetInfo";

bool ReadBool(const std::wstring& ini, const wchar_t* key, bool def) {
    return GetPrivateProfileIntW(kSection, key, def ? 1 : 0, ini.c_str()) != 0;
}

int ReadClamped(const std::wstring& ini, const wchar_t* key, int def, int lo, int hi) {
    int v = static_cast<int>(GetPrivateProfileIntW(kSection, key, def, ini.c_str()));
    return std::clamp(v, lo, hi);
}

bool WriteString(const std::wstring& ini, const wchar_t* key, const std::wstring& value) {
    return WritePrivateProfileStringW(kSection, key, value.c_str(), ini.c_str()) != FALSE;
}

bool WriteInt(const std::wstring& ini, const wchar_t* key, int value) {
    return WriteString(ini, key, std::to_wstring(value));
}

} // namespace

std::wstring Settings::IniPath() {
    wchar_t dir[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", dir, MAX_PATH);
    std::wstring path;
    if (n > 0 && n < MAX_PATH) {
        path = std::wstring(dir) + L"\\TaskbarNetInfo";
        CreateDirectoryW(path.c_str(), nullptr); // уже существует — не ошибка
    } else {
        // APPDATA недоступен — храним рядом с exe.
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        path = exe;
        path.erase(path.find_last_of(L'\\'));
    }
    return path + L"\\TaskbarNetInfo.ini";
}

void Settings::Load() {
    const std::wstring ini = IniPath();
    showDown = ReadBool(ini, L"ShowDownload", true);
    showUp = ReadBool(ini, L"ShowUpload", true);
    showLan = ReadBool(ini, L"ShowLanIp", true);
    showWan = ReadBool(ini, L"ShowWanIp", true);
    displayEnabled = ReadBool(ini, L"DisplayEnabled", true);
    statsIntervalMs = ReadClamped(ini, L"StatsIntervalMs", 1000, 500, 10000);
    wanIntervalSec = ReadClamped(ini, L"WanIntervalSec", 300, 60, 86400);
    speedUnits = ReadClamped(ini, L"SpeedUnits", 0, 0, 1);
    displayMode = ReadClamped(ini, L"DisplayMode", 0, 0, 1);

    wchar_t buf[1024] = {};
    GetPrivateProfileStringW(kSection, L"WanUrls", wanUrls.c_str(), buf, 1024, ini.c_str());
    if (buf[0] != L'\0') wanUrls = buf;
}

bool Settings::Save() const {
    const std::wstring ini = IniPath();
    bool ok = true;
    ok &= WriteInt(ini, L"ShowDownload", showDown);
    ok &= WriteInt(ini, L"ShowUpload", showUp);
    ok &= WriteInt(ini, L"ShowLanIp", showLan);
    ok &= WriteInt(ini, L"ShowWanIp", showWan);
    ok &= WriteInt(ini, L"DisplayEnabled", displayEnabled);
    ok &= WriteInt(ini, L"StatsIntervalMs", statsIntervalMs);
    ok &= WriteInt(ini, L"WanIntervalSec", wanIntervalSec);
    ok &= WriteInt(ini, L"SpeedUnits", speedUnits);
    ok &= WriteInt(ini, L"DisplayMode", displayMode);
    ok &= WriteString(ini, L"WanUrls", wanUrls);
    return ok;
}

bool Settings::IsAutostartEnabled() {
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr)
           == ERROR_SUCCESS;
}

bool Settings::SetAutostart(bool enable) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr)
        != ERROR_SUCCESS) {
        return false;
    }

    LSTATUS rc;
    if (enable) {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const std::wstring cmd = L"\"" + std::wstring(exe) + L"\"";
        rc = RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(key, kRunValue);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}
