#include "Application.h"
#include <stdexcept>

namespace {
constexpr UINT_PTR kTimerId = 1;
constexpr UINT     kTimerIntervalMs = 1000; // базовый интервал (Итерация 2)
}

Application::Application()
    : m_hWnd(nullptr), m_hInstance(GetModuleHandle(nullptr)), m_lastTickMs(0) {
    m_appName = L"TaskbarNetInfo";
    m_windowClassName = L"TaskbarNetInfoWndClass";
}

Application::~Application() {
    Cleanup();
}

bool Application::Initialize() {
    // ЗАЩИТА ОТ ПОВТОРНОГО ЗАПУСКА ОТЛОЖЕНА ДО ИТЕРАЦИИ 5.
    // CreateMutexW (даже локальный) и FindWindowW блокируются KES без
    // возможности добавить исключение. Single-instance будет реализован
    // через файл блокировки в %APPDATA%.

    // Итерация 2: сетевой монитор. Первый снимок формируем сразу, чтобы
    // первый тик таймера уже дал корректную дельту.
    m_net = std::make_unique<NetworkMonitor>();
    ULONGLONG now = 0;
    QueryInterruptTime(&now);
    m_lastTickMs = now;
    m_net->Update(0); // базовый снимок, скорости не выдаются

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
    // Базовый таймер на 1000 мс. В Итерации 3 здесь будут интервалы из настроек.
    SetTimer(m_hWnd, kTimerId, kTimerIntervalMs, nullptr);
}

// Тик таймера: измеряем реально прошедшее время (WM_TIMER может запаздывать),
// получаем дельту трафика и выводим её в отладочный поток.
// Реальное отображение в трее — Итерация 4.
void Application::OnTimer() {
    if (!m_net) {
        return;
    }

    ULONGLONG now = 0;
    QueryInterruptTime(&now);
    // QueryInterruptTime возвращает 100-нс тики -> миллисекунды.
    ULONGLONG elapsedMs = (now - m_lastTickMs) / 10000ull;
    m_lastTickMs = now;

    SpeedSnapshot snap = m_net->Update(elapsedMs);

    std::wstring line = L"TaskbarNetInfo: ";
    line += NetworkMonitor::FormatSpeeds(snap.DownBps, snap.UpBps);
    if (snap.HaveActive) {
        line += L" | iface: " + snap.ActiveName;
        line += snap.Online ? L" [online]" : L" [no-default-route]";
    } else {
        line += L" | no active interface";
    }
    line += L" | monitored: " + std::to_wstring(snap.MonitoredCount);
    line += L"\n";

    OutputDebugStringW(line.c_str());
}

void Application::Cleanup() {
    if (m_hWnd) {
        KillTimer(m_hWnd, kTimerId);
        DestroyWindow(m_hWnd);
        m_hWnd = nullptr;
    }
    UnregisterClassW(m_windowClassName.c_str(), m_hInstance);

    m_net.reset();
}

int Application::Run() {
    if (!Initialize()) {
        return 1; // Ошибка инициализации, тихий выход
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
            if (wParam == kTimerId) {
                pApp->OnTimer();
            }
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