#pragma once

#include <windows.h>
#include <string>
#include <memory>
#include "../NetworkMonitor/NetworkMonitor.h"

class Application {
public:
    Application();
    ~Application();

    int Run();

private:
    static LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam);

    HWND m_hWnd;
    HINSTANCE m_hInstance;
    std::wstring m_appName;
    std::wstring m_windowClassName;

    // Итерация 2: сетевой мониторинг (IP Helper API).
    // unique_ptr — чтобы не тянуть iphlpapi.h в заголовок приложения шире,
    // чем нужно, и гарантировать детрукцию в cpp.
    std::unique_ptr<NetworkMonitor> m_net;
    ULONGLONG m_lastTickMs;   // QueryInterruptTime предыдущего тика таймера

    bool Initialize();
    void Cleanup();
    void CreateHiddenWindow();
    void SetupTimer();
    void OnTimer();           // тик таймера: замер трафика + диагностика
};