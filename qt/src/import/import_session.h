#ifndef ARP_IMPORT_SESSION_H
#define ARP_IMPORT_SESSION_H

#include "import_db_backend.h"
#include "import_document.h"
#include "import_version_sync.h"

#include <QObject>
#include <QString>

namespace arp {
namespace import {

class ImportSession : public QObject {
    Q_OBJECT

public:
    explicit ImportSession(QObject *parent = 0);

    ImportDbBackend *backend();
    ImportVersionSync *versionSync();

    /* 接上真实库后，导入向导的写入改走 arp::db::Database；db 归调用方所有。disconnectDb 回到内存假库。 */
    bool connectDb(arp::db::Database *db, QString *errorMessage);
    void disconnectDb();

    bool applyDocument(const ImportDocument &document, QString *errorMessage);
    void cancel();
    bool isCancelled() const;

signals:
    void progressChanged(int current, int total, const QString &message);

private:
    ImportDbBackend m_backend;
    ImportVersionSync m_versionSync;
    bool m_cancelled;

    bool writeRow(const ImportRow &row, QString *errorMessage);
};

} // namespace import
} // namespace arp

#endif
