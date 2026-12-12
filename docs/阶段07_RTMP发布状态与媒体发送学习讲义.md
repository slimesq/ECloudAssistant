# ECloudAssistant 阶段七：RTMP 发布状态与媒体发送学习讲义

> 对应[项目学习规划的阶段七](项目学习规划.md#stage-7)。阅读源码和动手练习约需 8～12 小时。
>
> 沿用[阶段六的桌面帧 F](阶段06_屏幕音频采集与编码学习讲义.md#encoder-inputs)。虚拟机 B（`345`）把第一个包含 IDR 切片的视频包发给 ENET。宿主机 A（`346`）能否收到 F，取决于 A 何时加入播放会话。以下长度、流 ID 和时刻用于演算。

## 1. 跟踪一次发布

```text
握手    OpenUrl → C0+C1 → 收齐 S0+S1+S2 → C2
发布    connect → createStream → publish → NetStream.Publish.Start
封装    AVC 和 AAC 各自的配置、编码数据分别组成媒体消息
发送    每条媒体消息 → CreateChunk → B 的 TCP 发送队列
转发    ENET 按流路径找到播放连接 → 重新分块 → 发往 A 的 TCP 发送队列
```

首次接触 RTMP，可以先看 [ENET 阶段八](https://github.com/slimesq/ENET/blob/8d73e1a/docs/阶段08_RTMP握手Chunk与AMF学习讲义.md)的 Message、Chunk 和 AMF0 示例。下文的 AVC 指 H.264。TCP 如何续发未写完的数据，见[阶段四](阶段04_Winsock与客户端事件循环学习讲义.md)。

| 顺序 | 文件 | 本阶段看什么 |
| --- | --- | --- |
| 1 | [rtmp.h](../Pusher/rtmp/rtmp.h)、[RtmpPublisher.cpp](../Pusher/rtmp/RtmpPublisher.cpp)、[RtmpHandshake.cpp](../Pusher/rtmp/RtmpHandshake.cpp) | URL、TCP 连接与握手 |
| 2 | [RtmpConnection.h](../Pusher/rtmp/RtmpConnection.h)、[RtmpConnection.cpp](../Pusher/rtmp/RtmpConnection.cpp)、[amf.cpp](../Pusher/rtmp/amf.cpp) | 命令参数、应答与发布状态 |
| 3 | [RtmpPushManager.cpp](../Pusher/RtmpPushManager.cpp)、[H264Parser.cpp](../Codec/H264Parser.cpp)、[RtmpPublisher.cpp](../Pusher/rtmp/RtmpPublisher.cpp) | 编码条件、首个 IDR 和音视频封装 |
| 4 | [RtmpMessage.h](../Pusher/rtmp/RtmpMessage.h)、[RtmpChunk.cpp](../Pusher/rtmp/RtmpChunk.cpp)、[TcpConnection.cpp](../Net/TcpConnection.cpp) | 消息头、分块、发送队列与关闭 |

## 2. 从发布地址到 RTMP 握手

### 2.1 URL 各部分用在哪里

按 [servers.conf](../config/servers.conf) 中的示例地址和 B 首次生成的流名，`ParseRtmpUrl()` 收到 `rtmp://192.168.31.74:1935/live/2`。调试时以本次建流回复中的地址为准。

| 内容 | 当前用途 |
| --- | --- |
| IP 和端口 | 与媒体服务建立 TCP 连接。信令服务使用另一条连接 |
| `live` | 应用名，写入 `connect` 的 AMF 对象的 `app` 字段 |
| `2` | 流名，作为字符串进入 `publish` 命令 |
| `/live/2` | 服务端据此匹配发布连接与播放连接 |

`RtmpConnection` 在构造时从发布器取得流信息。建立 TCP 连接时，代码直接解析 IPv4 地址，没有执行域名解析，因此媒体服务地址应填写 IPv4 地址。

### 2.2 OpenUrl 返回 0 时，握手刚刚发起

`RtmpPublisher::OpenUrl()` 解析 URL 后，用 `TcpSocket::Connect()` 建立 TCP 连接，再创建 `RtmpConnection`，调用 `Handshake()` 提交 1537 字节的 C0+C1。`msec` 参数没有用于等待握手或发布结果。`IsConnected()` 也只检查连接对象存在且尚未关闭。

### 2.3 同一次接收里可能既有握手数据，又有 Chunk

`RtmpHandshake::Parse()` 等待 3073 字节的 S0+S1+S2。数据不足时返回 0，保留已有字节。若版本号不等于 3，则返回负数。收齐且版本正确后，代码复制 S1 生成 1536 字节的 C2，标记本地握手完成，未进一步验证 S2 回显。

`RtmpConnection::OnRead()` 先提交 C2。如果缓冲区里还有字节，就调用 `HandleChunk()` 处理它们。即使这次处理返回 `false`，`OnRead()` 仍会先调用 `SetChunkSize()` 和 `Connect()`，然后才把失败结果返回给外层。

后续数据直接交给 `RtmpChunk` 解析。`Parse()` 返回正数只表示消耗了多少字节，`IsCompleted()` 才表示已拼出完整的 Message。`Parse()` 返回 0 时保留尚未处理的字节，等待下一批数据。

## 3. 发布命令怎样推进连接状态

### 3.1 在消息中区分各类编号

| 编号 | 所在层次 | 本项目的例子 |
| --- | --- | --- |
| CSID | Chunk Basic Header，选择分块上下文 | 控制 2、命令 3、音频 4、视频 5 |
| Message Type ID | 消息类型 | Set Chunk Size=1、音频=8、视频=9、AMF0 命令=20 |
| Message Stream ID | 消息所属的逻辑流 | 初始为 0，收到 `createStream` 应答后把分配的流 ID 保存到 `stream_id_` |
| transaction ID | AMF 命令参数，关联请求与应答 | `number_` 递增产生 |
| CodecID / SoundFormat | 媒体负载内部 | H.264 为 7，AAC 为 10 |

例如，AAC 消息的 CSID 为 4，指定使用哪一套分块上下文。Message Type ID 为 8，表明这是音频消息。还要分清两个名字相似的编号。`RtmpChunk::GetStreamId()` 返回分块器实例的编号，发布消息头中的 `stream_id_` 则取自服务端的 `createStream` 应答。

下文字节序列使用十六进制，事务号和长度等数值默认为十进制。

### 3.2 发布连接发出哪些 AMF 参数

首次发布时，`number_` 从 0 开始。每次发出 `connect`、`createStream` 或 `publish` 前，代码先把它加 1，再写入命令。

| 方法 | AMF 命令及主要参数 | 消息头的流 ID |
| --- | --- | --- |
| `Connect()` | `"connect", 1, {app, type}` | 0 |
| `CreateStream()` | `"createStream", 2, null` | 0 |
| `Publish()` | `"publish", 3, null, stream_name` | `createStream` 返回的值 |
| `DeleteStream()` | `"deleteStream", 0, null, stream_id`，最后一项是 AMF Number | 0 |

`AmfEncoder::encodeObjects()` 遇到空对象集合时写入 AMF0 Null。`connect` 的对象含有属性，编码顺序取决于容器的遍历顺序。`deleteStream` 是连接级命令，所以消息头中的流 ID 为 0，待删除的流 ID 写在 AMF 负载里。

阅读抓包结果时要留意两处差异。规范规定 `publish` 的事务号为 0，并约定了 `live`、`record`、`append` 等发布类型。项目使用递增的事务号，省略了发布类型参数。参见 [Adobe RTMP 规范的 Commands 部分](https://ossrs.net/lts/en-us/assets/files/rtmp_specification_1.0-25a467618b92a3115bc97d4b0038b0ff.pdf)。

### 3.3 状态由哪条应答推进

`HandleInvoke()` 先从第一个 AMF 值取出方法名，再解析余下参数。方法名为 `_result` 或 `onStatus` 时，代码按当前状态处理应答。

| 触发条件 | 客户端的动作 |
| --- | --- |
| 调用 `Connect()` | 状态设为 `START_CONNECT` |
| `START_CONNECT` 收到 `_result`，`code` 为 `NetConnection.Connect.Success` | 调用 `CreateStream()`，进入 `START_CREATE_STREAM` |
| `START_CREATE_STREAM` 收到 `_result`，取到的 Number 大于 0 | 保存 `stream_id_`，调用 `Publish()`，进入 `START_PUBLISH` |
| `START_PUBLISH` 收到 `onStatus`，`code` 为 `NetStream.Publish.Start` | 将 `is_publishing_` 设为 `true`，`state_` 仍为 `START_PUBLISH` |

客户端没有核对 `_result` 的事务号，主要靠 `state_` 判断应答对应哪个请求。处理 `createStream` 应答时，`getNumber()` 返回最后解析到的 Number，客户端将其作为流 ID。

假设服务端为 B 分配流 ID 7。`publish` 的事务号与 CSID 恰好都是 3，消息头的流 ID 为 7，负载里的流名是字符串 `"2"`。A 播放同一路径时会单独取得自己的流 ID。

### 3.4 哪些异常应答会让发布流程停在原处

| 收到的内容 | 当前处理 |
| --- | --- |
| `connect` 的 `_result` 缺少 `code` 字段，或其值不等于 `NetConnection.Connect.Success` | `HandleResult()` 返回 `true`，状态停在 `START_CONNECT`，不发出 `createStream` |
| `createStream` 的 `_result` 中，`getNumber()` 返回值小于或等于 0 | `HandleResult()` 返回 `true`，状态停在 `START_CREATE_STREAM`，不发出 `publish` |
| 收到 `_error` | `HandleInvoke()` 没有处理该方法的分支 |
| 发布时收到的 `onStatus` 含有 `code`，但值不等于 `NetStream.Publish.Start` | `HandleOnStatus()` 返回 `false`，读回调随后报告失败，连接进入 `Close()` |
| 发布时收到的 `onStatus` 缺少 `code` 字段 | `HandleOnStatus()` 返回 `true`，不改变发布状态 |

<a id="publish-ready"></a>

## 4. 发布应答和首个 IDR 如何决定发送时机

### 4.1 收到发布成功应答后，视频线程才开始编码

收到 `NetStream.Publish.Start` 后，`HandleOnStatus()` 将 `is_publishing_` 设为 `true`。`CanSendMedia()` 除了检查这个标志，还要求连接存在、尚未关闭、待写队列少于 3 项（`PendingWrites() < 3`）。

| 路径 | 检查发送条件的时机 | 条件未满足时 |
| --- | --- | --- |
| 视频 | `EncodeVideo()` 取到采集帧后、编码前调用 `CanSendMedia()`。`PushVideoFrame()` 还会复查连接与发布状态 | 跳过这张画面 |
| 音频 | `EncodeAudio()` 先编码。`PushAudioFrame()` 再调用 `CanSendMedia()`，并检查音频类型是否为 AAC、首个 IDR 是否提交成功 | 跳过这份普通 AAC 数据 |

跳过的数据不会补发。

### 4.2 首个 IDR 与音视频配置的提交顺序

[RtmpPushManager::Init()](https://github.com/slimesq/ECloudAssistant/blob/957d4ce0bf836734b5dfa66639152c9cc79a976d/Pusher/RtmpPushManager.cpp#L125-L140) 必须先拿到 AAC 配置。获取失败时，`Open()` 会在发起 RTMP 握手前返回。假设 F 是 `PushVideoFrame()` 收到的首个 IDR，B 依次提交三条消息。

```text
SendVideoData(0, AVC 配置)
  → SendAudioData(0, AAC 配置)
  → SendVideoData(640, F 的视频负载)    假定此时 Timestamp::Elapsed() 为 640 毫秒
  → 最后一次调用返回 true，发布器才把 has_key_frame_ 设为 true
```

配置提交失败时，`PushVideoFrame()` 返回 `-1`。如果提交视频数据失败，还会清除 `RtmpPublisher::has_key_frame_`，等下一个 IDR 到来时重发配置。`RtmpConnection` 的同名字段不参与这个判断。

`PushVideoFrame()` 返回 `0` 时，可能尚未获准发布，也可能正在等待首个 IDR 而跳过了当前帧，还可能已经提交了视频数据。要确认本地发送路径接收了这一帧，请检查发送视频负载的 `SendVideoData()` 是否返回 `true`。

### 4.3 遍历整个 Annex B 输入来识别 IDR

`RtmpPushManager::PushVideo()` 保留完整的 Annex B 数据。发布器用 `H264Parser::findNal()` 逐个取出 NAL，以 `首字节 & 0x1F` 判断类型。即使开头是 SPS（7）和 PPS（8），只要后面有 IDR 切片（5），就会将该帧标为关键帧。参见 [FFmpeg 的 H.264 类型定义](https://github.com/FFmpeg/FFmpeg/blob/n8.0/libavcodec/h264.h)。

## 5. AVC/AAC 配置和普通数据怎样封装

RTMP 音视频消息沿用传统 FLV 的**媒体负载**格式，省略 FLV 文件头、完整的 Tag 头和 PreviousTagSize。参见 [Adobe FLV 规范 Annex E.4.2、E.4.3](https://veovera.org/docs/legacy/video-file-format-v10-1-spec.pdf)。

### 5.1 AVC 配置：让接收方知道怎样解释 H.264

`SetMediaInfo()` 用一个 SPS 和一个 PPS 构造 AVC 序列头。

```text
17 | 00 | 00 00 00 | AVCDecoderConfigurationRecord
```

前五个字节描述媒体类型、包类型和时间偏移。

- `17` 的高 4 位标记关键帧，低 4 位为 7，表示 AVC。
- 第二字节 `00` 表示 `AVCPacketType` 为 0，即 AVC 配置。
- 后三个字节 `00 00 00` 表示 `CompositionTime` 为 0。

配置记录依次写入版本号 1、从 SPS 取得的 profile、兼容性和 level，再写 `FF` 与 `E1`。`FF` 的低两位表示 `lengthSizeMinusOne=3`，所以普通视频包中每个 NAL 的长度字段占 `3 + 1 = 4` 字节。`E1` 的低五位表示有一个 SPS。

在配置记录本身，每个 SPS 和 PPS 的长度字段只占两个字节，也按大端写入。参见 [FFmpeg 的 AVC 配置构造](https://github.com/FFmpeg/FFmpeg/blob/n8.0/libavformat/avc.c)。

这些参数来自阶段六复制的编码配置。`SetMediaInfo()` 只在本地准备序列头，当前发布流程没有发送 `onMetaData` 消息。

### 5.2 普通 AVC：每个 NAL 都需要自己的长度

`PushVideoFrame()` 保留 NAL 的顺序，把三字节或四字节的 Annex B 起始码换成四字节大端长度。长度包括 NAL 头，不计起始码和长度字段本身。

假设 F 的 `encodedFrame` 中只有 SPS、PPS 和一个 IDR 切片，`findNal()` 返回的三段长度依次为 25、5 和 59954 字节。发布器第一次遍历时记录各段的位置并计算总长，第二次遍历时写入长度和数据。

```text
媒体头    17 01 00 00 00
SPS       00 00 00 19 | 25 字节
PPS       00 00 00 05 | 5 字节
IDR       00 00 EA 32 | 59954 字节
负载总长  5 + (4 + 25) + (4 + 5) + (4 + 59954) = 60001 字节
```

看第二字节即可区分消息。F 以 `17 01` 开头，即使含有 SPS 和 PPS，仍是视频数据。单独构造的 AVC 配置以 `17 00` 开头。接下来三个字节是有符号的 `CompositionTime`，表示 `PTS - DTS`（毫秒），项目固定写 0。参见 [FFmpeg 的 FLV 封装实现](https://github.com/FFmpeg/FFmpeg/blob/n8.0/libavformat/flvenc.c)。

真实的 NAL 数量和长度随编码输出变化。若没有有效 NAL，或完整负载超过 24 位消息长度上限 `0xFFFFFF`，`PushVideoFrame()` 返回 `-1`。

### 5.3 如何区分配置消息和普通数据

| 提交内容 | 发送函数 | Message Type ID | 媒体负载开头（十六进制） |
| --- | --- | --- | --- |
| AVC 配置 | `SendVideoData` | 9 | `17 00` |
| 普通 AVC | `SendVideoData` | 9 | `17 01` 或 `27 01` |
| AAC 配置 | `SendAudioData` | 8 | `AF 00`，随后是 AudioSpecificConfig |
| 普通 AAC | `SendAudioData` | 8 | `AF 01`，随后是 raw AAC，省略 ADTS 头 |

例如，服务端依据消息类型 8 进入 `HandleAudio()`。负载首字节 `AF` 的高四位标明 AAC，第二字节区分配置与普通音频。实际采样率和声道配置要从 AudioSpecificConfig 读取。

### 5.4 配置和普通数据的时间戳从哪里来

B 给两份配置的时间戳都填 0。普通音视频消息使用发布器构造以来经过的毫秒数。F 的编码输入 PTS 为 0，视频消息的时间戳为 640 毫秒。在这条消息的时间轴上，解码时刻是 640 毫秒，呈现时刻为 `640 + 0 = 640` 毫秒。服务端给新播放器[补发配置](#late-join)时会另取时间戳。

## 6. 把一条视频消息拆成 Chunk

### 6.1 两个方向的块大小独立

`RtmpChunk` 的入站和出站块大小初值都是 128 字节。管理器先调用 `SetChunkSize(60000)`，连接构造时保存这个值。握手完成后，`RtmpConnection::SetChunkSize()` 才把出站块大小改成 60000 字节，并发出类型 1 的通知。

通知负载是四字节大端整数 `00 00 EA 60`。本端入站块大小仍是 128 字节，直到对端发来自己的 Set Chunk Size 通知才更新。

`HandleMessage()` 当前主要处理 AMF0 命令和 Set Chunk Size。其他控制消息的处理还不完整。

### 6.2 给 F 的 60001 字节负载分块

`SendVideoData()` 填写 `RtmpMessage` 后调用 `SendRtmpChunks()`。沿用 B 的流 ID 7，视频使用 CSID 5、类型 9。首块使用 fmt0，时间戳和消息长度按大端写入，Message Stream ID 按小端写入。

```text
05   | 00 02 80 | 00 EA 61 | 09   | 07 00 00 00 | 17 01 00 00 00 ...
首块    时间 640   长度 60001  视频    流 ID 7       负载的前 60000 字节
C5   | 最后 1 字节
续块    fmt3 与 CSID 5 合成 0xC5
```

块大小只限制负载。首块头占 12 字节，续块头占 1 字节，合计 `12 + 60000 + 1 + 1 = 60014` 字节。服务端收齐 60001 字节的负载后，才会把消息交给 `HandleVideo()`。

### 6.3 调用前后检查容量、长度与时间戳

`CreateChunk()` 先检查块大小、CSID、消息长度和输出容量。成功时，传入消息的 `length` 从 60001 减到 1，再到 0，函数返回 60014。调试时在调用前看原始负载长度，调用后看返回值。容量不足时返回 `-1`，输出缓冲区和 `length` 保持原值。

示例中的时间戳只需三个字节。如果 `_timestamp` 的低 32 位大于或等于 `0xFFFFFF`，24 位字段写 `FF FF FF`，首块和每个续块都会多出四字节扩展时间戳。

## 7. 从 B 的发送队列到 A 的播放连接

### 7.1 哪些步骤复制了字节

```text
视频输出 → PushVideo 直接传完整 Annex B 数据     ┐
音频输出 → PushAudio 复制到临时数组              ┘
  → 发布器复制编码数据，组成媒体负载 payload
  → RtmpMessage 共享持有 payload
  → CreateChunk 复制到独立 Chunk 数组
  → Send(buffer, size)
  → BufferWriter::Append 复制 shared_ptr 入队，与调用方共享同一块 Chunk 数组
  → 立即尝试发送，未写完的部分等套接字可写时续发
```

`CreateChunk()` 一次生成一条消息的所有 Chunk。F 虽然拆成两个块，在 B 的 `BufferWriter` 中只占一个待写项（`BufferWriter::Packet`）。若未立即写完，队列会继续持有这块数组。

### 7.2 命令、媒体与续发可能来自不同线程

| 行为 | 当前执行线程 |
| --- | --- |
| 调用 `OpenUrl()`、发送 C0+C1 | 处理创建流信令的调度线程 |
| 执行 RTMP 的 `OnRead()`，处理应答并发出后续命令 | RTMP 连接所属调度线程 |
| 编码后调用 `PushVideo()` 或 `PushAudio()` | 各自的编码工作线程 |
| TCP 可写事件续发 | RTMP 连接所属调度线程 |

<a id="late-join"></a>

### 7.3 A 中途加入，为什么收到的配置顺序和时间戳会变

ENET 的 [HandleVideo()](https://github.com/slimesq/ENET/blob/8d73e1a36839e120d000d29e8eaf1d9e916e1796/RtmpServer/RtmpConnection.cpp#L295-L328) 和 `HandleAudio()` 识别并缓存配置，再调用 [RtmpSession::SendMediaData()](https://github.com/slimesq/ENET/blob/8d73e1a36839e120d000d29e8eaf1d9e916e1796/RtmpServer/RtmpSession.cpp#L79-L114)。会话按 `/live/2` 找到 A 的播放连接。`AddSink()` 只登记连接，下一条媒体消息到达时才触发补发。

| 观察位置 | 看到的顺序和时间戳（毫秒） |
| --- | --- |
| B → ENET，首次提交 F | AVC 配置 `17 00`（0）→ AAC 配置 `AF 00`（0）→ F 的 `17 01`（640） |
| ENET → A，两份配置已缓存，A 恰在 F 到达前加入 | 先补发 AAC 配置（640）和 AVC 配置（640），再发送 F（640）。[阶段八](阶段08_拉流解码与画面声音输出学习讲义.md#playback-delay)沿用这种情况 |
| ENET → A，A 在 F 到达后加入，下一条消息为 `27 01`（680） | 先补发 AAC 配置（680）和 AVC 配置（680），跳过这帧视频。后续普通 AAC 也会被跳过，直到下一条标记为关键帧的 `17 01` 到达 |

会话缓存配置，补发时沿用触发分发的消息时间戳。已经发过的 F 不会回放。如果 A 在第一条 AVC 配置到达前就已登记，服务端可能先补发缓存的配置，再转发当前消息，让 A 收到两份相同的配置。

B 根据 NAL 类型 5 识别 IDR。ENET 的[播放连接](https://github.com/slimesq/ENET/blob/8d73e1a36839e120d000d29e8eaf1d9e916e1796/RtmpServer/RtmpConnection.cpp#L683-L743)已有 AVC 配置且还在等待关键帧时，按 [FLV 首字节](https://github.com/slimesq/ENET/blob/8d73e1a36839e120d000d29e8eaf1d9e916e1796/RtmpServer/RtmpConnection.cpp#L643-L648)判断是否转发。`is_playing_` 在判断前就已置位，跳过消息时函数也可能返回 `true`。要确认哪些消息实际提交了，需检查 `SendRtmpChunks()`。

## 8. 关闭连接后再次发布，哪些状态会保留

### 8.1 关闭时为什么没有发出 deleteStream

```text
RtmpPublisher::Close
  → DisConnect
  → TcpConnection::Close 先设 is_closed_=true
  → 关闭回调 OnClose 清除 is_publishing_
  → DeleteStream 组装小写 deleteStream 命令并设 START_DELETE_STREAM
  → SendInvokeMsg 因 IsClosed() 拒发，DeleteStream 返回 false
```

所以 B 虽然组装了 `deleteStream` 命令，却没有发出它。服务端观察到 TCP 断开后才清理会话。

第 3.2 节引用的 RTMP 规范在 Commands 第 4.2.3 节规定 `deleteStream` 无应答。`HandleOnStatus()` 仍处理服务端可能额外发来的 `NetStream.Unpublish.Success`。

### 8.2 再次推流时，谁重置发布状态

每次推流时，`RtmpPushManager::Init()` 都会新建发布器，重新初始化流路径和计时起点。新连接仍需等待发布应答和首个 IDR。如果复用原发布器再调用 `OpenUrl()`，`has_key_frame_` 会重置，计时起点却保持不变，`ParseRtmpUrl()` 还会把新路径追加到原 `stream_path_`。

## 9. 练习与核对

B 的 `CreateChunk()` 返回 60014 时，能确认 A 已收到 F 吗？沿着两段连接逐项核对。

- B → ENET。60014 只说明 B 已完成分块。还要检查 `Send()` 的返回值，以及 ENET 的 `HandleVideo()` 是否收到完整消息。
- ENET → A。先看 F 到达时 A 是否已加入会话，再检查服务端的 `SendRtmpChunks()` 和 A 的收包情况。若 A 加入较晚，按[第 7.3 节](#late-join)找下一条标记为关键帧的视频消息。

**[双端调试](阶段10_客户端与服务端接口对照学习讲义.md#session-setup)（选做）**　在 A 点击“开始远程”之前，先在 B 的 `HandleOnStatus()`、`SendVideoData()` 和 `SendAudioData()` 设置断点。

- 发布成功时，AMF 字段 `code` 对应的局部变量 `status` 应为 `NetStream.Publish.Start`。
- 两份配置都已准备好时，B 首次发送它们的时间戳应为 0，`payload.get()` 指向的前两个字节分别为 `17 00` 和 `AF 00`。再看下一条 `17 01` 的实际长度和时间戳。

---

[上一讲 · 06 采集与编码](阶段06_屏幕音频采集与编码学习讲义.md)  ·  [返回学习规划](项目学习规划.md#time-estimation)  ·  [下一讲 · 08 拉流、解码与播放](阶段08_拉流解码与画面声音输出学习讲义.md)
