#include "SigConnection.h"
#include "defin.h"
#include <QDebug>
#include <windows.h>
#include <QGuiApplication>

int streamIndex = 1;

SigConnection::SigConnection(TaskScheduler* scheduler,
                             SOCKET sockfd,
                             QString const& code,
                             UserType const& type,
                             QString const& rtmpPublishPrefix)
    : TcpConnection(scheduler, sockfd),
      state_(NONE),
      code_(code),
      type_(type),
      rtmpPublishPrefix_(rtmpPublishPrefix)
{
    //设置回调函数
    SetReadCallback([this](std::shared_ptr<TcpConnection> conn, BufferReader& buffer) {
        return this->OnRead(buffer);
    });
    //关闭回调
    SetCloseCallback([this](std::shared_ptr<TcpConnection> conn) { return this->OnClose(); });

    screen_ = QGuiApplication::primaryScreen();
}

SigConnection::~SigConnection()
{
}

bool SigConnection::OnRead(BufferReader& buffer)
{
    while (buffer.ReadableBytes() > 0)
    {
        auto const before{buffer.ReadableBytes()};
        this->HandleMessage(buffer);
        if (buffer.ReadableBytes() == before)
        {
            break;
        }
    }
    return true;
}

void SigConnection::OnClose()
{
    quit_ = true;
}

void SigConnection::HandleMessage(BufferReader& buffer)
{
    if (buffer.ReadableBytes() < sizeof(packet_head))
    {
        return;
    }
    packet_head* head = (packet_head*)buffer.Peek();
    if (buffer.ReadableBytes() < head->len)
    {
        return;  //要去返回true,不能返回false
    }
    //数据完整
    switch (head->cmd)
    {
        case JOIN:
            doJoin(head);  //处理创建房间
            break;
        case OBTAINSTREAM:
            if (head->len == sizeof(ObtainStreamReply_body) && this->state_ == PULLER &&
                reinterpret_cast<ObtainStreamReply_body const*>(head)->result != S_OK_)
            {
                this->state_ = IDLE;
                qDebug() << "获取流请求失败";
                streamFailureCb_();
            }
            break;
        case PLAYSTREAM:
            doPlayStream(head);
            break;
        case CREATESTREAM:
            doCreateStream(head);
            break;
        case DELETESTREAM:
            doDeleteStream(head);
            break;
        case MOUSE:
            doMouseEvent(head);
            break;
        case MOUSEMOVE:
            doMouseMoveEvent(head);
            break;
        case KEY:
            doKeyEvent(head);
            break;
        case WHEEL:
            doWheelEvent(head);
            break;
        default:
            break;
    }
    //更新bufferr缓冲区
    buffer.Retrieve(head->len);
}

qint32 SigConnection::Join()
{
    //创建房间
    if (state_ != NONE)  //当前已经创建房间
    {
        return -1;
    }
    //申请创建房间
    Join_body body;
    if (type_ == CONTROLLED)
    {
        body.SetId(code_.toStdString());  //设置识别码，由外部传入
    }
    else  //控制端，就需要重新创建一个匿名code
    {
        body.SetId("154564");  //设置识别码，由外部传入
    }
    this->Send((char const*)&body, body.len);
    return 0;
}

qint32 SigConnection::obtainStream()
{
    //获取流，由控制端主动发送
    if (state_ == IDLE && type_ == CONTROLLING)
    {
        //获取流
        ObtainStream_body body;
        body.SetId(code_.toStdString());  //id就是标识符，每个客户端有一个标识符
        this->Send((char const*)&body, body.len);
        return 0;
    }
    return -1;
}

void SigConnection::doJoin(packet_head const* data)
{
    //处理创建房间
    JoinReply_body* reply = (JoinReply_body*)data;
    if (reply->result == S_OK)
    {
        //更新状态
        state_ = IDLE;
        if (type_ == CONTROLLING)
        {
            //控制端开始申请流
            if (obtainStream() != 0)
            {
                qDebug() << "获取流请求发送失败";
                streamFailureCb_();
            }
            else
            {
                state_ = PULLER;
                qDebug() << "获取流请求发送成功";
            }
        }
    }
    else if (type_ == CONTROLLING)
    {
        streamFailureCb_();
    }
}

void SigConnection::doPlayStream(packet_head const* data)
{
    //播放流，控制端来去播放
    if (state_ == PULLER && type_ == CONTROLLING)
    {
        //开始播放流
        PlayStream_body* playStream = (PlayStream_body*)data;
        if (playStream->result == S_OK)
        {
            //需要获取这个流地址
            //通过这个回调函数返回
            qDebug() << "开始播放流";
            if (startStreamCb_)
            {
                startStreamCb_(QString::fromStdString(playStream->GetStreamAddress()));
            }
        }
        else
        {
            this->state_ = IDLE;
            qDebug() << "播放流失败";
            streamFailureCb_();
        }
    }
}

void SigConnection::doCreateStream(packet_head const* data)
{
    //创建流，由被控端来处理
    if (state_ == IDLE && type_ == CONTROLLED)
    {
        CreateStreamReply_body reply;
        //准备一个流地址
        QString streamAddr = rtmpPublishPrefix_ + QString::number(++streamIndex);
        //开始推流
        if (startStreamCb_)
        {
            //传到外部，由这个推流器开始推流 ,是否推流成功
            if (startStreamCb_(streamAddr))
            {
                //推流成功
                reply.SetStreamAddress(streamAddr.toStdString());
                reply.SetCode((ResultCode)0);
                //发送
                qDebug() << "streamaddr: " << reply.GetStreamAddress().c_str()
                         << "len: " << reply.len;
                this->Send((char const*)&reply, reply.len);
                state_ = PUSHER;
            }
            else
            {
                //推流失败
                qDebug() << "streamaddr failed: ";
                reply.SetCode(SERVER_ERROR);
                this->Send((char const*)&reply, reply.len);
            }
        }
    }
}

void SigConnection::doDeleteStream(packet_head const* data)
{
    //删除流 如果推流端发现这个拉流数量为0,我们就需要停止推流，如果有一个或者多个拉流端就需要继续推流‘
    DeleteStream_body* body = (DeleteStream_body*)data;
    if (body->streamCount == 0)
    {
        this->state_ = IDLE;
        //停止推流
        if (stopStreamCb_)
        {
            stopStreamCb_();
        }
    }
}

void SigConnection::doMouseEvent(packet_head const* data)
{
    //处理鼠标按下松开事件
    Mouse_Body* body = (Mouse_Body*)data;
    DWORD dwFlags = 0;
    if (body->type == PRESS)
    {
        dwFlags |= (body->mouseButtons & MouseType::LeftButton) ? MOUSEEVENTF_LEFTDOWN : 0;
        dwFlags |= (body->mouseButtons & MouseType::RightButton) ? MOUSEEVENTF_RIGHTDOWN : 0;
        dwFlags |= (body->mouseButtons & MouseType::MiddleButton) ? MOUSEEVENTF_MIDDLEDOWN : 0;
    }
    else if (body->type == RELEASE)
    {
        dwFlags |= (body->mouseButtons & MouseType::LeftButton) ? MOUSEEVENTF_LEFTUP : 0;
        dwFlags |= (body->mouseButtons & MouseType::RightButton) ? MOUSEEVENTF_RIGHTUP : 0;
        dwFlags |= (body->mouseButtons & MouseType::MiddleButton) ? MOUSEEVENTF_MIDDLEUP : 0;
    }
    //模拟事件
    if (dwFlags != 0)
    {
        INPUT input = {0};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = dwFlags;
        SendInput(1, &input, sizeof(input));
    }
}

void SigConnection::doMouseMoveEvent(packet_head const* data)
{
    //鼠标移动
    //传来的时候他是一个double 左边和右边，我们需要去组成浮点数，这个值他是一个比值(x/w,y/h),组成一个浮点数，乘上当前这个电脑高/宽，来获取当前的坐标
    MouseMove_Body* body = (MouseMove_Body*)data;
    //获取当前电脑宽高
    double combined_x =
        (static_cast<double>(body->xl_ratio) + (static_cast<double>(body->xr_ratio) / 100.0f)) /
        100.0f;
    double combined_y =
        (static_cast<double>(body->yl_ratio) + (static_cast<double>(body->yr_ratio) / 100.0f)) /
        100.0f;
    const int x{static_cast<int>(combined_x * this->screen_->size().width())};
    const int y{static_cast<int>(combined_y * this->screen_->size().height())};
    QCursor::setPos(x, y);
}

void SigConnection::doKeyEvent(packet_head const* data)
{
    //获取键值去模拟
    Key_Body* body = (Key_Body*)data;
    DWORD vk = body->key;
    qDebug() << "key: " << vk;
    INPUT input[1];
    ZeroMemory(input, sizeof(input));
    //操作类型是按下，松开
    int op = body->type ? KEYEVENTF_KEYUP : 0;
    input[0].type = INPUT_KEYBOARD;
    input[0].ki.wVk = vk;
    input[0].ki.dwFlags = op;
    input[0].ki.wScan = MapVirtualKey(vk, 0);
    input[0].ki.time = 0;
    input[0].ki.dwExtraInfo = 0;
    SendInput(1, input, sizeof(input));
}

void SigConnection::doWheelEvent(packet_head const* data)
{
    Wheel_Body* body = (Wheel_Body*)data;
    //获取滚轮是向上还是向下滚动
    INPUT input = {0};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_WHEEL;
    input.mi.mouseData = body->wheel * 240;
    SendInput(1, &input, sizeof(input));
}
