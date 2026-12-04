#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h> // должен идти до netioapi.h: определяет NTSTATUS, нужный netioapi.h
#include <netioapi.h>

#include "../Network/IpMonitor.h"
#include "../Network/NetworkMonitor.h"
#include "../Settings/Settings.h"
#include "../Taskbar/TaskbarDisplay.h"

// Жизненный цикл приложения: единственный экземпляр, служебное окно, таймеры,
// уведомления об изменении сети, контекстное меню.
class Application {
public:
    explicit Application(HINSTANCE inst);
    ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    int Run();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    bool Initialize();
    void Cleanup();

    void OnTick();
    void OnNetworkChanged(bool force);
    void UpdateDisplay();
    void ShowMenu();
    void CopyToClipboard(const std::wstring& text);
    void ApplySettings();
    void UpdateTrayIcon();
    void RemoveTrayIcon();
    void StartTick();

    HINSTANCE m_inst;
    HWND m_hwnd = nullptr;
    HANDLE m_mutex = nullptr;
    bool m_classRegistered = false;
    bool m_trayIcon = false; // значок в области уведомлений (только когда отображение выключено)

    HANDLE m_notifyIface = nullptr;
    HANDLE m_notifyAddr = nullptr;
    bool m_netForce = false;
    ULONGLONG m_nextLanCheck = 0;

    Settings m_settings;
    NetworkMonitor m_net;
    IpMonitor m_ip;
    TaskbarDisplay m_display;
};
