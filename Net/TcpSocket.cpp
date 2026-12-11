#include "TcpSocket.h"

void SocketUtil::SetNonBlock(SOCKET sockfd)
{
    unsigned long on = 1;
    ioctlsocket(sockfd, FIONBIO, &on);
}

void SocketUtil::SetBlock(SOCKET sockfd)
{
    unsigned long on = 0;
    ioctlsocket(sockfd, FIONBIO, &on);
}

void SocketUtil::SetReuseAddr(SOCKET sockfd)
{
    int on = 1;
    setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, (char const*)&on, sizeof(on));
}

void SocketUtil::SetReusePort(SOCKET sockfd)
{
}

void SocketUtil::SetKeepAlive(SOCKET sockfd)
{
    int on = 1;
    setsockopt(sockfd, SOL_SOCKET, SO_KEEPALIVE, (char*)&on, sizeof(on));
}

void SocketUtil::SetSendBufSize(SOCKET sockfd, int size)
{
    setsockopt(sockfd, SOL_SOCKET, SO_SNDBUF, (char*)&size, sizeof(size));
}

void SocketUtil::SetRecvBufSize(SOCKET sockfd, int size)
{
    setsockopt(sockfd, SOL_SOCKET, SO_RCVBUF, (char*)&size, sizeof(size));
}

TcpSocket::TcpSocket()
{
}

TcpSocket::~TcpSocket()
{
}

SOCKET TcpSocket::Create()
{
    this->sockfd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    return this->sockfd_;
}

bool TcpSocket::Bind(std::string ip, short port)
{
    if (this->sockfd_ == INVALID_SOCKET)
    {
        return false;
    }
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    if (InetPtonA(AF_INET, ip.c_str(), &addr.sin_addr) != 1)
    {
        return false;
    }
    addr.sin_port = htons(port);

    if (::bind(this->sockfd_, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR)
    {
        return false;
    }
    return true;
    ;
}

bool TcpSocket::Listen(int backlog)
{
    if (this->sockfd_ == INVALID_SOCKET)
    {
        return false;
    }
    if (::listen(this->sockfd_, backlog) == SOCKET_ERROR)
    {
        return false;
    }
    return true;
}

bool TcpSocket::Connect(std::string ip, uint16_t port, int timeout)
{
    if (this->sockfd_ == INVALID_SOCKET)
    {
        return false;
    }

    struct sockaddr_in addr = {0};
    int const len{static_cast<int>(sizeof(addr))};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (InetPtonA(AF_INET, ip.c_str(), &addr.sin_addr) != 1)
    {
        return false;
    }

    //开始连接
    if (::connect(this->sockfd_, (struct sockaddr*)&addr, len) == SOCKET_ERROR)
    {
        return false;
    }

    return true;
}

SOCKET TcpSocket::Accept()
{
    struct sockaddr_in addr = {0};
    int addrlen{static_cast<int>(sizeof(addr))};
    return ::accept(this->sockfd_, (struct sockaddr*)&addr, &addrlen);
}

void TcpSocket::Close()
{
    if (this->sockfd_ != INVALID_SOCKET)
    {
        ::closesocket(this->sockfd_);
        this->sockfd_ = INVALID_SOCKET;
    }
}

void TcpSocket::ShutdownWrite()
{
    if (this->sockfd_ != INVALID_SOCKET)
    {
        ::shutdown(this->sockfd_, SD_SEND);
    }
}
