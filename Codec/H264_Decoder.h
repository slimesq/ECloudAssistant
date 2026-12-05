#ifndef H264_DECODER_H
#define H264_DECODER_H
#include <QThread>
#include <atomic>
#include <deque>
#include "AV_Common.h"

class VideoConverter;
class H264_Decoder : public QThread, public DecodBase
{
    Q_OBJECT
public:
    H264_Decoder(AVContext* ac, QObject* parent = nullptr);
    ~H264_Decoder();
    int Open(AVCodecParameters const* codecParameters);
    bool isFull();
    void put_packet(AVPacketPtr packet);

protected:
    void Close();
    virtual void run() override;

private:
    struct QueuedPacket
    {
        AVPacketPtr packet;
        bool flushBeforeDecode = false;
    };

    static constexpr std::size_t maxQueuedPackets = 12;
    bool takePacket(QueuedPacket& next);

    std::atomic_bool quit_{false};
    AVFramePtr yuv_frame_ = nullptr;
    std::deque<QueuedPacket> packets_;
    bool waitingForKeyFrame_ = false;
    AVContext* avContext_ = nullptr;
    std::unique_ptr<VideoConverter> videoConver_;
};

#endif  // H264_DECODER_H
