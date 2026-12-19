#pragma once
// Winsock as src/xdk/xnet.cpp uses it, on BSD sockets. The game's own numbers are Winsock's: the error codes it is
// given back (GuestError, through WSAGetLastError) and the socket options it asks for (HostOption). Where the two
// systems behave differently, xnet.cpp has a branch of its own.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <thread>

using SOCKET = int;
using DWORD = uint32_t;
using u_long = unsigned long;
constexpr SOCKET INVALID_SOCKET = -1;

// Winsock's error codes, which the game expects
constexpr int WSAEINTR = 10004, WSAEBADF = 10009, WSAEACCES = 10013, WSAEFAULT = 10014, WSAEINVAL = 10022,
              WSAEMFILE = 10024, WSAEWOULDBLOCK = 10035, WSAEINPROGRESS = 10036, WSAEALREADY = 10037,
              WSAENOTSOCK = 10038, WSAEDESTADDRREQ = 10039, WSAEMSGSIZE = 10040, WSAEPROTOTYPE = 10041,
              WSAENOPROTOOPT = 10042, WSAEPROTONOSUPPORT = 10043, WSAESOCKTNOSUPPORT = 10044, WSAEOPNOTSUPP = 10045,
              WSAEPFNOSUPPORT = 10046, WSAEAFNOSUPPORT = 10047, WSAEADDRINUSE = 10048, WSAEADDRNOTAVAIL = 10049,
              WSAENETDOWN = 10050, WSAENETUNREACH = 10051, WSAENETRESET = 10052, WSAECONNABORTED = 10053,
              WSAECONNRESET = 10054, WSAENOBUFS = 10055, WSAEISCONN = 10056, WSAENOTCONN = 10057,
              WSAESHUTDOWN = 10058, WSAETIMEDOUT = 10060, WSAECONNREFUSED = 10061, WSAEHOSTDOWN = 10064,
              WSAEHOSTUNREACH = 10065, WSAHOST_NOT_FOUND = 11001;
constexpr int WSA_OPERATION_ABORTED = 995, WSA_IO_INCOMPLETE = 996, WSA_IO_PENDING = 997;

// an errno as Winsock would report it
inline int GuestError(int e) {
    switch (e) {
        case 0: return 0;
        case EINTR: return WSAEINTR;
        case EBADF: return WSAEBADF;
        case EACCES: return WSAEACCES;
        case EFAULT: return WSAEFAULT;
        case EINVAL: return WSAEINVAL;
        case EMFILE: case ENFILE: return WSAEMFILE;
        // a nonblocking connect under way is WSAEWOULDBLOCK in Winsock, not WSAEINPROGRESS
        case EWOULDBLOCK: case EINPROGRESS: return WSAEWOULDBLOCK;
        case EALREADY: return WSAEALREADY;
        case ENOTSOCK: return WSAENOTSOCK;
        case EDESTADDRREQ: return WSAEDESTADDRREQ;
        case EMSGSIZE: return WSAEMSGSIZE;
        case EPROTOTYPE: return WSAEPROTOTYPE;
        case ENOPROTOOPT: return WSAENOPROTOOPT;
        case EPROTONOSUPPORT: return WSAEPROTONOSUPPORT;
        case ESOCKTNOSUPPORT: return WSAESOCKTNOSUPPORT;
        case EOPNOTSUPP: return WSAEOPNOTSUPP;
        case EPFNOSUPPORT: return WSAEPFNOSUPPORT;
        case EAFNOSUPPORT: return WSAEAFNOSUPPORT;
        case EADDRINUSE: return WSAEADDRINUSE;
        case EADDRNOTAVAIL: return WSAEADDRNOTAVAIL;
        case ENETDOWN: return WSAENETDOWN;
        case ENETUNREACH: return WSAENETUNREACH;
        case ENETRESET: return WSAENETRESET;
        case ECONNABORTED: return WSAECONNABORTED;
        // a send on a connection the peer closed
        case ECONNRESET: case EPIPE: return WSAECONNRESET;
        case ENOBUFS: case ENOMEM: return WSAENOBUFS;
        case EISCONN: return WSAEISCONN;
        case ENOTCONN: return WSAENOTCONN;
        case ESHUTDOWN: return WSAESHUTDOWN;
        case ETIMEDOUT: return WSAETIMEDOUT;
        case ECONNREFUSED: return WSAECONNREFUSED;
        case EHOSTDOWN: return WSAEHOSTDOWN;
        case EHOSTUNREACH: return WSAEHOSTUNREACH;
        default: return WSAEINVAL;
    }
}
inline int WSAGetLastError() { return GuestError(errno); }

struct WSADATA {};
inline uint16_t MAKEWORD(uint8_t lo, uint8_t hi) { return uint16_t(lo | hi << 8); }
inline int WSAStartup(uint16_t, WSADATA*) { return 0; }
inline int closesocket(SOCKET s) { return ::close(s); }

inline uint64_t GetTickCount64() {
    auto since = std::chrono::steady_clock::now().time_since_epoch();
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(since).count());
}
inline void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// Winsock's FIONBIO, the one ioctl the game sends that xnet.cpp acts on itself
constexpr uint32_t kGuestFionbio = 0x8004667E;
constexpr uint32_t kGuestFionread = 0x4004667F;

// A Winsock socket option (level, name) as Linux numbers it; false for one Linux has no counterpart to. Winsock's
// SO_LINGER is two u_shorts, Linux's two ints: the caller converts it.
inline bool HostOption(uint32_t level, uint32_t name, int& host_level, int& host_name) {
    struct Option {
        uint32_t level, name;
        int host_level, host_name;
    };
    static const Option kOptions[] = {
        {0xFFFF, 0x0004, SOL_SOCKET, SO_REUSEADDR}, {0xFFFF, 0x0008, SOL_SOCKET, SO_KEEPALIVE},
        {0xFFFF, 0x0020, SOL_SOCKET, SO_BROADCAST}, {0xFFFF, 0x0080, SOL_SOCKET, SO_LINGER},
        {0xFFFF, 0x1001, SOL_SOCKET, SO_SNDBUF},    {0xFFFF, 0x1002, SOL_SOCKET, SO_RCVBUF},
        {0xFFFF, 0x1007, SOL_SOCKET, SO_ERROR},     {0xFFFF, 0x1008, SOL_SOCKET, SO_TYPE},
        {IPPROTO_TCP, 0x0001, IPPROTO_TCP, TCP_NODELAY},
    };
    for (const Option& o : kOptions)
        if (o.level == level && o.name == name) {
            host_level = o.host_level;
            host_name = o.host_name;
            return true;
        }
    return false;
}

// Winsock takes its address and option lengths as int, Linux as socklen_t
inline int getsockname(SOCKET s, sockaddr* a, int* len) {
    socklen_t l = socklen_t(*len);
    int r = ::getsockname(s, a, &l);
    *len = int(l);
    return r;
}
inline int getsockopt(SOCKET s, int level, int name, char* v, int* len) {
    socklen_t l = socklen_t(*len);
    int r = ::getsockopt(s, level, name, v, &l);
    *len = int(l);
    return r;
}
inline int recvfrom(SOCKET s, char* buf, int len, int flags, sockaddr* from, int* fromlen) {
    socklen_t l = socklen_t(*fromlen);
    int r = int(::recvfrom(s, buf, size_t(len), flags, from, &l));
    *fromlen = int(l);
    return r;
}
inline SOCKET accept(SOCKET s, sockaddr* from, int* len) {
    socklen_t l = socklen_t(*len);
    SOCKET r = ::accept(s, from, &l);
    *len = int(l);
    return r;
}
