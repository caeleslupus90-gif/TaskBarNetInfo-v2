#pragma once

#include <string>

// Настройки приложения. Хранятся в %APPDATA%\TaskbarNetInfo\TaskbarNetInfo.ini.
struct Settings {
    bool showDown = true;
    bool showUp = true;
    bool showLan = true;
    bool showWan = true;
    bool displayEnabled = true;   // пункт меню «Показывать в панели задач»

    int statsIntervalMs = 1000;   // 500..10000
    int wanIntervalSec = 300;     // 60..86400
    int speedUnits = 0;           // 0 = байты (KB/s, MB/s), 1 = биты (Kbps, Mbps)
    int displayMode = 0;          // 0 = встроить в панель задач, 1 = окно поверх панели (нужен перезапуск)

    // Сервисы определения WAN IP через «;». Только HTTPS, порядок = приоритет.
    std::wstring wanUrls = L"https://api.ipify.org;https://icanhazip.com;https://ifconfig.me/ip";

    void Load();
    bool Save() const;

    // Автозапуск: HKCU\...\Run. Состояние хранится только в реестре.
    static bool IsAutostartEnabled();
    static bool SetAutostart(bool enable);

private:
    static std::wstring IniPath();
};
