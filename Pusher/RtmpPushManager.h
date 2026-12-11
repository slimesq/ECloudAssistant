#ifndef RTMPPUSHMANAGER_H
#define RTMPPUSHMANAGER_H
#include <atomic>
#include <thread>
#include <memory>
#include "RtmpPublisher.h"
#include "H264Encoder.h"
#include <QObject>

class AACEncoder;
class AudioCapture;
class GDIScreenCapture;
class RtmpPushManager : public QObject
{
    Q_OBJECT
public:
    virtual ~RtmpPushManager();
    RtmpPushManager();

public:
    bool Open(QString const& str);
    bool isClose()
    {
        return isConnect == false;
    }

protected:
    bool Init();
    void Close();
    void EncodeVideo();
    void EncodeAudio();
    void StopEncoder();
    void StopCapture();
    void PushVideo(quint8 const* data, quint32 size);
    void PushAudio(quint8 const* data, quint32 size);

private:
    std::atomic_bool exit_{false};
    std::atomic_bool isConnect{false};
    std::unique_ptr<EventLoop> m_loop;
    std::unique_ptr<AACEncoder> aac_encoder_;
    std::unique_ptr<H264Encoder> h264_encoder_;
    std::shared_ptr<RtmpPublisher> pusher_;
    std::unique_ptr<AudioCapture> audio_Capture_;
    std::unique_ptr<GDIScreenCapture> screen_Capture_;
    std::unique_ptr<std::thread> audioCaptureThread_ = nullptr;
    std::unique_ptr<std::thread> videoCaptureThread_ = nullptr;
};

#endif  // RTMPPUSHMANAGER_H
