#ifndef ARP_DBCFG_CONNECTION_WIDGET_H
#define ARP_DBCFG_CONNECTION_WIDGET_H

#include "dbcfg_backend.h"

#include <QWidget>

class QComboBox;
class QLineEdit;
class QLabel;
class QPushButton;
class QSpinBox;
class QProgressDialog;
class QThread;

namespace arp {
namespace dbcfg {

class DbcfgConnectWorker;

class DbcfgConnectionWidget : public QWidget {
    Q_OBJECT

public:
    explicit DbcfgConnectionWidget(QWidget *parent = 0);
    ~DbcfgConnectionWidget();

    void setBackend(DbCfgBackend *backend);
    void setIniPath(const QString &iniPath);
    void reloadFromBackend();
    void shutdownProbe();
    bool probeRunning() const;

    DbConnectionFields currentFields() const;
    QString iniPath() const;

signals:
    void connectionFinished(bool useLiveDatabase);
    void statusMessage(const QString &message);

private slots:
    void onDriverChanged(int index);
    void onSaveClicked();
    void onTestClicked();
    void onProbeCanceled();
    void onProbeProgress(int percent, const QString &message);
    void onProbeFinished(bool success, const QString &message);

private:
    void buildUi();
    void applyFieldsToUi(const DbConnectionFields &fields);
    void showError(const QString &message);
    void setLinkText(const QString &text);
    void setBusy(bool busy);

    DbCfgBackend *m_backend;
    QString m_iniPath;
    bool m_cancelProbe;

    QComboBox *m_driver;
    QLineEdit *m_library;
    QLineEdit *m_host;
    QSpinBox *m_port;
    QLineEdit *m_database;
    QLineEdit *m_user;
    QLabel *m_passwordHint;
    QLabel *m_linkState;
    QLabel *m_iniLabel;
    QPushButton *m_saveButton;
    QPushButton *m_testButton;

    QThread *m_probeThread;
    DbcfgConnectWorker *m_probeWorker;
    QProgressDialog *m_progress;
};

} // namespace dbcfg
} // namespace arp

#endif
