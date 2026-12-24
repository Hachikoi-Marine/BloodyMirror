// Finding the main PC. Everything else about the network is in Blood.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

static void ready(void) { WSADATA d; WSAStartup(0x0202, &d); }

// Connects to a name or address within `ms`. Returns a socket that never waits, or -1.
unsigned long long bloodymirror_dial(const wchar_t *host, unsigned port, int ms) {
    ready();
    wchar_t service[8];
    wsprintfW(service, L"%u", port & 0xffff);
    ADDRINFOW want = { 0 }, *list = NULL;
    want.ai_family = AF_INET; want.ai_socktype = SOCK_STREAM;
    if (GetAddrInfoW(host, service, &want, &list) || !list) return INVALID_SOCKET;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    u_long on = 1; int one = 1, bad = 0, len = sizeof bad;
    if (s != INVALID_SOCKET) {
        ioctlsocket(s, FIONBIO, &on);
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char *)&one, sizeof one);
        connect(s, list->ai_addr, (int)list->ai_addrlen);
        WSAPOLLFD p = { s, POLLWRNORM, 0 };
        if (WSAPoll(&p, 1, ms) != 1 || !(p.revents & POLLWRNORM) || getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&bad, &len) || bad) {
            closesocket(s);
            s = INVALID_SOCKET;
        }
    }
    FreeAddrInfoW(list);
    return s;
}

// Asks the local network who has this name. `tag` is 16 bytes made from it. Returns the address
// that answered, in network order, or 0. A false answer only leads to a refused login.
unsigned bloodymirror_find(const char *tag, size_t len, unsigned port, int ms) {
    ready();
    char ask[20] = "BMQ1", got[64];
    if (len != 16) return 0;
    CopyMemory(ask + 4, tag, 16);
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    BOOL yes = TRUE; unsigned found = 0;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, (char *)&yes, sizeof yes);
    struct sockaddr_in to = { 0 }, from;
    to.sin_family = AF_INET; to.sin_port = htons((u_short)port); to.sin_addr.s_addr = INADDR_BROADCAST;
    ULONGLONG end = GetTickCount64() + ms;
    for (int turn = 0; !found && GetTickCount64() < end; turn++) {
        if (turn % 4 == 0) sendto(s, ask, 20, 0, (struct sockaddr *)&to, sizeof to);
        WSAPOLLFD p = { s, POLLRDNORM, 0 };
        if (WSAPoll(&p, 1, 100) != 1) continue;
        int flen = sizeof from, n = recvfrom(s, got, sizeof got, 0, (struct sockaddr *)&from, &flen);
        if (n == 20 && !memcmp(got, "BMA1", 4) && !memcmp(got + 4, tag, 16)) found = from.sin_addr.s_addr;
    }
    closesocket(s);
    return found;
}

// This PC's address on the local network. "Connecting" a UDP socket sends nothing.
unsigned bloodymirror_lan(void) {
    ready();
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    struct sockaddr_in a = { 0 }; int len = sizeof a;
    a.sin_family = AF_INET; a.sin_port = htons(53); a.sin_addr.s_addr = htonl(0xC0000201);
    unsigned ip = connect(s, (struct sockaddr *)&a, sizeof a) == 0 && getsockname(s, (struct sockaddr *)&a, &len) == 0 ? a.sin_addr.s_addr : 0;
    closesocket(s);
    return ip;
}
