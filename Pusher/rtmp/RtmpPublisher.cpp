#include "RtmpPublisher.h"
#include "H264Parser.h"
#include <cstring>
#include <vector>

std::shared_ptr<RtmpPublisher> RtmpPublisher::Create(EventLoop* loop)
{
    std::shared_ptr<RtmpPublisher> publisher(new RtmpPublisher(loop));
    return publisher;
}

RtmpPublisher::RtmpPublisher(EventLoop* event_loop) : event_loop_(event_loop)
{
}

RtmpPublisher::~RtmpPublisher()
{
}

int RtmpPublisher::SetMediaInfo(MediaInfo media_info)
{
    // 保存编码参数并组装序列头，由 PushVideoFrame() 在首个 IDR 帧前发送。
    // RTMP 音视频负载保留 FLV 的音频头或视频头，不含 11 字节的公共 Tag Header。
    media_info_ = media_info;

    // AAC 序列头 = AF 00（2 字节 AudioTagHeader）+ AudioSpecificConfig。
    if (media_info_.audio_codec_id == RTMP_CODEC_ID_AAC)
    {
        if (media_info_.audio_specific_config_size > 0)
        {
            aac_sequence_header_size_ = media_info_.audio_specific_config_size + 2;
            this->aac_sequence_header_.reset(new char[this->aac_sequence_header_size_],
                                             std::default_delete<char[]>{});
            uint8_t* data = (uint8_t*)aac_sequence_header_.get();
            data[0] = 0xAF;  // 与普通 AAC 帧共用该字节，各位含义见 PushAudioFrame()。
            data[1] = 0;     // AACPacketType 为 0，后面直接复制 AAC 编码器的 extradata。

            memcpy(data + 2,
                   media_info_.audio_specific_config.get(),
                   media_info_.audio_specific_config_size);
        }
        else
        {
            // 缺少解码配置时，禁用 AAC 帧发送。
            media_info_.audio_codec_id = 0;
        }
    }

    // AVC 序列头 = 17 00 00 00 00（5 字节 VideoTagHeader）+ AVCDecoderConfigurationRecord。
    if (media_info_.video_codec_id == RTMP_CODEC_ID_H264)
    {
        if (media_info_.sps_size > 0 && media_info_.pps_size > 0)
        {
            avc_sequence_header_.reset(new char[4096], std::default_delete<char[]>());
            uint8_t* data = (uint8_t*)avc_sequence_header_.get();
            uint32_t index = 0;

            data[index++] = 0x17;  // 序列头也使用 AVC 关键帧标记，实际 IDR 帧另发。
            data[index++] = 0;     // AVCPacketType 为 0，视频头后跟解码配置。

            // 序列头的 3 字节 CompositionTime 填 0。
            data[index++] = 0;
            data[index++] = 0;
            data[index++] = 0;

            // 配置记录以版本号 1 开始，跳过 SPS 的 NALU 头，复制 profile、兼容性和 level。
            data[index++] = 0x01;
            data[index++] = media_info_.sps.get()[1];
            data[index++] = media_info_.sps.get()[2];
            data[index++] = media_info_.sps.get()[3];
            // 低 2 位 lengthSizeMinusOne 为 3，视频帧中每个 NALU 的长度字段占 3 + 1 字节。
            data[index++] = 0xff;

            // 配置记录中的 SPS、PPS 各用 2 字节大端长度，数据均不含 Annex B 起始码。
            data[index++] = 0xE1;  // 低 5 位表示 SPS 数量为 1。
            data[index++] = media_info_.sps_size >> 8;
            data[index++] = media_info_.sps_size & 0xff;
            memcpy(data + index, media_info_.sps.get(), media_info_.sps_size);
            index += media_info_.sps_size;

            data[index++] = 0x01;  // PPS 数量为 1。
            data[index++] = media_info_.pps_size >> 8;
            data[index++] = media_info_.pps_size & 0xff;
            memcpy(data + index, media_info_.pps.get(), media_info_.pps_size);
            index += media_info_.pps_size;

            avc_sequence_header_size_ = index;
        }
    }
    return 0;
}

int RtmpPublisher::OpenUrl(std::string url, int msec)
{
    //打开url
    if (ParseRtmpUrl(url) != 0)
    {
        return -1;
    }

    if (rtmp_conn_)  //连接存在，我们就需要断开连接
    {
        std::shared_ptr<RtmpConnection> con = rtmp_conn_;
        rtmp_conn_ = nullptr;
        con->DisConnect();
    }

    //创建连接
    TcpSocket socket;
    socket.Create();
    if (!socket.Connect(ip_, port_))
    {
        socket.Close();
        return -1;
    }

    //创建rtmp_conn_
    rtmp_conn_.reset(new RtmpConnection(
        shared_from_this(), event_loop_->GetTaskScheduler().get(), socket.GetSocket()));
    this->has_key_frame_ = false;

    //连接成功，我们需要开始rtmp握手
    rtmp_conn_->Handshake();
    return 0;
}

int RtmpPublisher::PushVideoFrame(uint8_t const* _data, uint32_t _size)
{
    // 连接或数据无效时返回错误，等待发布确认期间跳过当前帧。
    if (!this->rtmp_conn_ || this->rtmp_conn_->IsClosed() || !_data || _size == 0)
    {
        return -1;
    }
    if (!this->rtmp_conn_->IsPublishing())
    {
        return 0;
    }

    // 视频帧负载 = 5 字节 VideoTagHeader + 一个或多个 [4 字节长度 + NALU]。
    std::vector<H264Parser::Nal> nals;
    uint64_t payloadSize{5};
    bool isKeyFrame{false};
    auto const* const end{_data + _size};
    for (auto const* next{_data}; next < end;)
    {
        auto const nal{H264Parser::findNal(next, static_cast<uint32_t>(end - next))};
        if (!nal.first)
        {
            break;
        }
        nals.push_back(nal);
        isKeyFrame |= (*nal.first & 0x1f) == 5;  // 任一 NALU 为 IDR 切片即判为关键帧。
        payloadSize += 4 + static_cast<uint64_t>(nal.second - nal.first);
        next = nal.second;
    }

    // RTMP 消息长度字段只有 24 位。
    if (nals.empty() || payloadSize > 0xffffff)
    {
        return -1;
    }

    // 开始或恢复推流时，等待首个 IDR 帧。
    const bool firstKeyFrame{this->media_info_.video_codec_id == RTMP_CODEC_ID_H264 &&
                             !this->has_key_frame_};
    if (firstKeyFrame)
    {
        if (!isKeyFrame)
        {
            return 0;
        }

        // 先以时间戳 0 分别提交 AVC 序列头和可选的 AAC 序列头，再提交当前 IDR 帧。
        if (!rtmp_conn_->SendVideoData(0, avc_sequence_header_, avc_sequence_header_size_) ||
            (aac_sequence_header_size_ > 0 &&
             !rtmp_conn_->SendAudioData(0, aac_sequence_header_, aac_sequence_header_size_)))
        {
            return -1;
        }
    }

    auto const size{static_cast<uint32_t>(payloadSize)};
    std::shared_ptr<char> payload{new char[size], std::default_delete<char[]>{}};
    auto* const body{payload.get()};

    // VideoTagHeader 的字节 0 分为两部分。
    // 高 4 位是 FrameType，1 表示关键帧，2 表示帧间帧。
    // 低 4 位是 CodecID，7 表示 H.264（AVC）。
    body[0] = isKeyFrame ? 0x17 : 0x27;

    // 字节 1 为 AVCPacketType，0 表示 AVC 序列头，1 表示 NALU 数据，2 表示序列结束。
    body[1] = 1;

    // 字节 2～4 为 CompositionTime，以有符号 24 位大端整数记录 PTS - DTS（毫秒）。
    // 本项目禁用 B 帧，显示时间戳 PTS 与解码时间戳 DTS 相同，故填 0。
    WriteUint24BE(body + 2, 0);

    // 用 4 字节大端长度替换每个 NALU 的 Annex B 起始码，与序列头声明的长度字段一致。
    auto* output{body + 5};
    for (auto const& nal : nals)
    {
        auto const length{static_cast<uint32_t>(nal.second - nal.first)};
        WriteUint32BE(output, length);
        std::memcpy(output + 4, nal.first, length);
        output += 4 + length;
    }

    // 按毫秒时间戳提交视频帧，失败后等下一个 IDR 帧重发序列头。
    if (!rtmp_conn_->SendVideoData(timestamp_.Elapsed(), payload, size))
    {
        has_key_frame_ = false;
        return -1;
    }
    if (firstKeyFrame)
    {
        // 首个 IDR 帧提交成功后，PushAudioFrame() 才能发送普通 AAC 帧。
        this->has_key_frame_ = true;
    }
    return 0;
}

int RtmpPublisher::PushAudioFrame(uint8_t* data, uint32_t size)
{
    // 连接无效或音频帧长度为 0 时返回错误。
    if (rtmp_conn_ == nullptr || rtmp_conn_->IsClosed() || size <= 0)
    {
        return -1;
    }

    // 等待首个 IDR 帧或发送队列积压时，跳过当前 AAC 帧。
    if (CanSendMedia() && this->media_info_.audio_codec_id == RTMP_CODEC_ID_AAC &&
        this->has_key_frame_)
    {
        uint64_t timestamp = timestamp_.Elapsed();  // 与视频共用毫秒时钟。
        uint32_t play_size = size + 2;
        std::shared_ptr<char> payload(new char[size + 2], std::default_delete<char[]>());

        // 音频帧负载 = AF 01（2 字节 AudioTagHeader）+ 原始 AAC 帧。
        // AudioTagHeader 的字节 0 为 0xAF，从高位到低位依次为 1010 | 11 | 1 | 1。
        // bit 7～4 是 SoundFormat，1010（十进制 10）表示 AAC。
        // bit 3～2 是 SoundRate，11 表示 44 kHz。
        // bit 1 是 SoundSize，1 表示 16 位，仅对未压缩音频有意义。
        // bit 0 是 SoundType，1 表示双声道。
        // AAC 的实际采样率和声道数以序列头中的 AudioSpecificConfig 为准。
        payload.get()[0] = 0xAF;

        // 字节 1 为 AACPacketType，0 表示 AAC 序列头，1 表示原始 AAC 帧。
        payload.get()[1] = 1;

        memcpy(payload.get() + 2, data, size);
        rtmp_conn_->SendAudioData(timestamp, payload, play_size);
    }
    return 0;
}

void RtmpPublisher::Close()
{
    if (rtmp_conn_)
    {
        std::shared_ptr<RtmpConnection> con = rtmp_conn_;
        rtmp_conn_ = nullptr;
        con->DisConnect();
        has_key_frame_ = false;
    }
}

bool RtmpPublisher::IsConnected()
{
    if (rtmp_conn_)
    {
        return (!rtmp_conn_->IsClosed());
    }
    return false;
}

bool RtmpPublisher::CanSendMedia() const
{
    // RTMP 已入队的消息保持原有顺序，积压时跳过后续采样。
    constexpr uint32_t maxPendingWrites = 3;
    return rtmp_conn_ && rtmp_conn_->IsPublishing() && !rtmp_conn_->IsClosed() &&
           rtmp_conn_->PendingWrites() < maxPendingWrites;
}
