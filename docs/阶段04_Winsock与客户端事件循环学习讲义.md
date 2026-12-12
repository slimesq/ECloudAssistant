# ECloudAssistant 阶段四：Winsock 与客户端事件循环学习讲义

> 对应[项目学习规划的阶段四](项目学习规划.md#stage-4)。阅读源码和动手练习约需 8～12 小时。

## 1. 从一次信令登记认识客户端事件循环

宿主机 A（`346`）登录后，要向信令服务登记本机识别码，才能接收远控请求。本讲跟踪 A 如何发送 `JOIN(346)` 并处理应答。A 主动控制虚拟机 B（`345`）时还会建立一条连接，详见[阶段五](阶段05_信令状态与远程输入学习讲义.md#signal-roles)。

客户端有四条常用的网络路径，只有信令收发和 RTMP 发布共用本讲介绍的收发组件。

| 网络操作 | 主要接口 | 处理方式 |
| --- | --- | --- |
| 负载查询、登录与注册 | `LoginWgt` 中的 `QTcpSocket` | 由 Qt 处理网络事件，详见[阶段三讲义](阶段03_Qt登录链与二进制协议学习讲义.md) |
| 信令收发 | [SigConnection](../Net/SigConnection.cpp) → `TcpConnection` | 用 `select` 等待套接字就绪，再调用读写回调 |
| RTMP 发布 | `RtmpConnection → TcpConnection` | 用同一套收发组件传输媒体数据，封装见[阶段七](阶段07_RTMP发布状态与媒体发送学习讲义.md#publish-ready) |
| FFmpeg 拉流与播放 | `AVDEMuxer` 等 | FFmpeg 自行处理媒体输入，读包和播放线程见[阶段八](阶段08_拉流解码与画面声音输出学习讲义.md) |

本讲以[客户端 957d4ce](https://github.com/slimesq/ECloudAssistant/tree/957d4ce0bf836734b5dfa66639152c9cc79a976d)为准。客户端使用 `SelectTaskScheduler`。[CMakeLists.txt](../CMakeLists.txt) 在构建时排除了 `EpollTaskScheduler` 的源码。

| 阅读顺序 | 对照源码 | 观察什么 |
| --- | --- | --- |
| 创建连接 | [main.cpp](../main.cpp) · [TcpSocket.h](../Net/TcpSocket.h) · [TcpSocket.cpp](../Net/TcpSocket.cpp) | Winsock 的初始化与清理、套接字类型、阻塞连接 |
| 登记通道 | [EventLoop.cpp](../Net/EventLoop.cpp) · [TaskScheduler.cpp](../Net/TaskScheduler.cpp) · [Timer.cpp](../Net/Timer.cpp) | 调度器如何分配，每轮如何检查定时器和网络事件 |
| 发送请求 | [TcpConnection.cpp](../Net/TcpConnection.cpp) · [BufferWriter.cpp](../Net/BufferWriter.cpp) | 谁先尝试发送，没写完的字节留在哪里 |
| 接收应答 | [SelectTaskScheduler.cpp](../Net/SelectTaskScheduler.cpp) · [Channel.h](../Net/Channel.h) · [BufferReader.cpp](../Net/BufferReader.cpp) | 就绪事件如何触发读取，半包怎样留到下次 |

如果已学习 ENET [阶段三的就绪通知](https://github.com/slimesq/ENET/blob/main/docs/阶段03_epoll与事件循环学习讲义.md)和[阶段四的收发缓冲](https://github.com/slimesq/ENET/blob/main/docs/阶段04_TCP连接收发缓冲区与背压学习讲义.md)，可以直接对照客户端的 `select`、读写缓冲和关闭流程。

<a id="foundation"></a>

## 2. Winsock 与 Linux socket 的主要差异

### 2.1 谁初始化 Winsock，谁关闭每条连接

[main.cpp](https://github.com/slimesq/ECloudAssistant/blob/957d4ce0bf836734b5dfa66639152c9cc79a976d/main.cpp#L10-L65) 先构造 `WinsockSession`，再构造 `QApplication`，最后检查 `WSAStartup()` 的返回值。即使 Winsock 初始化失败，程序也能用 Qt 弹窗显示错误码。

```text
进入 main → WinsockSession 调用 WSAStartup(2.2) → 构造 QApplication
  ├─ Winsock 失败 → 提示错误码 → 返回 1，跳过 WSACleanup
  └─ Winsock 成功 → 加载配置
       ├─ 配置无效 → 提示配置错误 → 返回 1
       └─ 配置有效 → 创建主窗口 → app.exec() → 销毁主窗口
       两条退出路径都会先销毁 QApplication，随后调用 WSACleanup
```

`WSAStartup()` 直接返回错误码。初始化成功后，`WinsockSession` 在析构时调用一次 `WSACleanup()`，即使配置加载失败也会执行。每条连接的套接字则由连接对象单独关闭。参见 [WSAStartup](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsastartup) 和 [Winsock 错误处理](https://learn.microsoft.com/en-us/windows/win32/winsock/handling-winsock-errors)。

| 操作 | Windows 客户端 | Linux ENET |
| --- | --- | --- |
| 创建套接字 | `socket()` 返回 `SOCKET`，失败时返回 `INVALID_SOCKET`。`TcpSocket`、`Channel` 和收发缓冲接口都沿用 `SOCKET` | `socket()` 返回 `int`，失败时返回 -1。两端都不能用 0 判断创建失败 |
| 检查收发结果 | `send()` 和 `recv()` 返回 `int`。遇到 `SOCKET_ERROR`，立即在当前线程调用 `WSAGetLastError()` | 用 `errno` 获取错误码。非阻塞操作暂时无法完成时，`EAGAIN` 或 `EWOULDBLOCK` 对应 Windows 的 `WSAEWOULDBLOCK` |
| 释放句柄 | `closesocket()` | ENET 在 [TcpConnection 析构](https://github.com/slimesq/ENET/blob/8d73e1a36839e120d000d29e8eaf1d9e916e1796/EdoyunNet/TcpConnection.cpp#L36-L43)中调用 `close()` |

Win64 上的 `SOCKET` 占 64 位，而 `recv()` 返回的字节数用 32 位的 `int` 表示。用 `int` 保存套接字句柄可能截断高位。参见 [Socket Data Type](https://learn.microsoft.com/en-us/windows/win32/winsock/socket-data-type-2)。

### 2.2 先阻塞建连，再设置非阻塞模式

从 [RemoteManager::Init()](https://github.com/slimesq/ECloudAssistant/blob/957d4ce0bf836734b5dfa66639152c9cc79a976d/UI/center/RemoteManager.cpp#L21-L45) 进入，按调用顺序追踪本机的信令连接。

```text
GUI 入口
  → TcpSocket::Create
  → TcpSocket::Connect（若句柄为 INVALID_SOCKET，直接返回 false）
  → 创建 SigConnection
      → TcpConnection 构造
          → 尝试设置非阻塞、发送缓冲和 keepalive
          → 注册 Channel
```

`TcpSocket::Connect(ip, port, timeout)` 直接调用系统的 `connect()`，没有使用 `timeout` 参数。在这条路径上，GUI 线程会一直等到 `connect()` 返回。即使给 `timeout` 传入较小的值，也无法缩短这段等待。

连接成功后，`SocketUtil::SetNonBlock()` 把 `on` 设为 1，再调用 `ioctlsocket(sockfd, FIONBIO, &on)`。`on` 非零时启用非阻塞模式，为 0 时恢复阻塞模式。参见 [Winsock FIONBIO](https://learn.microsoft.com/en-us/windows/win32/winsock/winsock-ioctls#fionbio)。

`TcpConnection` 没有检查这三项设置的返回值。调试时可分别查看非阻塞模式、发送缓冲区大小和 keepalive 的设置是否成功。

<a id="join-roundtrip"></a>

### 2.3 跟踪 JOIN 的 14 字节请求和 8 字节应答

`RemoteManager::Init()` 创建本机信令连接，设置回调，再调用 `SigConnection::Join()`。先沿下面的路径推演，再去第 6.3 节看请求没有一次写完时如何续发。

```text
A 的 GUI 线程    Join → Send → BufferWriter::Append → HandleWrite → send
                                      ↓ 14 字节登记请求
ENET 信令服务   HandleJoin → 查找 346 → 登记连接 → 返回结果
                                      ↓ 8 字节应答
A 的调度线程    select → Channel → HandleRead → recv → OnRead → doJoin
```

用[客户端消息定义](../UI/tool/defin.h)对照 ENET 的 [HandleJoin](https://github.com/slimesq/ENET/blob/8d73e1a36839e120d000d29e8eaf1d9e916e1796/SigServer/SigConnection.cpp#L135-L162)。按当前小端布局，`ResultCode` 占 4 字节。假设 `346` 没有被占用，双方会交换下面两条消息。

```text
            len    cmd    包体
登记请求    0E 00  05 00  33 34 36 00 00 00 00 00 00 00
成功应答    08 00  05 00  00 00 00 00
```

请求的 `id` 字段固定占 10 字节，前三个字节表示 `"346"`，其余补零。应答沿用命令 5，包体改为结果码。`Join()` 返回 0 只说明它调用了 `Send()`。本机连接要等 `doJoin()` 处理成功应答才从 `NONE` 进入 `IDLE`。

如果第一次只收到应答的前 5 字节，能读出总长吗？能判断登记成功吗？第 5.3 节会用这条应答演示分两次接收的过程。

## 3. 调度对象、连接与线程

### 3.1 EventLoop 构造时已经启动线程

`EventLoop` 的构造函数立即调用 `Loop()`。每创建一个 `SelectTaskScheduler`，就会启动一条 `std::thread` 来执行该调度器的 `Start()`。

```text
每个客户端的 RemoteManager
  ├─ 基类 RtmpPushManager::m_loop → EventLoop(1) → RTMP 发布调度线程 0
  └─ 自身 event_loop_             → EventLoop(2) → 信令调度线程 0、1
```

三个调度线程在主窗口构造期间就会启动。登录前还没有信令连接，空调度器如何等待见第 4.2 节。

### 3.2 GetTaskScheduler 怎样分配连接

`GetTaskScheduler()` 根据调度器数量和当前的 `index_` 选择一个调度器。

- 只有一个调度器时，返回编号 0。
- 有两个调度器时，`index_` 初值为 1。依次调用四次，得到的编号是 **1 → 0 → 1 → 0**。
- 连接会保存选中的调度器，后续的就绪事件都交给它处理。

[RemoteManager::Init](../UI/center/RemoteManager.cpp) 和 [AVPlayer::Connect](../Puller/UI/AVPlayer.cpp) 都从 `EventLoop(2)` 取调度器。假设先登录、再首次发起远控，中间没有其他取用操作，那么本机连接分到 1 号，控制连接分到 0 号。调用顺序改变时，分配结果也会改变。

`EventLoop::UpdateChannel()` 和 `EventLoop::AddTimer()` 固定转给 0 号调度器。`TcpConnection` 构造时则直接调用所选调度器的 `UpdateChannel()`，所以连接也可以登记在 1 号调度器上。

`GetId()` 返回调度器编号。两个 `EventLoop` 各有一个 0 号调度器，调试时还要对照对象地址和操作系统线程 ID。

### 3.3 调度线程每轮做什么

`TaskScheduler::Start()` 每轮先检查 `is_shutdown_`。若为 false，就依次调用 `TimerQueue::HandleTimerEvent()` 和 `SelectTaskScheduler::HandleEvent()`，处理到期的定时器和 I/O 事件。

定时回调、I/O 回调以及它们直接调用的业务函数，都在同一条调度线程上依次执行。某个回调长时间不返回，同一调度器上其他连接的事件和停止检查也会推迟。主动调用 `Send()` 时，首次写入由调用线程执行，见第 6.1 节。

客户端的 `TimerQueue` 用 `steady_clock` 计时，单位是毫秒。通过 `EventLoop::AddTimer()` 添加的定时任务在 0 号调度器上执行。回调返回 true 时会重新安排下一次执行，返回 false 时移除任务。登录请求中的时间戳则使用 Unix 秒。

目前客户端业务代码没有调用 `AddTimer()`。该方法由调用线程直接操作队列，未将操作转交给调度线程。若从多个线程访问队列，还需检查同步方式。定时器算法可参看 ENET 阶段五。

## 4. select 怎样触发 Channel 回调

### 4.1 先分清关注集合、备份与就绪集合

`Channel` 保存套接字句柄、关注的事件和回调。`EnableReading()` 和 `EnableWriting()` 只修改事件位。调用 `UpdateChannel()` 后，调度器才会更新 `channels_`，移除不再关注任何事件的通道，并标记需要重建的集合。

下一轮 `HandleEvent()` 分别检查读、写、异常三个集合的变化标志，例如 `is_fd_exp_reset_` 控制异常集合。以读集合为例。

```text
需要重建 → FD_ZERO 清空 → 按 channels_ 逐个 FD_SET 加入句柄 → 保存备份
无需重建 → 从备份复制出本轮的工作集合
```

假设套接字 x 和 y 都关注读事件，本轮只有 x 可读，下一轮只有 y 可读。`select()` 会修改工作集合，只留下本轮就绪的句柄。如果下轮直接沿用 `{x}`，就会漏掉 y。

```text
读集合备份 {x,y} → 本轮工作集合 {x,y} → 就绪集合 {x} → FD_ISSET 命中 x
读集合备份 {x,y} → 下轮工作集合 {x,y} → 就绪集合 {y} → FD_ISSET 命中 y
```

Winsock 的 `fd_set` 存放套接字句柄。`FD_SETSIZE` 默认为 64，限制的是单个集合中的句柄数量。句柄的数值可以大于 64。参见 [fd_set](https://learn.microsoft.com/en-us/windows/win32/api/winsock/ns-winsock-fd_set)。

### 4.2 select 等待就绪或短暂超时

当至少有一个集合非空时，调度器按以下方式调用 `select()`。

```cpp
timeval tv{0, pollIntervalMs * 1000};
const int ret{select(0, &fd_read, &fd_write, &fd_exp, &tv)};
```

Winsock 忽略第一个参数 `nfds`。这里 `pollIntervalMs` 为 5，即超时设为 5 ms。如果有套接字就绪，`select()` 会提前返回。超时后，调度器进入下一轮，再次检查定时器和通道。参见 [select](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-select)。

| 返回情况 | 本项目接下来做什么 |
| --- | --- |
| 正数 | 收集就绪 Channel 并分发 |
| 0 | 本轮没有就绪结果，返回外层循环 |
| `SOCKET_ERROR` | 短暂休眠后返回 false，外层继续下一轮 |

三个集合都为空时，调度器直接休眠 5 ms。休眠期间新增的通道会在下一轮加入等待集合。

### 4.3 收集就绪事件后，先解锁再调用回调

`HandleEvent()` 持有调度器锁时，先把就绪的 `ChannelPtr` 和事件位放进 `event_list`。释放锁后再逐一调用 `Channel::HandleEvent()`。这样，业务回调就可以再次调用 `UpdateChannel()`。

调度器按下表把就绪结果转换为项目中的事件位。

| select 结果 | 项目事件 |
| --- | --- |
| 读集合命中 | `EVENT_IN` |
| 写集合命中 | `EVENT_OUT` |
| 异常集合命中 | `EVENT_HUP` |

最后一行是项目自己的映射。Winsock 的 `exceptfds` 可用于报告带外数据、非阻塞连接失败等情况。判断 TCP 对端是否正常关闭发送方向，应在可读事件发生后查看 `recv()` 是否返回 0。

`Channel::HandleEvent()` 按读、写、关闭、错误的顺序检查事件位。一次就绪可能触发多个回调，执行关闭回调后会直接返回。当前调度器没有生成 `EVENT_PRI` 或 `EVENT_ERR`。

### 4.4 对照 ENET 的 epoll 看同一次登记

Linux 信令服务等待 `JOIN` 请求，Windows 客户端等待应答，两边都要处理套接字可读事件。对照 [SelectTaskScheduler](../Net/SelectTaskScheduler.cpp) 与 ENET [EpollTaskScheduler](https://github.com/slimesq/ENET/blob/8d73e1a36839e120d000d29e8eaf1d9e916e1796/EdoyunNet/EpollTaskScheduler.cpp)，注意两边怎样找到对应的 `Channel`。

| 步骤 | Windows 客户端 | Linux ENET |
| --- | --- | --- |
| 更新关注项 | 更新以 `SOCKET` 为键的 `channels_`，下轮重建或复制 `fd_set` | 用 `epoll_ctl` 增加、修改或删除登记。每次新登记分配独立编号，写入 `event.data.u64` |
| 等待事件 | `select` 最多等待 5 ms。三个集合全空时休眠 5 ms | `epoll_wait(epollfd_, events, 512, 0)` 最后一个参数为 0，本轮没有就绪事件就立即返回 |
| 派发事件 | 遍历 `channels_`，用 `FD_ISSET` 筛出就绪项，再处理 `event_list` | 只遍历返回的事件，用登记编号查找通道。旧登记已移除就跳过，即使 fd 已被复用也不会匹配新登记 |

两边都在释放调度器锁后调用 `Channel::HandleEvent()`。ENET 的 [Channel](https://github.com/slimesq/ENET/blob/8d73e1a36839e120d000d29e8eaf1d9e916e1796/EdoyunNet/Channel.h) 启用读取时加入 `EVENT_IN`，这条路径没有设置 `EPOLLET`。读完一部分后，只要仍可读，下一轮仍能得到通知。

## 5. 从 `recv` 接收字节到业务回调处理消息

### 5.1 套接字可读时会依次调用哪些函数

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

调度线程调用 `readCb_` 前已释放连接锁，因此业务回调可以再次调用 `Send()`。回调仍在这条调度线程上同步执行。

`BufferReader::Read()` 每次最多调用一次 `recv(..., 4096, 0)`，只有返回正数时才推进写索引。若 套接字中还有数据，下一轮 `select()` 仍会报告可读。

### 5.2 API 语义与当前返回值处理

把 [Winsock recv](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-recv) 的返回值与项目分支逐项对照。

| `recv()` 结果 | 含义 | `HandleRead()` 的处理 |
| --- | --- | --- |
| `recv > 0` | 返回实际收到的字节数，可能只收到一条消息的一部分 | 更新写索引后进入业务回调 |
| `recv == 0` | TCP 对端有序关闭了发送方向 | 调用 `Close()` 并结束本轮 |
| `SOCKET_ERROR + WSAEWOULDBLOCK` | 非阻塞接收暂时没有数据 | 保留连接，等待下一次读事件 |
| `SOCKET_ERROR + WSAEINTR` | 本次接收被中断 | 保留连接并返回调度循环 |
| `SOCKET_ERROR` 且错误码为其他值 | 读取失败，包括 `WSAENOBUFS` | 当前 `HandleRead()` 会调用 `Close()` |

**看到 `WSAENOBUFS` 时，先确认有没有进入 `recv()`。** [BufferReader::Read()](https://github.com/slimesq/ECloudAssistant/blob/957d4ce0bf836734b5dfa66639152c9cc79a976d/Net/BufferReader.cpp#L13-L28) 在可写空间不足且现有缓冲已超过 `MAX_BUFFER_SIZE` 时，会自行设置这个错误并提前返回。若已调用 `recv()`，再查它的返回值和 Winsock 错误码。

### 5.3 BufferReader 保留了什么

[BufferReader.h](../Net/BufferReader.h) 用两个索引划分存储区。

```text
可读字节数 = writer_index_ - reader_index_
可读区间   = [reader_index_, writer_index_)
尾部可写量 = buffer_.size() - writer_index_
Peek()     = 可读区起点
```

- `recv` 追加成功后，写索引向后移动。
- `Peek()` 返回可读区起点的指针，不改变索引。
- `Retrieve(n)` 消费前 `n` 个字节。若消费了全部可读数据，两个索引就归零。
- `RetrieveAll()` 重置索引，不释放 vector，也不擦除其内容。
- `Size()` 返回存储区的大小。要判断消息是否收齐，应检查可读字节数。

假设 `reader_index_ = 10`、`writer_index_ = 14`，缓冲中还剩 4 字节。再读入 6 字节后，写索引增至 20，可读量变为 10 字节。当前实现始终从写索引处追加数据，未读数据不会自动搬到开头，所以已读前缀占用的空间暂时无法复用。

缓冲初始大小为 2048 字节。尾部可写空间不足 4096 字节时，存储区增加 4096 字节，因此第一次读取前就会扩到 6144 字节。代码在扩容前检查 `bufferReadSize > MAX_BUFFER_SIZE`，扩容后仍可能超过这个值。扩容还可能使此前取得的 `Peek()` 指针失效。

`BufferReader::ReadAll(std::string&)` 取出用户态缓冲中已有的可读数据并重置索引。阶段三的 `QTcpSocket::readAll()` 则从 Qt 管理的 socket 中读取数据。

回到第 2.3 节。第一次收到 `08 00 05 00 00`，前 4 字节已给出总长 8 和命令 5，但结果码只到了 1 字节。`HandleMessage()` 保留这 5 字节，`OnRead()` 发现可读量没变便退出。再收到剩余 3 字节后，`HandleMessage()` 才调用 `doJoin()`，随后用 `Retrieve(8)` 消费这条应答。

## 6. 数据入队后怎样发送，没发完时怎样续发

### 6.1 Send 先入队，再由调用线程尝试写入

`TcpConnection::Send()` 有两个重载。它们在调用线程上尝试立即发送，入队前后的检查略有不同。

```text
裸指针重载：检查 is_closed_ → 加锁并尝试 Append → 解锁 → HandleWrite()
共享指针重载：加锁 → 检查 is_closed_ 并确认 Append 成功 → 解锁 → HandleWrite()
```

共享指针重载在连接已关闭或入队失败时返回 false，还会在 `HandleWrite()` 返回后再次检查关闭标志。裸指针重载忽略 `Append()` 的结果，没有返回值。

例如，A 登录后在 GUI 线程调用 `Join()`，就由 GUI 线程先尝试发送。控制连接在 `doJoin()` 中请求目标画面时，则由处理应答的调度线程先尝试发送。

`HandleWrite()` 在连接锁内调用 `BufferWriter::Send()`，随后按队列状态决定是否继续监听可写事件。

- 队列非空且尚未监听可写事件时，启用 `EVENT_OUT`，更新调度器。
- 队列已空且仍在监听可写事件时，关闭 `EVENT_OUT`，更新调度器。

已连接的 TCP socket 通常有可用的发送空间。队列已空时如果还关注可写事件，调度器可能反复调用 `HandleWrite()`，却没有数据可发。

若还有数据待发，下次可写时，调度线程会调用 `HandleWrite()` 继续发送。

### 6.2 两个 `Append()` 重载如何保存待发送的数据

| Append 入口 | 当前行为 |
| --- | --- |
| `char const* + size` | 分配新内存并复制这些字节，队列保存自己的副本 |
| `shared_ptr<char> + size` | 共享传入内存，不复制内容 |

第二种重载让队列与调用方共享内存。调用方释放自己的 `shared_ptr` 后，队列仍能访问数据。若其他持有者继续修改共享数据，仍需同步访问。

[BufferWriter.h](../Net/BufferWriter.h) 把每个**待写项**定义为 `BufferWriter::Packet`。它用 `data` 保存数据，用 `size` 记录总字节数，用 `writeIndex` 标记下次写入的位置。一个待写项可能要调用多次 `send()` 才能发完，与 TCP 报文段没有一一对应关系。

### 6.3 用 14 字节 JOIN 推演部分发送

`SigConnection::Join()` 把 4 字节包头和 10 字节 `id` 作为一个待写项入队。假设连接此前没有积压，接下来发生三次发送尝试。

| 操作或返回值 | `writeIndex` | 剩余字节数 | 后续动作 |
| --- | ---: | ---: | --- |
| 刚入队 | 0 | 14 | 调用线程立即尝试发送 |
| `send()` 返回 3 | 3 | 11 | 保留待写项，开始监听可写事件 |
| `send()` 失败，错误码为 `WSAEWOULDBLOCK` | 3 | 11 | 保持写入位置，等待下次可写 |
| `send()` 返回 11 | 14 | 0 | 移除待写项，队列为空时取消可写监听 |

每次都从 `pkt.data.get() + pkt.writeIndex` 开始，最多发送 `pkt.size - pkt.writeIndex` 字节。上例中，后两次都从偏移 3 处开始。参见 [Winsock send](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-send)。

`BufferWriter::Send()` 用 `count` 控制是否继续循环。它的初值为 1，每次尝试前减 1。只有发完整个待写项，才会移除该项并把 `count` 加回 1，继续检查队列。若只发了一部分或暂时无法发送，本轮循环就结束。

调试时要分别看系统调用和包装函数的返回值。

- `::send()` 返回正数时，表示本机协议栈本次接收的字节数。远端可能还没有读到这些数据。
- `BufferWriter::Send()` 不累计发送量。它发完最后一个待写项后，再次检查队列时发现队列为空，就会返回 0。

因此，判断是否还要监听可写事件，应像 `HandleWrite()` 一样检查 `IsEmpty()`。

`send()` 失败时，当前实现也会把 `WSAEWOULDBLOCK`、`WSAEINPROGRESS` 和错误码 0 都处理为返回 0。调试时应单独查看 `WSAGetLastError()`，区分非阻塞发送暂时无法完成和其他情况。

### 6.4 发送队列满了以后会怎样

`BufferWriter` 默认容量为 10000 项，但 `TcpConnection` 创建它时传入的是 500。因此每条连接最多保留 **500 个待写项**。每项大小不同，队列占用的内存也随之变化。

队列满时，`Append()` 返回 false。RTMP 媒体发送使用共享缓冲的 `Send()` 重载，可以把入队失败返回给上层。发布端还会提前检查积压情况，队列里已有至少 3 个待写项时，就跳过本轮待编码画面或已编码的 AAC 包。已排队的数据仍按原顺序发送，包括只发出一部分的消息。

## 7. 沿一条连接区分线程和锁

假设 GUI 线程发出 `JOIN`，第一次只写出 3 字节，余下 11 字节由一次可写回调发完。

```text
GUI 线程       Join → Send → 入队 → HandleWrite → 余 11 字节，启用 EVENT_OUT
调度线程       select 可写 → HandleWrite → 余 0 字节，关闭 EVENT_OUT
同一调度线程   select 可读 → HandleRead → readCb_ → doJoin
同一调度线程   若是控制连接且登记成功，doJoin → obtainStream → Send
```

`doJoin` 在调度线程里调用 `Send` 时，首次写也在该线程执行。RTMP 编码线程提交媒体时，同样由编码线程先尝试发送。

| 锁 | 持锁期间 | 锁外还要注意什么 |
| --- | --- | --- |
| 连接的 `mutex_` | 保护写队列、读取数据及关闭操作 | `Send` 入队和 `HandleWrite` 分两次加锁。业务读回调在锁外运行，关闭回调在锁内运行 |
| 调度器的 `mutex_` | 保护 `channels_`、集合重建标志和本轮事件收集 | 调用 `select` 和分发回调时已经解锁。`event_list` 中仍可能留有已注销的 Channel |

<a id="connection-shutdown"></a>

## 8. 关闭连接和停止线程的先后顺序

### 8.1 TcpConnection::Close 实际做了什么

`DisConnect()`、`HandleClose()`、`HandleError()`、读到 TCP EOF、读回调返回 false 以及部分读写错误都会触发 `Close()`。首次关闭按下面的顺序执行。

```text
尚未标记关闭
  → is_closed_ = true
  → 请求调度器移除 Channel
  → 如果设置过 closeCb_，调用它
  → 如果设置过 disconnectCb_，再调用它
```

`Close()` 不等待写队列排空，也不直接释放系统句柄。连接对象的[析构函数](https://github.com/slimesq/ECloudAssistant/blob/957d4ce0bf836734b5dfa66639152c9cc79a976d/Net/TcpConnection.cpp#L24-L31)在 `fd != INVALID_SOCKET` 时调用 `closesocket(fd)`。

上述入口调用 `Close()` 时都持有连接锁。两个关闭回调在锁内同步执行，执行线程取决于谁调用了 `Close()`。第 5.1 节的业务读回调则在锁外执行。

`SigConnection::OnClose()` 只把 `quit_` 设为 true。移除通道、释放套接字和停止媒体线程分别由不同的函数完成。

### 8.2 调度器怎样移除 Channel

跟踪 `RemoveChannel()` 时，先查看调用方使用的指针类型，再比较基类和派生类的声明。

| 位置 | 实际名称与作用 |
| --- | --- |
| `TcpConnection::Close()` | 经 `TaskScheduler*` 调用 `RemoveChannel(channel_)` |
| [TaskScheduler.h](../Net/TaskScheduler.h) | `virtual RemoveChannel(ChannelPtr&)` 是空实现 |
| [SelectTaskScheduler.h](../Net/SelectTaskScheduler.h) | 以 `RemoveChannel(ChannelPtr&) override` 覆盖基类函数 |

关闭时会派发到 `SelectTaskScheduler::RemoveChannel()`，从 `channels_` 删除该 socket，并标记读、写、异常集合需要重建。`override` 让编译器检查派生函数确实覆盖了基类声明。

### 8.3 谁保持对象存活，谁释放 socket

假设调度线程已经收集完就绪事件，另一条线程此时断开连接。

```text
1. 调度线程   将 ChannelPtr 放进 event_list，释放调度器锁
2. GUI 线程   DisConnect → Close → RemoveChannel，从 channels_ 删除条目
3. 调度线程   继续分发 event_list 中的事件，仍可取到这个 Channel
```

`event_list` 持有 `Channel` 的共享指针。回调捕获的是连接的裸 `this`，不会延长 `TcpConnection` 的寿命。上面第 3 步仍要访问连接，不能只凭第 2 步已返回就销毁回调目标。

`TcpSocket` 的析构函数当前为空。`RemoteManager::Init()` 和 `AVPlayer::Connect()` 在 `Connect()` 失败时显式调用局部 `TcpSocket` 的 `Close()`，成功时则将句柄交给连接对象使用。局部封装对象销毁时不会自动关闭该句柄。

`TcpSocket::ShutdownWrite()` 调用 `shutdown(..., SD_SEND)`，只关闭发送方向，保留句柄供后续读取和关闭。当前业务路径没有调用这个方法。参见 [shutdown](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-shutdown) 和 [closesocket](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-closesocket)。

### 8.4 线程退出后，为什么还要保留调度器

`TcpConnection` 注销通道时仍需通过借用的 `TaskScheduler*` 调用 `RemoveChannel()`。因此 [EventLoop](https://github.com/slimesq/ECloudAssistant/blob/957d4ce0bf836734b5dfa66639152c9cc79a976d/Net/EventLoop.cpp#L83-L103) 将等待线程和销毁调度器分开。

- `stopAndJoin()` 请求各调度器停止，等待线程退出，保留调度器对象。
- `Quit()` 先调用 `stopAndJoin()`，再释放调度器。

[RemoteManager 析构](https://github.com/slimesq/ECloudAssistant/blob/957d4ce0bf836734b5dfa66639152c9cc79a976d/UI/center/RemoteManager.cpp#L5-L9)时先等待信令线程退出，再断开连接、注销通道。更换本机识别码时，`ResetSession()` 保留调度线程，仍需考虑第 8.3 节的时序。两条路径的完整顺序见[阶段九](阶段09_线程停止与资源释放学习讲义.md#network-shutdown)。

`select()` 的 5 ms 超时只约束一次等待。如果调度线程还在执行回调，`join()` 就要等回调返回。`Stop()` 早于 `Start()` 的情况见[阶段一](阶段01_已有基础复用与源码阅读方法学习讲义.md)。

## 9. 推演一次收发和注销

不运行程序也可以完成下面的练习。先推算，再对照右列，最后在对应函数里找到依据。

| 给定情况 | 要判断什么 | 核对结果 |
| --- | --- | --- |
| GUI 线程提交 14 字节 `JOIN`，首次写出 3 字节，下一次可写回调又写出 4 字节，此后没有新消息入队 | 接下来谁从哪里续发 | 调度线程下次收到可写事件后，从偏移 7 处尝试发送剩余 7 字节。全部发完且队列为空才取消可写监听 |
| 调度器已经收集了事件，另一线程注销连接 | 能否立即销毁回调目标 | 本轮 `event_list` 仍可能持有 Channel，需确认不会再进入回调，正在执行的回调也已返回 |
| `stopAndJoin()` 已返回，信令循环还没析构 | 还可以注销通道吗 | 可以，调度器仍在。若先调用 `Quit()` 清空调度器，连接借用的指针可能失效 |

**观察本机登记（选做）**　只需启动 ENET 的负载、登录和信令服务，无需启动 RTMP 服务。

1. 确认登录服务已向负载服务上报地址，并准备一个已注册、当前未被占用的本机识别码，例如 `346`。
2. 启动 Debug 客户端前，给 `TcpConnection::Send(char const*, uint32_t)` 调用 `HandleWrite()` 的位置和 `TcpConnection::HandleRead()` 调用 `readCb_` 的位置各设一个断点。
3. 用 `346` 登录。发送 `JOIN` 时记录连接的 `this` 和线程 ID，继续运行到应答断点，再比较这两个值。预期连接对象相同，发送由 GUI 线程发起，应答由信令调度线程处理。若消息一次发完，可用上表推演分次发送。

---

[上一讲 · 03 Qt 登录与二进制协议](阶段03_Qt登录链与二进制协议学习讲义.md)  ·  [返回学习规划](项目学习规划.md#time-estimation)  ·  [下一讲 · 05 信令与键鼠输入](阶段05_信令状态与远程输入学习讲义.md)
