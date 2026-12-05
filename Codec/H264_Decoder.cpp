#include "H264_Decoder.h"
#include "VideoConvert.h"
#include <utility>

H264_Decoder::H264_Decoder(AVContext* ac, QObject* parent) : QThread(parent), avContext_(ac)
{
    videoConver_.reset(new VideoConverter());
    yuv_frame_ = AVFramePtr(av_frame_alloc(), [](AVFrame* p) { av_frame_free(&p); });
}

H264_Decoder::~H264_Decoder()
{
    Close();
}

int H264_Decoder::Open(AVCodecParameters const* codecParameters)
{
    //i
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

    //创建解码器上下文
    codecCtx_ = avcodec_alloc_context3(codec_);
    //复制解码器参数到上下文
    if (avcodec_parameters_to_context(codecCtx_, codecParameters) < 0)
    {
        return -1;
    }

    //设置加速属性
    codecCtx_->flags |= AV_CODEC_FLAG2_FAST;

    //打开解码器
    if (avcodec_open2(codecCtx_, codec_, nullptr) != 0)
    {
        return -1;
    }

    //更新这个上下文
    avContext_->video_width = codecCtx_->width;
    avContext_->video_height = codecCtx_->height;
    avContext_->video_fmt = AV_PIX_FMT_YUV420P;

    //初始化视频转换器
    if (!videoConver_->Open(codecCtx_->width,
                            codecCtx_->height,
                            codecCtx_->pix_fmt,
                            codecCtx_->width,
                            codecCtx_->height,
                            AV_PIX_FMT_YUV420P))
    {
        return -1;
    }
    is_initial_ = true;
    //开始解码
    start();
    return 0;
}

void H264_Decoder::Close()
{
    quit_ = true;
    if (isRunning())
    {
        this->quit();
        this->wait();
    }
}

bool H264_Decoder::isFull()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return packets_.size() >= maxQueuedPackets;
}

void H264_Decoder::put_packet(AVPacketPtr packet)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (packets_.size() >= maxQueuedPackets)
    {
        packets_.clear();
        waitingForKeyFrame_ = true;
    }
    // 丢弃积压后，预测帧缺少参考帧，必须等到下一个关键帧才能恢复解码。
    if (waitingForKeyFrame_ && (!packet || !(packet->flags & AV_PKT_FLAG_KEY)))
    {
        return;
    }
    packets_.push_back({std::move(packet), waitingForKeyFrame_});
    waitingForKeyFrame_ = false;
}

bool H264_Decoder::takePacket(QueuedPacket& next)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (packets_.empty())
    {
        return false;
    }
    next = std::move(packets_.front());
    packets_.pop_front();
    return true;
}

void H264_Decoder::run()
{
    //解码线程
    QueuedPacket next;
    while (!quit_ && videoConver_)
    {
        if (!takePacket(next))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        if (next.flushBeforeDecode)
        {
            avcodec_flush_buffers(codecCtx_);
        }
        if (avcodec_send_packet(codecCtx_, next.packet.get()))
        {
            //如果是不为0，erro
            break;
        }
        int ret = 0;
        while (ret >= 0)
        {
            //开始接收frame
            ret = avcodec_receive_frame(codecCtx_, yuv_frame_.get());
            if (ret < 0)
            {
                break;
            }
            //转换视频帧
            AVFramePtr outFrame = nullptr;
            if (this->videoConver_->Convert(this->yuv_frame_, outFrame) > 0)
            {
                if (outFrame)
                {
                    //添加这个帧到帧队列
                    avContext_->video_queue_.push(outFrame);
                }
            }
        }
    }
}
