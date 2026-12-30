#include "LocalPort.h"

#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

bool localPortTaken(unsigned short port)
{
    if (port == 0)
    {
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#ifdef _WIN32
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
    {
        return false;
    }
    bool taken = false;
    const SOCKET probe = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (probe != INVALID_SOCKET)
    {
        // With no option set: on Windows a socket that lets its address be used again would
        // be given a port another program listens on.
        if (::bind(probe, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
        {
            const int why = WSAGetLastError();
            taken = why == WSAEADDRINUSE || why == WSAEACCES;
        }
        ::closesocket(probe);
    }
    WSACleanup();
    return taken;
#else
    bool taken = false;
    const int probe = ::socket(AF_INET, SOCK_STREAM, 0);
    if (probe >= 0)
    {
        // Here the option only lets a port be taken that a closed connection still holds for
        // a while: a port a program listens on is refused all the same.
        int yes = 1;
        ::setsockopt(probe, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        if (::bind(probe, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
        {
            taken = errno == EADDRINUSE;
        }
        ::close(probe);
    }
    return taken;
#endif
}

unsigned long long listenOnLocalPort(unsigned short port, std::string& error, bool* taken)
{
    error.clear();
    if (taken)
    {
        *taken = false;
    }
#ifdef _WIN32
    using Handle = SOCKET;
    const Handle none = INVALID_SOCKET;
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
    {
        error = "WSAStartup failed";
        return kNoLocalListener;
    }
    const auto letGo = [](Handle socket) {
        if (socket != INVALID_SOCKET)
        {
            ::closesocket(socket);
        }
        WSACleanup();
    };
    const auto inUse = []() {
        const int why = WSAGetLastError();
        return why == WSAEADDRINUSE || why == WSAEACCES;
    };
#else
    using Handle = int;
    const Handle none = -1;
    const auto letGo = [](Handle socket) {
        if (socket >= 0)
        {
            ::close(socket);
        }
    };
    const auto inUse = []() { return errno == EADDRINUSE; };
#endif
    const Handle listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == none)
    {
        error = "socket() failed";
        letGo(none);
        return kNoLocalListener;
    }
    int yes = 1;
#ifdef _WIN32
    // The port for this program alone. On Windows a socket that lets its address be used
    // again (SO_REUSEADDR) is given a port another program listens on when that one let it
    // too: both would listen, and what is sent to the port would reach either.
    ::setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&yes), sizeof(yes));
#else
    // Here the option only lets a port be taken that a closed connection still holds for a
    // while: a port a program listens on is refused all the same.
    ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#if defined(__APPLE__)
    // The sockets of the clients take this from the listening one: a client that left must
    // not end the program with SIGPIPE.
    ::setsockopt(listener, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
    {
        if (inUse())
        {
            error = "port " + std::to_string(port) + " is in use by another program";
            if (taken)
            {
                *taken = true;
            }
        }
        else
        {
            error = "bind(127.0.0.1:" + std::to_string(port) + ") failed";
        }
        letGo(listener);
        return kNoLocalListener;
    }
    if (::listen(listener, 4) != 0)
    {
        error = "listen() failed";
        letGo(listener);
        return kNoLocalListener;
    }
    return static_cast<unsigned long long>(listener);
}

void closeLocalListener(unsigned long long listener)
{
    if (listener == kNoLocalListener)
    {
        return;
    }
#ifdef _WIN32
    ::closesocket(static_cast<SOCKET>(listener));
    WSACleanup();
#else
    ::close(static_cast<int>(listener));
#endif
}
