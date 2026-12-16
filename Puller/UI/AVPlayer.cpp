#include "TcpSocket.h"
#include "AVPlayer.h"
#include "EventLoop.h"
#include "SigConnection.h"
#include <QCoreApplication>
#include <QPointer>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include "defin.h"
#include <QResizeEvent>
#include <utility>

AVPlayer::~AVPlayer()
{
    if (sig_conn_)
    {
        sig_conn_->DisConnect();
    }
    Close();
}

AVPlayer::AVPlayer(EventLoop* loop, QWidget* parent) : OpenGLRender(parent), loop_(loop)
{
    setFocus();
    //设置窗口属性
    this->resize(parentWidget()->size());
    //设置无边框
    this->setWindowFlags(Qt::FramelessWindowHint);
    //背景颜色
    this->setAttribute(Qt::WA_StyledBackground);
    Init();
}

void AVPlayer::Init()
{
    //准备一个音频上下文
    this->avContext_ = std::make_unique<AVContext>();
    //创建这个解封装器
    this->avDEMuxer_.reset(new AVDEMuxer{this->avContext_.get()});
    //初始化这个音频播放器
    this->InitAudio(2, 44100, 16);
    connect(this, &AVPlayer::sig_repaint, this, [this]() {
        auto frame = std::atomic_exchange(&pendingVideoFrame_, AVFramePtr{});
        if (frame && !stop_)
        {
            Repaint(std::move(frame));
        }
    }, Qt::QueuedConnection);
}

void AVPlayer::Close()
{
    stop_ = true;
    if (this->audioThread_ && this->audioThread_->joinable())
    {
        audioThread_->join();
        audioThread_.reset();
        audioThread_ = nullptr;
    }
    if (this->videoThread_ && this->videoThread_->joinable())
    {
        videoThread_->join();
        videoThread_.reset();
        videoThread_ = nullptr;
    }
    std::atomic_store(&pendingVideoFrame_, AVFramePtr{});
    this->avDEMuxer_.reset();
    this->avContext_.reset();
}

bool AVPlayer::Connect(QString ip, uint16_t port, QString code)
{
    TcpSocket tcp_socket;
    tcp_socket.Create();
    if (!tcp_socket.Connect(ip.toStdString(), port))
    {
        tcp_socket.Close();
        qDebug() << "连接信令服务器失败";
        return false;
    }
    qDebug() << "连接信令服务器成功";
    //生成一个信令连接器
    sig_conn_.reset(new SigConnection(loop_->GetTaskScheduler().get(),
                                      tcp_socket.GetSocket(),
                                      code,
                                      SigConnection::CONTROLLING));  //控制端
    sig_conn_->SetStopStreamCallBack([this]() { this->HandleStopStream(); });
    sig_conn_->SetStartStreamCallBack(
        [this](QString const& streamAddr) { return this->HandleStartStream(streamAddr); });
    sig_conn_->SetStreamFailureCallBack([player = QPointer<AVPlayer>(this), code]() {
        QMetaObject::invokeMethod(QCoreApplication::instance(), [player, code]() {
            if (player)
            {
                player->ShowStreamUnavailable(
                    QStringLiteral("无法获取设备 %1 的画面。\n请确认对端已上线，并核对远程识别码。").arg(code));
            }
        }, Qt::QueuedConnection);
    });
    sig_conn_->Join();
    return true;
}

void AVPlayer::audioPlay()
{
    AVFramePtr frame;
    qint64 offset = 0;
    while (!stop_ && avDEMuxer_ && avContext_)
    {
        if ((!frame && !avContext_->audio_queue_.pop(frame)) || !Write(frame, offset))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        frame.reset();
        offset = 0;
    }
}

void AVPlayer::videoPlay()
{
    //视频播放
    AVFramePtr frame = nullptr;
    while (!stop_ && avDEMuxer_ && avContext_)
    {
        if (!avContext_->video_queue_.pop(frame))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        // GUI 忙时更新待绘帧，已有通知会取走最新帧。
        if (!std::atomic_exchange(&pendingVideoFrame_, std::move(frame)))
        {
            emit sig_repaint();
        }
    }
}

void AVPlayer::resizeEvent(QResizeEvent* event)
{
    OpenGLRender::resizeEvent(event);
}

void AVPlayer::wheelEvent(QWheelEvent* event)
{
    auto const pixelDelta{event->pixelDelta()};
    auto const verticalDelta{pixelDelta.isNull() ? event->angleDelta().y() : pixelDelta.y()};
    if (verticalDelta != 0 && this->sig_conn_ && !this->sig_conn_->IsClosed())
    {
        Wheel_Body body{};
        body.wheel = verticalDelta > 0 ? 1 : -1;
        this->sig_conn_->Send(reinterpret_cast<char const*>(&body), body.len);
    }
    QWidget::wheelEvent(event);
}

void AVPlayer::mouseMoveEvent(QMouseEvent* event)
{
    if (this->sig_conn_ && !this->sig_conn_->IsClosed())
    {
        MouseMove_Body body;
        if (this->GetPosRatio(body))
        {
            this->sig_conn_->Send(reinterpret_cast<char const*>(&body), body.len);
        }
    }
    QWidget::mouseMoveEvent(event);
}

void AVPlayer::mousePressEvent(QMouseEvent* event)
{
    if (this->sig_conn_ && !this->sig_conn_->IsClosed())
    {
        Mouse_Body body;
        body.type = MouseKeyType::PRESS;
        body.mouseButtons = (MouseType)event->button();
        //发送
        sig_conn_->Send((char const*)&body, body.len);
    }
    QWidget::mousePressEvent(event);
}

void AVPlayer::mouseReleaseEvent(QMouseEvent* event)
{
    if (this->sig_conn_ && !this->sig_conn_->IsClosed())
    {
        Mouse_Body body;
        body.type = MouseKeyType::RELEASE;
        body.mouseButtons = (MouseType)event->button();
        //发送
        sig_conn_->Send((char const*)&body, body.len);
    }
    QWidget::mouseReleaseEvent(event);
}

void AVPlayer::keyPressEvent(QKeyEvent* event)
{
    auto const virtualKey{event->nativeVirtualKey()};
    if (virtualKey > 0 && virtualKey <= 0xfe && this->sig_conn_ && !this->sig_conn_->IsClosed())
    {
        Key_Body body;
        body.type = MouseKeyType::PRESS;
        body.key = static_cast<uint16_t>(virtualKey);
        //发送
        sig_conn_->Send((char const*)&body, body.len);
    }
    QWidget::keyPressEvent(event);
}

void AVPlayer::keyReleaseEvent(QKeyEvent* event)
{
    auto const virtualKey{event->nativeVirtualKey()};
    if (virtualKey > 0 && virtualKey <= 0xfe && this->sig_conn_ && !this->sig_conn_->IsClosed())
    {
        Key_Body body;
        body.type = MouseKeyType::RELEASE;
        body.key = static_cast<uint16_t>(virtualKey);
        //发送
        sig_conn_->Send((char const*)&body, body.len);
    }
    QWidget::keyReleaseEvent(event);
}

void AVPlayer::HandleStopStream()
{
    //停止拉流
    Close();
}

bool AVPlayer::HandleStartStream(QString const& streamAddr)
{
    // 重复的播放通知不能覆盖仍在运行的线程。
    if (!this->avDEMuxer_ || !this->avDEMuxer_->Open(streamAddr.toStdString()))
    {
        return false;
    }

    //开始启动线程
    audioThread_.reset(new std::thread([this]() { this->audioPlay(); }));
    videoThread_.reset(new std::thread([this]() { this->videoPlay(); }));
    return true;
}
