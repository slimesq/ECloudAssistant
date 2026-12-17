#include "AudioEncoder.h"
#include "Audio_Resampler.h"

AudioEncoder::AudioEncoder() : audio_resampler_(nullptr)
{
}

AudioEncoder::~AudioEncoder()
{
    Close();
}

bool AudioEncoder::Open(AVConfig& config)
{
    // PCM 从单个缓冲区复制到 data[0]，只接收交错格式。
    if (is_initialized_ || av_sample_fmt_is_planar(config.audio.format))
    {
        return false;
    }

    config_ = config;
    //创建编码器
    codec_ = const_cast<AVCodec*>(avcodec_find_encoder(AV_CODEC_ID_AAC));
    if (!codec_)
    {
        Close();
        return false;
    }

    //创建编码器上下文
    codecContext_ = avcodec_alloc_context3(codec_);
    if (!codecContext_)
    {
        Close();
        return false;
    }

    //设置编码器上下文参数
    codecContext_->sample_rate = config.audio.samplerate;
    codecContext_->sample_fmt = AV_SAMPLE_FMT_FLTP;
    av_channel_layout_default(&codecContext_->ch_layout, config.audio.channels);
    codecContext_->bit_rate = config.audio.bitrate;
    //获取全局的AAC头部
    codecContext_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    //打开编码器
    if (avcodec_open2(codecContext_, codec_, NULL) != 0)
    {
        Close();
        return false;
    }

    //创建重采样对象
    audio_resampler_.reset(new AudioResampler());
    //初始化这个重采样对象 将格式转为AV_SAMPLE_FMT_FLTP
    if (!audio_resampler_->Open(config.audio.samplerate,
                                config.audio.channels,
                                config.audio.format,
                                config.audio.samplerate,
                                config.audio.channels,
                                AV_SAMPLE_FMT_FLTP))
    {
        Close();
        return false;
    }

    is_initialized_ = true;
    return true;
}

void AudioEncoder::Close()
{
    this->audio_resampler_.reset();
    avcodec_free_context(&this->codecContext_);
    this->is_initialized_ = false;
    this->pts_ = 0;
}

uint32_t AudioEncoder::GetSamplesPerFrame() const noexcept
{
    // 一帧音频中每个声道的采样点数。
    return this->is_initialized_ ? this->codecContext_->frame_size : 0;
}

AVPacketPtr AudioEncoder::Encode(uint8_t const* pcm, int samples)
{
    if (!this->is_initialized_ || !pcm || samples <= 0)
    {
        return nullptr;
    }
    AVFramePtr in_frame(av_frame_alloc(), [](AVFrame* ptr) { av_frame_free(&ptr); });
    if (!in_frame || av_channel_layout_copy(&in_frame->ch_layout, &codecContext_->ch_layout) < 0)
    {
        return nullptr;
    }
    in_frame->sample_rate = codecContext_->sample_rate;
    in_frame->format = this->config_.audio.format;
    in_frame->nb_samples = samples;
    in_frame->pts = av_rescale_q(pts_, {1, codecContext_->sample_rate}, codecContext_->time_base);

    //创建内存
    if (av_frame_get_buffer(in_frame.get(), 0) < 0)
    {
        return nullptr;
    }

    // 每个声道的单个样本占用的字节数。
    int bytes_per_samples = av_get_bytes_per_sample(config_.audio.format);
    if (bytes_per_samples == 0)
    {
        return nullptr;
    }

    //接下来开始拷贝内存 pcm->in_frame
    memcpy(in_frame->data[0], pcm, bytes_per_samples * in_frame->ch_layout.nb_channels * samples);

    //在开始重采样
    AVFramePtr fltp_frame = nullptr;
    if (audio_resampler_->Convert(in_frame, fltp_frame) <= 0)
    {
        return nullptr;
    }

    //我们开始编码数据
    int ret = avcodec_send_frame(codecContext_, fltp_frame.get());
    if (ret != 0)
    {
        return nullptr;
    }

    this->pts_ += samples;
    AVPacketPtr av_packet(av_packet_alloc(), [](AVPacket* ptr) { av_packet_free(&ptr); });
    if (!av_packet || avcodec_receive_packet(codecContext_, av_packet.get()) < 0)
    {
        return nullptr;
    }
    //接收成功
    return av_packet;
}
