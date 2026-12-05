#include "MainWgt.h"
#include "ClientConfig.h"
#include "RemoteWgt.h"
#include "LoginWgt.h"

MainWgt::MainWgt(const ClientConfig& config, QWidget* parent) : QWidget{parent}
{
    setWindowFlag(Qt::FramelessWindowHint);
    setAttribute(Qt::WA_StyledBackground);
    setFixedSize(600, 510);

    stackWgt_ = new QStackedWidget(this);
    stackWgt_->setFixedSize(600, 510);
    login_ = new LoginWgt(config, this);
    remoteWgt_ = new RemoteWgt(config, this);
    deviceWgt_ = new QWidget(this);
    settingWgt_ = new QWidget(this);

    deviceWgt_->setFixedSize(600, 510);
    settingWgt_->setFixedSize(600, 510);

    deviceWgt_->setStyleSheet("background-color: #664764");
    settingWgt_->setStyleSheet("background-color: #957522");

    stackWgt_->addWidget(login_);       //0
    stackWgt_->addWidget(remoteWgt_);   //1
    stackWgt_->addWidget(deviceWgt_);   //2
    stackWgt_->addWidget(settingWgt_);  //3
    connect(stackWgt_, &QStackedWidget::currentChanged, this, &MainWgt::sig_pageChanged);

    connect(login_, &LoginWgt::sig_logined, remoteWgt_, &RemoteWgt::handleLogined);
    connect(login_, &LoginWgt::sig_loginUnavailable, remoteWgt_, &RemoteWgt::handleLoginUnavailable);
    connect(login_, &LoginWgt::sig_localCodeChanged, remoteWgt_, &RemoteWgt::handleLocalCodeChanged);
    connect(login_, &LoginWgt::sig_loginReady, this, [this]() {
        if (stackWgt_->currentWidget() == login_)
        {
            stackWgt_->setCurrentWidget(remoteWgt_);
        }
    });

    if (!config.localCode.isEmpty())
    {
        stackWgt_->setCurrentWidget(remoteWgt_);
    }
}

void MainWgt::slot_ItemClicked(int index)
{
    QWidget* widget = stackWgt_->widget(index);
    if (widget)
    {
        stackWgt_->setCurrentWidget(widget);
    }
}
