#ifndef REMOTEMANAGER_H
#define REMOTEMANAGER_H
#include "RtmpPushManager.h"
#include "PullerWgt.h"
#include "SigConnection.h"

struct ClientEndpoint;

class RemoteManager : public RtmpPushManager
{
public:
    ~RemoteManager();
    explicit RemoteManager(const ClientEndpoint& rtmp);
    RemoteManager(RemoteManager&&) = delete;
    RemoteManager(RemoteManager const&) = delete;
    RemoteManager& operator=(RemoteManager&&) = delete;
    RemoteManager& operator=(RemoteManager const&) = delete;

public:
    bool Init(QString const& sigIp, uint16_t port, QString const& code);
    bool StartRemote(QString const& sigIp, uint16_t port, QString const& code);
    void ResetSession();

protected:
    void HandleStopStream();
    bool HandleStartStream(QString const& streamAddr);

private:
    void closeRemoteConnections();

    QString const rtmpPublishPrefix_;
    std::unique_ptr<PullerWgt> pullerWgt_;
    std::unique_ptr<EventLoop> event_loop_;
    std::shared_ptr<SigConnection> sig_conn_;
};
#endif  // REMOTEMANAGER_H
