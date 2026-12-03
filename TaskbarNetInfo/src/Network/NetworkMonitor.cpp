#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h> // должен идти до netioapi.h: определяет NTSTATUS, нужный netioapi.h
#include <netioapi.h>

#include "NetworkMonitor.h"

void NetworkMonitor::Update() {
    LARGE_INTEGER freq = {};
    LARGE_INTEGER now = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);

    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || !table) {
        m_down = m_up = 0;
        m_prev.clear();
        return;
    }

    const double elapsed = m_prevQpc ? static_cast<double>(now.QuadPart - static_cast<LONGLONG>(m_prevQpc))
                                         / static_cast<double>(freq.QuadPart)
                                     : 0.0;

    std::unordered_map<ULONG64, Counters> cur;
    cur.reserve(table->NumEntries);

    ULONG64 hwIn = 0, hwOut = 0;     // приращения по физическим адаптерам
    ULONG64 swIn = 0, swOut = 0;     // приращения по остальным (запасной вариант)
    bool haveHardware = false;

    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2& row = table->Table[i];

        if (row.OperStatus != IfOperStatusUp) continue;
        if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (row.InterfaceAndOperStatusFlags.FilterInterface) continue;

        const bool hardware = row.InterfaceAndOperStatusFlags.HardwareInterface != 0;
        if (hardware) haveHardware = true;

        cur[row.InterfaceLuid.Value] = {row.InOctets, row.OutOctets};

        auto it = m_prev.find(row.InterfaceLuid.Value);
        if (it == m_prev.end()) continue; // новый интерфейс: пока только базовая точка

        // Счётчик уменьшился — интерфейс был сброшен; такой отсчёт пропускаем.
        const ULONG64 dIn = row.InOctets >= it->second.in ? row.InOctets - it->second.in : 0;
        const ULONG64 dOut = row.OutOctets >= it->second.out ? row.OutOctets - it->second.out : 0;

        if (hardware) {
            hwIn += dIn;
            hwOut += dOut;
        } else if (row.Type != IF_TYPE_TUNNEL) {
            swIn += dIn;
            swOut += dOut;
        }
    }
    FreeMibTable(table);

    if (elapsed > 0.0) {
        m_down = static_cast<double>(haveHardware ? hwIn : swIn) / elapsed;
        m_up = static_cast<double>(haveHardware ? hwOut : swOut) / elapsed;
    } else {
        m_down = m_up = 0;
    }

    m_prev = std::move(cur);
    m_prevQpc = static_cast<ULONGLONG>(now.QuadPart);
}
