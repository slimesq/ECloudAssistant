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
    // 保存编码参数，共享持有 SPS、PPS 和 AAC 配置。
    media_info_ = media_info;

    // 准备 AAC 序列头，由 2 字节 FLV 音频头和 AudioSpecificConfig 组成。
    if (media_info_.audio_codec_id == RTMP_CODEC_ID_AAC)
    {
        if (media_info_.audio_specific_config_size > 0)
        {
            aac_sequence_header_size_ = media_info_.audio_specific_config_size + 2;
            this->aac_sequence_header_.reset(new char[this->aac_sequence_header_size_],
                                             std::default_delete<char[]>{});
            uint8_t* data = (uint8_t*)aac_sequence_header_.get();
            data[0] = 0xAF;  // FLV 音频头，高 4 位表示 AAC。
            data[1] = 0;     // AACPacketType 为 0，表示序列头。

            memcpy(data + 2,
                   media_info_.audio_specific_config.get(),
                   media_info_.audio_specific_config_size);
        }
        else
        {
            // 缺少 AudioSpecificConfig，将音频编码 ID 置 0。
            media_info_.audio_codec_id = 0;
        }
    }

    // 准备 AVC 序列头，由 5 字节 FLV 视频头和 AVCDecoderConfigurationRecord 组成。
    if (media_info_.video_codec_id == RTMP_CODEC_ID_H264)
    {
        if (media_info_.sps_size > 0 && media_info_.pps_size > 0)
        {
            avc_sequence_header_.reset(new char[4096], std::default_delete<char[]>());
            uint8_t* data = (uint8_t*)avc_sequence_header_.get();
            uint32_t index = 0;

            data[index++] = 0x17;  // 高 4 位标记关键帧，低 4 位表示 AVC。
            data[index++] = 0;     // AVCPacketType 为 0，表示序列头。

            // 序列头的 3 字节 CompositionTime 填 0。
            data[index++] = 0;
            data[index++] = 0;
            data[index++] = 0;

            // 配置记录版本为 1，接着从 SPS 复制 profile、兼容性和 level。
            data[index++] = 0x01;
            data[index++] = media_info_.sps.get()[1];
            data[index++] = media_info_.sps.get()[2];
            data[index++] = media_info_.sps.get()[3];
            data[index++] = 0xff;  // 低 2 位为 3，后续每个 NALU 的长度字段占 4 字节。

            // 0xE1 的低 5 位表示 1 个 SPS，随后写入 2 字节大端长度和 SPS 数据。
            data[index++] = 0xE1;
            data[index++] = media_info_.sps_size >> 8;
            data[index++] = media_info_.sps_size & 0xff;
            memcpy(data + index, media_info_.sps.get(), media_info_.sps_size);
            index += media_info_.sps_size;

            // 写入 1 个 PPS、2 字节大端长度和 PPS 数据。
            data[index++] = 0x01;
            data[index++] = media_info_.pps_size >> 8;
            data[index++] = media_info_.pps_size & 0xff;
            memcpy(data + index, media_info_.pps.get(), media_info_.pps_size);
            index += media_info_.pps_size;

            avc_sequence_header_size_ = index;
        }
    }
    // 序列头由 PushVideoFrame() 在首个关键帧前发送。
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

    // 遍历 Annex B 数据，记录各 NAL 的范围并计算封装后的总长度。
    std::vector<H264Parser::Nal> nals;
    uint64_t payloadSize{5};  // FLV 视频头、AVCPacketType、CompositionTime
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
        isKeyFrame |= (*nal.first & 0x1f) == 5;  // 任一 NAL 为 IDR 切片即判为关键帧。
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

        // 在 IDR 帧前依次发送 AVC 序列头和可选的 AAC 序列头。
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
    body[0] = isKeyFrame ? 0x17 : 0x27;  // 高 4 位标记帧类型，低 4 位为 AVC。
    body[1] = 1;                         // AVCPacketType 为 1，表示 NALU 数据。
    WriteUint24BE(body + 2, 0);          // 无 B 帧，PTS 与 DTS 的差值为 0。

    // 用 4 字节大端长度替换每个 NAL 的起始码。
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
        // 首个 IDR 帧提交成功后，允许发送普通 AAC 帧。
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

    // 首个视频关键帧提交成功后才发送 AAC 帧，发送队列积压时跳过当前帧。
    if (CanSendMedia() && this->media_info_.audio_codec_id == RTMP_CODEC_ID_AAC &&
        this->has_key_frame_)
    {
        uint64_t timestamp = timestamp_.Elapsed();  // 与视频共用毫秒时钟。
        uint32_t play_size = size + 2;
        std::shared_ptr<char> payload(new char[size + 2], std::default_delete<char[]>());

        // 在 AAC 帧前添加 2 字节的 FLV 音频头。
        payload.get()[0] = 0xAF;  // 高 4 位为 10，表示 AAC。
        payload.get()[1] = 1;     // AACPacketType 为 1，表示原始 AAC 帧。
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
