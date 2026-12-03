#pragma once

// ---------------------------------------------------------------------------
// Корректный порядок системных заголовков.
//
// windows.h по умолчанию подтягивает устаревший ws1_32.h (Winsock 1): его
// макросы/структуры конфликтуют с winsock2.h, если второй подключается позже
// — отсюда C2011/C4005 ("sockaddr: переопределение", "FD_ACCEPT: изменение
// макроопределения") и каскад C2065/C2447 ниже по файлу. Поэтому winsock2.h
// (+ ws2ipdef.h) ОБЯЗАТЕЛЬНО до windows.h. iphlpapi.h без WINVER/_WIN32_WINNT
// >= 0x0600 не объявляет IP Helper v2 (GetIfTable2 и др.) — определяем их здесь,
// чтобы заголовок был самодостаточным при любом порядке включения.
// ---------------------------------------------------------------------------
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif

#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <string>
#include <vector>
#include <cstdint>

// ============================================================================
// NetworkMonitor — модуль Итерации 2 (ТЗ, п. 4.1)
//
// Измеряет скорость Download / Upload через IP Helper API:
//   - GetIfTable2        — снимок счётчиков всех интерфейсов (64-битные поля
//                          InOctets / OutOctets; проблема переполнения
//                          32-битных счётчиков не возникает);
//   - GetBestInterface2  — определение активного (маршрутизируемого до
//                          Интернета) интерфейса;
//   - GetIpForwardTable2 — проверка наличия действующего маршрута по умолчанию
//                          (защита от ложного «онлайн» на интерфейсах без шлюза).
//
// Виртуальные адаптеры (loopback, tunnel, PPP и т.п.) исключаются по типу
// интерфейса (IF_TYPE_*) и по признаку системного loopback-адаптера.
//
// Ограничение среды эксплуатации (KES, параноидальный режим): модуль НЕ
// использует CreateMutexW / FindWindowW и другие API синхронизации имён/окон —
// только запросы к IP Helper API.
//
// Потоки: вызывается только из потока сообщения (WM_TIMER), блокировок нет.
// ============================================================================

struct InterfaceSample {
    NET_LUID     Luid = {};
    IF_INDEX     Index = 0;
    DWORD        Type = 0;          // IF_TYPE_*
    std::wstring Alias;             // Friendly name / описание
    uint64_t     InOctets = 0;      // принято, байт (монотонный счётчик)
    uint64_t     OutOctets = 0;     // передано, байт (монотонный счётчик)
    bool         IsLoopback = false;
    bool         IsTunnel = false;
};

struct SpeedSnapshot {
    bool         HaveActive = false; // есть активный интерфейс с трафиком
    bool         Online = false;     // через активный интерфейс есть маршрут по умолчанию
    double       DownBps = 0.0;      // суммарная скорость приёма, байт/с
    double       UpBps = 0.0;        // суммарная скорость отправки, байт/с
    std::wstring ActiveName;         // FriendlyName активного интерфейса
    DWORD        ActiveType = 0;     // IF_TYPE_* активного интерфейса
    size_t       MonitoredCount = 0; // сколько интерфейсов учитывается в сумме
};

class NetworkMonitor {
public:
    NetworkMonitor() = default;
    ~NetworkMonitor() = default;

    NetworkMonitor(const NetworkMonitor&) = delete;
    NetworkMonitor& operator=(const NetworkMonitor&) = delete;

    // Сброс базового снимка (первый запуск, смена/переподключение сети).
    void Reset();

    // Основной вызов — один раз на тик таймера. elapsedMs — реально прошедшее
    // время между измерениями (компенсирует дрейф WM_TIMER).
    SpeedSnapshot Update(ULONGLONG elapsedMs);

    // Человекочитаемая строка вида "DL: 1.2 MB/s | UL: 34 KB/s" для диагностики.
    static std::wstring FormatSpeeds(double downBps, double upBps);

private:
    static bool EnumerateInterfaces(std::vector<InterfaceSample>& out);
    static bool HasDefaultRoute(const NET_LUID& luid);
    static bool IsMonitored(const InterfaceSample& s);
    static const InterfaceSample* FindByLuid(const std::vector<InterfaceSample>& v, const NET_LUID& luid);
    static int ActivityScore(const InterfaceSample& cur, const InterfaceSample& prev);

    std::vector<InterfaceSample> m_prev; // предыдущий снимок
    bool m_havePrev = false;
    bool m_lastOnline = false;           // детект смены состояния связи
};
