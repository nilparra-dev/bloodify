/// Announces a Spotify Connect device on the local network under this computer's own name, which
/// Windows answers with the right address on each network. Soloist lists at most eight addresses,
/// so on a PC with many adapters phones never learn the one they can reach.
#include "wh_common.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windns.h>

/// Addresses Soloist lists before it leaves the rest out.
#define WH_SOLOIST_MAX_ADDRESSES 8u

typedef struct WhAnnounce {
    DNS_SERVICE_REGISTER_REQUEST request;
    bool registered;
    bool stop;
} WhAnnounce;

static SRWLOCK g_announce_lock = SRWLOCK_INIT;
static WhAnnounce *g_announce = NULL;

static void wh_announce_free(WhAnnounce *a) {
    DnsServiceFreeInstance(a->request.pServiceInstance);
    free(a);
}

static VOID WINAPI wh_announce_removed(DWORD status, PVOID context, PDNS_SERVICE_INSTANCE instance) {
    (void)status;
    if (instance != NULL) DnsServiceFreeInstance(instance);
    wh_announce_free((WhAnnounce *)context);
}

static void wh_announce_remove(WhAnnounce *a) {
    a->request.pRegisterCompletionCallback = wh_announce_removed;
    if (DnsServiceDeRegister(&a->request, NULL) != DNS_REQUEST_PENDING) wh_announce_free(a);
}

/// Windows keeps using the request until this runs, so a stop that comes earlier waits for it.
static VOID WINAPI wh_announce_registered(DWORD status, PVOID context, PDNS_SERVICE_INSTANCE instance) {
    WhAnnounce *a = (WhAnnounce *)context;
    if (instance != NULL) DnsServiceFreeInstance(instance);
    AcquireSRWLockExclusive(&g_announce_lock);
    bool stop = a->stop;
    a->registered = status == ERROR_SUCCESS;
    bool failed = !a->registered;
    if (failed && g_announce == a) g_announce = NULL;
    ReleaseSRWLockExclusive(&g_announce_lock);
    if (failed) {
        wh_announce_free(a);
    } else if (stop) {
        wh_announce_remove(a);
    }
}

/// True when this PC has more IPv4 addresses than Soloist lists, not counting loopback.
static bool wh_too_many_addresses(void) {
    PMIB_UNICASTIPADDRESS_TABLE table = NULL;
    if (GetUnicastIpAddressTable(AF_INET, &table) != NO_ERROR) return true;
    uint32_t count = 0u;
    for (ULONG i = 0u; i < table->NumEntries; i++) {
        if (table->Table[i].Address.Ipv4.sin_addr.S_un.S_un_b.s_b1 != 127u) count++;
    }
    FreeMibTable(table);
    return count > WH_SOLOIST_MAX_ADDRESSES;
}

/// The TCP port `pid` listens on for other devices, or 0. Its loopback port is the WebSocket.
static uint16_t wh_network_port(DWORD pid) {
    DWORD size = 0u;
    PMIB_TCPTABLE_OWNER_PID table = NULL;
    DWORD rc = GetExtendedTcpTable(NULL, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0u);
    for (int attempt = 0; attempt < 4 && rc == ERROR_INSUFFICIENT_BUFFER; attempt++) {
        free(table);
        table = (PMIB_TCPTABLE_OWNER_PID)malloc(size);
        if (table == NULL) return 0u;
        rc = GetExtendedTcpTable(table, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0u);
    }
    uint16_t port = 0u;
    if (rc == NO_ERROR && table != NULL) {
        for (DWORD i = 0u; i < table->dwNumEntries; i++) {
            if (table->table[i].dwOwningPid != pid || table->table[i].dwLocalAddr != INADDR_ANY) continue;
            port = ntohs((u_short)table->table[i].dwLocalPort);
            break;
        }
    }
    free(table);
    return port;
}

/// Announces the Connect device that process `pid` serves. Returns 0 when it is announced or
/// Soloist's own announcement is enough, 1 when `pid` does not listen yet, and 2 on failure.
uint32_t wh_announce_start(uint32_t pid) {
    if (!wh_too_many_addresses()) return 0u;
    uint16_t port = wh_network_port((DWORD)pid);
    if (port == 0u) return 1u;

    wchar_t host[256u + 8u];
    DWORD host_len = 256u;
    if (!GetComputerNameExW(ComputerNameDnsHostname, host, &host_len)) return 2u;
    if (wcscat_s(host, ARRAYSIZE(host), L".local") != 0) return 2u;

    WhAnnounce *a = (WhAnnounce *)calloc(1u, sizeof(*a));
    if (a == NULL) return 2u;
    PCWSTR keys[] = {L"CPath", L"VERSION", L"Stack"};
    PCWSTR values[] = {L"/zc", L"1.0", L"SP"};
    a->request.Version = DNS_QUERY_REQUEST_VERSION1;
    a->request.pServiceInstance = DnsServiceConstructInstance(
        L"Bloodify._spotify-connect._tcp.local", host, NULL, NULL, port, 0u, 0u,
        (DWORD)ARRAYSIZE(keys), keys, values);
    a->request.pRegisterCompletionCallback = wh_announce_registered;
    a->request.pQueryContext = a;
    if (a->request.pServiceInstance == NULL) {
        free(a);
        return 2u;
    }

    AcquireSRWLockExclusive(&g_announce_lock);
    bool active = g_announce != NULL;
    if (!active) g_announce = a;
    ReleaseSRWLockExclusive(&g_announce_lock);
    if (active) {
        wh_announce_free(a);
        return 0u;
    }
    if (DnsServiceRegister(&a->request, NULL) != DNS_REQUEST_PENDING) {
        AcquireSRWLockExclusive(&g_announce_lock);
        g_announce = NULL;
        ReleaseSRWLockExclusive(&g_announce_lock);
        wh_announce_free(a);
        return 2u;
    }
    return 0u;
}

/// Withdraws the announcement. Does nothing when there is none.
void wh_announce_stop(void) {
    AcquireSRWLockExclusive(&g_announce_lock);
    WhAnnounce *a = g_announce;
    g_announce = NULL;
    bool registered = false;
    if (a != NULL) {
        registered = a->registered;
        a->stop = true;
    }
    ReleaseSRWLockExclusive(&g_announce_lock);
    if (registered) wh_announce_remove(a);
}
