#ifndef GDISCREENCAPTURE_H
#define GDISCREENCAPTURE_H
#include <QThread>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <vector>
struct AVFrame;
struct AVPacket;
struct AVInputFormat;
struct AVCodecContext;
struct AVFormatContext;
using FrameContainer = std::vector<quint8>;

class GDIScreenCapture : public QThread
{
public:
    GDIScreenCapture();
    GDIScreenCapture(GDIScreenCapture const&) = delete;
    GDIScreenCapture& operator=(GDIScreenCapture const&) = delete;
    virtual ~GDIScreenCapture();

public:
    virtual quint32 GetWidth() const;
    virtual quint32 GetHeight() const;
    quint32 GetFrameRate() const;
    virtual bool Init(qint64 display_index = 0);
    virtual bool Close();
    virtual bool CaptureFrame(FrameContainer& rgba, quint32& width, quint32& height);

protected:
    virtual void run() override;

private:
    void StopCapture();
    bool GetOneFrame();
    bool Decode(AVFrame* av_frame, AVPacket* av_packet);

private:
    using framePtr = std::shared_ptr<quint8>;
    std::atomic_bool stop_;
    bool is_initialized_;
    quint32 frame_size_;
    framePtr rgba_frame_;
    quint32 width_;
    quint32 height_;
    qint64 video_index_;
    qint64 framerate_;
    std::mutex mutex_;
    std::condition_variable frameReady_;
    AVInputFormat* input_format_;
    AVCodecContext* codec_context_;
    AVFormatContext* format_context_;
    std::shared_ptr<AVFrame> av_frame_;
    std::shared_ptr<AVPacket> av_packet_;
};
#endif  // GDISCREENCAPTURE_H
