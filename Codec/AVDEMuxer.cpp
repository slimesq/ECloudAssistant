#include "AVDEMuxer.h"
#include "H264_Decoder.h"
#include "AAC_Decoder.h"

AVDEMuxer::AVDEMuxer(AVContext* ac) : avContext_(ac), avDict_(nullptr), readthread_(nullptr)
{
    aacDecoder_.reset(new AAC_Decoder(avContext_));
    h264Decoder_.reset(new H264_Decoder(avContext_));
    //设置字典
    //    av_dict_set(&avDict_,"stimeout","1000000",0);
    //    av_dict_set(&avDict_,"analyzeduration","0",0);//设为0可以快速播放
    //    av_dict_set(&avDict_,"fflags","nobuffer",0);//可以快速播放
    //    av_dict_set(&avDict_,"flags","low_delay",0);//无延迟
    //    av_dict_set(&avDict_,"tune","zerolatency",0);//零延迟

    av_dict_set(&avDict_, "stimeout", "1000000", 0);
    av_dict_set(&avDict_, "analyzeduration", "0", 0);
    av_dict_set(&avDict_, "max_analyze_duration", "10", 0);
    av_dict_set(&avDict_, "fflags", "nobuffer", 0);
    av_dict_set(&avDict_, "flags", "low_delay", 0);
    av_dict_set(&avDict_, "tune", "zerolatency", 0);
    av_dict_set(&avDict_, "reconnect", "0", 0);
    av_dict_set(&avDict_, "reconnect_streamed", "0", 0);
    av_dict_set(&avDict_, "reconnect_delay_max", "5", 0);

    //创建这个封装格式上下文
    pFormatCtx_ = avformat_alloc_context();
    //设置参数
    pFormatCtx_->max_ts_probe = 50;
    pFormatCtx_->probesize = 500000;
    pFormatCtx_->interrupt_callback.callback = InterruptFunction;  //通过这个回调函数来去退出
    pFormatCtx_->interrupt_callback.opaque = this;
    pFormatCtx_->flags |= AVFMT_FLAG_DISCARD_CORRUPT;  //加速
}

AVDEMuxer::~AVDEMuxer()
{
    Close();
}

bool AVDEMuxer::Open(std::string const& path)
{
    //启动线程去查询流消息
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
            readthread_ = nullptr;
        }
    }
    av_dict_free(&this->avDict_);
    //释放这个封装格式上下文
    if (pFormatCtx_)
    {
        avformat_close_input(&pFormatCtx_);
        pFormatCtx_ = nullptr;
    }
}

void AVDEMuxer::FetchStream(std::string const& path)
{
    bool ret = true;
    //读流信息
    //返回这个流查询结果
    if (streamCb_)
    {
        ret = FetchStreamInfo(path);
        streamCb_(ret);
    }
    if (!ret)
    {
        return;
    }
    //如果这个结果为true就是有流信息，我们开始读取数据；
    AVPacketPtr packet = nullptr;
    while (!quit_ && pFormatCtx_)
    {
        packet = AVPacketPtr(av_packet_alloc(), [](AVPacket* p) { av_packet_free(&p); });
        //在开始读取
        int r = av_read_frame(pFormatCtx_, packet.get());
        if (r == 0)  //读取成功
        {
            if (packet->stream_index == videoIndex)  //h264数据包
            {
                //将数据传到这个264解码器队列中
                h264Decoder_->put_packet(packet);
            }
            else if (packet->stream_index == audioIndex)
            {
                //将数据传到AAC解码器队列
                aacDecoder_->put_packet(packet);
            }
            else
            {
                //释放包
                av_packet_unref(packet.get());
            }
        }
        else
        {
            av_packet_unref(packet.get());
            break;
        }
    }
}

bool AVDEMuxer::FetchStreamInfo(std::string const& path)
{
    //获取流信息
    if (avformat_open_input(&pFormatCtx_, path.c_str(), nullptr, &avDict_) != 0)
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
            //更新视频流索引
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
            h264Decoder_.reset();
            h264Decoder_ = nullptr;
            return false;
        }
    }
    if (audioIndex != -1)  //存在音频
    {
        //初始化音频解码器
        if (aacDecoder_->Open(pFormatCtx_->streams[audioIndex]->codecpar) != 0)
        {
            aacDecoder_.reset();
            aacDecoder_ = nullptr;
            return false;
        }
    }
    return true;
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
