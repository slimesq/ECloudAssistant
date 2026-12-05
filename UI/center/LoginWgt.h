#ifndef LOGINWGT_H
#define LOGINWGT_H
#include <QByteArray>
#include <QLabel>
#include <QTcpSocket>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QWidget>
#include "ClientConfig.h"
#include "defin.h"

class LoginWgt : public QWidget
{
    Q_OBJECT
public:
    explicit LoginWgt(const ClientConfig& config, QWidget* parent = nullptr);
    ~LoginWgt() override;
signals:
    void sig_logined(std::string const ip, uint16_t port);
    void sig_loginUnavailable(const QString& reason);
    void sig_loginReady();
    void sig_localCodeChanged(const QString& code);

private:
    enum class Request { None, Login, Register };

    void RequestLogin();
    void RequestRegistration();
    bool ApplyLocalCode();
    void StartRequest(Request request);
    void FinishRequest(const QString& message);
    void FailRequest(const QString& reason);
    void SendRequest();
    void ReadData();
    void HandleRegister(const RegisterResult& data);
    void HandleLogin(const LoginResult& data);
    void HandleLoadLogin(const LoginReply& data);

    QLineEdit* localCodeEdit_;
    QLineEdit* accountEdit_;
    QLineEdit* passwordEdit_;
    QPushButton* loginBtn_;
    QPushButton* registerBtn_;
    QLabel* statusLabel_;

    ClientConfig config_;
    Request request_ = Request::None;
    QTimer requestTimer_;
    bool atLoginServer_ = false;
    bool loggedIn_ = false;
    QTcpSocket* socket_ = nullptr;
    QByteArray m_receiveBuffer;
};

#endif  // LOGINWGT_H
