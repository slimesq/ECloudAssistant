#include "LoginWgt.h"
#include "ClientConfig.h"
#include <QVBoxLayout>
#include "StyleLoader.h"
#include <QDateTime>
#include <QDebug>
#include <cstring>

uint64_t GetTimeStamp()
{
    QDateTime currentDataTime = QDateTime::currentDateTime();
    qint64 timestamp = currentDataTime.toSecsSinceEpoch();
    return static_cast<uint64_t>(timestamp);
}

LoginWgt::LoginWgt(const ClientEndpoint& load, QWidget* parent) : QWidget{parent}
{
    setWindowFlag(Qt::FramelessWindowHint);
    setAttribute(Qt::WA_StyledBackground);
    setFixedSize(600, 510);

    accountEdit_ = new QLineEdit(this);
    passwordEdit_ = new QLineEdit(this);

    loginBtn_ = new QPushButton(QString("登录"), this);
    connect(loginBtn_, &QPushButton::clicked, this, [this]() {
        if (socket_ && is_connect_)
        {  //请求负载返回登陆服务器IP和端口去开始登录
            Login_Info info;
            info.timestamp = GetTimeStamp();
            socket_->write((char const*)&info, info.len);
            socket_->flush();
        }
    });

    //创建套接字
    socket_ = new QTcpSocket(this);
    //关联信号与槽
    connect(socket_, SIGNAL(readyRead()), this, SLOT(ReadData()));
    //连接负载
    socket_->connectToHost(load.ip, load.port);
    if (socket_->waitForConnected(1000))
    {
        is_connect_ = true;
        Login_Info info;
        info.timestamp = GetTimeStamp();
        socket_->write((char const*)&info, info.len);
        socket_->flush();
        qDebug() << "连接负载成功" << load.ip << load.port;
    }
    else
    {
        qWarning() << "连接负载失败" << load.ip << load.port << socket_->errorString();
    }

    this->setObjectName("Loginer");
    accountEdit_->setObjectName("AccountEdit");
    passwordEdit_->setObjectName("PasswdEdit");
    loginBtn_->setObjectName("login_Btn");

    accountEdit_->setPlaceholderText(QString("请输入账号"));
    passwordEdit_->setPlaceholderText(QString("请输入密码"));
    passwordEdit_->setEchoMode(QLineEdit::Password);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addStretch(3);
    layout->addWidget(accountEdit_, 0, Qt::AlignCenter);
    layout->addSpacing(30);
    layout->addWidget(passwordEdit_, 1, Qt::AlignCenter);
    layout->addWidget(loginBtn_, 2, Qt::AlignCenter);
    layout->addStretch(1);
    setLayout(layout);

    StyleLoader::getInstance()->loadStyle(":/UI/brown/main.css", this);
}

void LoginWgt::ReadData()
{
    this->m_receiveBuffer.append(this->socket_->readAll());
    const auto consume = [this](auto& _packet) {
        std::memcpy(&_packet, this->m_receiveBuffer.constData(), sizeof(_packet));
        this->m_receiveBuffer.remove(0, static_cast<int>(sizeof(_packet)));
    };
    while (this->m_receiveBuffer.size() >= static_cast<int>(sizeof(packet_head)))
    {
        packet_head head{};
        std::memcpy(&head, this->m_receiveBuffer.constData(), sizeof(head));

        std::size_t expectedSize{};
        if (head.cmd == Login)
        {
            expectedSize = this->is_login_ ? sizeof(LoginResult) : sizeof(LoginReply);
        }
        else if (head.cmd == Register && this->is_login_)
        {
            expectedSize = sizeof(RegisterResult);
        }
        else if (head.cmd == ERROR_ && !this->is_login_)
        {
            expectedSize = sizeof(LoginReply);
        }

        if (expectedSize == 0 || head.len != expectedSize)
        {
            qDebug() << "登录响应包头不匹配" << head.cmd << head.len;
            this->m_receiveBuffer.clear();
            this->is_connect_ = false;
            this->is_login_ = false;
            this->socket_->abort();
            return;
        }
        if (this->m_receiveBuffer.size() < head.len)
        {
            return;
        }

        if (head.cmd == Login)
        {
            if (!this->is_login_)
            {
                LoginReply reply{};
                consume(reply);
                reply.ip.back() = '\0';
                this->HandleLoadLogin(&reply);
                return;
            }

            LoginResult reply{};
            consume(reply);
            reply.ctrSvrIp.back() = '\0';
            this->HandleLogin(&reply);
        }
        else if (head.cmd == Register)
        {
            RegisterResult reply{};
            consume(reply);
            this->HandleRegister(&reply);
        }
        else
        {
            this->m_receiveBuffer.remove(0, head.len);
            this->HandleError(&head);
        }
    }
}

void LoginWgt::HandleRegister(RegisterResult* data)
{
}

void LoginWgt::HandleLogin(LoginResult* data)
{
    if (data->resultCode == S_OK_)  //登录成功，获取信令服务器 IP 和端口
    {
        const auto sigServer{data->GetIp()};
        qDebug() << "login succeful " << "sigIp: " << sigServer.c_str()
                 << "port: " << data->port;
        emit this->sig_logined(sigServer, data->port);
    }
}

void LoginWgt::HandleError(packet_head const* data)
{
    qDebug() << "error";
}

void LoginWgt::HandleLoadLogin(LoginReply* data)
{
    //请求负载，返回的结果
    ip_ = QString(data->ip.data());
    port_ = data->port;
    qDebug() << "login ip: " << ip_ << "port: " << port_;

    //先结束负载连接，并丢弃该连接尚未处理的字节
    this->m_receiveBuffer.clear();
    this->is_connect_ = false;
    this->socket_->abort();

    socket_->connectToHost(ip_, port_);
    if (socket_->waitForConnected(1000))
    {
        is_connect_ = true;
        is_login_ = true;

        qDebug() << "登录服务器";

        //开始登录
        UserLogin login;
        QString account = accountEdit_->text();
        QString passwd = passwordEdit_->text();
        login.SetCode("345");
        login.SetCount(account.toStdString());
        login.SetPasswd(passwd.toStdString());
        login.timestamp = GetTimeStamp();
        socket_->write((char const*)&login, login.len);
        socket_->flush();
    }
}
