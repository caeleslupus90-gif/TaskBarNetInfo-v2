#pragma once

#include <windows.h>

// Внутренние сообщения приложения.
enum AppMessage : UINT {
    WM_APP_NETCHANGE      = WM_APP + 1, // wParam = 1: принудительно обновить WAN IP
    WM_APP_WAN            = WM_APP + 2, // WAN IP изменился (из рабочего потока)
    WM_APP_MENU           = WM_APP + 3, // ПКМ по отображению
    WM_APP_TASKBARCREATED = WM_APP + 4, // Explorer перезапущен
    WM_APP_ACTIVATE       = WM_APP + 5, // повторный запуск: включить отображение
    WM_APP_TRAYICON       = WM_APP + 6, // сообщение значка в области уведомлений (lParam — мышь)
};
