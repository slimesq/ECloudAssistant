#include <winsock2.h>
#include "ClientConfig.h"
#include "ECloudAssistant.h"
#include <QApplication>
#include <QDir>
#include <QMessageBox>

namespace
{
class WinsockSession
{
public:
    WinsockSession() noexcept
    {
        WSADATA data{};
        this->m_status = WSAStartup(MAKEWORD(2, 2), &data);
    }

    ~WinsockSession() noexcept
    {
        if (this->m_status == 0)
        {
            WSACleanup();
        }
    }

    WinsockSession(WinsockSession const&) = delete;
    WinsockSession& operator=(WinsockSession const&) = delete;

    int status() const noexcept
    {
        return this->m_status;
    }

private:
    int m_status{};
};
}

int main(int argc, char* argv[])
{
    // 让 Winsock 在窗口、网络线程和 QApplication 销毁之后再清理。
    WinsockSession winsock{};
    QApplication app{argc, argv};
    if (const auto status{winsock.status()}; status != 0)
    {
        QMessageBox::critical(nullptr,
                              QStringLiteral("ECloudAssistant 网络初始化失败"),
                              QStringLiteral("WSAStartup 失败，错误码 %1。").arg(status));
        return 1;
    }

    const auto path = QDir(QCoreApplication::applicationDirPath())
                          .filePath(QStringLiteral("config/servers.conf"));
    QString error;
    const auto config = ClientConfig::Load(path, error);
    if (!config)
    {
        QMessageBox::critical(nullptr, QStringLiteral("ECloudAssistant 配置错误"), error);
        return 1;
    }

    ECloudAssistant window(*config);
    window.show();
    return app.exec();
}
