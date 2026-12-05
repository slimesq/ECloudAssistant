#include "AudioRender.h"

AudioRender::AudioRender()
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    audioFmt_.setCodec("audio/pcm");
    audioFmt_.setByteOrder(QAudioFormat::LittleEndian);
    audioFmt_.setSampleType(QAudioFormat::SignedInt);
#endif
}

AudioRender::~AudioRender()
{
    delete audioOut_;
}

bool AudioRender::InitAudio(int nChannels, int SampleRate, int nSampleSize)
{
    //初始化音频输出
    if (audioOut_ || is_initialized_ || device_)
    {
        return true;
    }

    //设置格式
    audioFmt_.setChannelCount(nChannels);
    audioFmt_.setSampleRate(SampleRate);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    audioFmt_.setSampleFormat(nSampleSize == 16 ? QAudioFormat::Int16 : QAudioFormat::UInt8);
#else
    audioFmt_.setSampleSize(nSampleSize);
#endif

//创建输出
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    audioOut_ = new QAudioSink(audioFmt_);
#else
    audioOut_ = new QAudioOutput(audioFmt_);
#endif
    // 避免一时积压后继续播放数秒前的声音。
    constexpr qint64 bufferDurationUs = 100'000;
    audioOut_->setBufferSize(audioFmt_.bytesForDuration(bufferDurationUs));
    //设置音量
    audioOut_->setVolume(volume_ / 100.0);
    //创建接入设备
    device_ = audioOut_->start();
    is_initialized_ = true;
    return true;
}

bool AudioRender::Write(AVFramePtr const& frame, qint64& offset)
{
    const qint64 total = audioFmt_.bytesForFrames(frame->nb_samples);
    if (!device_ || offset >= total)
    {
        return true;
    }
    const qint64 bytes = qMin<qint64>(total - offset, audioOut_->bytesFree());
    if (bytes <= 0)
    {
        return false;
    }
    const qint64 written = device_->write(reinterpret_cast<char const*>(frame->data[0]) + offset, bytes);
    if (written < 0)
    {
        return true;
    }
    offset += written;
    return offset == total;
}
