#ifndef LOGINWGT_H
#define LOGINWGT_H
#include <QByteArray>
#include <QTcpSocket>
#include <QLineEdit>
#include <QPushButton>
#include <QWidget>
#include "defin.h"

struct ClientEndpoint;

class LoginWgt : public QWidget
{
    Q_OBJECT
public:
    explicit LoginWgt(const ClientEndpoint& load, QWidget* parent = nullptr);
signals:
    void sig_logined(std::string const ip, uint16_t port);
protected slots:
    void ReadData();

protected:
    void HandleRegister(RegisterResult* data);
    void HandleLogin(LoginResult* data);
    void HandleError(packet_head const* data);
    void HandleLoadLogin(LoginReply* data);

private:
    QLineEdit* accountEdit_;
    QLineEdit* passwordEdit_;
    QPushButton* loginBtn_;

private:
    QString ip_;
    uint16_t port_;
    bool is_login_ = false;
    bool is_connect_ = false;
    QTcpSocket* socket_ = nullptr;
    QByteArray m_receiveBuffer;
};

#endif  // LOGINWGT_H
