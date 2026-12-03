#pragma once

#include <windows.h>
#include <string>

class Application {
public:
    Application();
    ~Application();

    int Run();

private:
    static LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam);
    
    HWND m_hWnd;
    HINSTANCE m_hInstance;
    HANDLE m_hMutex;
    std::wstring m_appName;
    std::wstring m_windowClassName;

    bool Initialize();
    void Cleanup();
    void CreateHiddenWindow();
    void SetupTimer();
};