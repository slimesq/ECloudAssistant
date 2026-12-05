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

    static std::optional<ClientConfig> Load(const QString& path, QString& error);
};
