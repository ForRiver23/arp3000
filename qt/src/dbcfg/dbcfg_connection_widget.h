#ifndef ARP_DBCFG_CONNECTION_WIDGET_H
#define ARP_DBCFG_CONNECTION_WIDGET_H

#include "dbcfg_backend.h"

#include <QWidget>

class QComboBox;
class QLineEdit;
class QLabel;
class QPushButton;
class QSpinBox;

namespace arp {
namespace dbcfg {

class DbcfgConnectionWidget : public QWidget {
    Q_OBJECT

public:
    explicit DbcfgConnectionWidget(QWidget *parent = 0);

    void setBackend(DbCfgBackend *backend);
    void setIniPath(const QString &iniPath);
    void reloadFromBackend();

    DbConnectionFields currentFields() const;
    QString iniPath() const;

signals:
    void connectionApplied();
    void statusMessage(const QString &message);

private slots:
    void onDriverChanged(int index);
    void onSaveClicked();
    void onTestClicked();

private:
    void buildUi();
    void applyFieldsToUi(const DbConnectionFields &fields);
    void showError(const QString &message);

    DbCfgBackend *m_backend;
    QString m_iniPath;

    QComboBox *m_driver;
    QLineEdit *m_library;
    QLineEdit *m_host;
    QSpinBox *m_port;
    QLineEdit *m_database;
    QLineEdit *m_user;
    QLabel *m_passwordHint;
    QPushButton *m_saveButton;
    QPushButton *m_testButton;
};

} // namespace dbcfg
} // namespace arp

#endif
