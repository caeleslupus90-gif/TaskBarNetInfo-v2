#include "TaskbarDisplay.h"
#include "../Messages.h"

#include <climits>

#include <commctrl.h>

#include <algorithm>

TaskbarDisplay* TaskbarDisplay::s_instance = nullptr;

namespace {

const wchar_t kClassName[] = L"TaskbarNetInfoView";
const wchar_t kTipText[] = L"Информация о соединении: нажмите, чтобы посмотреть скорость и IP-адрес";

int Scale(int v, UINT dpi) { return MulDiv(v, static_cast<int>(dpi), 96); }

bool SystemUsesLightTheme() {
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS) {
        return v != 0;
    }
    return false;
}

bool IsWindows11() {
    wchar_t build[16] = {};
    DWORD size = sizeof(build);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                     L"CurrentBuildNumber", RRF_RT_REG_SZ, nullptr, build, &size) != ERROR_SUCCESS) {
        return false;
    }
    return _wtoi(build) >= 22000;
}

} // namespace

// ---------------------------------------------------------------------------
bool TaskbarDisplay::Create(HINSTANCE inst, HWND owner, bool embed) {
    m_inst = inst;
    m_owner = owner;
    m_wantEmbed = embed;
    m_isWin11 = IsWindows11();
    m_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc)) return false;

    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc); // класс подсказок (tooltip)

    s_instance = this;

    // Скрытое окно верхнего уровня: получает широковещательные сообщения, владеет меню.
    m_host = CreateWindowExW(WS_EX_TOOLWINDOW, kClassName, L"TaskbarNetInfo", WS_POPUP, 0, 0, 0, 0,
                             nullptr, nullptr, inst, this);
    if (!m_host) return false;

    m_memDC = CreateCompatibleDC(nullptr);
    if (!m_memDC) return false;

    if (!m_wantEmbed) InstallHooks();
    return true; // само окно с текстом создаётся при первом Update, когда панель найдена
}

void TaskbarDisplay::InstallHooks() {
    if (m_hookForeground) return;
    // В режиме наложения панель задач поднимает себя над нашим окном при открытии флайаутов
    // и миниатюр. Реагируем на смену z-порядка и переднего окна сразу, а не по таймеру,
    // чтобы текст не мигал. Коллбэки доставляются в наш поток (OUTOFCONTEXT).
    m_hookForeground = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                       WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    m_hookReorder = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, nullptr,
                                    WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void TaskbarDisplay::RemoveHooks() {
    if (m_hookForeground) { UnhookWinEvent(m_hookForeground); m_hookForeground = nullptr; }
    if (m_hookReorder) { UnhookWinEvent(m_hookReorder); m_hookReorder = nullptr; }
}

void CALLBACK TaskbarDisplay::WinEventProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (s_instance) s_instance->KeepOnTop();
}

void TaskbarDisplay::Destroy() {
    RemoveHooks();
    if (s_instance == this) s_instance = nullptr;

    ReleaseRebarSpace();
    if (m_tip) {
        if (IsWindow(m_tip)) DestroyWindow(m_tip);
        m_tip = nullptr;
    }
    if (m_hwnd) {
        if (IsWindow(m_hwnd)) DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_host) {
        DestroyWindow(m_host);
        m_host = nullptr;
        UnregisterClassW(kClassName, m_inst);
    }
    if (m_memDC) {
        if (m_oldFont) SelectObject(m_memDC, m_oldFont);
        DeleteDC(m_memDC);
        m_memDC = nullptr;
    }
    if (m_font) {
        DeleteObject(m_font);
        m_font = nullptr;
    }
}

void TaskbarDisplay::Reattach() {
    m_tray = m_notify = m_rebar = nullptr;
    m_rebarShrunk = false; // новый Explorer создал панель заново
    m_signature.clear();
}

// ---------------------------------------------------------------------------
LRESULT CALLBACK TaskbarDisplay::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    TaskbarDisplay* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<TaskbarDisplay*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<TaskbarDisplay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        switch (msg) {
        case WM_RBUTTONUP:
            PostMessageW(self->m_owner, WM_APP_MENU, 0, 0);
            return 0;
        case WM_LBUTTONUP:
            if (hwnd == self->m_hwnd) PostMessageW(self->m_owner, WM_APP_VIEWCLICK, 0, 0);
            return 0;
        case WM_SETCURSOR:
            if (hwnd == self->m_hwnd && self->m_clickable) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        default:
            break;
        }

        // Широковещательные сообщения приходят только окнам верхнего уровня; обрабатываем в host.
        if (hwnd == self->m_host) {
            switch (msg) {
            case WM_ENDSESSION:
                if (wp) PostMessageW(self->m_owner, WM_CLOSE, 0, 0);
                return 0;
            case WM_POWERBROADCAST:
                // После сна сеть меняется без уведомлений — принудительно обновляем.
                if (wp == PBT_APMRESUMEAUTOMATIC) PostMessageW(self->m_owner, WM_APP_NETCHANGE, 1, 0);
                return TRUE;
            default:
                // Перезапуск Explorer.
                if (self->m_taskbarCreatedMsg && msg == self->m_taskbarCreatedMsg) {
                    PostMessageW(self->m_owner, WM_APP_TASKBARCREATED, 0, 0);
                    return 0;
                }
                break;
            }
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
bool TaskbarDisplay::FindTaskbar() {
    if (!IsWindow(m_tray)) {
        m_tray = FindWindowW(L"Shell_TrayWnd", nullptr);
        m_notify = m_rebar = nullptr;
        m_rebarShrunk = false;
    }
    if (!m_tray) return false;
    if (!IsWindow(m_notify)) m_notify = FindWindowExW(m_tray, nullptr, L"TrayNotifyWnd", nullptr);
    if (!m_isWin11 && !IsWindow(m_rebar)) m_rebar = FindWindowExW(m_tray, nullptr, L"ReBarWindow32", nullptr);
    return true;
}

// Создаёт (или пересоздаёт) окно с текстом в нужном режиме.
bool TaskbarDisplay::EnsureView() {
    // Explorer перезапущен: дочернее окно уничтожено вместе со старой панелью.
    if (m_hwnd && !IsWindow(m_hwnd)) m_hwnd = nullptr;
    // Панель пересоздана, а окно ещё живо (не должно происходить, но проверяем).
    if (m_hwnd && m_embedded && GetParent(m_hwnd) != m_tray) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_hwnd) return true;

    m_shown = false;
    m_signature.clear();
    m_px = m_py = m_w = m_h = INT_MIN;
    m_embedded = false;

    const DWORD ex = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | (m_wantEmbed ? 0 : WS_EX_TOPMOST);
    m_hwnd = CreateWindowExW(ex, kClassName, L"TaskbarNetInfo", WS_POPUP, 0, 0, 1, 1,
                             nullptr, nullptr, m_inst, this);
    if (!m_hwnd) return false;

    if (m_wantEmbed) {
        // Порядок из документации SetParent: сначала стиль WS_CHILD вместо WS_POPUP, потом SetParent.
        const LONG_PTR style = GetWindowLongPtrW(m_hwnd, GWL_STYLE);
        SetWindowLongPtrW(m_hwnd, GWL_STYLE, (style & ~static_cast<LONG_PTR>(WS_POPUP)) | WS_CHILD | WS_CLIPSIBLINGS);
        SetParent(m_hwnd, m_tray);

        if (GetParent(m_hwnd) == m_tray) {
            m_embedded = true;
            SetWindowPos(m_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        } else {
            // Встроить не удалось — работаем в режиме наложения.
            DestroyWindow(m_hwnd);
            m_hwnd = nullptr;
            m_wantEmbed = false;
            InstallHooks();
            return EnsureView();
        }
    }
    CreateTooltip();
    return true;
}

// Подсказка привязана к текущему окну; при пересоздании окна создаётся заново.
void TaskbarDisplay::CreateTooltip() {
    if (m_tip && IsWindow(m_tip)) DestroyWindow(m_tip);
    m_tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                            m_host, nullptr, m_inst, nullptr);
    if (!m_tip) return;
    SetWindowPos(m_tip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    TOOLINFOW ti = {};
    ti.cbSize = sizeof(ti);
    ti.uFlags = TTF_SUBCLASS | TTF_IDISHWND; // подсказка сама следит за мышью над окном
    ti.hwnd = m_hwnd;
    ti.uId = reinterpret_cast<UINT_PTR>(m_hwnd);
    ti.lpszText = const_cast<LPWSTR>(kTipText);
    SendMessageW(m_tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    SendMessageW(m_tip, TTM_SETMAXTIPWIDTH, 0, 320);
}

// Полноэкранное приложение: окно на переднем плане закрывает весь монитор панели и не имеет
// заголовка (развёрнутое обычное окно заголовок имеет). Окна Explorer (флайауты панели,
// скрытые значки, меню, рабочий стол) и наши собственные игнорируются.
bool TaskbarDisplay::IsFullscreenAppActive(const RECT& tray) const {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;

    DWORD fgPid = 0, trayPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    GetWindowThreadProcessId(m_tray, &trayPid);
    if (fgPid == trayPid || fgPid == GetCurrentProcessId()) return false;

    HMONITOR trayMon = MonitorFromRect(&tray, MONITOR_DEFAULTTONEAREST);
    if (MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) != trayMon) return false; // другой монитор

    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    RECT r = {};
    if (!GetMonitorInfoW(trayMon, &mi) || !GetWindowRect(fg, &r)) return false;
    if (r.left > mi.rcMonitor.left || r.top > mi.rcMonitor.top || r.right < mi.rcMonitor.right
        || r.bottom < mi.rcMonitor.bottom) {
        return false;
    }
    const LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    return (style & WS_CAPTION) != WS_CAPTION;
}

// Панель должна быть горизонтальной, видимой на экране, и не должно быть полноэкранного приложения.
bool TaskbarDisplay::TaskbarUsable(const RECT& tray, const wchar_t*& why) const {
    if (!IsWindowVisible(m_tray)) { why = L"taskbar not visible"; return false; }

    const int tw = tray.right - tray.left;
    const int th = tray.bottom - tray.top;
    if (tw <= th) { why = L"vertical taskbar"; return false; } // вертикальная панель не поддерживается

    // Автоскрытая панель уходит за край экрана — показывать нечего.
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromRect(&tray, MONITOR_DEFAULTTONEAREST), &mi)) { why = L"no monitor info"; return false; }
    RECT vis = {};
    if (!IntersectRect(&vis, &tray, &mi.rcMonitor) || (vis.bottom - vis.top) < th / 2) {
        why = L"taskbar off-screen (auto-hide)";
        return false;
    }

    if (IsFullscreenAppActive(tray)) { why = L"fullscreen app"; return false; }
    return true;
}

void TaskbarDisplay::RebuildFont(UINT dpi) {
    // Системный шрифт сообщений (Segoe UI 9 pt) в масштабе DPI панели задач.
    LOGFONTW lf = {};
    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi)) {
        lf = ncm.lfMessageFont;
    } else {
        lf.lfHeight = -MulDiv(9, static_cast<int>(dpi), 72);
        wcscpy_s(lf.lfFaceName, L"Segoe UI");
    }
    lf.lfQuality = ANTIALIASED_QUALITY; // серое сглаживание: ClearType несовместим с альфа-каналом

    HFONT font = CreateFontIndirectW(&lf);
    if (!font) return;

    HGDIOBJ old = SelectObject(m_memDC, font);
    if (!m_oldFont) m_oldFont = old;
    if (m_font) DeleteObject(m_font);
    m_font = font;
    m_dpi = dpi;

    TEXTMETRICW tm = {};
    GetTextMetricsW(m_memDC, &tm);
    m_lineH = tm.tmHeight;
}

int TaskbarDisplay::TextWidth(const std::wstring& s) const {
    SIZE sz = {};
    GetTextExtentPoint32W(m_memDC, s.c_str(), static_cast<int>(s.size()), &sz);
    return sz.cx;
}

// ---------------------------------------------------------------------------
void TaskbarDisplay::Hide(const wchar_t* why) {
    ReleaseRebarSpace();
    if (m_shown && m_hwnd) {
#ifdef _DEBUG
        OutputDebugStringW((std::wstring(L"TaskbarNetInfo: hide - ") + why + L"\n").c_str());
#else
        (void)why;
#endif
        if (IsWindow(m_hwnd)) ShowWindow(m_hwnd, SW_HIDE);
        m_shown = false;
        m_signature.clear();
    }
}

void TaskbarDisplay::Update(const std::vector<Item>& items, bool clickable) {
    if (!m_host) return;
    if (!FindTaskbar()) {
        Hide(L"no taskbar");
        return;
    }

    RECT tray = {};
    const wchar_t* why = L"no taskbar rect";
    if (!GetWindowRect(m_tray, &tray) || !TaskbarUsable(tray, why)) {
        Hide(why);
        return;
    }
    if (!EnsureView()) {
        Hide(L"cannot create view window");
        return;
    }

    UINT dpi = GetDpiForWindow(m_tray);
    if (dpi == 0) dpi = 96;
    if (dpi != m_dpi || !m_font) RebuildFont(dpi);
    if (!m_font) return;

    m_compact = items.empty();
    m_clickable = clickable;
    if (m_tip) SendMessageW(m_tip, TTM_ACTIVATE, m_compact ? TRUE : FALSE, 0);

    const int padX = Scale(4, dpi);
    const int padY = Scale(2, dpi);
    const int gap = Scale(12, dpi);
    const int trayH = tray.bottom - tray.top;
    std::vector<int> colW;
    int w, h;

    if (m_compact) {
        // Значок: четыре столбика разной высоты (как у индикатора уровня сигнала).
        w = Scale(8, dpi) * 2 + 4 * Scale(3, dpi) + 3 * Scale(2, dpi);
        h = 2 * m_lineH + padY * 2;
    } else {
        // Раскладка: две строки, элементы идут по столбцам (↓/↑, затем LAN/WAN).
        const int n = static_cast<int>(items.size());
        const int rows = std::min(n, 2);
        const int cols = (n + 1) / 2;
        colW.assign(cols, 0);
        for (int i = 0; i < n; ++i) {
            const int cw = std::max(TextWidth(items[i].widthRef), TextWidth(items[i].text));
            colW[i / 2] = std::max(colW[i / 2], cw);
        }
        w = padX * 2 + gap * (cols - 1);
        for (int cw : colW) w += cw;
        h = rows * m_lineH + padY * 2;
    }
    h = std::min(h, trayH);

    // Позиция: слева от области уведомлений, по центру панели по вертикали (экранные координаты).
    RECT notify = {};
    int right;
    if (m_notify && GetWindowRect(m_notify, &notify) && notify.right > notify.left
        && notify.left > tray.left && notify.left <= tray.right) {
        right = notify.left;
    } else {
        right = tray.right - Scale(200, dpi); // область уведомлений не найдена — приблизительно
    }
    const int x = right - w;
    const int y = tray.top + (trayH - h) / 2;

    // Дочернему окну координаты задаются относительно клиентской области панели.
    const int px = m_embedded ? x - tray.left : x;
    const int py = m_embedded ? y - tray.top : y;
    if (px != m_px || py != m_py || w != m_w || h != m_h) {
        SetWindowPos(m_hwnd, nullptr, px, py, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        m_px = px; m_py = py;
    }

    const bool light = SystemUsesLightTheme();

    // Перерисовываем только при изменении содержимого/размера (без мерцания).
    std::wstring sig;
    for (const auto& it : items) sig += it.text + L'\n';
    sig += std::to_wstring(w) + L',' + std::to_wstring(h) + L',' + std::to_wstring(dpi) + (light ? L"L" : L"D") + (m_compact ? L"C" : L"T");

    if (sig != m_signature) {
        Render(items, colW, w, h, light);
        m_signature = sig;
        m_w = w; m_h = h;
    }

    if (!m_shown) {
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        m_shown = true;
    }
    KeepOnTop();
    if (!m_isWin11) ReserveRebarSpace(x);
}

void TaskbarDisplay::Render(const std::vector<Item>& items, const std::vector<int>& colW, int w, int h,
                            bool light) {
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(m_memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        return;
    }
    HGDIOBJ oldBmp = SelectObject(m_memDC, dib);

    // 1) Белый текст на чёрном: яркость пикселя = покрытие (альфа) глифа.
    memset(bits, 0, static_cast<size_t>(w) * h * 4);
    SetBkMode(m_memDC, TRANSPARENT);
    SetTextColor(m_memDC, RGB(255, 255, 255));

    if (items.empty()) {
        // Компактный значок: столбики по возрастанию высоты, прижаты к нижней линии.
        const int barW = Scale(3, m_dpi), barGap = Scale(2, m_dpi);
        const int iconW = 4 * barW + 3 * barGap;
        const int iconH = std::min(h - 2 * Scale(2, m_dpi), Scale(16, m_dpi));
        const int x0 = (w - iconW) / 2;
        const int bottom = (h + iconH) / 2;
        HBRUSH white = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
        for (int i = 0; i < 4; ++i) {
            const int bh = std::max(barW, iconH * (i + 1) / 4);
            const int left = x0 + i * (barW + barGap);
            RECT bar = {left, bottom - bh, left + barW, bottom};
            FillRect(m_memDC, &bar, white);
        }
    } else {
        const int padX = Scale(4, m_dpi);
        const int padY = Scale(2, m_dpi);
        const int gap = Scale(12, m_dpi);
        std::vector<int> colX(colW.size());
        int cx = padX;
        for (size_t c = 0; c < colW.size(); ++c) {
            colX[c] = cx;
            cx += colW[c] + gap;
        }
        for (size_t i = 0; i < items.size(); ++i) {
            RECT rc = {colX[i / 2], padY + static_cast<int>(i % 2) * m_lineH, colX[i / 2] + colW[i / 2] + gap,
                       padY + static_cast<int>(i % 2 + 1) * m_lineH};
            DrawTextW(m_memDC, items[i].text.c_str(), -1, &rc, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
        }

    }

    // 2) Покрытие → premultiplied ARGB цвета текста (светлого или тёмного — по теме панели).
    //    Фон получает альфу 1: визуально прозрачен, но принимает щелчки мыши (меню).
    const UINT tc = light ? 0u : 255u;
    DWORD* px = static_cast<DWORD*>(bits);
    for (int i = 0, total = w * h; i < total; ++i) {
        const DWORD p = px[i];
        const DWORD cov = std::max({(p >> 16) & 0xFFu, (p >> 8) & 0xFFu, p & 0xFFu});
        const DWORD a = cov ? cov : 1u;
        const DWORD c = tc * a / 255u;
        px[i] = (a << 24) | (c << 16) | (c << 8) | c;
    }

    // Положение задано через SetWindowPos; здесь обновляется только содержимое.
    SIZE size = {w, h};
    POINT src = {0, 0};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(m_hwnd, nullptr, nullptr, &size, m_memDC, &src, 0, &bf, ULW_ALPHA);

    SelectObject(m_memDC, oldBmp);
    DeleteObject(dib);
}

void TaskbarDisplay::KeepOnTop() {
    if (!m_shown || !m_hwnd || !IsWindow(m_hwnd)) return;
    if (m_embedded) {
        // Среди дочерних окон панели (в том числе XAML-подложки Windows 11) — самым верхним.
        if (GetWindow(m_hwnd, GW_HWNDPREV)) {
            SetWindowPos(m_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    } else if (IsWindow(m_tray)) {
        EnsureAboveTaskbar();
    }
}

// Режим наложения: окно и панель задач — оба topmost; если панель оказалась выше (её
// активировали), поднимаем своё окно. Если над панелью лежит что-то ещё (меню «Пуск»),
// не вмешиваемся.
void TaskbarDisplay::EnsureAboveTaskbar() {
    for (HWND h = GetWindow(m_tray, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV)) {
        if (h == m_hwnd) return;
    }
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// Windows 10: освободить место справа в области кнопок приложений.
void TaskbarDisplay::ReserveRebarSpace(int ourLeft) {
    RECT rb = {};
    if (!m_rebar || !GetWindowRect(m_rebar, &rb) || rb.right <= ourLeft) return;
    const int newW = ourLeft - rb.left;
    if (newW <= 0) return;
    SetWindowPos(m_rebar, nullptr, 0, 0, newW, rb.bottom - rb.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    m_rebarShrunk = true;
}

void TaskbarDisplay::ReleaseRebarSpace() {
    if (!m_rebarShrunk) return;
    m_rebarShrunk = false;
    RECT rb = {}, nt = {};
    if (IsWindow(m_rebar) && IsWindow(m_notify) && GetWindowRect(m_rebar, &rb) && GetWindowRect(m_notify, &nt)
        && nt.left > rb.left) {
        SetWindowPos(m_rebar, nullptr, 0, 0, nt.left - rb.left, rb.bottom - rb.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}
