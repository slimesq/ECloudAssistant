#ifndef REMOTEWGT_H
#define REMOTEWGT_H
#include <QLineEdit>
#include <QWidget>
#include <QPushButton>
#include "RemoteManager.h"

struct ClientConfig;

class RemoteWgt : public QWidget
{
    Q_OBJECT
public:
    explicit RemoteWgt(const ClientConfig& config, QWidget* parent = nullptr);
public slots:
    void handleLogined(std::string const ip, uint16_t port);
    void handleLoginUnavailable(const QString& reason);
    void handleLocalCodeChanged(const QString& code);

private:
    QString ip_;
    QString connectionError_;
    uint16_t port_{};
    QLineEdit* selfCodeEdit_;
    QLineEdit* rmoteCodeEdit_;
    QPushButton* startRmoteBtn_;
    std::unique_ptr<RemoteManager> manager_;
};

#endif  // REMOTEWGT_H
