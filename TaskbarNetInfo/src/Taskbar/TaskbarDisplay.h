#pragma once

#include <windows.h>

#include <string>
#include <vector>

// Отображение показателей рядом с областью уведомлений панели задач.
//
// Механизм (одинаков для Windows 10 и 11): небольшое слой-окно (layered, per-pixel alpha)
// верхнего уровня без кнопки на панели задач, расположенное в панели слева от области
// уведомлений. Только документированные API: никаких SetParent в Shell_TrayWnd и
// хуков в Explorer. Почему так: панель задач Windows 11 построена на XAML и не
// поддерживает размещение чужих дочерних окон, поведение зависит от сборки.
// Платой за это становятся проверки видимости (полноэкранные приложения,
// автоскрытие панели) и z-порядка — они выполняются при каждом обновлении.
// На Windows 10 дополнительно сдвигается правая граница ReBarWindow32, чтобы
// кнопки приложений не оказывались под текстом; при скрытии/выходе граница возвращается.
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

    bool Create(HINSTANCE inst, HWND owner);
    void Destroy();

    // Вызывать периодически: пересчитывает положение, видимость, DPI и перерисовывает при изменении.
    void Update(const std::vector<Item>& items, bool enabled);

    // Быстрая лёгкая проверка z-порядка (вызывать часто, ~каждые 150 мс): панель задач
    // поднимает себя над другими topmost-окнами при открытии флайаутов и меню — окно
    // нужно сразу вернуть наверх, не дожидаясь обычного обновления.
    void KeepOnTop();

    // Explorer перезапущен: забыть найденные окна панели.
    void Reattach();

    HWND Hwnd() const { return m_hwnd; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static void CALLBACK WinEventProc(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG idObject,
                                      LONG idChild, DWORD thread, DWORD time);
    static TaskbarDisplay* s_instance; // единственный экземпляр (нужен коллбэку WinEvent)

    bool FindTaskbar();
    bool TaskbarUsable(const RECT& tray, const wchar_t*& why) const;
    bool IsFullscreenAppActive(const RECT& tray) const;
    void RebuildFont(UINT dpi);
    int TextWidth(const std::wstring& s) const;
    void Render(const std::vector<Item>& items, const std::vector<int>& colW, int w, int h,
                int x, int y, bool light);
    void EnsureAboveTaskbar();
    void ReserveRebarSpace(int ourLeft);
    void ReleaseRebarSpace();
    void Hide(const wchar_t* why);

    HINSTANCE m_inst = nullptr;
    HWND m_owner = nullptr;
    HWND m_hwnd = nullptr;
    UINT m_taskbarCreatedMsg = 0;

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
    std::wstring m_signature; // последнее нарисованное состояние
};
