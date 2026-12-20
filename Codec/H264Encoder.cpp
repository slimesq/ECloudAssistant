#include "H264Encoder.h"
#include "VideoEncoder.h"

H264Encoder::H264Encoder() : config_{}, h264_encoder_(nullptr)
{
    h264_encoder_.reset(new VideoEncoder());
}

H264Encoder::~H264Encoder()
{
    Close();
}

bool H264Encoder::Open(qint32 width, qint32 height, qint32 framerate, qint32 bitrate, qint32 format)
{
    //初始化编码器
    config_.video.width = width;
    config_.video.height = height;
    config_.video.framerate = framerate;
    config_.video.bitrate = bitrate * 1000;
    config_.video.gop = (framerate + 1) / 2;
    config_.video.format = (AVPixelFormat)format;
    return h264_encoder_->Open(config_);
}

void H264Encoder::Close()
{
    h264_encoder_->Close();
}

qint32 H264Encoder::Encode(quint8* rgba_buffer,
                           quint32 width,
                           quint32 height,
                           quint32 size,
                           std::vector<quint8>& out_frame)
{
    AVPacketPtr pkt = h264_encoder_->Encode(rgba_buffer, width, height, size);
    if (!pkt || pkt->size <= 0)
    {
        out_frame.clear();
        return -1;
    }

    out_frame.assign(pkt->data, pkt->data + pkt->size);
    return pkt->size;
}

qint32 H264Encoder::GetSequenceParams(quint8* out_buffer, qint32 out_buffer_size)
{
    auto const* context{this->h264_encoder_->GetAVCodecContext()};
    if (!out_buffer || !context || !context->extradata)
    {
        return -1;
    }
    auto const size{context->extradata_size};
    if (size <= 0 || size > out_buffer_size)
    {
        return -1;
    }
    memcpy(out_buffer, context->extradata, size);
    return size;
}
