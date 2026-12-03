#include "Application.h"

Application::~Application()
{
    if (m_instanceMutex != nullptr)
    {
        ReleaseMutex(m_instanceMutex);
        CloseHandle(m_instanceMutex);
        m_instanceMutex = nullptr;
    }
}

int Application::Run(HINSTANCE hInstance)
{
    m_instance = hInstance;
    
    SetLastError(ERROR_SUCCESS);

    // Защита от запуска нескольких экземпляров.
    m_instanceMutex = CreateMutexW(
        nullptr,
        TRUE,
        kMutexName);

    if (m_instanceMutex == nullptr)
    {
        MessageBoxW(
            nullptr,
            L"Не удалось создать объект синхронизации.",
            L"TaskbarNetInfo",
            MB_OK | MB_ICONERROR);

        return 1;
    }

    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        CloseHandle(m_instanceMutex);
        m_instanceMutex = nullptr;
        return 0;
    }

    if (!RegisterWindowClass(hInstance))
    {
        MessageBoxW(
            nullptr,
            L"Не удалось зарегистрировать класс окна.",
            L"TaskbarNetInfo",
            MB_OK | MB_ICONERROR);

        return 1;
    }

    if (!CreateServiceWindow(hInstance))
    {
        MessageBoxW(
            nullptr,
            L"Не удалось создать сервисное окно.",
            L"TaskbarNetInfo",
            MB_OK | MB_ICONERROR);

        return 1;
    }

    // Основной цикл обработки сообщений Windows.
    MSG message{};

    while (true)
    {
        const BOOL result = GetMessageW(
            &message,
            nullptr,
            0,
            0);

        if (result == 0)
        {
            break;
        }

        if (result == -1)
        {
            return 1;
        }

        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    return static_cast<int>(message.wParam);
}

bool Application::RegisterWindowClass(HINSTANCE hInstance)
{
    WNDCLASSEXW windowClass{};

    windowClass.cbSize = sizeof(WNDCLASSEXW);
    windowClass.lpfnWndProc = &Application::WindowProc;
    windowClass.hInstance = hInstance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kWindowClassName;

    if (RegisterClassExW(&windowClass) == 0)
    {
        return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }

    return true;
}

bool Application::CreateServiceWindow(HINSTANCE hInstance)
{
    // HWND_MESSAGE создаёт невидимое сервисное окно,
    // не отображаемое в панели задач и списке окон.
    m_serviceWindow = CreateWindowExW(
        0,
        kWindowClassName,
        L"TaskbarNetInfo Service",
        0,
        0,
        0,
        0,
        0,
        HWND_MESSAGE,
        nullptr,
        hInstance,
        this);

    return m_serviceWindow != nullptr;
}

LRESULT CALLBACK Application::WindowProc(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    Application* application = nullptr;

    if (message == WM_NCCREATE)
    {
        const auto* createInfo =
            reinterpret_cast<const CREATESTRUCTW*>(lParam);

        application =
            static_cast<Application*>(createInfo->lpCreateParams);

        SetWindowLongPtrW(
            window,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(application));
    }
    else
    {
        application = reinterpret_cast<Application*>(
            GetWindowLongPtrW(window, GWLP_USERDATA));
    }

    if (application != nullptr)
    {
        return application->HandleMessage(
            window,
            message,
            wParam,
            lParam);
    }

    return DefWindowProcW(
        window,
        message,
        wParam,
        lParam);
}

LRESULT Application::HandleMessage(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        // Основа для периодического обновления данных.
        if (SetTimer(
            window,
            kTimerId,
            kTimerIntervalMs,
            nullptr) == 0)
        {
            return -1;
        }

        return 0;

    case WM_TIMER:
        if (wParam == kTimerId)
        {
            // Здесь позднее будет выполняться обновление
            // сетевой статистики и состояния приложения.
        }

        return 0;

    case WM_DESTROY:
        KillTimer(window, kTimerId);
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(
            window,
            message,
            wParam,
            lParam);
    }
}