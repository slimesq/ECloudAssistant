#include "PullerWgt.h"

PullerWgt::PullerWgt(EventLoop* loop, QWidget* parent) : QMainWindow{parent}
{
    this->setMinimumSize(400, 250);
    this->resize(800, 500);
    //窗口标题
    setWindowTitle(QString("EcloudAssistant"));
    //窗口图标
    setWindowIcon(QIcon(":/UI/brown/center/favicon-32.ico"));
    //设置窗口背景
    setStyleSheet("background-color:#121212");

    player_.reset(new AVPlayer(loop, this));
    setCentralWidget(player_.get());
}

bool PullerWgt::Connect(QString ip, uint16_t port, QString code)
{
    return player_->Connect(ip, port, code);
}
