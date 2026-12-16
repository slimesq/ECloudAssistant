#include "AAC_Decoder.h"
#include "Audio_Resampler.h"

AAC_Decoder::AAC_Decoder(AVContext* ac, QObject* parent) : QThread(parent), avContext_(ac)
{
    audioResampler_.reset(new AudioResampler());
}

AAC_Decoder::~AAC_Decoder()
{
    Close();
}

int AAC_Decoder::Open(AVCodecParameters const* codecParameters)
{
    //初始化解码器，通过codecParameters解码参数来去初始化
    if (is_initial_ || !codecParameters)
    {
        return -1;
    }

    //创建解码器
    codec_ = const_cast<AVCodec*>(avcodec_find_decoder(codecParameters->codec_id));
    if (!codec_)
    {
        return -1;
    }

    //我们去创建一个解码器上下文
    codecCtx_ = avcodec_alloc_context3(codec_);
    //复制这个解码器参数 codecParameters->codecCtx_
    if (!codecCtx_ || avcodec_parameters_to_context(codecCtx_, codecParameters) < 0)  //赋值失败
    {
        avcodec_free_context(&this->codecCtx_);
        return -1;
    }
    codecCtx_->flags2 |= AV_CODEC_FLAG2_FAST;
    //打开解码器
    if (avcodec_open2(codecCtx_, codec_, nullptr) != 0)
    {
        avcodec_free_context(&this->codecCtx_);
        return -1;
    }

    //初始化这个重采样
    avContext_->audio_channels_layout = AV_CH_LAYOUT_STEREO;  //立体声
    avContext_->audio_fmt = AV_SAMPLE_FMT_S16;
    avContext_->audio_sample_rate = 44100;
    //打开这个重采样
    if (!audioResampler_->Open(codecCtx_->sample_rate,
                               codecCtx_->ch_layout.nb_channels,
                               codecCtx_->sample_fmt,
                               44100,
                               2,
                               AV_SAMPLE_FMT_S16))
    {
        avcodec_free_context(&this->codecCtx_);
        return -1;
    }
    is_initial_ = true;
    //启动线程开始解码
    start();
    return 0;
}

void AAC_Decoder::Close()
{
    this->quit_ = true;
    this->wait();
}

void AAC_Decoder::run()
{
    //解码线程
    int ret = -1;
    //准备这个avpacket
    AVPacketPtr pkt = nullptr;
    //输出帧
    AVFramePtr outframe = nullptr;  //重采样之后的音频帧
    AVFramePtr pFrame =
        AVFramePtr(av_frame_alloc(), [](AVFrame* p) { av_frame_free(&p); });  //解码帧
    while (!quit_ && pFrame)
    {
        if (!pkt && !this->audio_queue_.pop(pkt))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        // EAGAIN 时先取出已有帧，下一轮重试原包。
        auto const result{avcodec_send_packet(this->codecCtx_, pkt.get())};
        if (result != AVERROR(EAGAIN))
        {
            pkt.reset();
            if (result == AVERROR_INVALIDDATA)
            {
                continue;
            }
            if (result < 0)
            {
                break;
            }
        }
        while (true)
        {
            ret = avcodec_receive_frame(codecCtx_, pFrame.get());
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_INVALIDDATA)
            {
                break;
            }
            else if (ret < 0)
            {
                return;
            }
            else
            {
                //处理帧
                //须要重采样
                if (this->audioResampler_->Convert(pFrame, outframe) > 0)
                {
                    //重采样成功
                    if (outframe)
                    {
                        avContext_->audio_queue_.push(outframe);
                    }
                }
                //再将帧数据填充到
            }
        }
    }
}
