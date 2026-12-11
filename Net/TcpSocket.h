#ifndef _TCPSOCKET_H_
#define _TCPSOCKET_H_
#include <string>
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

class SocketUtil
{
public:
    static void SetNonBlock(SOCKET sockfd);
    static void SetBlock(SOCKET sockfd);
    static void SetReuseAddr(SOCKET sockfd);
    static void SetReusePort(SOCKET sockfd);
    static void SetKeepAlive(SOCKET sockfd);
    static void SetSendBufSize(SOCKET sockfd, int size);
    static void SetRecvBufSize(SOCKET sockfd, int size);
};

class TcpSocket
{
public:
    TcpSocket();
    virtual ~TcpSocket();
    SOCKET Create();
    bool Bind(std::string ip, short port);
    bool Listen(int backlog);
    bool Connect(std::string ip, uint16_t port, int timeout = 0);
    SOCKET Accept();
    void Close();
    void ShutdownWrite();
    SOCKET GetSocket() const
    {
        return this->sockfd_;
    }

private:
    SOCKET sockfd_{INVALID_SOCKET};
};
#endif
