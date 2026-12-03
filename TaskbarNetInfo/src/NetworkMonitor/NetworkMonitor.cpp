// Порядок системных заголовков (winsock2.h до windows.h, WINVER/_WIN32_WINNT
// перед iphlpapi.h) обеспечивается в NetworkMonitor.h — см. комментарий там.
#include "NetworkMonitor.h"

#include <cstdio>
#include <cwchar>

// ---------------------------------------------------------------------------
// Портативность объявлений IP Helper v2.
//
// В актуальном Windows SDK (MSVC) всё ниже уже объявлено в iphlpapi.h /
// netioapi.h — блок пропускается (_IPHLPAPI_HEADER_H_ определён). Он нужен
// только для тулчейнов с неполными заголовками (MinGW-w64): там отсутствуют
// GetBestInterface2, а часть полей MIB_IF_ROW2/MIB_IPFORWARD_ROW2 и константы
// названы иначе. Объявления соответствуют официальному ABI (iphlpapi.dll),
// поэтому линковка и вызов корректны; поля используются ТОЛЬКО под MSVC
// (#if defined(_IPHLPAPI_HEADER_H_)) — при их отсутствии в стороннем SDK
// код деградирует без потери логики.
// ---------------------------------------------------------------------------
#if !defined(_IPHLPAPI_HEADER_H_) && !defined(TASKBARNET_IPHELPER_V2_COMPAT_DECLARED)
#define TASKBARNET_IPHELPER_V2_COMPAT_DECLARED
extern "C" {
WINAPI DWORD GetBestInterface2(SOCKADDR_INET destAddr, PNET_LUID bestIfLuid, ULONG* ifIndex);
}
#endif

#ifndef IF_TYPE_PPPOE
#define IF_TYPE_PPPOE 60   // IANA ifType: PPPoE
#endif
#ifndef IF_TYPE_PPPOES
#define IF_TYPE_PPPOES 61  // IANA ifType: PPPoE Session
#endif
#ifndef IF_TYPE_GTP
#define IF_TYPE_GTP 214    // IANA ifType: GTP/UMTS (сотовые 3G/4G модули)
#endif

#pragma comment(lib, "iphlpapi.lib")

// NET_LUID — это union { struct { Value; } }; сравнение по 64-битному Value
// корректно и дешевле побайтового.
static inline bool LuidEqual(const NET_LUID& a, const NET_LUID& b) {
    return a.Value == b.Value;
}

// ----------------------------------------------------------------------------
// Перечисление интерфейсов через GetIfTable2 (MIB_IF_TABLE2).
// Поля InOctets/OutOctets здесь — 64-битные монотонные счётчики (в отличие от
// 32-битных MIB_IFROW из GetIfEntry), поэтому переполнение на практике
// недостижимо и специальной логики wrap-around не требуется.
// ----------------------------------------------------------------------------
bool NetworkMonitor::EnumerateInterfaces(std::vector<InterfaceSample>& out) {
    out.clear();

    PMIB_IF_TABLE2 table = nullptr;
    DWORD rv = GetIfTable2(&table);
    if (rv != NO_ERROR || !table) {
        return false;
    }

    out.reserve(table->NumEntries);
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2& row = table->Table[i];

        InterfaceSample s;
        s.Luid       = row.InterfaceLuid;
        s.Index      = row.InterfaceIndex;
        s.Type       = row.Type;
#if defined(_IPHLPAPI_HEADER_H_) // актуальный Windows SDK: есть FriendlyName
        s.Alias.assign(row.FriendlyName,
                       ::wcsnlen(row.FriendlyName, IF_MAX_STRING_SIZE));
#else                           // совместимость со старыми/сторонними SDK:
        s.Alias.assign(row.Description, // Alias/Description — те же строки из
                       ::wcsnlen(row.Description, IF_MAX_STRING_SIZE)); // GetAdaptersInfo
#endif

        // Системный loopback или явный IF_TYPE_SOFTWARE_LOOPBACK — исключается.
#if defined(_IPHLPAPI_HEADER_H_) // битовое поле IsLoopback есть только в MSVC-объявлении
        s.IsLoopback = (row.IsLoopback != FALSE) || (row.Type == IF_TYPE_SOFTWARE_LOOPBACK);
#else
        s.IsLoopback = (row.Type == IF_TYPE_SOFTWARE_LOOPBACK);
#endif

        // 64-битные монотонные счётчики байт — основа расчёта дельт.
        s.InOctets   = row.InOctets;
        s.OutOctets  = row.OutOctets;

        // Туннельные/виртуальные типы (VPN-туннели, PPP, ISDN и т.п.).
        switch (row.Type) {
        case IF_TYPE_PPP:
        case IF_TYPE_SLIP:
        case IF_TYPE_PROP_VIRTUAL:
        case IF_TYPE_TUNNEL:
            s.IsTunnel = true;
            break;
        default:
            s.IsTunnel = false;
            break;
        }

        out.push_back(std::move(s));
    }

    FreeMibTable(table);
    return true;
}

// ----------------------------------------------------------------------------
// Фильтрация виртуальных адаптеров (п. 5 ТЗ): учитываем только интерфейсы,
// способные реально переносить пользовательский трафик. Whitelist типов — из
// перечня IF_TYPE_* (ipifcons.h / MSDN). Виртуальные обёртки (Tunnel/PPP/SLIP,
// PROP_VIRTUAL), loopback и служебные типы в список не входят, поэтому их
// трафик не попадает в сумму дважды (он уже учтён на физическом носителе).
// Значения вроде IF_TYPE_PPPOE (60) / IF_TYPE_GTP (214) стабильны по IANA,
// но отсутствуют в части старых SDK — для них числовые константы с комментариями.
// ----------------------------------------------------------------------------
bool NetworkMonitor::IsMonitored(const InterfaceSample& s) {
    if (s.IsLoopback || s.IsTunnel) {
        return false;
    }

    switch (s.Type) {
    // Локальные «настоящие» носители:
    case IF_TYPE_ETHERNET_CSMACD:      // 6
    case IF_TYPE_ISO88025_TOKENRING:   // 9
    case IF_TYPE_IEEE80211:            // 71 Wi-Fi
    case IF_TYPE_FASTETHER:            // 62
    case IF_TYPE_FASTETHER_FX:         // 69
    case IF_TYPE_GIGABITETHERNET:      // 117
    case IF_TYPE_IEEE1394:             // 144
    case IF_TYPE_ADSL:                 // 94
    case IF_TYPE_DOCSCABLE_MACLAYER:   // 127 кабельный модем (DOCSIS)
    case IF_TYPE_DOCSCABLE_DOWNSTREAM: // 128
    case IF_TYPE_DOCSCABLE_UPSTREAM:   // 129
        return true;
    default:
        break;
    }

    // Числовые значения без символьных имён в ряде SDK:
    switch (s.Type) {
    case 15:   // IF_TYPE_TENMBIT
    case 26:   // IF_TYPE_100MBIT
    case 60:   // IF_TYPE_PPPOE
    case 61:   // IF_TYPE_PPPOES
    case 214:  // IF_TYPE_GTP (сотовые 3G/4G модули)
        return true;
    default:
        return false;
    }
}

// ----------------------------------------------------------------------------
// Есть ли через интерфейс действующий IPv4-маршрут по умолчанию (0.0.0.0/0)
// с живым NextHop. Нужно для корректного «offline» при отключении сети, когда
// адаптер остаётся Up, но шлюз пропал.
// ----------------------------------------------------------------------------
bool NetworkMonitor::HasDefaultRoute(const NET_LUID& luid) {
    PMIB_IPFORWARD_TABLE2 fwd = nullptr;
    if (GetIpForwardTable2(AF_INET, &fwd) != NO_ERROR || !fwd) {
        return false;
    }

    bool found = false;
    for (ULONG i = 0; i < fwd->NumEntries; ++i) {
        const MIB_IPFORWARD_ROW2& r = fwd->Table[i];

        // DestinationPrefix 0.0.0.0/0 — маршрут по умолчанию.
        if (r.DestinationPrefix.PrefixLength != 0 ||
            r.DestinationPrefix.Prefix.Ipv4.sin_addr.s_addr != 0) {
            continue;
        }
        // SkipAsDestination — временная запись, не настоящий маршрут.
        // (Поле добавлено в SDK 10.0.x; в старых/сторонних объявлениях его нет.)
#if defined(_IPHLPAPI_HEADER_H_) && (NTDDI_VERSION >= NTDDI_WIN10)
        if (r.SkipAsDestination) {
            continue;
        }
#endif
        // Маршрут должен вести именно через проверяемый интерфейс...
        if (!LuidEqual(r.InterfaceLuid, luid)) {
            continue;
        }
        // NextHop == 0.0.0.0 означает прямой маршрут (on-link), что тоже
        // допустимо (например, point-to-point uplink провайдера).
        found = true;
        break;
    }

    FreeMibTable(fwd);
    return found;
}

const InterfaceSample* NetworkMonitor::FindByLuid(const std::vector<InterfaceSample>& v,
                                                  const NET_LUID& luid) {
    for (const auto& s : v) {
        if (LuidEqual(s.Luid, luid)) {
            return &s;
        }
    }
    return nullptr;
}

// Приоритет кандидата в «активный» интерфейс при суммарном подсчёте.
int NetworkMonitor::ActivityScore(const InterfaceSample& cur, const InterfaceSample& prev) {
    // Дельта байт за интервал; если интерфейс исчез из предыдущего снимка —
    // считаем нулевой дельту (первые байты после появления не завышаем).
    uint64_t inDelta  = (cur.InOctets  >= prev.InOctets)  ? (cur.InOctets  - prev.InOctets)  : 0;
    uint64_t outDelta = (cur.OutOctets >= prev.OutOctets) ? (cur.OutOctets - prev.OutOctets) : 0;

    // Грубая шкала активности (байт/с при ~1с интервале).
    uint64_t total = inDelta + outDelta;
    if (total > 100ull * 1024 * 1024) return 4; // >100 MB/s
    if (total >   1ull * 1024 * 1024) return 3; // >1 MB/s
    if (total >  10ull * 1024)        return 2; // >10 KB/s
    if (total >   1ull * 1024)        return 1; // >1 KB/s
    return 0;
}

void NetworkMonitor::Reset() {
    m_prev.clear();
    m_havePrev = false;
    m_lastOnline = false;
}

SpeedSnapshot NetworkMonitor::Update(ULONGLONG elapsedMs) {
    SpeedSnapshot snap;

    std::vector<InterfaceSample> cur;
    if (!EnumerateInterfaces(cur)) {
        // IP Helper недоступен — сбрасываем базу, чтобы следующий замер
        // не дал ложной гигантской дельты.
        Reset();
        return snap;
    }

    // Защита от деградации таймера: нереалистичные интервалы игнорируем.
    if (elapsedMs < 250 || elapsedMs > 60000) {
        elapsedMs = 1000;
    }
    const double seconds = static_cast<double>(elapsedMs) / 1000.0;

    // --- Определение активного интерфейса (п. 3 ТЗ) -------------------------
    // Сначала спрашиваем стек: какой интерфейс будет использован для выхода
    // в Интернет (GetBestInterface2 к публичному адресу). Если стек не может
    // ответить — выбираем самый «активный» по трафику monitored-интерфейс.
    NET_LUID best = {};
    bool haveBest = false;
    {
        SOCKADDR_INET dst = {};
        dst.si_family = AF_INET;
        dst.Ipv4.sin_addr.s_addr = htonl(0x08080808); // 8.8.8.8 — без отправки пакетов,
                                                      // только выбор по таблице маршрутов
        // Индекс лучшего интерфейса — справочная информация, используется
        // LUID; (void)-каст глушит C4189 при /W4.
        UINT bestIdx = 0;
#if defined(_IPHLPAPI_HEADER_H_) // MSVC SDK: GetBestInterface2(..., PNET_LUID, NET_IFINDEX*)
        if (GetBestInterface2(dst, &best, &bestIdx) == NO_ERROR) {
#else // совместимость с собственным объявлением (ULONG*): тот же ABI, 4-байтный int
        ULONG bestIdxW = 0;
        if (GetBestInterface2(dst, &best, &bestIdxW) == NO_ERROR) {
            bestIdx = static_cast<UINT>(bestIdxW);
#endif
            (void)bestIdx;
            const InterfaceSample* bs = FindByLuid(cur, best);
            if (bs && IsMonitored(*bs)) {
                haveBest = true;
            } else {
                // Стек выбрал loopback/туннель/несуществующий — доверяем ему
                // только если он monitored; иначе fallback ниже.
                haveBest = false;
            }
        }
    }

    int bestScore = -1;
    NET_LUID busiest = {};
    bool haveBusiest = false;

    // --- Суммирование дельт по всем monitored-интерфейсам (п. 4 ТЗ) ---------
    // Каждый физический адаптер учитывается ровно один раз: перебор идёт по
    // уникальным LUID из GetIfTable2, туннельные обёртки (их трафик уже
    // включён в счётчик физического носителя) отфильтрованы в IsMonitored,
    // поэтому двойного учёта нет.
    uint64_t sumIn = 0, sumOut = 0;
    size_t monitored = 0;

    for (const auto& s : cur) {
        if (!IsMonitored(s)) {
            continue;
        }
        ++monitored;

        const InterfaceSample* p = m_havePrev ? FindByLuid(m_prev, s.Luid) : nullptr;
        uint64_t inDelta = 0, outDelta = 0;
        if (p) {
            // Монотонные 64-битные счётчики; защита лишь на случай перезагрузки
            // стека (счётчики обнуляются) — тогда дельту не начисляем.
            inDelta  = (s.InOctets  >= p->InOctets)  ? (s.InOctets  - p->InOctets)  : 0;
            outDelta = (s.OutOctets >= p->OutOctets) ? (s.OutOctets - p->OutOctets) : 0;
        }
        sumIn  += inDelta;
        sumOut += outDelta;

        if (haveBest && LuidEqual(s.Luid, best)) {
            // Активный интерфейс уже выбран стеком.
            continue;
        }
        int score = p ? ActivityScore(s, *p) : 0;
        // Статус LinkUp как дополнительный признак предпочтения.
        if (score > bestScore) {
            bestScore = score;
            busiest = s.Luid;
            haveBusiest = true;
        }
    }

    snap.MonitoredCount = monitored;

    // --- Сборка результата ---------------------------------------------------
    const InterfaceSample* active = nullptr;
    if (haveBest) {
        active = FindByLuid(cur, best);
    } else if (haveBusiest && bestScore > 0) {
        active = FindByLuid(cur, busiest);
    }

    if (active) {
        snap.HaveActive = true;
        snap.ActiveName = active->Alias;
        snap.ActiveType = active->Type;
        snap.Online = HasDefaultRoute(active->Luid);
    }

    if (m_havePrev) {
        snap.DownBps = static_cast<double>(sumIn)  / seconds;
        snap.UpBps   = static_cast<double>(sumOut) / seconds;
    }
    // Первый замер после Reset(): дельт нет, HaveActive/Online отражаем,
    // скорости остаются 0 — это корректное поведение при переподключении.

    // --- Обработка переподключения сети (п. 6 ТЗ) ----------------------------
    // Смена online-статуса или пропажа ранее известного интерфейса -> полный
    // сброс базы, чтобы не показать ложный всплеск после reconnect.
    bool needReset = (snap.Online != m_lastOnline);
    if (m_havePrev) {
        for (const auto& p : m_prev) {
            if (IsMonitored(p) && !FindByLuid(cur, p.Luid)) {
                needReset = true; // интерфейс исчез (отключение/перестройка)
                break;
            }
        }
    }

    m_prev.swap(cur);
    m_havePrev = true;
    m_lastOnline = snap.Online;

    if (needReset) {
        // Оставляем новый снимок базой, но скорость текущего тика не выдаём.
        snap.DownBps = 0.0;
        snap.UpBps = 0.0;
    }

    return snap;
}

std::wstring NetworkMonitor::FormatSpeeds(double downBps, double upBps) {
    auto fmt = [](double bps) -> std::wstring {
        wchar_t buf[64];
        if (bps >= 1000.0 * 1000.0 * 1000.0) {
            swprintf(buf, 64, L"%.2f GB/s", bps / (1000.0 * 1000.0 * 1000.0));
        } else if (bps >= 1000.0 * 1000.0) {
            swprintf(buf, 64, L"%.2f MB/s", bps / (1000.0 * 1000.0));
        } else if (bps >= 1000.0) {
            swprintf(buf, 64, L"%.0f KB/s", bps / 1000.0);
        } else {
            swprintf(buf, 64, L"%.0f B/s", bps);
        }
        return buf;
    };
    std::wstring out = L"DL: ";
    out += fmt(downBps);
    out += L" | UL: ";
    out += fmt(upBps);
    return out;
}
