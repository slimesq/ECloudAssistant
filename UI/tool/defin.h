#ifndef DEFIN_H
#define DEFIN_H
#include <cstdint>
#include <string>
#include <array>
#include <algorithm>
#include <cstddef>

namespace protocol
{
template <std::size_t Capacity>
void setFixedString(std::array<char, Capacity>& _field, std::string const& _value)
{
    auto const count{_value.copy(_field.data(), _field.size())};
    std::fill(_field.begin() + count, _field.end(), '\0');
}

template <std::size_t Capacity>
std::string getFixedString(std::array<char, Capacity> const& _field)
{
    auto const end{std::find(_field.begin(), _field.end(), '\0')};
    return std::string{_field.begin(), end};
}
}  // namespace protocol

#pragma pack(push, 1)
enum Cmd : uint16_t
{
    Monitor,
    ERROR_,
    Login,
    Register,
    Destroy,
    JOIN,
    OBTAINSTREAM,
    CREATESTREAM,
    PLAYSTREAM,
    DELETESTREAM,
    MOUSE,
    MOUSEMOVE,
    KEY,
    WHEEL,
};

enum ResultCode
{
    S_OK_ = 0,
    SERVER_ERROR,
    REQUEST_TIMEOUT,
    ALREADY_REGISTERED,
    USER_DISAPPEAR,
    ALREADY_LOGIN,
    VERIFICATION_FAILED,
};

struct packet_head
{
    packet_head() : len(-1), cmd(-1)
    {
    }
    uint16_t len;
    uint16_t cmd;
};

struct Login_Info : public packet_head
{
    Login_Info() : packet_head()
    {
        cmd = Login;
        len = sizeof(Login_Info);
        timestamp = -1;
    }
    uint64_t timestamp;
};

//登录应答
struct LoginReply : public packet_head
{
    LoginReply() : packet_head()
    {
        cmd = Login;  //如果请求超时，将这个cmd置为ERROR
        len = sizeof(LoginReply);
        port = -1;
        ip.fill('\0');
    }
    uint16_t port;
    std::array<char, 16> ip;
};

struct UserRegister : public packet_head
{
    UserRegister() : packet_head()
    {
        cmd = Register;
        len = sizeof(UserRegister);
    }
    void SetCode(std::string const& _value)
    {
        protocol::setFixedString(this->code, _value);
    }
    std::string GetCode() const
    {
        return protocol::getFixedString(this->code);
    }
    void SetName(std::string const& _value)
    {
        protocol::setFixedString(this->name, _value);
    }
    std::string GetName() const
    {
        return protocol::getFixedString(this->name);
    }
    void SetCount(std::string const& _value)
    {
        protocol::setFixedString(this->count, _value);
    }
    std::string GetCount() const
    {
        return protocol::getFixedString(this->count);
    }
    void SetPasswd(std::string const& _value)
    {
        protocol::setFixedString(this->passwd, _value);
    }
    std::string GetPasswd() const
    {
        return protocol::getFixedString(this->passwd);
    }
    std::array<char, 20> code{};
    std::array<char, 20> name{};
    std::array<char, 12> count{};
    std::array<char, 20> passwd{};
    uint64_t timestamp;
};

struct UserLogin : public packet_head
{
    UserLogin() : packet_head()
    {
        cmd = Login;
        len = sizeof(UserLogin);
    }
    void SetCode(std::string const& _value)
    {
        protocol::setFixedString(this->code, _value);
    }
    std::string GetCode() const
    {
        return protocol::getFixedString(this->code);
    }
    void SetCount(std::string const& _value)
    {
        protocol::setFixedString(this->count, _value);
    }
    std::string GetCount() const
    {
        return protocol::getFixedString(this->count);
    }
    void SetPasswd(std::string const& _value)
    {
        protocol::setFixedString(this->passwd, _value);
    }
    std::string GetPasswd() const
    {
        return protocol::getFixedString(this->passwd);
    }
    std::array<char, 20> code{};
    std::array<char, 12> count{};
    std::array<char, 33> passwd{};  //Md5
    uint64_t timestamp;
};

struct RegisterResult : public packet_head
{
    RegisterResult() : packet_head()
    {
        cmd = Register;
        len = sizeof(RegisterResult);
    }
    ResultCode resultCode;
};

struct LoginResult : public packet_head
{
    LoginResult() : packet_head()
    {
        cmd = Login;
        len = sizeof(LoginResult);
    }
    void SetIp(std::string const& _value)
    {
        protocol::setFixedString(this->ctrSvrIp, _value);
        this->ctrSvrIp.back() = '\0';
    }
    std::string GetIp() const
    {
        return protocol::getFixedString(this->ctrSvrIp);
    }
    ResultCode resultCode;
    uint16_t port;
    std::array<char, 16> ctrSvrIp{};
};

struct UserDestroy : public packet_head
{
    UserDestroy() : packet_head()
    {
        cmd = Destroy;
        len = sizeof(UserDestroy);
    }
    void SetCode(std::string const& _value)
    {
        protocol::setFixedString(this->code, _value);
    }
    std::string GetCode() const
    {
        return protocol::getFixedString(this->code);
    }
    std::array<char, 20> code{};
};

struct Monitor_body : public packet_head
{
    Monitor_body() : packet_head()
    {
        cmd = Monitor;
        len = sizeof(Monitor_body);
        ip.fill('\0');
    }
    void SetIp(std::string const& _value)
    {
        protocol::setFixedString(this->ip, _value);
        this->ip.back() = '\0';
    }
    std::string GetIp() const
    {
        return protocol::getFixedString(this->ip);
    }
    uint8_t mem;
    std::array<char, 16> ip;
    uint16_t port;
};

//创建房间
struct Join_body : public packet_head
{
    Join_body() : packet_head()
    {
        cmd = JOIN;
        len = sizeof(Join_body);
        id.fill('\0');
    }
    void SetId(std::string const& _value)
    {
        protocol::setFixedString(this->id, _value);
    }
    std::string GetId() const
    {
        return protocol::getFixedString(this->id);
    }
    std::array<char, 10> id;
};
//创建房间应答
struct JoinReply_body : public packet_head
{
    JoinReply_body() : packet_head()
    {
        cmd = JOIN;
        len = sizeof(JoinReply_body);
        result = SERVER_ERROR;
    }
    //设置结果
    void SetCode(ResultCode const code)
    {
        result = code;
    }
    ResultCode result;
};
//获取流
struct ObtainStream_body : public packet_head
{
    ObtainStream_body() : packet_head()
    {
        cmd = OBTAINSTREAM;
        len = sizeof(ObtainStream_body);
        id.fill('\0');
    }
    void SetId(std::string const& _value)
    {
        protocol::setFixedString(this->id, _value);
    }
    std::string GetId() const
    {
        return protocol::getFixedString(this->id);
    }
    std::array<char, 10> id;
};
//获取流应答
struct ObtainStreamReply_body : public packet_head
{
    ObtainStreamReply_body() : packet_head()
    {
        cmd = OBTAINSTREAM;
        len = sizeof(ObtainStreamReply_body);
        result = SERVER_ERROR;
    }
    void SetCode(ResultCode const code)
    {
        result = code;
    }
    ResultCode result;
};
//创建流
struct CreateStream_body : public packet_head
{
    CreateStream_body() : packet_head()
    {
        cmd = CREATESTREAM;
        len = sizeof(CreateStream_body);
    }
};
//创建流应答 流地址和结果
struct CreateStreamReply_body : public packet_head
{
    CreateStreamReply_body() : packet_head()
    {
        cmd = CREATESTREAM;
        len = sizeof(CreateStreamReply_body);
        result = SERVER_ERROR;
        streamAddress.fill('\0');
    }
    void SetStreamAddress(std::string const& _value)
    {
        protocol::setFixedString(this->streamAddress, _value);
    }
    std::string GetStreamAddress() const
    {
        return protocol::getFixedString(this->streamAddress);
    }
    void SetCode(ResultCode const code)
    {
        result = code;
    }
    ResultCode result;
    std::array<char, 70> streamAddress;
};

//播放流 提供播放流地址
struct PlayStream_body : public packet_head
{
    PlayStream_body() : packet_head()
    {
        cmd = PLAYSTREAM;
        len = sizeof(PlayStream_body);
        result = SERVER_ERROR;
        streamAddress.fill('\0');
    }
    void SetStreamAddress(std::string const& _value)
    {
        protocol::setFixedString(this->streamAddress, _value);
    }
    std::string GetStreamAddress() const
    {
        return protocol::getFixedString(this->streamAddress);
    }
    void SetCode(ResultCode const code)
    {
        result = code;
    }
    ResultCode result;
    std::array<char, 70> streamAddress;
};

struct PlayStreamReply_body : public packet_head
{
    PlayStreamReply_body() : packet_head()
    {
        cmd = PLAYSTREAM;
        len = sizeof(PlayStreamReply_body);
        result = SERVER_ERROR;
    }
    void SetCode(ResultCode const code)
    {
        result = code;
    }
    ResultCode result;
};

struct DeleteStream_body : public packet_head
{
    DeleteStream_body() : packet_head()
    {
        cmd = DELETESTREAM;
        streamCount = -1;
        len = sizeof(DeleteStream_body);
    }
    void SetStreamCount(int const count)
    {
        streamCount = count;
    }
    int streamCount;  //推流的时候，如果发现拉流数量为0,我们就需要停止推流，如果流数量不为0，就说明还有客户端连接，不能停止推流
};

enum MouseType : uint8_t
{
    NoButton = 0,
    LeftButton = 1,
    RightButton = 2,
    MiddleButton = 4,
    XButton1 = 8,
    XButton2 = 16,
};

enum MouseKeyType : uint8_t
{
    PRESS,
    RELEASE
};

struct Key_Body : public packet_head
{
    Key_Body() : packet_head()
    {
        cmd = KEY;
        len = sizeof(Key_Body);
    }
    MouseKeyType type;
    uint16_t key;
};

struct Wheel_Body : public packet_head
{
    Wheel_Body() : packet_head()
    {
        cmd = WHEEL;
        len = sizeof(Wheel_Body);
    }
    int8_t wheel;
};

struct MouseMove_Body : public packet_head
{
    MouseMove_Body() : packet_head()
    {
        cmd = MOUSEMOVE;
        len = sizeof(MouseMove_Body);
    }
    uint8_t xl_ratio;
    uint8_t xr_ratio;
    uint8_t yl_ratio;
    uint8_t yr_ratio;
};

struct Mouse_Body : public packet_head
{
    Mouse_Body() : packet_head()
    {
        cmd = MOUSE;
        len = sizeof(Mouse_Body);
    }
    MouseKeyType type;
    MouseType mouseButtons;
};

#pragma pack(pop)
#endif  // DEFIN_H
