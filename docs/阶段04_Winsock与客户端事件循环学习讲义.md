# ECloudAssistant 阶段四：Winsock 与客户端事件循环学习讲义

> 对应[项目学习规划的阶段四](项目学习规划.md#stage-4)。源码与实践参考用时：8～12 小时；本讲基础在阶段内学习，计入规划的基础预算，环境准备与排障另计。
>
> 本阶段沿调度、收包、立即发送、可写续发和关闭路径阅读客户端自建网络组件。已有 Linux socket/epoll、TCP 字节流与缓冲知识直接复用，先补 Winsock 差异，再核对项目怎样实现这些职责。

## 1. 学完后应能回答什么

1. Winsock 初始化、socket 类型、错误获取、非阻塞和关闭，与熟悉的 Linux API 有哪些差别？
2. `EventLoop(2)` 创建几条线程，连接怎样选择调度器？
3. `select` 前为什么保留 fd 集合备份，返回的事件怎样进入连接回调？
4. 数据从 `recv` 到业务回调、从 `Send` 到系统 `send` 分别经过什么缓冲？
5. 立即发送与可写事件续发在哪个线程，哪些位置加锁，哪些条件还没有得到保证？
6. 关闭标志、移除 Channel、`closesocket` 和停止线程分别发生在哪里？

本讲的 `Close()` 主要指 `Net/TcpConnection::Close()`。界面、采集、编码和播放器对象的完整退出顺序，在阶段九统一检查。

### 1.1 先认清本讲处理哪部分网络

| 路径 | 主要接口 | 与本讲的关系 |
| --- | --- | --- |
| 负载查询、登录 | `LoginWgt` 中的 `QTcpSocket` | 沿用[阶段三讲义](阶段03_Qt登录链与二进制协议学习讲义.md)，不由这里的 select 调度器接管 |
| 信令收发 | `SigConnection → TcpConnection` | 本讲主要业务入口 |
| RTMP 发布 | `RtmpConnection → TcpConnection` | 共用本讲收发组件，协议和媒体封装留阶段七 |
| FFmpeg 拉流与播放 | `AVDEMuxer` 等 | 内部读取与播放线程留阶段八，不概括为都使用本套调度器 |

当前主构建使用 `SelectTaskScheduler`；`Net/main.cpp`、`Acceptor`、`TcpServer`、`EpollTaskScheduler` 被主目标排除。阅读范围沿用阶段零，不要求另跑这些演示入口。

### 1.2 阅读顺序

| 先后 | 文件 | 要回答的问题 |
| --- | --- | --- |
| 1 | [TcpSocket.h](../Net/TcpSocket.h)、[TcpSocket.cpp](../Net/TcpSocket.cpp) | 句柄、连接、非阻塞和资源释放 |
| 2 | [EventLoop.cpp](../Net/EventLoop.cpp)、[TaskScheduler.cpp](../Net/TaskScheduler.cpp) | 调度对象与线程怎样创建、循环和停止 |
| 3 | [SelectTaskScheduler.cpp](../Net/SelectTaskScheduler.cpp)、[Channel.h](../Net/Channel.h) | 关注事件如何变成回调 |
| 4 | [TcpConnection.cpp](../Net/TcpConnection.cpp)、[BufferReader.cpp](../Net/BufferReader.cpp)、[BufferWriter.cpp](../Net/BufferWriter.cpp) | 一次读写、缓冲消费和发送续传 |
| 5 | 调度器头文件、`Close()`、`Quit()`、[Timer.cpp](../Net/Timer.cpp) | 注销能否抵达实现，线程何时结束，定时器怎样接入 |

ENET [阶段三的就绪通知](../../ENET/docs/阶段03_epoll与事件循环学习讲义.md)与[阶段四的收发缓冲](../../ENET/docs/阶段04_TCP连接收发缓冲区与背压学习讲义.md)直接复用。阅读时同时核对组件承担什么职责，以及现有代码实际完成了哪些动作。

<a id="foundation"></a>

## 2. 先补 Winsock 差异

### 2.1 初始化、类型、错误与关闭

先认出下面的使用顺序，再读第 2.3 节的本地完整例子；无需先跳转到外部示例。微软 [Complete Winsock Client Code](https://learn.microsoft.com/en-us/windows/win32/winsock/complete-client-code) 作为选读出处保留：

```text
WSAStartup → socket → connect → send/recv
  → shutdown（按需关闭方向）→ closesocket → WSACleanup
```

重点对照已有 Linux 经验：

| 内容 | Winsock 中怎样理解 |
| --- | --- |
| 使用网络 API 前 | 成功调用 `WSAStartup`，如请求 Winsock 2.2 |
| socket 句柄 | 用 `SOCKET`；不能假定是小的正整数或普通文件描述符 |
| `socket / accept` 失败 | 与 `INVALID_SOCKET` 比较 |
| `connect / send / recv` 等操作失败 | 返回 `SOCKET_ERROR` 后，立即在当前线程取 `WSAGetLastError()` |
| 暂时不能非阻塞读写 | 看 `WSAEWOULDBLOCK`，不照搬 `errno == EAGAIN` |
| 释放单个 socket | `closesocket()` |
| 停止一个方向的收发 | `shutdown()`，它本身不释放句柄 |
| 结束 Winsock 使用期 | 成功的 `WSAStartup` 要有相应的 `WSACleanup` |

`WSAStartup` 是一个例外：它自己返回错误码，0 表示成功，不能按普通 socket 操作的错误获取方式处理。初始化作用于进程中的 Winsock 使用期，不要求每条调度线程或每个连接分别初始化；由明确的使用期管理保证成功调用与清理配对。参见 [WSAStartup](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsastartup)、[Winsock 错误处理](https://learn.microsoft.com/en-us/windows/win32/winsock/handling-winsock-errors)。

客户端在 [main.cpp](../main.cpp) 中通过 `WinsockSession` 请求 Winsock 2.2。若 `WSAStartup` 返回非零，界面显示该错误码，程序在创建主窗口和网络线程之前退出。初始化成功后，`WinsockSession` 保持到主窗口和 `QApplication` 销毁之后，统一调用一次 `WSACleanup`。这时连接已关闭，信令与 RTMP 推流的调度线程也已结束。具体等待顺序见[阶段九](./阶段09_线程停止与资源释放学习讲义.md#71-remotemanager-的实际析构顺序)。

客户端从 `TcpSocket` 创建句柄，到调度器登记 `Channel`、缓冲区收发和 `TcpConnection` 析构关闭，均用 `SOCKET` 传递句柄。Win64 下它占 64 位，`0` 也可能是有效句柄，因此统一与 `INVALID_SOCKET` 比较。`send()` 和 `recv()` 的返回值仍用 `int`，表示字节数或 `SOCKET_ERROR`。见 [Socket Data Type](https://learn.microsoft.com/en-us/windows/win32/winsock/socket-data-type-2)。

### 2.2 当前连接先阻塞，再尝试设置非阻塞

沿 `RemoteManager::Init()` 看调用顺序：

```text
GUI 入口
  → TcpSocket::Create
  → TcpSocket::Connect（句柄为 INVALID_SOCKET 时立即返回失败）
  → 连接成功后创建 SigConnection
      → TcpConnection 构造
          → 尝试设置非阻塞、发送缓冲和 keepalive
          → 注册 Channel
```

`TcpSocket::Connect(ip, port, timeout)` 内直接调用系统 `connect()`，没有使用 `timeout` 参数。在这条路径上，GUI 线程要等阻塞式 `connect()` 返回后才能继续；传入的 `timeout` 没有提供额外的超时控制。

`SocketUtil::SetNonBlock()` 内部将 `on` 设为 1，再调用 `ioctlsocket(sockfd, FIONBIO, &on)`。控制模式的是 `on` 的值：非零表示启用非阻塞，0 表示恢复阻塞，见 [Winsock FIONBIO](https://learn.microsoft.com/en-us/windows/win32/winsock/winsock-ioctls#fionbio)。

当前非阻塞、发送缓冲和 keepalive 设置均未检查返回值。因此应区分“尝试设置”和“已经确认设置成功”。本阶段先认识实际顺序，不要求改造连接状态机或另建示例服务。

### 2.3 一个完整的 Winsock 最小客户端

下面是独立的 `winsock_demo.cpp`。它使用阻塞 socket，向本机教学 echo 服务发送 4 字节 `ping`，再读取服务返回的数据；**echo 服务若不存在，连接失败就是正常的观察结果**。不需要搭服务才能读懂本例，也不要把这段文本请求发给 ENET 的二进制协议端口。

```cpp
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h> // 在可能包含 Windows.h 的其他头文件之前
#include <ws2tcpip.h>
#include <iostream>

struct WsaSession {
    WSADATA data{};
    int status{WSAStartup(MAKEWORD(2, 2), &data)};
    ~WsaSession() { if (status == 0) WSACleanup(); }
};

struct SocketOwner {
    SOCKET value{INVALID_SOCKET};
    ~SocketOwner() { if (value != INVALID_SOCKET) closesocket(value); }
};

int main()
{
    WsaSession session; // 先创建，最后销毁；覆盖全部 socket 使用期
    if (session.status != 0) {
        std::cerr << "WSAStartup error: " << session.status << '\n';
        return 1;
    }
    SocketOwner socket;
    socket.value = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket.value == INVALID_SOCKET) {
        std::cerr << "socket error: " << WSAGetLastError() << '\n';
        return 1;
    }

    sockaddr_in peer{};
    peer.sin_family = AF_INET;
    peer.sin_port = htons(12345); // 网络地址结构中的端口采用网络字节序
    if (InetPtonA(AF_INET, "127.0.0.1", &peer.sin_addr) != 1)
        return 1;
    if (::connect(socket.value, reinterpret_cast<sockaddr*>(&peer),
                  static_cast<int>(sizeof(peer))) == SOCKET_ERROR) {
        std::cerr << "connect error: " << WSAGetLastError() << '\n';
        return 1;
    }

    DWORD timeoutMs = 1500; // 只限制后面的阻塞接收，不是 connect 超时
    if (setsockopt(socket.value, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<char const*>(&timeoutMs), sizeof(timeoutMs))
        == SOCKET_ERROR) {
        std::cerr << "timeout option error: " << WSAGetLastError() << '\n';
        return 1;
    }

    char const request[] = "ping";
    int sent = 0;
    while (sent < 4) {
        int n = send(socket.value, request + sent, 4 - sent, 0);
        if (n == SOCKET_ERROR) {
            std::cerr << "send error: " << WSAGetLastError() << '\n';
            return 1;
        }
        if (n == 0) return 1; // 本次没有取得进展，不无限重试
        sent += n;
    }
    if (shutdown(socket.value, SD_SEND) == SOCKET_ERROR) {
        std::cerr << "shutdown error: " << WSAGetLastError() << '\n';
        return 1;
    }

    char buffer[64];
    for (;;) {
        int n = recv(socket.value, buffer, sizeof(buffer), 0);
        if (n > 0) {
            std::cout.write(buffer, n); // recv 不会自动补字符串结束符
        } else if (n == 0) {
            break; // 对端有序关闭了发送方向
        } else {
            std::cerr << "recv error: " << WSAGetLastError() << '\n';
            return 1; // 包括等待超时，本教学程序选择结束并清理
        }
    }
} // 先 closesocket，再 WSACleanup；提前 return 也遵循该顺序
```

可在阶段零的 Windows MSVC x64 开发终端中编译：

```powershell
cl /nologo /EHsc /std:c++17 /utf-8 winsock_demo.cpp ws2_32.lib
```

示例由局部 `SocketOwner` 析构时调用 `closesocket()`。项目中的句柄由 `TcpSocket` 创建，连接成功后交给 `TcpConnection`，由后者在析构时关闭。两条路径都用 `INVALID_SOCKET` 判断句柄是否有效。

本例的阻塞 `recv` 可能等待；项目后来调用 `FIONBIO` 开启非阻塞后，则会在暂时没有数据时返回 `SOCKET_ERROR/WSAEWOULDBLOCK`，由后续就绪事件再尝试。不能给它写一个不退让的 while 重试，也不能把它当作对端关闭。

基础自查与答案：

1. `send` 第一次只返回 2，剩余从哪里发？从 `request + 2` 发余下 2 字节，不能重发开头。
2. `recv` 返回 3，能当 C 字符串打印吗？不能保证；只保证前 3 字节有效，应按长度处理。
3. `shutdown(SD_SEND)` 后能否接收？可以，它只关闭本机发送方向，句柄仍要关闭。
4. `WSAStartup` 失败后要用 `WSAGetLastError()` 取失败码吗？不用，它已直接返回错误码，本例也不对失败初始化调用配对清理。

## 3. 调度对象、连接与线程

### 3.1 EventLoop 构造时已经启动线程

`EventLoop` 的构造函数立即调用 `Loop()`。它为每个编号创建一个 `SelectTaskScheduler`，再创建一条 `std::thread` 执行该调度器的 `Start()`：

```text
EventLoop(2)
  ├─ scheduler[0] → 工作线程 → TaskScheduler::Start()
  └─ scheduler[1] → 工作线程 → TaskScheduler::Start()
```

`EventLoop` 是持有和组织这些对象的管理类，不是在两条线程外又增加一条调度线程。

客户端主窗口构造时，`RemoteManager` 的基类 `RtmpPushManager` 已创建 `EventLoop(1)`，派生类自身又创建 `EventLoop(2)`。前者供 RTMP 发布使用，后者供信令连接使用；它们是两组不同的调度对象。

### 3.2 GetTaskScheduler 怎样分配连接

`GetTaskScheduler()` 按调度器数量选择线程。

- 只有一个调度器时，返回编号 0。
- 有两个时，`index_` 初值是 1，串行调用的选择顺序为 **1 → 0 → 1 → 0**。
- 返回某个调度器后，连接保存并使用该调度器；不是每收到一个事件再换线程。

[RemoteManager::Init](../UI/center/RemoteManager.cpp) 与 [AVPlayer::Connect](../Puller/UI/AVPlayer.cpp) 都从双调度器对象中取调度器。实际落在哪条线程，取决于调用先后，不能把某个角色永久等同于编号 0 或 1。

`EventLoop::UpdateChannel() / AddTimer()` 包装接口固定转发编号 0；但 `TcpConnection` 构造时是直接调用它拿到的 `TaskScheduler*` 的 `UpdateChannel()`，没有经过这个固定 0 号的包装。

`GetId()` 是调度器的编号，不是操作系统线程 ID；两组 `EventLoop` 中都可以存在编号 0。检查线程时，结合实例和调试器中的实际线程区分。

### 3.3 Start 每一轮实际做什么

`TaskScheduler::Start()` 的主体是：

```text
检查构造时初始化的停止标志
只要 is_shutdown_ 为 false，就继续循环：
  → TimerQueue::HandleTimerEvent()
  → SelectTaskScheduler::HandleEvent()
```

本循环分发的定时回调、就绪事件，以及由这些事件同步调用的业务回调，都在该调度线程中依次执行。`Send()` 主动触发的立即写仍由调用线程执行，见第 6.1 节。调度回调长时间不返回，会拖住这条线程的其他连接和后续停止检查。

客户端 `TimerQueue` 使用 `steady_clock` 的毫秒计时；`EventLoop::AddTimer()` 接入编号 0 的调度器，回调返回 true 表示重新安排，false 表示移除。它不是 Qt 的 `QTimer`，也不同于登录报文里的系统纪元秒。

当前主业务源码未见注册 `AddTimer()` 的调用。本阶段只定位接入点，定时器算法复用 ENET 阶段五，不另安排心跳或定时任务实验。其队列接口也没有自动投递到调度线程或完整的同步保护。

## 4. select 如何变成 Channel 回调

### 4.1 先分清关注集合、备份与就绪集合

`Channel` 保存一个 socket 的句柄、关注事件和回调，本身不创建线程，也不执行系统 `recv / send`。`EnableReading() / EnableWriting()` 只修改它的事件位；随后调用 `UpdateChannel()`，才会通知调度器更新关注集合。

对于尚未登记且有关注事件的 Channel，`SelectTaskScheduler::UpdateChannel()` 将其加入 `channels_`；对于已登记的 Channel，则更新集合变化标志，若已不关注任何事件就移除。

下一轮 `HandleEvent()` 按变化标志重建集合，或者从备份复制工作集合：

```text
channels_ + Channel 关注事件
  → 需要变化时重建，并保存 fd_set 备份
  → 本轮工作 fd_set
  → select 修改工作集合，只留下相应就绪 socket
  → 用 FD_ISSET 查询结果
```

备份保存的是持续关注的对象，本轮返回集合保存的是当前就绪结果。读、写、异常集合各按自己的标志重建，例如异常集合由 `is_fd_exp_reset_` 控制。

代码中 `FD_ZERO` 用于清空集合，`FD_SET` 用于加入句柄，`FD_ISSET` 用于查询返回集合中是否包含该句柄。

Winsock 的 `fd_set` 是句柄集合，默认 `FD_SETSIZE` 为 64，限制的是单个集合中的 socket 数量，不是 socket 数值必须小于 64。具体编译配置仍需核对，见 [fd_set](https://learn.microsoft.com/en-us/windows/win32/api/winsock/ns-winsock-fd_set)。

### 4.2 select 等待就绪或短暂超时

当前代码传入的是：

```cpp
timeval tv{0, pollIntervalMs * 1000};
const int ret{select(0, &fd_read, &fd_write, &fd_exp, &tv)};
```

Winsock 忽略 `nfds` 参数，因此这里传 0。`pollIntervalMs` 为 5，有事件时 `select` 提前返回，超时后外层循环重新检查通道和定时器。[select](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-select)

| 返回情况 | 本项目接下来做什么 |
| --- | --- |
| 正数 | 收集就绪 Channel 并分发 |
| 0 | 本轮没有就绪结果，返回外层循环 |
| `SOCKET_ERROR` | 短暂休眠后返回 false，外层继续下一轮 |

三个集合都为空时，调度器休眠 5ms 后重新检查。新增通道会在下一轮进入等待集合。

这里能从源码判断轮询方式；实际 CPU 占用仍需运行观察，不能把某个固定占用率当成已验证结果。

### 4.3 在映射锁外执行回调

`HandleEvent()` 在锁内根据就绪集合收集 `ChannelPtr + 事件位`，然后离开调度器锁的保护范围，再调用 `Channel::HandleEvent()`。这样业务回调执行时可以再次更新关注事件。

本项目映射如下：

| select 结果 | 项目事件 |
| --- | --- |
| 读集合命中 | `EVENT_IN` |
| 写集合命中 | `EVENT_OUT` |
| 异常集合命中 | `EVENT_HUP` |

最后一行是**当前代码的映射**。Winsock 的 `exceptfds` 涉及带外数据、非阻塞连接失败等异常条件，并非对端关闭的专用通知。普通 TCP 对端关闭还要经可读事件后的 `recv()` 结果判断，不能将 `exceptfds` 直接解释为“对端正常关闭”。

`Channel::HandleEvent()` 按读 → 写 → 关闭 → 错误的顺序执行回调；一个结果可以命中多个分支，关闭分支执行后直接返回。当前调度器没有生成 `EVENT_PRI / EVENT_ERR`。

## 5. 收包：从 recv 到业务消费

### 5.1 一条实际读事件路径

```text
调度工作线程
  → TaskScheduler::Start
  → SelectTaskScheduler::HandleEvent
  → Channel::HandleEvent(EVENT_IN)
  → TcpConnection::HandleRead
      → 持有连接 mutex，检查关闭标志
      → BufferReader::Read → recv，按返回值决定继续还是关闭
      → 退出这一段锁范围
      → 收到数据时执行 readCb_(shared_from_this(), *read_buffer_)
```

`readCb_` 是普通 C++ 回调，在当前调度线程同步执行，不是投递到 Qt GUI 线程。业务回调前已经释放连接锁，因此回调可以再进入 `Send()`；但这不代表业务内部所有共享字段都已受到保护。

`BufferReader::Read()` 每次最多调用一次 `recv(..., 4096, 0)`，正数时才推进写索引。这里使用 select 的持续就绪检查，不需要把它当成 epoll ET 模式的“必须一次读到暂缓”循环。

### 5.2 API 语义与当前返回值处理

先按 [Winsock recv](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-recv) 区分情况：

| 结果 | API 的含义 | 当前 HandleRead 行为 |
| --- | --- | --- |
| `recv > 0` | 收到这些字节，不保证完整消息 | 更新写索引后进入业务回调 |
| `recv == 0` | TCP 对端有序关闭了发送方向 | 调用 `Close()` 并结束本轮 |
| `SOCKET_ERROR + WSAEWOULDBLOCK` | 非阻塞接收暂时没有数据 | 保留连接，等待下一次读事件 |
| `SOCKET_ERROR + WSAEINTR` | 本次接收被中断 | 保留连接并返回调度循环 |
| `BufferReader::Read` 报 `WSAENOBUFS` | 用户态接收缓冲无法继续扩容 | 按接收失败关闭连接 |
| 其他接收错误 | 依据错误码判断 | 遇到不可恢复的错误时关闭连接 |

缓冲达到增长限制时，`BufferReader::Read()` 直接报告 `WSAENOBUFS`。返回 0 对应的是 `recv()` 读到 EOF，关闭路径会撤掉读关注。就绪通知只表示可以尝试 I/O，具体动作取决于接收结果。

### 5.3 BufferReader 保留了什么

`BufferReader.h` 中的关系是：

```text
可读字节数 = writer_index_ - reader_index_
可读区间   = [reader_index_, writer_index_)
尾部可写量 = buffer_.size() - writer_index_
Peek()     = 可读区起点
```

- `recv` 追加成功后，写索引向后移动。
- `Peek()` 只借用当前数据，不消费。
- `Retrieve(n)` 消费前缀；全部消费时，两个索引归零。
- `RetrieveAll()` 重置索引，不释放 vector，也不擦除其内容。
- `Size()` 返回存储区的当前大小，不是有效可读字节数。

例如当前 `reader=10、writer=14`，保留 4 字节；再读入 6 字节后，`writer=20`，可读量成为 10。新增数据仍从 `writer_index_` 追加；当前实现不会把未读数据搬到开头来回收已读前缀空间。

当前存储区初始为 2048，尾部不足 4096 时再增加 4096，所以第一次读前会先扩到 6144。增长限制检查的是扩容前大小，使用 `> MAX_BUFFER_SIZE`，不是严格的接收总量上限或完整背压机制。扩容也可能使旧 `Peek()` 指针失效。

`BufferReader::ReadAll(std::string&)` 只是取出这个用户态缓冲中的可读数据并重置索引，与阶段三从 Qt socket 取数据的 `readAll()` 所在层次不同。

持久读缓冲会保留半包。`SigConnection::HandleMessage()` 等到包头和该消息的全部字节到齐才消费，`OnRead()` 会连续处理完整消息，遇到本轮可读字节数没有变化时退出循环。具体的包头、长度与状态处理在阶段五继续检查。

## 6. 发包：立即写、可写续发与队列

### 6.1 Send 先入队，再在调用者线程尝试发送

两种 `TcpConnection::Send()` 都在调用线程尝试立即写入，入队时的检查不同。

```text
裸指针重载：检查 is_closed_ → 加锁并尝试 Append → 解锁 → HandleWrite()
共享指针重载：加锁 → 检查 is_closed_ 并确认 Append 成功 → 解锁 → HandleWrite()
```

共享指针重载在连接已关闭或入队失败时返回 false。裸指针重载不检查 `Append()` 的结果。

这里没有任务投递接口。GUI 线程调用，就先在 GUI 线程尝试发送；业务回调在调度线程调用，就先在该调度线程尝试发送。

`HandleWrite()` 在连接锁内调用 `BufferWriter::Send()`，并按队列状态更新可写监听：

- 队列非空且尚未关注写：启用 `EVENT_OUT`，更新调度器。
- 队列已空且仍关注写：关闭 `EVENT_OUT`，更新调度器。

已连接的 TCP socket 通常有发送空间。如果队列已空仍关注可写，就可能反复执行无数据可发的写回调；因此只在有待发数据时保留写关注。

之后 select 命中可写事件，会在所属调度线程再次调用同一个 `HandleWrite()`。因此，一条连接的立即写与后续续发可能来自不同线程。

### 6.2 两种 Append 的数据寿命不同

| Append 入口 | 当前行为 |
| --- | --- |
| `char const* + size` | 分配新内存并复制这些字节，队列保存自己的副本 |
| `shared_ptr<char> + size` | 共享传入内存，不复制内容 |

队列持有同一个 `shared_ptr` 的副本，调用方释放自己的副本不会使这份数据立即销毁。但其他线程仍可能修改同一块内存，共享持有也不等于零拷贝网络发送。

队列中的 `Packet` 包含 `data / size / writeIndex`。这里的 Packet 是一个待发送数据项，不是 TCP 报文段；分次 `send` 不改变应用消息的逻辑内容。

### 6.3 用 14 字节 JOIN 推演部分发送

以 `SigConnection::Join()` 提交的一条 14 字节消息为例，假定它作为一个 Packet 入队。下面是假定系统调用结果的索引推演，不要求实际制造网络拥塞：

| 时刻或结果 | writeIndex | 尚未提交的字节 | 后续动作 |
| --- | ---: | ---: | --- |
| 刚入队 | 0 | 14 | 首次立即尝试 |
| 系统 `send` 返回 3 | 3 | 11 | Packet 保留，关注可写 |
| 下次 `send` 暂时不能完成 | 3 | 11 | 位置不前进，保留待续发 |
| 后续系统 `send` 返回 11 | 14 | 0 | Packet 出队；队列空则关闭可写关注 |

每次都从 `data + writeIndex` 发送 `size - writeIndex` 个字节。成功写出部分后，下次不能从头重发，也不能提前丢弃余下字节。系统 send 语义见 [Winsock send](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-send)。

对应到 `BufferWriter::Send()` 的 `count`：每次尝试前先减 1，只有完整发完当前项才加回 1 并出队。因此部分发送或暂缓都会结束本次循环，交给后续可写事件续发；完整发完一项后，才继续检查下一项。

这里要区分两个返回值：

- 系统 `::send()` 的正数表示本次接受了多少字节，不表示远端已完成处理。
- `BufferWriter::Send()` 不是累计发送量。它在整项发完后可以继续处理下一项；队列全部发空后，下一轮遇到空队列可能直接返回 0。

所以，“包装函数返回 0”不能直接解释为本轮没有发出字节。`HandleWrite()` 还要根据 `IsEmpty()` 决定是否继续关注写事件。

当前 Writer 将 `WSAEWOULDBLOCK / WSAEINPROGRESS / 错误码 0` 都转成返回 0。前者是常见的非阻塞暂缓；后两者不能不加区分地解释成相同的标准语义。这是现有代码分支，不是完整错误分类。

### 6.4 队列上限还没有形成完整背压

`TcpConnection` 实际创建 `BufferWriter(500)`，限制的是 **500 个 Packet**，不是 500 字节，也不是类声明中的默认 10000 项。它没有按待发送总字节数限制内存。

满队列时 `Append()` 返回 false。RTMP 使用共享缓冲的 `Send()` 重载，将入队失败返回给媒体层。发布端在写队列已有 3 条待发消息时，跳过本轮待编码画面或 AAC 包。部分写入的消息和已排队的消息仍按原顺序发送。

## 7. 把实际执行线程与锁范围对应起来

以现有调用方为例：

| 行为 | 当前执行线程 |
| --- | --- |
| GUI 入口创建 `SigConnection` 并设置回调，再调用 `Join → Send → HandleWrite` | GUI 调用线程 |
| `select → HandleRead` 或可写事件续发 | 该连接所属调度工作线程 |
| 信令回调中再次调用 `Send` | 执行该回调的调度工作线程 |
| 后续编码线程提交 RTMP 数据 | 该编码调用线程；内部媒体流程留阶段六、七 |

`TcpConnection` 的连接锁保护入队和部分读写操作，业务读回调在锁外执行。原子标志 `is_closed_` 也有锁外访问。

`SelectTaskScheduler::HandleEvent()` 在锁内读取和复位集合变化标志，`UpdateChannel()` 在同一把锁内更新这些标志。当前仍需分别核对 Channel 状态、定时器数据和业务回调各自的访问线程与同步方式。

本阶段要能查到实际调用线程与加锁范围。完整的对象生命周期、回调寿命和跨线程停止顺序，留阶段九集中检查。

## 8. 关闭：标记、注销、句柄与线程分别看

### 8.1 TcpConnection::Close 实际做了什么

`DisConnect()`、`HandleClose()`、`HandleError()`、读到 TCP EOF，以及部分读写错误分支，都会进入 `Close()`。主体顺序如下。

```text
尚未标记关闭
  → is_closed_ = true
  → 请求调度器移除 Channel
  → 如果设置过 closeCb_，调用它
  → 如果设置过 disconnectCb_，再调用它
```

`Close()` 返回时，写队列可能仍有待发送数据。连接对象的析构函数检查句柄，值不等于 `INVALID_SOCKET` 时调用 `closesocket()`。

上述入口持有连接 `mutex` 时调用 `Close()`，两个关闭回调也在该锁内同步执行。它们的执行线程由触发关闭的入口决定；这与第 5.1 节中先解锁再执行的读回调不同。

`SigConnection` 的关闭回调进入 `OnClose()` 并设置业务退出标志。此时调度器已经移除 Channel，系统 socket 的释放和媒体线程的停止仍有各自的入口。

### 8.2 调度器怎样移除 Channel

必须把以下三个位置一起看：

| 位置 | 实际名称与作用 |
| --- | --- |
| `TcpConnection::Close()` | 经 `TaskScheduler*` 调用 `RemoveChannel(channel_)` |
| [TaskScheduler.h](../Net/TaskScheduler.h) | `virtual RemoveChannel(ChannelPtr&)` 是空实现 |
| [SelectTaskScheduler.h](../Net/SelectTaskScheduler.h)、对应 cpp | 以 `RemoveChannel(ChannelPtr&) override` 覆盖基类函数 |

关闭时会派发到 `SelectTaskScheduler::RemoveChannel()`，从 `channels_` 删除该 socket，并标记读、写、异常集合需要重建。`override` 让编译器检查派生函数确实覆盖了基类声明。

### 8.3 谁保持对象存活，谁释放 socket

```text
业务对象的 shared_ptr ──持有──> TcpConnection / SigConnection
连接对象 ──持有──> Channel
调度器 channels_、本轮 event_list ──持有──> Channel
Channel 中的回调 ──捕获裸 this──> TcpConnection
```

本轮 `event_list` 可能已持有 Channel。即使关闭后已从 `channels_` 移除，仍要核对已取出的回调何时结束，因为其捕获的裸 `this` 不会延长连接对象的寿命。

`TcpSocket` 的析构函数当前为空。`RemoteManager::Init()` 和 `AVPlayer::Connect()` 在 `Connect()` 失败时显式调用局部 `TcpSocket` 的 `Close()`，成功时则将句柄交给连接对象使用。局部封装对象销毁时不会自动关闭该句柄。

`TcpSocket::ShutdownWrite()` 用 `shutdown(SD_SEND)` 停止发送并保留句柄，供后续 `Close()` 调用 `closesocket()` 释放。该方法用来说明 TCP 半关闭。见 [shutdown](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-shutdown)、[closesocket](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-closesocket)。

### 8.4 停止事件循环不是自动关闭所有连接

`EventLoop::Quit()` 先对调度器调用 `Stop()`，再对工作线程 `join()`，最后清理内部容器。`Stop()` 设置原子停止标志，工作线程回到循环条件时才能结束。

当前 `select` 的等待超时参数为 5 ms，套接字就绪时可以提前返回。业务或定时回调仍可能迟迟不返回，影响 `join()`。`Start()` 直接检查停止标志，`Stop()` 先于工作线程进入时，工作线程在首次检查就会退出。具体时序见[阶段一](阶段01_已有基础复用与源码阅读方法学习讲义.md)。

停止循环、销毁调度器、关闭每个连接与销毁业务对象，需要相互匹配的顺序；连接还保存着调度器裸指针，不能假定它会反过来保持整个 EventLoop 存活。完整顺序留阶段九，本阶段先追清这些动作的边界。

## 9. 用一次路径观察或索引推演核对

先读第 2 节的本地完整客户端，认识初始化、错误判断和关闭。有现成 echo 服务时可用本讲例子观察；没有现成服务，完成字段与返回值推演即可。外部官方样例只作选读，不是进入项目源码的前置任务。

已有可用的自建网络连接和调试器时，选择一条路径：

1. 若观察读取，在 `TcpConnection::HandleRead()` 调用 `read_buffer_->Read()` 后设断点；若观察发送，在 `Send()` 的 `Append()` 之后设断点。再用已有调试器运行 Debug 产物，沿既有信令流程观察一次调用。
2. 查看调用栈、当前线程和 `task_scheduler_->GetId()`。发送从哪里调用，就先在哪个线程尝试；不要只凭函数属于网络类就判断为网络线程。
3. 若观察读取，核对本次读入后的索引和返回值，再跟到业务回调看它消费多少；若观察发送，先确认入队，再跟入 `BufferWriter::Send()` 查看队首 Packet 的 `writeIndex`，返回 `HandleWrite()` 后核对 `IsWriting()`。读写任选一条观察即可。

没有连接条件时，先按源码确认调度线程和三条 I/O 路径，再用第 6.3 节的 3 / 暂缓 / 11 字节结果推演索引。能解释部分发送即可，不强行制造队列满、网络错误或完整远控。

关闭部分直接对照两个头文件和 `Close()`，确认虚函数名称、真正移除实现与 socket 析构位置。识别当前缺口，不把修完所有网络和退出问题作为进入下一阶段的条件。

## 10. 自查与下一步

结合源码回答：

1. `WSAStartup` 与其他 Winsock 函数怎样报告错误？`SOCKET` 为什么不能直接当 Linux 的 `int fd` 使用？
2. 有两个调度器时，选择为什么从 1 开始？EventLoop 包装接口与连接直接使用的调度器有什么区别？
3. fd 集合为什么要复制？5 ms 超时、空集合和异常集合在当前循环中各意味着什么？
4. `recv == 0`、`WSAEWOULDBLOCK` 与缓冲达到上限报 `WSAENOBUFS`，当前分别会走到哪里？
5. 立即发送与可写续发怎样衔接？包装函数返回 0 为什么不能当作本轮发送字节数？
6. 满 500 项、逻辑 Close、移除 Channel、释放 socket 和停止线程，哪些动作目前没有形成可靠闭环？

完成标准：

- [ ] 能解释 Windows API 差异及项目实际连接、非阻塞设置顺序。
- [ ] 能跟通收包、立即发送和可写事件续发三条路径，指出实际执行线程。
- [ ] 能解释缓冲索引和发送队列单位，完成一次部分发送推演。
- [ ] 能追到逻辑关闭、移除请求、句柄释放与线程退出，并指出当前确定存在的缺口。

随后进入[阶段五：信令状态与远程输入](项目学习规划.md#stage-5)，阅读消息怎样驱动角色、状态和输入执行。网络组件的职责与疑点保留在本阶段，完整对象生命周期在阶段九集中检查。
