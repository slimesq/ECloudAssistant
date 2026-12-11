#include "RemoteManager.h"
#include "ClientConfig.h"
#include <QDebug>

RemoteManager::~RemoteManager()
{
    this->event_loop_->stopAndJoin();
    this->closeRemoteConnections();
}

RemoteManager::RemoteManager(const ClientEndpoint& rtmp)
    : rtmpPublishPrefix_(QStringLiteral("rtmp://%1:%2/live/").arg(rtmp.ip).arg(rtmp.port)),
      pullerWgt_(nullptr),
      event_loop_(nullptr),
      sig_conn_(nullptr)
{
    //创建事件循环
    event_loop_.reset(new EventLoop(2));
}

bool RemoteManager::Init(QString const& sigIp, uint16_t port, QString const& code)
{
    ResetSession();
    //连接这个信令服务器
    //创建tcp连接
    TcpSocket tcp_socket;
    tcp_socket.Create();
    if (!tcp_socket.Connect(sigIp.toStdString(), port))
    {
        tcp_socket.Close();
        qDebug() << "连接信令服务器失败";
        return false;
    }
    qDebug() << "连接信令服务器成功";
    //生成一个信令连接器
    sig_conn_.reset(new SigConnection(event_loop_->GetTaskScheduler().get(),
                                      tcp_socket.GetSocket(),
                                      code,
                                      SigConnection::CONTROLLED,
                                      rtmpPublishPrefix_));
    sig_conn_->SetStopStreamCallBack([this]() { this->HandleStopStream(); });
    sig_conn_->SetStartStreamCallBack(
        [this](QString const& streamAddr) { return this->HandleStartStream(streamAddr); });
    sig_conn_->Join();
    return true;
}

bool RemoteManager::StartRemote(QString const& sigIp, uint16_t port, QString const& code)
{
    //开始远程
    pullerWgt_.reset(new PullerWgt(event_loop_.get(), nullptr));
    //创建一个拉流器开始连接
    if (!pullerWgt_->Connect(sigIp, port, code))
    {
        qDebug() << "远程连接失败";
        pullerWgt_.reset();
        return false;
    }
    pullerWgt_->show();
    qDebug() << "已建立控制端信令连接";
    return true;
}

void RemoteManager::HandleStopStream()
{
    //停止推流
    RtmpPushManager::Close();
}

bool RemoteManager::HandleStartStream(QString const& streamAddr)
{
    //开始推流
    qDebug() << "push: " << streamAddr;
    return this->Open(streamAddr);
}

void RemoteManager::ResetSession()
{
    this->closeRemoteConnections();
    RtmpPushManager::Close();
}

void RemoteManager::closeRemoteConnections()
{
    this->pullerWgt_.reset();
    if (this->sig_conn_)
    {
        this->sig_conn_->DisConnect();
        this->sig_conn_.reset();
    }
}
