#pragma once

#include <QString>
#include <optional>

struct ClientEndpoint
{
    QString ip;
    quint16 port{};
};

struct ClientConfig
{
    ClientEndpoint load;
    ClientEndpoint rtmp;
    QString localCode;

    static std::optional<ClientConfig> Load(const QString& path, QString& error);
    static bool IsValidLocalCode(const QString& code);
    bool SaveLocalCode(const QString& code, QString& error) const;

private:
    QString path_;
};
