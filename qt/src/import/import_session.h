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

    /* 写进库：ICD、CID 来的行先按库里现有的最大号往后重编（renumberSclKeys），全部行写完后在同一个事务里
     * 经在线修改统一入口记一个版本（接了真实库时），运行中的进程和主备节点据此知道配置改了。 */
    bool applyDocument(const ImportDocument &document, QString *errorMessage);
    /* 版本记录里的修改人、保存人；空时写「组态工具」。 */
    void setOperatorName(const QString &name);
    void cancel();
    bool isCancelled() const;

signals:
    void progressChanged(int current, int total, const QString &message);

private:
    ImportDbBackend m_backend;
    ImportVersionSync m_versionSync;
    bool m_cancelled;
    QString m_operatorName;

    bool writeRow(const ImportRow &row, QString *errorMessage);
    bool renumberSclKeys(QList<ImportRow> *rows, QString *errorMessage);
    bool recordVersion(const ImportDocument &document, QString *errorMessage);
};

} // namespace import
} // namespace arp

#endif
