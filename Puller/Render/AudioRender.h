#ifndef AUDIO_RENDER_H
#define AUDIO_RENDER_H
#include <QAudioOutput>
#include <QAudioFormat>
#include <QIODevice>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QAudioSink>
#endif
#include "AV_Common.h"

class AudioRender
{
public:
    AudioRender();
    ~AudioRender();
    inline bool IsInit()
    {
        return is_initialized_;
    }
    bool InitAudio(int nChannels, int SampleRate, int nSampleSize);
    bool Write(AVFramePtr const& frame, qint64& offset);

private:
    bool is_initialized_ = false;
    int volume_ = 50;
    //接入设备
    QAudioFormat audioFmt_;
    QIODevice* device_ = nullptr;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QAudioSink* audioOut_ = nullptr;
#else
    QAudioOutput* audioOut_ = nullptr;
#endif
};

#endif
