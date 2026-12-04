#include "Application.h"

#include "../Messages.h"
#include "../Settings/SettingsDialog.h"
#include "../resource.h"

namespace {

const wchar_t kClassName[] = L"TaskbarNetInfoWndClass";
const wchar_t kMutexName[] = L"Local\\TaskbarNetInfo.SingleInstance";

const UINT_PTR kTimerTick = 1;
const UINT_PTR kTimerNet = 2;
const UINT_PTR kTimerGuard = 3;        // быстрая проверка z-порядка
const UINT kGuardIntervalMs = 30;
const UINT kNetDebounceMs = 800;       // сеть «дребезжит» несколькими уведомлениями подряд
const ULONGLONG kLanRecheckMs = 15000; // страховка на случай пропущенных уведомлений
const ULONGLONG kPeekMs = 10000;       // сколько компактный значок показывает полную информацию

// Скорость в удобных единицах: до 999.x в текущей, дальше — следующая.
std::wstring FormatSpeed(double bytesPerSec, bool bits) {
    double v = bits ? bytesPerSec * 8.0 : bytesPerSec;
    const double base = bits ? 1000.0 : 1024.0;
    static const wchar_t* const kBytes[] = {L"B/s", L"KB/s", L"MB/s", L"GB/s"};
    static const wchar_t* const kBits[] = {L"bps", L"Kbps", L"Mbps", L"Gbps"};
    const wchar_t* const* units = bits ? kBits : kBytes;

    int u = 0;
    while (v >= 1000.0 && u < 3) {
        v /= base;
        ++u;
    }
    const int decimals = (u == 0) ? 0 : (u == 1 ? 1 : 2);
    wchar_t buf[32];
    swprintf_s(buf, L"%.*f %ls", decimals, v, units[u]);
    return buf;
}

// Вызываются из потоков пула — только PostMessage.
VOID WINAPI OnInterfaceChange(PVOID ctx, PMIB_IPINTERFACE_ROW, MIB_NOTIFICATION_TYPE) {
    PostMessageW(static_cast<HWND>(ctx), WM_APP_NETCHANGE, 0, 0);
}

VOID WINAPI OnAddressChange(PVOID ctx, PMIB_UNICASTIPADDRESS_ROW, MIB_NOTIFICATION_TYPE) {
    PostMessageW(static_cast<HWND>(ctx), WM_APP_NETCHANGE, 0, 0);
}

} // namespace

Application::Application(HINSTANCE inst) : m_inst(inst) {}

Application::~Application() {
    Cleanup();
}

// ---------------------------------------------------------------------------
bool Application::Initialize() {
    // Один экземпляр на сеанс.
    m_mutex = CreateMutexW(nullptr, FALSE, kMutexName);
    if (!m_mutex) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        return false; // уже запущен
    }

    m_settings.Load();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = m_inst;
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc)) return false;
    m_classRegistered = true;

    // Служебное окно только для сообщений: невидимое, без кнопки на панели задач.
    m_hwnd = CreateWindowExW(0, kClassName, L"TaskbarNetInfo", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, m_inst, this);
    if (!m_hwnd) return false;

    if (!m_display.Create(m_inst, m_hwnd, m_settings.displayMode == 0)) return false;

    m_ip.RefreshLan();
    m_ip.Start(m_hwnd, m_settings.wanIntervalSec, m_settings.wanUrls);
    m_nextLanCheck = GetTickCount64() + kLanRecheckMs;

    // Уведомления об изменении сети (сбой регистрации не критичен: есть периодическая проверка).
    NotifyIpInterfaceChange(AF_UNSPEC, OnInterfaceChange, m_hwnd, FALSE, &m_notifyIface);
    NotifyUnicastIpAddressChange(AF_UNSPEC, OnAddressChange, m_hwnd, FALSE, &m_notifyAddr);

    m_net.Update(); // базовая точка для расчёта скорости
    StartTick();
    SetTimer(m_hwnd, kTimerGuard, kGuardIntervalMs, nullptr);
    UpdateDisplay();
    return true;
}

void Application::Cleanup() {
    if (m_hwnd) {
        KillTimer(m_hwnd, kTimerTick);
        KillTimer(m_hwnd, kTimerNet);
        KillTimer(m_hwnd, kTimerGuard);
    }
    if (m_notifyIface) { CancelMibChangeNotify2(m_notifyIface); m_notifyIface = nullptr; }
    if (m_notifyAddr) { CancelMibChangeNotify2(m_notifyAddr); m_notifyAddr = nullptr; }

    m_ip.Stop();
    m_display.Destroy(); // возвращает панель задач в исходное состояние (Windows 10)

    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_classRegistered) {
        UnregisterClassW(kClassName, m_inst);
        m_classRegistered = false;
    }
    if (m_mutex) {
        CloseHandle(m_mutex);
        m_mutex = nullptr;
    }
}

int Application::Run() {
    if (!Initialize()) {
        Cleanup();
        return 1;
    }

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Cleanup();
    return static_cast<int>(msg.wParam);
}

// ---------------------------------------------------------------------------
void Application::StartTick() {
    SetTimer(m_hwnd, kTimerTick, static_cast<UINT>(m_settings.statsIntervalMs), nullptr);
}

void Application::OnTick() {
    m_net.Update();

    const ULONGLONG now = GetTickCount64();
    if (now >= m_nextLanCheck) {
        m_nextLanCheck = now + kLanRecheckMs;
        if (m_ip.RefreshLan()) m_ip.OnConnectionChanged();
    }
    UpdateDisplay();
}

void Application::OnNetworkChanged(bool force) {
    m_nextLanCheck = GetTickCount64() + kLanRecheckMs;
    // Основное подключение сменилось (другая сеть, адрес, шлюз) — внешний адрес мог измениться.
    if (m_ip.RefreshLan() || force) m_ip.OnConnectionChanged();
    UpdateDisplay();
}

// Все четыре показателя сняты в настройках — компактный режим: в панели значок, щелчок по которому
// на 10 секунд показывает всю информацию (повторный щелчок сворачивает).
bool Application::IsCompactMode() const {
    return !m_settings.showDown && !m_settings.showUp && !m_settings.showLan && !m_settings.showWan;
}

void Application::UpdateDisplay() {
    const bool compact = IsCompactMode();
    if (m_peekUntil && GetTickCount64() >= m_peekUntil) m_peekUntil = 0;
    const bool peek = compact && m_peekUntil != 0;
    const bool bits = m_settings.speedUnits == 1;

    std::vector<TaskbarDisplay::Item> items;
    if (m_settings.showDown || peek) {
        items.push_back({L"\u2193 " + FormatSpeed(m_net.DownloadBytesPerSec(), bits), L"\u2193 999.99 MB/s"});
    }
    if (m_settings.showUp || peek) {
        items.push_back({L"\u2191 " + FormatSpeed(m_net.UploadBytesPerSec(), bits), L"\u2191 999.99 MB/s"});
    }
    if (m_settings.showLan || peek) {
        items.push_back({L"LAN " + (m_ip.Lan().empty() ? std::wstring(L"--") : m_ip.Lan()),
                         L"LAN 255.255.255.255"});
    }
    if (m_settings.showWan || peek) {
        const std::wstring wan = m_ip.Wan();
        items.push_back({L"WAN " + (wan.empty() ? std::wstring(L"--") : wan), L"WAN 255.255.255.255"});
    }
    // Пустой список — значок; щелчок имеет смысл только в компактном режиме.
    m_display.Update(items, compact);
}

void Application::ApplySettings() {
    m_peekUntil = 0;
    m_settings.Save();
    m_ip.Configure(m_settings.wanIntervalSec, m_settings.wanUrls);
    StartTick();
    UpdateDisplay();
}

// Помещает текст в буфер обмена (CF_UNICODETEXT). Пустой текст игнорируется.
void Application::CopyToClipboard(const std::wstring& text) {
    if (text.empty()) return;

    // Буфер обмена может быть кратковременно занят другим процессом.
    bool opened = false;
    for (int i = 0; i < 5 && !(opened = OpenClipboard(m_display.MenuOwner()) != FALSE); ++i) Sleep(20);
    if (!opened) return;

    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* dst = GlobalLock(mem);
        if (dst) {
            memcpy(dst, text.c_str(), bytes);
            GlobalUnlock(mem);
            // При успехе память переходит во владение системы.
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

void Application::ShowMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_SETTINGS, L"Настройки…");
    AppendMenuW(menu, MF_STRING, IDM_REFRESH_WAN, L"Обновить WAN IP");
    // Копирование доступно, только если адрес известен.
    const std::wstring lan = m_ip.Lan();
    const std::wstring wan = m_ip.Wan();
    AppendMenuW(menu, MF_STRING | (lan.empty() ? MF_GRAYED : 0), IDM_COPY_LAN, L"Копировать LAN IP");
    AppendMenuW(menu, MF_STRING | (wan.empty() ? MF_GRAYED : 0), IDM_COPY_WAN, L"Копировать WAN IP");
    AppendMenuW(menu, MF_STRING | (Settings::IsAutostartEnabled() ? MF_CHECKED : 0), IDM_AUTOSTART,
                L"Автозапуск Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Выход");

    POINT pt = {};
    GetCursorPos(&pt);
    const HWND owner = m_display.MenuOwner();
    SetForegroundWindow(owner); // иначе меню не закроется щелчком снаружи
    const UINT cmd = static_cast<UINT>(TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_RIGHTALIGN,
        pt.x, pt.y, 0, owner, nullptr));
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(menu);

    switch (cmd) {
    case IDM_SETTINGS:
        if (ShowSettingsDialog(m_inst, owner, m_settings)) ApplySettings();
        break;
    case IDM_REFRESH_WAN:
        m_ip.RequestWanRefresh();
        break;
    case IDM_COPY_LAN:
        // Берём актуальное значение, а не то, что было при открытии меню.
        CopyToClipboard(m_ip.Lan());
        break;
    case IDM_COPY_WAN:
        CopyToClipboard(m_ip.Wan());
        break;
    case IDM_AUTOSTART:
        Settings::SetAutostart(!Settings::IsAutostartEnabled());
        break;
    case IDM_EXIT:
        DestroyWindow(m_hwnd);
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
LRESULT CALLBACK Application::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Application* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<Application*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<Application*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        switch (msg) {
        case WM_TIMER:
            if (wp == kTimerTick) {
                self->OnTick();
            } else if (wp == kTimerGuard) {
                self->m_display.KeepOnTop();
            } else if (wp == kTimerNet) {
                KillTimer(hwnd, kTimerNet);
                const bool force = self->m_netForce;
                self->m_netForce = false;
                self->OnNetworkChanged(force);
            }
            return 0;

        case WM_APP_NETCHANGE:
            if (wp) self->m_netForce = true;
            SetTimer(hwnd, kTimerNet, kNetDebounceMs, nullptr); // повторный SetTimer перезапускает отсчёт
            return 0;

        case WM_APP_WAN:
            self->UpdateDisplay();
            return 0;

        case WM_APP_MENU:
            self->ShowMenu();
            return 0;

        case WM_APP_TASKBARCREATED:
            self->m_display.Reattach();
            self->UpdateDisplay();
            return 0;

        case WM_APP_VIEWCLICK:
            if (self->IsCompactMode()) {
                self->m_peekUntil = self->m_peekUntil ? 0 : GetTickCount64() + kPeekMs;
                self->UpdateDisplay();
            }
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            break;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
