#include "RemoteWgt.h"
#include "ClientConfig.h"
#include <QMessageBox>
#include <QVBoxLayout>
#include "StyleLoader.h"

RemoteWgt::RemoteWgt(const ClientConfig& config, QWidget* parent) : QWidget{parent}
{
    setWindowFlag(Qt::FramelessWindowHint);
    setAttribute(Qt::WA_StyledBackground);
    setFixedSize(600, 510);

    selfCodeEdit_ = new QLineEdit(this);
    rmoteCodeEdit_ = new QLineEdit(this);
    startRmoteBtn_ = new QPushButton(QString("开始远程"), this);
    manager_.reset(new RemoteManager(config.rtmp));

    selfCodeEdit_->setText(config.localCode);
    selfCodeEdit_->setReadOnly(true);
    selfCodeEdit_->setToolTip(QStringLiteral("点击左上角头像，在登录页更改本机识别码"));

    this->setObjectName("RemoteWgt");
    selfCodeEdit_->setObjectName("selfCodeEdit");
    rmoteCodeEdit_->setObjectName("remoteCodeEdit");
    startRmoteBtn_->setObjectName("remoteBtn");

    selfCodeEdit_->setPlaceholderText(QString("本机识别码"));
    rmoteCodeEdit_->setPlaceholderText(QString("远程识别码"));

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addStretch(3);
    layout->addWidget(selfCodeEdit_, 0, Qt::AlignCenter);
    layout->addSpacing(30);
    layout->addWidget(rmoteCodeEdit_, 1, Qt::AlignCenter);
    layout->addWidget(startRmoteBtn_, 2, Qt::AlignCenter);
    layout->addStretch(1);
    setLayout(layout);

    StyleLoader::getInstance()->loadStyle(":/UI/brown/main.css", this);

    connect(startRmoteBtn_, &QPushButton::clicked, this, [this]() {
        //开始远程
        //获取远程code
        QString code = rmoteCodeEdit_->text();
        if (code.isEmpty())
        {
            return;
        }
        if (ip_.isEmpty() || port_ == 0)
        {
            const auto reason = connectionError_.isEmpty()
                                    ? QStringLiteral("本机尚未连接到信令服务。请检查登录状态及本机识别码。")
                                    : connectionError_;
            QMessageBox::warning(this, QStringLiteral("无法开始远程"), reason);
            return;
        }
        if (!manager_->StartRemote(ip_, port_, code))
        {
            QMessageBox::warning(this, QStringLiteral("无法开始远程"),
                                 QStringLiteral("信令连接失败。请检查信令服务是否可达。"));
        }
    });
}

void RemoteWgt::handleLogined(std::string const ip, uint16_t port)
{
    const auto endpoint = QString::fromStdString(ip);
    if (manager_->Init(endpoint, port, selfCodeEdit_->text()))
    {
        ip_ = endpoint;
        port_ = port;
        connectionError_.clear();
    }
    else
    {
        handleLoginUnavailable(QStringLiteral("本机登录成功，但未能连接到信令服务。"));
    }
}

void RemoteWgt::handleLoginUnavailable(const QString& reason)
{
    ip_.clear();
    port_ = 0;
    connectionError_ = reason;
}

void RemoteWgt::handleLocalCodeChanged(const QString& code)
{
    manager_->ResetSession();
    selfCodeEdit_->setText(code);
    handleLoginUnavailable(QStringLiteral("请使用当前本机识别码登录后开始远程。"));
}
