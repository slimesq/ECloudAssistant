#include "ClientConfig.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHostAddress>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringList>
#include <algorithm>

namespace
{
const auto codeKey = QStringLiteral("client.code");
const auto invalidCode = QStringLiteral("client.code must contain 1 to 10 letters, digits, underscores or hyphens");
}  // namespace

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
        if (!keys.contains(key) && key != codeKey)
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
    config.path_ = QFileInfo(file).absoluteFilePath();
    const auto code = settings.constFind(codeKey);
    if (code != settings.cend())
    {
        if (!IsValidLocalCode(code->value))
        {
            lineError(code->line, invalidCode);
            return std::nullopt;
        }
        config.localCode = code->value;
    }
    if (!readEndpoint(QStringLiteral("load"), config.load) ||
        !readEndpoint(QStringLiteral("rtmp"), config.rtmp))
    {
        return std::nullopt;
    }
    return config;
}

bool ClientConfig::IsValidLocalCode(const QString& code)
{
    static const QRegularExpression validCode(QStringLiteral("\\A[A-Za-z0-9_-]{1,10}\\z"));
    return validCode.match(code).hasMatch();
}

bool ClientConfig::SaveLocalCode(const QString& code, QString& error) const
{
    error.clear();
    if (!IsValidLocalCode(code))
    {
        error = invalidCode;
        return false;
    }

    QFile input(path_);
    if (!input.open(QIODevice::ReadOnly))
    {
        error = QStringLiteral("%1: %2").arg(path_, input.errorString());
        return false;
    }
    const auto original = input.readAll();
    if (input.error() != QFileDevice::NoError)
    {
        error = QStringLiteral("%1: %2").arg(path_, input.errorString());
        return false;
    }
    input.close();

    const auto encodedCode = code.toLatin1();
    auto lines = original.split('\n');
    bool found = false;
    for (auto& line : lines)
    {
        const auto equals = line.indexOf('=');
        if (equals < 0)
        {
            continue;
        }
        auto key = QString::fromUtf8(line.left(equals)).trimmed();
        if (&line == &lines.front() && key.startsWith(QChar::ByteOrderMark))
        {
            key.remove(0, 1);
            key = key.trimmed();
        }
        if (key != codeKey)
        {
            continue;
        }
        if (found)
        {
            error = QStringLiteral("%1: duplicate setting '%2'").arg(path_, codeKey);
            return false;
        }

        const auto comment = line.indexOf('#', equals + 1);
        const auto end = comment >= 0 ? comment : line.size() - (line.endsWith('\r') ? 1 : 0);
        auto value = ' ' + encodedCode;
        if (comment >= 0)
        {
            value += ' ';
        }
        line.replace(equals + 1, end - equals - 1, value);
        found = true;
    }

    auto updated = lines.join('\n');
    if (!found)
    {
        const QByteArray newline = original.contains("\r\n") ? "\r\n" : "\n";
        if (!updated.isEmpty() && !updated.endsWith('\n'))
        {
            updated += newline;
        }
        updated += codeKey.toLatin1() + " = " + encodedCode + newline;
    }

    QSaveFile output(path_);
    if (!output.open(QIODevice::WriteOnly) ||
        output.write(updated) != updated.size() || !output.commit())
    {
        error = QStringLiteral("%1: %2").arg(path_, output.errorString());
        return false;
    }
    return true;
}
