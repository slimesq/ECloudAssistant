#include "ClientConfig.h"
#include "ECloudAssistant.h"
#include <QApplication>
#include <QDir>
#include <QMessageBox>

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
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
