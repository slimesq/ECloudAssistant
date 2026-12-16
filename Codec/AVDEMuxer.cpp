#include "AVDEMuxer.h"
#include "H264_Decoder.h"
#include "AAC_Decoder.h"
#include <chrono>

AVDEMuxer::AVDEMuxer(AVContext* ac) : avContext_(ac)
{
    aacDecoder_.reset(new AAC_Decoder(avContext_));
    h264Decoder_.reset(new H264_Decoder(avContext_));
    pFormatCtx_ = avformat_alloc_context();
    if (!pFormatCtx_)
    {
        return;
    }
    pFormatCtx_->probesize = 500'000;
    pFormatCtx_->interrupt_callback.callback = InterruptFunction;
    pFormatCtx_->interrupt_callback.opaque = this;
    pFormatCtx_->flags |= AVFMT_FLAG_DISCARD_CORRUPT;
}

AVDEMuxer::~AVDEMuxer()
{
    Close();
}

bool AVDEMuxer::Open(std::string const& path)
{
    if (this->readthread_ || !this->pFormatCtx_)
    {
        return false;
    }
    readthread_.reset(new std::thread([this, path]() { this->FetchStream(path); }));
    return true;
}

void AVDEMuxer::Close()
{
    //将退出标志置为true;
    quit_ = true;
    //回收线程资源
    if (readthread_)
    {
        if (readthread_->joinable())
        {
            readthread_->join();
            readthread_.reset();
        }
    }
    //释放这个封装格式上下文
    if (pFormatCtx_)
    {
        avformat_close_input(&pFormatCtx_);
    }
}

void AVDEMuxer::FetchStream(std::string const& path)
{
    bool const ret{this->FetchStreamInfo(path)};
    if (streamCb_)
    {
        streamCb_(ret);
    }
    if (!ret)
    {
        return;
    }
    while (!quit_ && pFormatCtx_)
    {
        AVPacketPtr packet{av_packet_alloc(), [](AVPacket* p) { av_packet_free(&p); }};
        if (!packet)
        {
            break;
        }
        int r = av_read_frame(pFormatCtx_, packet.get());
        if (r == 0)  //读取成功
        {
            // 解码线程因错误退出后，不再向无人消费的队列写入。
            if (packet->stream_index == videoIndex && h264Decoder_->isRunning())
            {
                //将数据传到这个264解码器队列中
                h264Decoder_->put_packet(packet);
            }
            else if (packet->stream_index == audioIndex && aacDecoder_->isRunning())
            {
                //将数据传到AAC解码器队列
                aacDecoder_->put_packet(packet);
            }
        }
        else if (r == AVERROR(EAGAIN))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        else
        {
            break;
        }
    }
}

bool AVDEMuxer::FetchStreamInfo(std::string const& path)
{
    if (!pFormatCtx_)
    {
        return false;
    }
    if (path.rfind("rtmp://", 0) == 0)
    {
        // 播放不依赖估算帧率。保留探测读入的包，包括首个关键帧。
        pFormatCtx_->fps_probe_size = 0;
    }
    if (avformat_open_input(&pFormatCtx_, path.c_str(), nullptr, nullptr) != 0)
    {
        return false;
    }
    //查询流信息
    if (avformat_find_stream_info(pFormatCtx_, nullptr) < 0)  //查询失败
    {
        return false;
    }
    //遍历流
    for (int i = 0; i < pFormatCtx_->nb_streams; i++)
    {
        if (pFormatCtx_->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
        {
            //更新视频流索引
            videoIndex = i;
            //时长
            avContext_->videoDuration =
                pFormatCtx_->streams[i]->duration * av_q2d(pFormatCtx_->streams[i]->time_base);
        }
        else if (pFormatCtx_->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
        {
            //更新音频流索引
            audioIndex = i;
            //时长
            avContext_->audioDuration =
                pFormatCtx_->streams[i]->duration * av_q2d(pFormatCtx_->streams[i]->time_base);
        }
    }

    if (videoIndex != -1)  //存在视频流
    {
        //初始化视频解码器
        if (h264Decoder_->Open(pFormatCtx_->streams[videoIndex]->codecpar) != 0)
        {
            return false;
        }
    }
    if (audioIndex != -1)  //存在音频
    {
        //初始化音频解码器
        if (aacDecoder_->Open(pFormatCtx_->streams[audioIndex]->codecpar) != 0)
        {
            if (videoIndex != -1)
            {
                this->h264Decoder_->Close();
            }
            return false;
        }
    }
    return videoIndex != -1 || audioIndex != -1;
}

double AVDEMuxer::audioDuration()
{
    //音频时长
    return avContext_->audioDuration;
}

double AVDEMuxer::videoDuration()
{
    return avContext_->videoDuration;
}

int AVDEMuxer::InterruptFunction(void* arg)
{
    //退出标志
    AVDEMuxer* thiz = (AVDEMuxer*)arg;
    return thiz->quit_;  //0 false 1 true;
}
