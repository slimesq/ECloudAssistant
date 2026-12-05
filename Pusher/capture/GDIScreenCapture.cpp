#include "GDIScreenCapture.h"
//添加ffmpeg头文件
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavdevice/avdevice.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#include <QDebug>
#include <chrono>
#include <thread>
#include <utility>
#include <windows.h>

GDIScreenCapture::GDIScreenCapture()
    : stop_(false),
      is_initialized_(false),
      frame_size_(0),
      rgba_frame_(nullptr),
      width_(0),
      height_(0),
      video_index_(-1),
      framerate_(25),
      input_format_(nullptr),
      codec_context_(nullptr),
      format_context_(nullptr),
      av_frame_(nullptr),
      av_packet_(nullptr)
{
    //注册设备,使用gdi采集
    avdevice_register_all();
    //创建frame和packet
    av_frame_ =
        std::shared_ptr<AVFrame>(av_frame_alloc(), [](AVFrame* ptr) { av_frame_free(&ptr); });
    av_packet_ =
        std::shared_ptr<AVPacket>(av_packet_alloc(), [](AVPacket* ptr) { av_packet_free(&ptr); });
}

GDIScreenCapture::~GDIScreenCapture()
{
    Close();
}

quint32 GDIScreenCapture::GetWidth() const
{
    return width_;
}

quint32 GDIScreenCapture::GetHeight() const
{
    return height_;
}

quint32 GDIScreenCapture::GetFrameRate() const
{
    return static_cast<quint32>(framerate_);
}

bool GDIScreenCapture::Init(qint64 display_index)
{
    if (is_initialized_)
    {
        return true;
    }

    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    const auto primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoW(primary, reinterpret_cast<MONITORINFO*>(&monitor)) ||
        !EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode))
    {
        qWarning() << "无法读取主屏分辨率";
        return false;
    }
    const auto width = static_cast<quint32>(mode.dmPelsWidth) & ~quint32{1};
    const auto height = static_cast<quint32>(mode.dmPelsHeight) & ~quint32{1};
    if (width == 0 || height == 0)
    {
        return false;
    }
    const auto captureSize = QByteArray::number(width) + 'x' + QByteArray::number(height);

    //创建输入format
    input_format_ = const_cast<AVInputFormat*>(av_find_input_format("gdigrab"));  //gdi
    if (!input_format_)
    {
        qDebug() << "av_find_input_format failed";
        return false;
    }

    AVDictionary* options = nullptr;
    //设置属性
    av_dict_set_int(&options, "framerate", framerate_, AV_DICT_MATCH_CASE);  //设置采集帧率
    av_dict_set_int(&options, "draw_mouse", 1, AV_DICT_MATCH_CASE);          //绘制鼠标
    av_dict_set_int(&options, "offset_x", 0, AV_DICT_MATCH_CASE);
    av_dict_set_int(&options, "offset_y", 0, AV_DICT_MATCH_CASE);
    av_dict_set(&options, "video_size", captureSize.constData(), 0);

    //创建格式上下文
    format_context_ = avformat_alloc_context();
    const int openResult = avformat_open_input(&format_context_, "desktop", input_format_, &options);
    av_dict_free(&options);
    if (openResult != 0)
    {
        qWarning() << "桌面采集打开失败" << captureSize << openResult;
        return false;
    }

    //查询流信息
    if (avformat_find_stream_info(format_context_, nullptr) < 0)
    {
        qDebug() << "avformat_find_stream_info failed";
        return false;
    }

    //找到视频流，来采集视频
    int video_index = -1;
    for (uint32_t i = 0; i < format_context_->nb_streams; i++)
    {
        if (format_context_->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
        {
            video_index = i;
        }
    }

    if (video_index == -1)
    {
        //没有视频流
        return false;
    }

    //创建解码器
    AVCodec* codec = const_cast<AVCodec*>(
        avcodec_find_decoder(format_context_->streams[video_index]->codecpar->codec_id));
    if (!codec)
    {
        return false;
    }

    //创建解码器上下文
    codec_context_ = avcodec_alloc_context3(codec);
    if (!codec_context_)
    {
        return false;
    }

    //为解码器上下文设置参数
    codec_context_->pix_fmt = AV_PIX_FMT_RGBA;
    //我们需要去复制解码器上下文
    avcodec_parameters_to_context(codec_context_, format_context_->streams[video_index]->codecpar);
    //打开解码器
    if (avcodec_open2(codec_context_, codec, nullptr) != 0)
    {
        return false;
    }

    //初始化成功
    video_index_ = video_index;
    width_ = width;
    height_ = height;
    stop_ = false;
    is_initialized_ = true;
    qInfo() << "主屏采集尺寸" << captureSize;
    //启动线程来去捕获视频流
    this->start();  //因为我们继承QThread，所有通过start可以去执行run
    return true;
}

bool GDIScreenCapture::Close()
{
    if (is_initialized_)
    {
        StopCapture();
    }
    avcodec_free_context(&this->codec_context_);
    if (format_context_)
    {
        avformat_close_input(&format_context_);
        format_context_ = nullptr;
    }
    input_format_ = nullptr;
    video_index_ = -1;
    is_initialized_ = false;
    stop_ = true;  //停掉线程
    return true;
}

bool GDIScreenCapture::CaptureFrame(FrameContainer& rgba, quint32& width, quint32& height)
{
    std::unique_lock<std::mutex> lock(mutex_);
    if (!frameReady_.wait_for(lock, std::chrono::milliseconds(50),
                              [this]() { return stop_ || rgba_frame_; }) || stop_)
    {
        rgba.clear();
        return false;
    }

    auto frame = std::move(rgba_frame_);
    const auto frameSize = frame_size_;
    width = width_;
    height = height_;
    lock.unlock();
    rgba.assign(frame.get(), frame.get() + frameSize);
    return true;
}

void GDIScreenCapture::run()
{
    if (is_initialized_ && !stop_)
    {
        while (!stop_)
        {
            // gdigrab 按配置的帧率等待下一次采集。
            if (!GetOneFrame())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
    }
}

void GDIScreenCapture::StopCapture()
{
    if (is_initialized_)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        frameReady_.notify_all();
        if (this->isRunning())
        {
            this->quit();
            this->wait();
        }
        //清空这个帧数据
        std::lock_guard<std::mutex> lock(mutex_);
        rgba_frame_.reset();
        frame_size_ = 0;
        width_ = 0;
        height_ = 0;
    }
}

bool GDIScreenCapture::GetOneFrame()
{
    //获取帧数据
    if (stop_)
    {
        return false;
    }
    //我们就去读一帧
    int ret = av_read_frame(format_context_, av_packet_.get());
    if (ret < 0)
    {
        return false;
    }

    if (av_packet_->stream_index == video_index_)  //视频流
    {
        Decode(av_frame_.get(), av_packet_.get());
    }
    av_packet_unref(av_packet_.get());
    return true;
}

bool GDIScreenCapture::Decode(AVFrame* av_frame, AVPacket* av_packet)
{
    int ret = avcodec_send_packet(codec_context_, av_packet);
    if (ret < 0)
    {
        return false;
    }
    if (ret >= 0)
    {
        //接收frame
        ret = avcodec_receive_frame(codec_context_, av_frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
        {
            return false;
        }
        if (ret < 0)
        {
            return false;
        }
        // 下游编码器使用 BGRA；gdigrab 的 BGR0 具有相同的四字节颜色布局。
        AVPixelFormat const frameFormat{static_cast<AVPixelFormat>(av_frame->format)};
        if ((frameFormat != AV_PIX_FMT_BGRA && frameFormat != AV_PIX_FMT_BGR0) ||
            av_frame->width != static_cast<int>(width_) || av_frame->height != static_cast<int>(height_))
        {
            av_frame_unref(av_frame);
            return false;
        }
        int const frameSize{av_image_get_buffer_size(frameFormat, av_frame->width, av_frame->height, 1)};
        if (frameSize <= 0)
        {
            av_frame_unref(av_frame);
            return false;
        }
        framePtr frameData{new uint8_t[frameSize], std::default_delete<uint8_t[]>{}};
        // 按实际像素格式打包，移除源行的 padding，并支持负 linesize。
        int const copiedSize{av_image_copy_to_buffer(frameData.get(),
                                                    frameSize,
                                                    av_frame->data,
                                                    av_frame->linesize,
                                                    frameFormat,
                                                    av_frame->width,
                                                    av_frame->height,
                                                    1)};
        if (copiedSize < 0)
        {
            av_frame_unref(av_frame);
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            frame_size_ = static_cast<quint32>(copiedSize);
            rgba_frame_ = std::move(frameData);
        }
        frameReady_.notify_one();
        av_frame_unref(av_frame);
    }
    return true;
}
