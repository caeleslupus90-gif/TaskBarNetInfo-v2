#pragma once

#include <windows.h>

struct Settings;

// Модальный диалог настроек. Возвращает true, если пользователь нажал OK
// (settings при этом обновлён, автозапуск применён).
bool ShowSettingsDialog(HINSTANCE inst, HWND parent, Settings& settings);
