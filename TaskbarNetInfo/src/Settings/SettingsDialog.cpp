#include "SettingsDialog.h"
#include "Settings.h"
#include "../resource.h"

#include <algorithm>

namespace {

struct DialogState {
    Settings* settings;
};

void SetChecked(HWND dlg, int id, bool on) {
    CheckDlgButton(dlg, id, on ? BST_CHECKED : BST_UNCHECKED);
}

bool IsChecked(HWND dlg, int id) {
    return IsDlgButtonChecked(dlg, id) == BST_CHECKED;
}

void InitDialog(HWND dlg, DialogState* st) {
    const Settings& s = *st->settings;

    SetWindowTextW(dlg, L"TaskbarNetInfo — настройки");
    SetDlgItemTextW(dlg, IDC_GROUP_SHOW, L"Показывать");
    SetDlgItemTextW(dlg, IDC_HINT, L"Если ничего не выбрано, вместо текста показывается компактный значок. Щелчок по нему на 10 секунд показывает всю информацию.");
    SetDlgItemTextW(dlg, IDC_SHOW_DOWN, L"Download");
    SetDlgItemTextW(dlg, IDC_SHOW_UP, L"Upload");
    SetDlgItemTextW(dlg, IDC_SHOW_LAN, L"LAN IP");
    SetDlgItemTextW(dlg, IDC_SHOW_WAN, L"WAN IP");
    SetDlgItemTextW(dlg, IDC_LABEL_STATS, L"Интервал обновления скорости, мс (500–10000):");
    SetDlgItemTextW(dlg, IDC_LABEL_WAN, L"Интервал обновления WAN IP, мин (1–1440):");
    SetDlgItemTextW(dlg, IDC_LABEL_UNITS, L"Единицы измерения скорости:");
    SetDlgItemTextW(dlg, IDC_AUTOSTART, L"Запускать вместе с Windows");
    SetDlgItemTextW(dlg, IDCANCEL, L"Отмена");

    SetChecked(dlg, IDC_SHOW_DOWN, s.showDown);
    SetChecked(dlg, IDC_SHOW_UP, s.showUp);
    SetChecked(dlg, IDC_SHOW_LAN, s.showLan);
    SetChecked(dlg, IDC_SHOW_WAN, s.showWan);
    SetChecked(dlg, IDC_AUTOSTART, Settings::IsAutostartEnabled());

    SetDlgItemInt(dlg, IDC_STATS_INTERVAL, static_cast<UINT>(s.statsIntervalMs), FALSE);
    SetDlgItemInt(dlg, IDC_WAN_INTERVAL, static_cast<UINT>(s.wanIntervalSec / 60), FALSE);

    HWND combo = GetDlgItem(dlg, IDC_UNITS);
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Байты (MB/s)"));
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Биты (Mbps)"));
    SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(s.speedUnits), 0);
}

void ApplyDialog(HWND dlg, Settings& s) {
    s.showDown = IsChecked(dlg, IDC_SHOW_DOWN);
    s.showUp = IsChecked(dlg, IDC_SHOW_UP);
    s.showLan = IsChecked(dlg, IDC_SHOW_LAN);
    s.showWan = IsChecked(dlg, IDC_SHOW_WAN);

    BOOL ok = FALSE;
    UINT v = GetDlgItemInt(dlg, IDC_STATS_INTERVAL, &ok, FALSE);
    s.statsIntervalMs = ok ? std::clamp<int>(static_cast<int>(v), 500, 10000) : s.statsIntervalMs;
    v = GetDlgItemInt(dlg, IDC_WAN_INTERVAL, &ok, FALSE);
    s.wanIntervalSec = ok ? std::clamp<int>(static_cast<int>(v), 1, 1440) * 60 : s.wanIntervalSec;

    const LRESULT sel = SendDlgItemMessageW(dlg, IDC_UNITS, CB_GETCURSEL, 0, 0);
    s.speedUnits = (sel == 1) ? 1 : 0;

    Settings::SetAutostart(IsChecked(dlg, IDC_AUTOSTART));
}

INT_PTR CALLBACK DialogProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowLongPtrW(dlg, GWLP_USERDATA, lp);
        InitDialog(dlg, reinterpret_cast<DialogState*>(lp));
        return TRUE;

    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            auto* st = reinterpret_cast<DialogState*>(GetWindowLongPtrW(dlg, GWLP_USERDATA));
            ApplyDialog(dlg, *st->settings);
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

} // namespace

bool ShowSettingsDialog(HINSTANCE inst, HWND parent, Settings& settings) {
    DialogState st = {&settings};
    return DialogBoxParamW(inst, MAKEINTRESOURCEW(IDD_SETTINGS), parent, DialogProc,
                           reinterpret_cast<LPARAM>(&st)) == IDOK;
}
