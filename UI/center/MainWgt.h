#ifndef MAINWGT_H
#define MAINWGT_H
#include <QWidget>
#include <QStackedWidget>

struct ClientConfig;
class LoginWgt;
class RemoteWgt;
class MainWgt : public QWidget
{
    Q_OBJECT
public:
    explicit MainWgt(const ClientConfig& config, QWidget* parent = nullptr);
public slots:
    void slot_ItemClicked(int index);

private:
    QStackedWidget* stackWgt_;
    LoginWgt* login_;
    RemoteWgt* remoteWgt_;
    QWidget* deviceWgt_;
    QWidget* settingWgt_;
};

#endif  // MAINWGT_H
