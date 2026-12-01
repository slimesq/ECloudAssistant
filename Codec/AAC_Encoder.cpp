#include "AAC_Encoder.h"
#include "AudioEncoder.h"
#include <cstring>
#include <limits>

AACEncoder::AACEncoder()
{
    AAC_encoder_.reset(new AudioEncoder());
}

AACEncoder::~AACEncoder()
{
    Close();
}

bool AACEncoder::Open(int samplerate, int channels, int format, int bitrate_kbps)
{
    //初始化这个AAC编码
    if (AAC_encoder_->GetAVCodecContext())
    {
        //已经初始化完毕
        return false;
    }
    const qint64 bitrate{static_cast<qint64>(bitrate_kbps) * 1000};
    if (bitrate < 0 || bitrate > (std::numeric_limits<quint32>::max)())
    {
        return false;
    }

    AVConfig encoder_config{};
    encoder_config.audio.samplerate = samplerate;
    encoder_config.audio.channels = channels;
    encoder_config.audio.bitrate = static_cast<quint32>(bitrate);
    encoder_config.audio.format = (AVSampleFormat)format;
    //初始化这个编码器
    if (!AAC_encoder_->Open(encoder_config))
    {
        return false;
    }
    return true;
}

void AACEncoder::Close()
{
    channel_ = 0;
    bitrate_ = 0;
    samplerate_ = 0;
    format_ = AV_SAMPLE_FMT_NONE;
    if (AAC_encoder_)
    {
        AAC_encoder_->Close();
        AAC_encoder_.reset();
        AAC_encoder_ = nullptr;
    }
}

int AACEncoder::GetFrames()
{
    if (!AAC_encoder_->GetAVCodecContext())
    {
        return -1;
    }
    return AAC_encoder_->GetFrameSamples();
}

int AACEncoder::GetSpecificConfig(uint8_t* buf, int max_buf_size)
{
    auto const* const codecContext{this->AAC_encoder_ ? this->AAC_encoder_->GetAVCodecContext()
                                                     : nullptr};
    if (!buf || !codecContext || !codecContext->extradata)
    {
        return -1;
    }

    const auto size{codecContext->extradata_size};
    if (size <= 0 || size > max_buf_size)
    {
        return -1;
    }

    std::memcpy(buf, codecContext->extradata, size);
    return size;
}

AVPacketPtr AACEncoder::Encode(uint8_t const* pcm, int samples)
{
    //编码AAC
    //先要判断aac编码器是否存在
    if (!AAC_encoder_->GetAVCodecContext())
    {
        return nullptr;
    }
    return AAC_encoder_->Encode(pcm, samples);
}
