#ifndef ARP_DBCFG_BACKEND_H
#define ARP_DBCFG_BACKEND_H

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbcfg {

struct DbConnectionFields {
    QString driver;
    QString library;
    QString host;
    int port;
    QString database;
    QString user;

    DbConnectionFields()
        : port(0) {
    }
};

struct DbTablePage {
    QStringList columnNames;
    QVector<QStringList> rows;
};

class DbCfgBackend {
public:
    virtual ~DbCfgBackend() {}

    virtual bool isLiveDatabase() const = 0;
    virtual QString displayName() const = 0;

    virtual bool loadConnectionFields(DbConnectionFields *fields, QString *errorMessage) = 0;
    virtual bool saveConnectionFields(const DbConnectionFields &fields, QString *errorMessage) = 0;
    virtual void setLocation(const QString &iniPath, const QString &libraryDir) = 0;

    virtual bool testConnection(QString *errorMessage) = 0;

    virtual bool fetchTablePage(const QString &tableName,
                                int offset,
                                int limit,
                                DbTablePage *page,
                                QString *errorMessage) = 0;

    virtual bool applyTableRows(const QString &tableName,
                                const QStringList &columnNames,
                                const QVector<QStringList> &rows,
                                QString *errorMessage) = 0;
};

typedef DbCfgBackend *(*LiveBackendFactory)(const QString &iniPath, const QString &libraryDir);

DbCfgBackend *createFakeBackend();
void installLiveBackendFactory(LiveBackendFactory factory);
DbCfgBackend *createLiveBackend(const QString &iniPath, const QString &libraryDir);
DbCfgBackend *createArpLiveBackend(const QString &iniPath, const QString &libraryDir);
DbCfgBackend *createArpDbBackend(const QString &iniPath, const QString &libraryDir);

void destroyBackend(DbCfgBackend *backend);

} // namespace dbcfg
} // namespace arp

#endif
