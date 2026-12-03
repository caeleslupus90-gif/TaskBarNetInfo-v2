#pragma once

#include <Windows.h>

class Application final
{
public:
    Application() = default;
    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    int Run(HINSTANCE hInstance);

private:
    static constexpr wchar_t kWindowClassName[] =
        L"TaskbarNetInfo.ServiceWindow";

    static constexpr wchar_t kMutexName[] =
        L"Local\\TaskbarNetInfo.Singleton";

    static constexpr UINT_PTR kTimerId = 1;
    static constexpr UINT kTimerIntervalMs = 1000;

    static LRESULT CALLBACK WindowProc(
        HWND window,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);

    LRESULT HandleMessage(
        HWND window,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);

    bool RegisterWindowClass(HINSTANCE hInstance);
    bool CreateServiceWindow(HINSTANCE hInstance);

private:
    HANDLE m_instanceMutex = nullptr;
    HWND m_serviceWindow = nullptr;
    HINSTANCE m_instance = nullptr;
};