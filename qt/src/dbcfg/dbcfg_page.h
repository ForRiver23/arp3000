#ifndef ARP_DBCFG_PAGE_H
#define ARP_DBCFG_PAGE_H

#include "dbcfg_backend.h"

#include <QWidget>

class QLabel;
class QResizeEvent;
class QScrollArea;
class QShowEvent;

namespace arp {
namespace dbcfg {

class DbcfgConnectionWidget;
class DbcfgBrowseWidget;

class DbcfgPage : public QWidget {
    Q_OBJECT

public:
    explicit DbcfgPage(QWidget *parent = 0);
    ~DbcfgPage();

    void setIniPath(const QString &iniPath);
    void setLibraryDir(const QString &libraryDir);

    DbcfgConnectionWidget *connectionWidget() const;
    DbcfgBrowseWidget *browseWidget() const;

protected:
    void showEvent(QShowEvent *event);
    void resizeEvent(QResizeEvent *event);

private slots:
    void onStatusMessage(const QString &message);
    void onConnectionFinished(bool useLiveDatabase);

private:
    void rebuildBackend();
    void tightenConnectionHeight();

    QString m_iniPath;
    QString m_libraryDir;
    DbCfgBackend *m_memory;
    DbCfgBackend *m_live;

    DbcfgConnectionWidget *m_connection;
    QScrollArea *m_connectionScroll;
    DbcfgBrowseWidget *m_browse;
    QLabel *m_statusBar;
};

} // namespace dbcfg
} // namespace arp

#endif
