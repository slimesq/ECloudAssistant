#include "LoginWgt.h"
#include "StyleLoader.h"
#include <QDateTime>
#include <QDebug>
#include <QNetworkProxy>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <cstring>

namespace
{
uint64_t GetTimeStamp()
{
    return static_cast<uint64_t>(QDateTime::currentSecsSinceEpoch());
}
}  // namespace

LoginWgt::LoginWgt(const ClientConfig& config, QWidget* parent)
    : QWidget(parent), config_(config)
{
    setWindowFlag(Qt::FramelessWindowHint);
    setAttribute(Qt::WA_StyledBackground);
    setFixedSize(600, 510);

    auto* codeLabel = new QLabel(QStringLiteral("本机识别码"), this);
    codeLabel->setObjectName("localCodeLabel");
    localCodeEdit_ = new QLineEdit(config.localCode, this);
    localCodeEdit_->setObjectName("localCodeEdit");
    localCodeEdit_->setPlaceholderText(QStringLiteral("请输入本机识别码"));
    localCodeEdit_->setToolTip(QStringLiteral("1～10 位字母、数字、下划线或连字符"));
    codeLabel->setBuddy(localCodeEdit_);
    accountEdit_ = new QLineEdit(this);
    passwordEdit_ = new QLineEdit(this);

    loginBtn_ = new QPushButton(QStringLiteral("登录"), this);
    registerBtn_ = new QPushButton(QStringLiteral("注册"), this);
    statusLabel_ = new QLabel(this);
    statusLabel_->setAlignment(Qt::AlignCenter);
    statusLabel_->setWordWrap(true);
    statusLabel_->setFixedWidth(360);
    statusLabel_->setMinimumHeight(42);
    connect(loginBtn_, &QPushButton::clicked, this, &LoginWgt::RequestLogin);
    connect(registerBtn_, &QPushButton::clicked, this, &LoginWgt::RequestRegistration);

    //创建套接字
    socket_ = new QTcpSocket(this);
    socket_->setProxy(QNetworkProxy::NoProxy);
    connect(socket_, &QTcpSocket::connected, this, &LoginWgt::SendRequest);
    connect(socket_, &QTcpSocket::readyRead, this, &LoginWgt::ReadData);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    connect(socket_, &QTcpSocket::errorOccurred, this, [this]() {
#else
    connect(socket_, QOverload<QAbstractSocket::SocketError>::of(&QTcpSocket::error), this, [this]() {
#endif
        if (request_ != Request::None)
        {
            qWarning() << "连接服务失败" << socket_->peerName() << socket_->errorString();
            FailRequest(atLoginServer_ ? QStringLiteral("无法连接登录服务。")
                                       : QStringLiteral("无法连接负载服务。请检查客户端配置和网络。"));
        }
    });
    connect(socket_, &QTcpSocket::disconnected, this, [this]() {
        if (loggedIn_)
        {
            loggedIn_ = false;
            statusLabel_->setText(QStringLiteral("登录连接已断开，请重新登录。"));
            emit sig_loginUnavailable(QStringLiteral("登录连接已断开。请点击左上角头像后重新登录。"));
        }
    });
    requestTimer_.setSingleShot(true);
    requestTimer_.setInterval(5000);
    connect(&requestTimer_, &QTimer::timeout, this, [this]() {
        FailRequest(QStringLiteral("等待服务端响应超时，请重试。"));
    });

    this->setObjectName("Loginer");
    accountEdit_->setObjectName("AccountEdit");
    passwordEdit_->setObjectName("PasswdEdit");
    loginBtn_->setObjectName("login_Btn");
    registerBtn_->setObjectName("register_Btn");
    statusLabel_->setObjectName("loginStatus");

    accountEdit_->setPlaceholderText(QString("请输入账号"));
    passwordEdit_->setPlaceholderText(QString("请输入密码"));
    passwordEdit_->setEchoMode(QLineEdit::Password);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addStretch(1);
    layout->addWidget(codeLabel, 0, Qt::AlignCenter);
    layout->addWidget(localCodeEdit_, 0, Qt::AlignCenter);
    layout->addSpacing(16);
    layout->addWidget(accountEdit_, 0, Qt::AlignCenter);
    layout->addSpacing(16);
    layout->addWidget(passwordEdit_, 0, Qt::AlignCenter);
    layout->addSpacing(24);
    layout->addWidget(loginBtn_, 0, Qt::AlignCenter);
    layout->addWidget(registerBtn_, 0, Qt::AlignCenter);
    layout->addWidget(statusLabel_, 0, Qt::AlignCenter);
    layout->addStretch(1);
    setLayout(layout);

    StyleLoader::getInstance()->loadStyle(":/UI/brown/main.css", this);
    if (config_.localCode.isEmpty())
    {
        statusLabel_->setText(QStringLiteral("请输入本机识别码。新识别码请先注册。"));
        localCodeEdit_->setFocus();
    }
    else
    {
        QTimer::singleShot(0, this, &LoginWgt::RequestLogin);
    }
}

LoginWgt::~LoginWgt()
{
    // 让套接字在析构时断开连接，不再触发界面回调。
    disconnect(socket_, nullptr, this, nullptr);
}

void LoginWgt::RequestLogin()
{
    if (request_ != Request::None || !ApplyLocalCode())
    {
        return;
    }
    if (loggedIn_)
    {
        statusLabel_->setText(QStringLiteral("已登录。"));
        emit sig_loginReady();
        return;
    }
    StartRequest(Request::Login);
}

void LoginWgt::RequestRegistration()
{
    if (request_ != Request::None)
    {
        return;
    }
    if (loggedIn_ && localCodeEdit_->text().trimmed() == config_.localCode)
    {
        statusLabel_->setText(QStringLiteral("本机识别码 %1 已注册并登录。").arg(config_.localCode));
        return;
    }

    const auto account = accountEdit_->text().toUtf8();
    const auto password = passwordEdit_->text().toUtf8();
    if (account.trimmed().isEmpty() || password.isEmpty())
    {
        statusLabel_->setText(QStringLiteral("注册前请填写账号和密码。"));
        return;
    }
    const UserRegister fields;
    if (static_cast<std::size_t>(account.size()) > fields.count.size() ||
        static_cast<std::size_t>(password.size()) > fields.passwd.size())
    {
        statusLabel_->setText(QStringLiteral("账号最多 12 字节，密码最多 20 字节。"));
        return;
    }
    // 旧版注册服务无法保存这些字符。
    const auto unsupported = [](const QByteArray& value) {
        return value.contains('\'') || value.contains('\\') || value.contains('\0');
    };
    if (unsupported(account) || unsupported(password))
    {
        statusLabel_->setText(QStringLiteral("账号和密码不能包含单引号、反斜杠或空字符。"));
        return;
    }
    if (ApplyLocalCode())
    {
        StartRequest(Request::Register);
    }
}

bool LoginWgt::ApplyLocalCode()
{
    const QString code = localCodeEdit_->text().trimmed();
    if (!ClientConfig::IsValidLocalCode(code))
    {
        statusLabel_->setText(QStringLiteral("请输入 1～10 位字母、数字、下划线或连字符作为本机识别码。"));
        localCodeEdit_->setFocus();
        return false;
    }

    localCodeEdit_->setText(code);
    if (code == config_.localCode)
    {
        return true;
    }
    QString error;
    if (!config_.SaveLocalCode(code, error))
    {
        qWarning() << "保存本机识别码失败" << error;
        statusLabel_->setText(QStringLiteral("无法保存本机识别码。请检查客户端配置文件是否可写。"));
        return false;
    }

    loggedIn_ = false;
    socket_->abort();
    config_.localCode = code;
    emit sig_localCodeChanged(code);
    return true;
}

void LoginWgt::StartRequest(Request request)
{
    request_ = request;
    atLoginServer_ = false;
    loginBtn_->setEnabled(false);
    registerBtn_->setEnabled(false);
    localCodeEdit_->setEnabled(false);
    accountEdit_->setEnabled(false);
    passwordEdit_->setEnabled(false);
    statusLabel_->setText(request == Request::Login ? QStringLiteral("正在登录…")
                                                    : QStringLiteral("正在注册…"));
    requestTimer_.start();
    socket_->connectToHost(config_.load.ip, config_.load.port);
}

void LoginWgt::FinishRequest(const QString& message)
{
    requestTimer_.stop();
    request_ = Request::None;
    m_receiveBuffer.clear();
    loginBtn_->setEnabled(true);
    registerBtn_->setEnabled(true);
    localCodeEdit_->setEnabled(true);
    accountEdit_->setEnabled(true);
    passwordEdit_->setEnabled(true);
    statusLabel_->setText(message);
}

void LoginWgt::FailRequest(const QString& reason)
{
    const bool login = request_ == Request::Login;
    FinishRequest((login ? QStringLiteral("登录失败。") : QStringLiteral("注册失败。")) + reason);
    socket_->abort();
    if (login)
    {
        emit sig_loginUnavailable(reason);
    }
}

void LoginWgt::SendRequest()
{
    const auto send = [this](const auto& packet) {
        socket_->write(reinterpret_cast<const char*>(&packet), sizeof(packet));
    };
    if (!atLoginServer_)
    {
        Login_Info request;
        request.timestamp = GetTimeStamp();
        send(request);
    }
    else if (request_ == Request::Register)
    {
        UserRegister request;
        const auto account = accountEdit_->text().toStdString();
        request.SetCode(config_.localCode.toStdString());
        request.SetName(account);
        request.SetCount(account);
        request.SetPasswd(passwordEdit_->text().toStdString());
        request.timestamp = GetTimeStamp();
        send(request);
    }
    else if (request_ == Request::Login)
    {
        UserLogin request;
        request.SetCode(config_.localCode.toStdString());
        request.SetCount(accountEdit_->text().toStdString());
        request.SetPasswd(passwordEdit_->text().toStdString());
        request.timestamp = GetTimeStamp();
        send(request);
    }
}

void LoginWgt::ReadData()
{
    m_receiveBuffer.append(socket_->readAll());
    if (request_ == Request::None)
    {
        m_receiveBuffer.clear();
        return;
    }
    if (m_receiveBuffer.size() < static_cast<int>(sizeof(packet_head)))
    {
        return;
    }

    packet_head head{};
    std::memcpy(&head, m_receiveBuffer.constData(), sizeof(head));
    const Cmd command = (atLoginServer_ && request_ == Request::Register) ? Register : Login;
    std::size_t expectedSize = sizeof(LoginReply);
    if (atLoginServer_)
    {
        expectedSize = command == Register ? sizeof(RegisterResult) : sizeof(LoginResult);
    }
    const bool loadError = !atLoginServer_ && head.cmd == ERROR_;
    if (head.len != expectedSize || (head.cmd != command && !loadError))
    {
        qWarning() << "登录或注册响应包头不匹配" << head.cmd << head.len;
        FailRequest(QStringLiteral("服务端响应格式异常。"));
        return;
    }
    if (m_receiveBuffer.size() < head.len)
    {
        return;
    }

    if (loadError)
    {
        FailRequest(QStringLiteral("负载服务没有返回可用的登录地址。"));
    }
    else if (!atLoginServer_)
    {
        LoginReply reply{};
        std::memcpy(&reply, m_receiveBuffer.constData(), sizeof(reply));
        HandleLoadLogin(reply);
    }
    else if (command == Register)
    {
        RegisterResult reply{};
        std::memcpy(&reply, m_receiveBuffer.constData(), sizeof(reply));
        HandleRegister(reply);
    }
    else
    {
        LoginResult reply{};
        std::memcpy(&reply, m_receiveBuffer.constData(), sizeof(reply));
        HandleLogin(reply);
    }
}

void LoginWgt::HandleLoadLogin(const LoginReply& data)
{
    const auto ip = protocol::getFixedString(data.ip);
    if (ip.empty() || data.port == 0)
    {
        FailRequest(QStringLiteral("负载服务没有返回可用的登录地址。"));
        return;
    }

    // 结束负载连接，再向登录服务发送请求。
    m_receiveBuffer.clear();
    {
        const QSignalBlocker blocker(socket_);
        socket_->abort();
    }
    atLoginServer_ = true;
    socket_->connectToHost(QString::fromStdString(ip), data.port);
}

void LoginWgt::HandleLogin(const LoginResult& data)
{
    if (data.resultCode == S_OK_)
    {
        loggedIn_ = true;
        FinishRequest(QStringLiteral("登录成功。"));
        emit sig_logined(data.GetIp(), data.port);
        emit sig_loginReady();
    }
    else if (data.resultCode == ALREADY_LOGIN)
    {
        FailRequest(QStringLiteral("本机识别码 %1 已被服务端标为在线。").arg(config_.localCode));
    }
    else if (data.resultCode == REQUEST_TIMEOUT)
    {
        FailRequest(QStringLiteral("服务端判定请求超时，请检查系统时间后重试。"));
    }
    else
    {
        FailRequest(QStringLiteral("本机识别码 %1，服务端返回码 %2。")
                        .arg(config_.localCode)
                        .arg(data.resultCode));
    }
}

void LoginWgt::HandleRegister(const RegisterResult& data)
{
    if (data.resultCode == S_OK_)
    {
        FinishRequest(QStringLiteral("注册成功，请点击登录。"));
        socket_->abort();
    }
    else if (data.resultCode == ALREADY_REGISTERED)
    {
        FailRequest(QStringLiteral("本机识别码 %1 已注册，请点击登录。").arg(config_.localCode));
    }
    else if (data.resultCode == REQUEST_TIMEOUT)
    {
        FailRequest(QStringLiteral("服务端判定请求超时，请检查系统时间后重试。"));
    }
    else
    {
        FailRequest(QStringLiteral("服务端返回码 %1。").arg(data.resultCode));
    }
}
