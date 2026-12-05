#include "VideoEncoder.h"
#include "VideoConvert.h"
#include <limits>

extern "C"
{
#include <libavutil/rational.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

VideoEncoder::VideoEncoder()
    : pts_(0),
      force_idr_(false),
      rgba_frame_(nullptr),
      h264_packet_(nullptr),
      converter_(nullptr)
{
    //创建AVframe avpacket
    rgba_frame_.reset(av_frame_alloc(), [](AVFrame* ptr) { av_frame_free(&ptr); });
    h264_packet_.reset(av_packet_alloc(), [](AVPacket* ptr) { av_packet_free(&ptr); });
}

VideoEncoder::~VideoEncoder()
{
    Close();
}

bool VideoEncoder::Open(AVConfig& video_config)
{
    //初始化
    if (is_initialized_)
    {
        Close();
    }

    config_ = video_config;

    //查找编码器H264
    codec_ = const_cast<AVCodec*>(avcodec_find_encoder(AV_CODEC_ID_H264));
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

    //配置上下文参数
    codecContext_->width = config_.video.width;
    codecContext_->height = config_.video.height;
    codecContext_->time_base = {1, (qint32)config_.video.framerate};  //帧率倒数
    codecContext_->framerate = {(qint32)config_.video.framerate, 1};
    codecContext_->gop_size = 30;
    codecContext_->max_b_frames = 0;  //降低延迟
    codecContext_->pix_fmt = AV_PIX_FMT_YUV420P;
    codecContext_->bit_rate = config_.video.bitrate;
    //还需要设置全局头
    codecContext_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    //还需要加上参数，降低编码延迟
    codecContext_->rc_min_rate = config_.video.bitrate;
    codecContext_->rc_max_rate = config_.video.bitrate;
    codecContext_->rc_buffer_size = config_.video.bitrate;
    //设置字典
    av_opt_set(codecContext_->priv_data, "tune", "zerolatency", 0);  //极速编码
    av_opt_set(codecContext_->priv_data, "preset", "ultrafast", 0);  //极速编码

    //打开编码器
    if (avcodec_open2(codecContext_, codec_, NULL) != 0)
    {
        Close();
        return false;
    }

    is_initialized_ = true;
    return true;
}

void VideoEncoder::Close()
{
    pts_ = 0;
    is_initialized_ = false;
    if (converter_)
    {
        converter_->Close();
        converter_.reset();
        converter_ = nullptr;
    }
}

AVPacketPtr VideoEncoder::Encode(
    quint8 const* data, quint32 width, quint32 height, quint32 data_size, qint64 pts)
{
    //开始编码
    if (!is_initialized_ || !data || width > (std::numeric_limits<int>::max)() ||
        height > (std::numeric_limits<int>::max)())
    {
        return nullptr;
    }

    const auto inputWidth = static_cast<int>(width);
    const auto inputHeight = static_cast<int>(height);
    const auto inputFormat = static_cast<AVPixelFormat>(config_.video.format);
    const int requiredSize = av_image_get_buffer_size(inputFormat, inputWidth, inputHeight, 1);
    if (requiredSize <= 0 || data_size < static_cast<quint32>(requiredSize))
    {
        return nullptr;
    }

    if (!converter_ || rgba_frame_->width != inputWidth || rgba_frame_->height != inputHeight)
    {
        converter_.reset(new VideoConverter());
        //初始化视频转换器
        if (!converter_->Open(inputWidth,
                              inputHeight,
                              inputFormat,
                              codecContext_->width,
                              codecContext_->height,
                              codecContext_->pix_fmt))
        {
            //初始化失败
            converter_.reset();
            converter_ = nullptr;
            return nullptr;
        }

        av_frame_unref(rgba_frame_.get());
        rgba_frame_->width = inputWidth;
        rgba_frame_->height = inputHeight;
        rgba_frame_->format = inputFormat;
        //获取内存
        if (av_frame_get_buffer(rgba_frame_.get(), 32) != 0)  //四字节rgba
        {
            converter_.reset();
            return nullptr;
        }
    }

    uint8_t* packedData[4]{};
    int packedStride[4]{};
    if (av_image_fill_arrays(packedData, packedStride, data, inputFormat, inputWidth, inputHeight, 1) < 0)
    {
        return nullptr;
    }
    const uint8_t* sourceData[4]{packedData[0], packedData[1], packedData[2], packedData[3]};
    av_image_copy(rgba_frame_->data, rgba_frame_->linesize, sourceData, packedStride,
                  inputFormat, inputWidth, inputHeight);

    //开始转换
    //准备输出
    AVFramePtr out_frame = nullptr;
    if (converter_->Convert(rgba_frame_, out_frame) <= 0)
    {
        return nullptr;
    }

    //更新out_frame参数
    out_frame->pts = pts >= 0 ? pts : this->pts_++;
    out_frame->pict_type = AV_PICTURE_TYPE_NONE;

    //再去编码
    if (avcodec_send_frame(codecContext_, out_frame.get()) < 0)
    {
        return nullptr;
    }
    //我们再去接收这个值
    int ret = avcodec_receive_packet(codecContext_, h264_packet_.get());
    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
    {
        return nullptr;
    }
    else if (ret < 0)
    {
        return nullptr;
    }
    return h264_packet_;
}
