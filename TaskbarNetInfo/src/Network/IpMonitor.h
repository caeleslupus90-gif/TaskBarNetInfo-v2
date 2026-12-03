#pragma once

#include <windows.h>

#include <memory>
#include <string>
#include <thread>

// LAN IP (GetAdaptersAddresses) и WAN IP (WinHTTP, фоновый поток).
class IpMonitor {
public:
    IpMonitor() = default;
    ~IpMonitor() { Stop(); }
    IpMonitor(const IpMonitor&) = delete;
    IpMonitor& operator=(const IpMonitor&) = delete;

    // Запускает фоновый поток WAN. notifyWnd получает WM_APP_WAN при изменении WAN IP.
    void Start(HWND notifyWnd, int wanIntervalSec, const std::wstring& wanUrls);
    void Stop();

    // Применить новые настройки (интервал, список сервисов).
    void Configure(int wanIntervalSec, const std::wstring& wanUrls);

    // Пересчитать LAN IP. Возвращает true, если изменилось основное подключение
    // (адрес, адаптер или шлюз) — тогда WAN IP считается недостоверным.
    bool RefreshLan();

    // Основное подключение изменилось: сбросить WAN и получить заново.
    void OnConnectionChanged();

    // Запросить обновление WAN IP немедленно.
    void RequestWanRefresh();

    const std::wstring& Lan() const { return m_lan; }
    std::wstring Wan() const; // пустая строка — адрес неизвестен

    struct Shared; // состояние, которым владеет и рабочий поток

private:
    static void WanThreadMain(std::shared_ptr<Shared> state);

    std::shared_ptr<Shared> m_shared;
    std::thread m_thread;
    std::wstring m_lan;
    std::wstring m_lanKey;
};
