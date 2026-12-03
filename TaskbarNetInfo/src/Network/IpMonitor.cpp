#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <winhttp.h>

#include "IpMonitor.h"
#include "../Messages.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

// ---------------------------------------------------------------------------
// Общее состояние (живёт, пока жив хотя бы один из владельцев: окно или поток)
// ---------------------------------------------------------------------------
struct IpMonitor::Shared {
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr); // авто-сброс: «обновить сейчас»
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // ручной: «завершиться»
    HWND notifyWnd = nullptr;

    std::atomic<bool> hasNetwork{false};
    std::atomic<bool> done{false};
    std::atomic<int> intervalSec{300};

    std::mutex mtx; // защищает wan и urls
    std::string wan;
    std::wstring urls;

    ~Shared() {
        CloseHandle(wake);
        CloseHandle(stop);
    }
};

namespace {

// RAII для дескрипторов WinHTTP.
class HInet {
public:
    explicit HInet(HINTERNET h = nullptr) : m_h(h) {}
    ~HInet() { if (m_h) WinHttpCloseHandle(m_h); }
    HInet(const HInet&) = delete;
    HInet& operator=(const HInet&) = delete;
    operator HINTERNET() const { return m_h; }
private:
    HINTERNET m_h;
};

std::vector<std::wstring> SplitUrls(const std::wstring& s) {
    std::vector<std::wstring> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t end = s.find(L';', pos);
        if (end == std::wstring::npos) end = s.size();
        std::wstring item = s.substr(pos, end - pos);
        item.erase(0, item.find_first_not_of(L" \t"));
        item.erase(item.find_last_not_of(L" \t") + 1);
        if (!item.empty()) out.push_back(item);
        pos = end + 1;
    }
    return out;
}

// Достоверный ответ сервиса — только текст IPv4/IPv6 адреса.
bool IsValidIp(const std::string& s) {
    if (s.empty() || s.size() > 45) return false;
    IN_ADDR a4;
    IN6_ADDR a6;
    return InetPtonA(AF_INET, s.c_str(), &a4) == 1 || InetPtonA(AF_INET6, s.c_str(), &a6) == 1;
}

// GET по HTTPS, ответ — короткий текст. Не-HTTPS адреса отвергаются.
bool HttpsGetText(HINTERNET session, const std::wstring& url, std::string& out) {
    wchar_t host[256] = {};
    wchar_t path[1024] = {};
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = _countof(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = _countof(path);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;
    if (uc.nScheme != INTERNET_SCHEME_HTTPS) return false;
    if (path[0] == L'\0') wcscpy_s(path, L"/");

    HInet conn(WinHttpConnect(session, host, uc.nPort, 0));
    if (!conn) return false;
    HInet req(WinHttpOpenRequest(conn, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!req) return false;

    if (!WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
        || !WinHttpReceiveResponse(req, nullptr)) {
        return false;
    }

    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)
        || status != 200) {
        return false;
    }

    out.clear();
    for (;;) {
        char buf[128];
        DWORD got = 0;
        if (!WinHttpReadData(req, buf, sizeof(buf), &got)) return false;
        if (got == 0) break;
        out.append(buf, got);
        if (out.size() > 256) return false; // не похоже на ответ с адресом
    }

    // Обрезать пробелы и переводы строк.
    const auto notSpace = [](unsigned char c) { return !isspace(c); };
    out.erase(out.begin(), std::find_if(out.begin(), out.end(), notSpace));
    out.erase(std::find_if(out.rbegin(), out.rend(), notSpace).base(), out.end());
    return IsValidIp(out);
}

bool FetchWan(HINTERNET session, const std::vector<std::wstring>& urls, std::string& ip) {
    for (const auto& u : urls) {
        if (HttpsGetText(session, u, ip)) return true;
    }
    return false;
}

} // namespace

// Обновить WAN под мьютексом и сообщить окну, если значение изменилось.
static void StoreWan(IpMonitor::Shared& s, const std::string& ip) {
    bool changed;
    {
        std::lock_guard<std::mutex> lock(s.mtx);
        changed = (s.wan != ip);
        s.wan = ip;
    }
    if (changed) PostMessageW(s.notifyWnd, WM_APP_WAN, 0, 0);
}

// ---------------------------------------------------------------------------
// Рабочий поток WAN
// ---------------------------------------------------------------------------
void IpMonitor::WanThreadMain(std::shared_ptr<Shared> state) {
    Shared& s = *state;

    HInet session(WinHttpOpen(L"TaskbarNetInfo/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (session) {
        // resolve, connect, send, receive (мс)
        WinHttpSetTimeouts(session, 3000, 4000, 4000, 6000);

        const HANDLE handles[2] = {s.wake, s.stop};
        DWORD waitMs = 0; // первое получение — сразу
        unsigned failures = 0;

        for (;;) {
            if (WaitForMultipleObjects(2, handles, FALSE, waitMs) == WAIT_OBJECT_0 + 1) break;

            const DWORD intervalMs = static_cast<DWORD>(s.intervalSec.load()) * 1000;

            if (!s.hasNetwork) {          // сети нет — ждём сигнала о подключении
                StoreWan(s, std::string());
                failures = 0;
                waitMs = INFINITE;
                continue;
            }

            std::vector<std::wstring> urls;
            {
                std::lock_guard<std::mutex> lock(s.mtx);
                urls = SplitUrls(s.urls);
            }

            std::string ip;
            if (FetchWan(session, urls, ip)) {
                StoreWan(s, ip);
                failures = 0;
                waitMs = intervalMs;
            } else {
                // Одиночный сбой не стираем (может быть случайным), второй подряд — да.
                if (++failures >= 2) StoreWan(s, std::string());
                // Повторы с нарастающей паузой 5, 10, 20, 40, 60 с, но не реже интервала.
                const DWORD backoff = std::min<DWORD>(5000u << std::min(failures - 1, 4u), 60000u);
                waitMs = std::min(backoff, intervalMs);
            }
        }
    }
    s.done = true;
}

// ---------------------------------------------------------------------------
// IpMonitor
// ---------------------------------------------------------------------------
void IpMonitor::Start(HWND notifyWnd, int wanIntervalSec, const std::wstring& wanUrls) {
    if (m_shared) return;
    m_shared = std::make_shared<Shared>();
    m_shared->notifyWnd = notifyWnd;
    m_shared->intervalSec = wanIntervalSec;
    m_shared->urls = wanUrls;
    m_shared->hasNetwork = !m_lan.empty();
    m_thread = std::thread(&IpMonitor::WanThreadMain, m_shared);
}

void IpMonitor::Stop() {
    if (!m_shared) return;
    SetEvent(m_shared->stop);

    // Поток может находиться в сетевом запросе (до нескольких секунд).
    // Не заставляем пользователя ждать при выходе: если не успел — отпускаем поток.
    for (int i = 0; i < 100 && !m_shared->done; ++i) Sleep(10);
    if (m_shared->done) m_thread.join();
    else m_thread.detach();
    m_shared.reset();
}

void IpMonitor::Configure(int wanIntervalSec, const std::wstring& wanUrls) {
    if (!m_shared) return;
    m_shared->intervalSec = wanIntervalSec;
    {
        std::lock_guard<std::mutex> lock(m_shared->mtx);
        m_shared->urls = wanUrls;
    }
    SetEvent(m_shared->wake); // перечитать интервал и получить адрес заново
}

void IpMonitor::RequestWanRefresh() {
    if (m_shared) SetEvent(m_shared->wake);
}

void IpMonitor::OnConnectionChanged() {
    if (!m_shared) return;
    StoreWan(*m_shared, std::string()); // старый внешний адрес больше недостоверен
    SetEvent(m_shared->wake);
}

std::wstring IpMonitor::Wan() const {
    if (!m_shared) return std::wstring();
    std::string ip;
    {
        std::lock_guard<std::mutex> lock(m_shared->mtx);
        ip = m_shared->wan;
    }
    return std::wstring(ip.begin(), ip.end()); // только ASCII
}

namespace {

bool IsHardwareInterface(const NET_LUID& luid) {
    MIB_IF_ROW2 row = {};
    row.InterfaceLuid = luid;
    return GetIfEntry2(&row) == NO_ERROR && row.InterfaceAndOperStatusFlags.HardwareInterface != 0;
}

} // namespace

bool IpMonitor::RefreshLan() {
    const ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST
                        | GAA_FLAG_SKIP_DNS_SERVER;

    ULONG size = 16 * 1024;
    std::vector<BYTE> buf;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && rc == ERROR_BUFFER_OVERFLOW; ++i) {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                  reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &size);
    }

    std::wstring bestIp;
    std::wstring bestKey;

    if (rc == NO_ERROR) {
        ULONGLONG bestScore = ~0ULL;

        for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp) continue;
            if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL) continue;

            // Первый действительный IPv4: без link-local (169.254.x.x) и «устаревших» адресов.
            const SOCKADDR_IN* sin = nullptr;
            for (auto* ua = a->FirstUnicastAddress; ua; ua = ua->Next) {
                if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
                if (ua->DadState != IpDadStatePreferred) continue;
                const auto* cand = reinterpret_cast<const SOCKADDR_IN*>(ua->Address.lpSockaddr);
                const BYTE b0 = cand->sin_addr.S_un.S_un_b.s_b1;
                const BYTE b1 = cand->sin_addr.S_un.S_un_b.s_b2;
                if (b0 == 127 || b0 == 0 || (b0 == 169 && b1 == 254)) continue;
                sin = cand;
                break;
            }
            if (!sin) continue;

            // Приоритет: физический адаптер → есть шлюз → меньшая метрика.
            // Так VPN/TUN-адаптеры (с низкой метрикой) не перекрывают реальную сеть.
            const bool hw = IsHardwareInterface(a->Luid);
            const bool gw = a->FirstGatewayAddress != nullptr;
            const ULONGLONG score = (static_cast<ULONGLONG>(hw ? 0 : 1) << 40)
                                    | (static_cast<ULONGLONG>(gw ? 0 : 1) << 32) | a->Ipv4Metric;
            if (score >= bestScore) continue;
            bestScore = score;

            wchar_t ip[INET_ADDRSTRLEN] = {};
            InetNtopW(AF_INET, &sin->sin_addr, ip, _countof(ip));
            bestIp = ip;

            std::wstring gwText;
            if (gw && a->FirstGatewayAddress->Address.lpSockaddr
                && a->FirstGatewayAddress->Address.lpSockaddr->sa_family == AF_INET) {
                wchar_t g[INET_ADDRSTRLEN] = {};
                InetNtopW(AF_INET,
                          &reinterpret_cast<const SOCKADDR_IN*>(a->FirstGatewayAddress->Address.lpSockaddr)->sin_addr,
                          g, _countof(g));
                gwText = g;
            }
            bestKey = bestIp + L"|" + std::to_wstring(a->Luid.Value) + L"|" + gwText;
        }
    }

    m_lan = bestIp;
    if (m_shared) m_shared->hasNetwork = !m_lan.empty();

    const bool changed = (bestKey != m_lanKey);
    m_lanKey = bestKey;
    return changed;
}
