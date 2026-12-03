#include "Application.h"
#include <stdexcept>

Application::Application() 
    : m_hWnd(nullptr), m_hInstance(GetModuleHandle(nullptr)), m_hMutex(nullptr) {
    m_appName = L"TaskbarNetInfo";
    m_windowClassName = L"TaskbarNetInfoWndClass";
}

Application::~Application() {
    Cleanup();
}

bool Application::Initialize() {
    // Защита от запуска нескольких экземпляров
    m_hMutex = CreateMutexW(nullptr, TRUE, L"Global\\TaskbarNetInfo_SingleInstance_Mutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        return false; 
    }

    CreateHiddenWindow();
    SetupTimer();
    return true;
}

void Application::CreateHiddenWindow() {
    WNDCLASSEXW wcex = {};
    wcex.cbSize = sizeof(WNDCLASSEXW);
    wcex.lpfnWndProc = WndProc;
    wcex.hInstance = m_hInstance;
    wcex.lpszClassName = m_windowClassName.c_str();

    RegisterClassExW(&wcex);

    // Создаем message-only window (невидимое, существует только для обработки сообщений)
    m_hWnd = CreateWindowExW(
        0,
        m_windowClassName.c_str(),
        m_appName.c_str(),
        0,
        0, 0, 0, 0,
        HWND_MESSAGE, 
        nullptr,
        m_hInstance,
        this 
    );

    if (!m_hWnd) {
        throw std::runtime_error("Failed to create message-only window");
    }
}

void Application::SetupTimer() {
    // Базовый таймер на 1000 мс. В Итерации 2 здесь будут интервалы из настроек.
    SetTimer(m_hWnd, 1, 1000, nullptr);
}

void Application::Cleanup() {
    if (m_hWnd) {
        KillTimer(m_hWnd, 1);
        DestroyWindow(m_hWnd);
        m_hWnd = nullptr;
    }
    UnregisterClassW(m_windowClassName.c_str(), m_hInstance);
    
    if (m_hMutex) {
        ReleaseMutex(m_hMutex);
        CloseHandle(m_hMutex);
        m_hMutex = nullptr;
    }
}

int Application::Run() {
    if (!Initialize()) {
        return 1; // Приложение уже запущено, тихий выход
    }

    MSG msg = {};
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK Application::WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Application* pApp = nullptr;

    if (message == WM_NCCREATE) {
        CREATESTRUCTW* pCreate = reinterpret_cast<CREATESTRUCTW*>(lParam);
        pApp = static_cast<Application*>(pCreate->lpCreateParams);
        SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(pApp));
    } else {
        pApp = reinterpret_cast<Application*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
    }

    if (pApp) {
        switch (message) {
        case WM_TIMER:
            // Заглушка для Итерации 2 (сетевой мониторинг)
            OutputDebugStringW(L"Timer tick\n");
            break;

        case WM_DESTROY:
            PostQuitMessage(0);
            break;

        case WM_ENDSESSION:
            if (wParam) {
                PostQuitMessage(0);
            }
            break;

        default:
            return DefWindowProcW(hWnd, message, wParam, lParam);
        }
    }
    return 0;
}