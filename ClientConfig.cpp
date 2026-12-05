#include "ClientConfig.h"

#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QStringList>
#include <algorithm>

std::optional<ClientConfig> ClientConfig::Load(const QString& path, QString& error)
{
    error.clear();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        error = QStringLiteral("%1: %2").arg(path, file.errorString());
        return std::nullopt;
    }

    struct Setting
    {
        QString value;
        int line{};
    };
    const QStringList keys = {QStringLiteral("load.ip"), QStringLiteral("load.port"),
                              QStringLiteral("rtmp.ip"), QStringLiteral("rtmp.port")};
    QHash<QString, Setting> settings;
    const auto lineError = [&](int line, const QString& message) {
        error = QStringLiteral("%1:%2: %3").arg(path).arg(line).arg(message);
    };

    int lineNumber{};
    while (!file.atEnd())
    {
        QString line = QString::fromUtf8(file.readLine());
        if (file.error() != QFileDevice::NoError)
        {
            error = QStringLiteral("%1: %2").arg(path, file.errorString());
            return std::nullopt;
        }
        ++lineNumber;
        if (lineNumber == 1 && line.startsWith(QChar::ByteOrderMark))
        {
            line.remove(0, 1);
        }
        const auto comment = line.indexOf(QLatin1Char('#'));
        if (comment >= 0)
        {
            line.truncate(comment);
        }
        line = line.trimmed();
        if (line.isEmpty())
        {
            continue;
        }

        const auto equals = line.indexOf(QLatin1Char('='));
        if (equals < 0)
        {
            lineError(lineNumber, QStringLiteral("expected key = value"));
            return std::nullopt;
        }
        const auto key = line.left(equals).trimmed();
        if (!keys.contains(key))
        {
            lineError(lineNumber, QStringLiteral("unknown setting '%1'").arg(key));
            return std::nullopt;
        }
        if (settings.contains(key))
        {
            lineError(lineNumber, QStringLiteral("duplicate setting '%1'").arg(key));
            return std::nullopt;
        }
        settings.insert(key, {line.mid(equals + 1).trimmed(), lineNumber});
    }

    for (const auto& key : keys)
    {
        if (!settings.contains(key))
        {
            error = QStringLiteral("%1: missing setting '%2'").arg(path, key);
            return std::nullopt;
        }
    }

    const auto readEndpoint = [&](const QString& name, ClientEndpoint& endpoint) {
        const auto ip = settings.value(name + QStringLiteral(".ip"));
        const QHostAddress address(ip.value);
        if (address.protocol() != QAbstractSocket::IPv4Protocol ||
            address.toString() != ip.value || address == QHostAddress::AnyIPv4 ||
            address == QHostAddress::Broadcast || address.isMulticast())
        {
            lineError(ip.line, QStringLiteral("%1.ip must be a destination IPv4 address").arg(name));
            return false;
        }

        const auto setting = settings.value(name + QStringLiteral(".port"));
        bool ok{};
        const auto port = setting.value.toUShort(&ok, 10);
        const bool decimal = std::all_of(setting.value.cbegin(), setting.value.cend(), [](QChar ch) {
            return ch >= QLatin1Char('0') && ch <= QLatin1Char('9');
        });
        if (!ok || !decimal || port == 0)
        {
            lineError(setting.line, QStringLiteral("%1.port must be between 1 and 65535").arg(name));
            return false;
        }
        endpoint = {ip.value, port};
        return true;
    };

    ClientConfig config;
    if (!readEndpoint(QStringLiteral("load"), config.load) ||
        !readEndpoint(QStringLiteral("rtmp"), config.rtmp))
    {
        return std::nullopt;
    }
    return config;
}
