#pragma once

#include <windows.h>

#include <string>
#include <vector>

// Отображение показателей рядом с областью уведомлений панели задач.
//
// Окно показа — слой-окно (layered, попиксельная прозрачность) без кнопки на панели.
// Два режима размещения:
//  - «встроенный» (по умолчанию): окно становится дочерним окном Shell_TrayWnd. Оно
//    принадлежит панели, поэтому не конкурирует с ней по z-порядку и не скрывается при
//    флайаутах, миниатюрах и Aero Peek (Peek скрывает все чужие окна верхнего уровня, в том
//    числе topmost). Это единственная «недокументированная» часть: Microsoft не описывает
//    размещение чужих дочерних окон в панели, но так работают многие утилиты, в том числе
//    TrafficMonitor. Если SetParent не удался — автоматический переход в режим наложения.
//  - «наложение» (DisplayMode=1 в INI): topmost-окно верхнего уровня поверх панели; только
//    документированные API, но Peek его скрывает, а z-порядок приходится постоянно
//    возвращать (хуки WinEvent + быстрый таймер).
// Перезапуск Explorer уничтожает дочернее окно вместе с панелью — оно создаётся заново.
// Отдельное скрытое окно верхнего уровня (host) принимает широковещательные сообщения
// (TaskbarCreated, сон/пробуждение, завершение сеанса) и служит владельцем меню и диалогов.
// На Windows 10 дополнительно сдвигается правая граница ReBarWindow32, чтобы кнопки
// приложений не оказывались под текстом; при скрытии/выходе граница возвращается.
class TaskbarDisplay {
public:
    struct Item {
        std::wstring text;     // что показать
        std::wstring widthRef; // самая широкая ожидаемая строка (чтобы ширина не «прыгала»)
    };

    TaskbarDisplay() = default;
    ~TaskbarDisplay() { Destroy(); }
    TaskbarDisplay(const TaskbarDisplay&) = delete;
    TaskbarDisplay& operator=(const TaskbarDisplay&) = delete;

    bool Create(HINSTANCE inst, HWND owner, bool embed);
    void Destroy();

    // Вызывать периодически: пересчитывает положение, видимость, DPI и перерисовывает при изменении.
    // Пустой items — компактный режим: вместо текста рисуется значок (уровень сигнала) с подсказкой.
    // clickable — окно реагирует на щелчок (рука вместо стрелки).
    void Update(const std::vector<Item>& items, bool clickable);

    // Быстрая лёгкая проверка z-порядка (вызывать часто, ~каждые 30 мс).
    void KeepOnTop();

    // Explorer перезапущен: забыть найденные окна панели.
    void Reattach();

    // Невидимое окно верхнего уровня: владелец контекстного меню, диалогов и буфера обмена.
    HWND MenuOwner() const { return m_host; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static void CALLBACK WinEventProc(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG idObject,
                                      LONG idChild, DWORD thread, DWORD time);
    static TaskbarDisplay* s_instance; // единственный экземпляр (нужен коллбэку WinEvent)

    bool FindTaskbar();
    bool EnsureView();
    void CreateTooltip();
    bool TaskbarUsable(const RECT& tray, const wchar_t*& why) const;
    bool IsFullscreenAppActive(const RECT& tray) const;
    void RebuildFont(UINT dpi);
    int TextWidth(const std::wstring& s) const;
    void Render(const std::vector<Item>& items, const std::vector<int>& colW, int w, int h, bool light);
    void EnsureAboveTaskbar();
    void ReserveRebarSpace(int ourLeft);
    void ReleaseRebarSpace();
    void InstallHooks();
    void RemoveHooks();
    void Hide(const wchar_t* why);

    HINSTANCE m_inst = nullptr;
    HWND m_owner = nullptr;
    HWND m_host = nullptr;   // скрытое окно верхнего уровня
    HWND m_hwnd = nullptr;   // окно с текстом (дочернее окно панели или popup)
    HWND m_tip = nullptr;    // подсказка для компактного значка
    bool m_compact = false;  // сейчас рисуется значок, а не текст
    bool m_clickable = false;
    UINT m_taskbarCreatedMsg = 0;
    bool m_wantEmbed = true;
    bool m_embedded = false;

    HWND m_tray = nullptr;
    HWND m_notify = nullptr;
    HWND m_rebar = nullptr;
    bool m_isWin11 = false;
    bool m_rebarShrunk = false;

    HWINEVENTHOOK m_hookForeground = nullptr;
    HWINEVENTHOOK m_hookReorder = nullptr;

    HDC m_memDC = nullptr;
    HFONT m_font = nullptr;
    HGDIOBJ m_oldFont = nullptr;
    UINT m_dpi = 0;
    int m_lineH = 0;

    bool m_shown = false;
    int m_px = 0, m_py = 0, m_w = 0, m_h = 0; // последняя применённая геометрия окна
    std::wstring m_signature;                 // последнее нарисованное содержимое
};
