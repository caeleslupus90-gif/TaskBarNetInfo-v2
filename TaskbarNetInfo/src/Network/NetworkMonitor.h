#pragma once

#include <windows.h>

#include <unordered_map>

// Скорость загрузки/отдачи по сетевым интерфейсам.
//
// Алгоритм суммирования (исключает двойной учёт):
//  - берутся только интерфейсы в состоянии Up, кроме loopback и фильтр-интерфейсов;
//  - суммируются ФИЗИЧЕСКИЕ адаптеры (HardwareInterface). VPN/TUN, Hyper-V, Docker,
//    мосты и прочие виртуальные адаптеры не учитываются: их трафик уже виден на
//    физическом адаптере, иначе он считался бы дважды;
//  - если ни одного физического адаптера в состоянии Up нет — запасной вариант:
//    все остальные Up-интерфейсы, кроме туннельных.
// Скорость считается по разности 64-битных счётчиков для каждого интерфейса отдельно,
// поэтому подключение/отключение адаптеров и сброс счётчиков не дают скачков.
class NetworkMonitor {
public:
    // Снять очередной отсчёт. Вызывать периодически (из таймера).
    void Update();

    double DownloadBytesPerSec() const { return m_down; }
    double UploadBytesPerSec() const { return m_up; }

private:
    struct Counters {
        ULONG64 in = 0;
        ULONG64 out = 0;
    };

    std::unordered_map<ULONG64, Counters> m_prev; // ключ — NET_LUID.Value
    ULONGLONG m_prevQpc = 0;
    double m_down = 0;
    double m_up = 0;
};
