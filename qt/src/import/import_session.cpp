#include "import_session.h"
#include "import_table_schema.h"
#include "import_translate.h"

#include "arp/operate/online_modify.h"

#include <QFileInfo>
#include <QHash>

namespace arp {
namespace import {

ImportSession::ImportSession(QObject *parent)
    : QObject(parent)
    , m_cancelled(false)
{
    QString error;
    m_backend.openMemory(&error);
}

ImportDbBackend *ImportSession::backend()
{
    return &m_backend;
}

bool ImportSession::connectDb(arp::db::Database *db, QString *errorMessage)
{
    return m_backend.openArpDb(db, errorMessage);
}

void ImportSession::disconnectDb()
{
    QString error;
    m_backend.openMemory(&error);
}

ImportVersionSync *ImportSession::versionSync()
{
    return &m_versionSync;
}

void ImportSession::cancel()
{
    m_cancelled = true;
}

bool ImportSession::isCancelled() const
{
    return m_cancelled;
}

bool ImportSession::writeRow(const ImportRow &row, QString *errorMessage)
{
    if (m_cancelled) {
        if (errorMessage != 0) {
            *errorMessage = importTr("导入已取消");
        }
        return false;
    }
    /* 只写目标表有的列；其余列在校验结论里已经提示不导入。 */
    return m_backend.upsertRow(targetPart(row), errorMessage);
}

bool ImportSession::applyDocument(const ImportDocument &document, QString *errorMessage)
{
    m_cancelled = false;
    QString localError;
    if (!m_backend.beginTransaction(&localError)) {
        if (errorMessage != 0) {
            *errorMessage = localError;
        }
        return false;
    }

    QList<ImportRow> rows = document.rows();
    if ((document.sourceKind() == ImportSourceKind::Icd
         || document.sourceKind() == ImportSourceKind::Cid)
        && !renumberSclKeys(&rows, &localError)) {
        m_backend.rollback();
        if (errorMessage != 0) {
            *errorMessage = localError;
        }
        return false;
    }
    const int total = rows.size();
    for (int i = 0; i < total; ++i) {
        if (m_cancelled) {
            m_backend.rollback();
            if (errorMessage != 0) {
                *errorMessage = importTr("导入已取消");
            }
            return false;
        }
        if (!writeRow(rows.at(i), &localError)) {
            m_backend.rollback();
            if (errorMessage != 0) {
                *errorMessage = localError;
            }
            return false;
        }
        emit progressChanged(i + 1, total, importTr("写入第 %1/%2 行").arg(i + 1).arg(total));
    }

    if (!recordVersion(document, &localError) || !m_backend.commit(&localError)) {
        m_backend.rollback();
        if (errorMessage != 0) {
            *errorMessage = localError;
        }
        return false;
    }
    emit progressChanged(total, total, importTr("完成，版本号 %1").arg(m_versionSync.currentVersion()));
    return true;
}

void ImportSession::setOperatorName(const QString &name)
{
    m_operatorName = name;
}

/* ICD、CID 解析时给的是临时编号（模板、逻辑设备、变量各从 1 起）。按库里三张表现有的最大号往后重编，
 * 逻辑设备和变量里的模板号（MODELID）跟着换，免得同号的行被「有就改」改掉。 */
bool ImportSession::renumberSclKeys(QList<ImportRow> *rows, QString *errorMessage)
{
    qint64 nextModel = 0;
    qint64 nextLd = 0;
    qint64 nextVar = 0;
    if (!m_backend.maxKey(AllowedTable::CfgUnitModel, &nextModel, errorMessage)
        || !m_backend.maxKey(AllowedTable::LdTable61850, &nextLd, errorMessage)
        || !m_backend.maxKey(AllowedTable::VarAssocTable61850, &nextVar, errorMessage)) {
        return false;
    }
    QHash<qint64, qint64> models;
    for (int i = 0; i < rows->size(); ++i) {
        ImportRow &row = (*rows)[i];
        if (row.targetTable() == AllowedTable::CfgUnitModel) {
            const qint64 old = row.value(QLatin1String("UNITMODELID")).toLongLong();
            models.insert(old, ++nextModel);
            row.setValue(QLatin1String("UNITMODELID"), nextModel);
        } else if (row.targetTable() == AllowedTable::LdTable61850) {
            row.setValue(QLatin1String("ID"), ++nextLd);
            row.setValue(QLatin1String("MODELID"),
                         models.value(row.value(QLatin1String("MODELID")).toLongLong()));
        } else if (row.targetTable() == AllowedTable::VarAssocTable61850) {
            row.setValue(QLatin1String("ID"), ++nextVar);
            row.setValue(QLatin1String("MODELID"),
                         models.value(row.value(QLatin1String("MODELID")).toLongLong()));
        }
    }
    return true;
}

/* 接了真实库：本事务写过的行经统一入口记一个版本（调用方已开事务，入口不另开，随事务提交或回滚）。
 * 内存假库没有版本记录，只递增本地号。 */
bool ImportSession::recordVersion(const ImportDocument &document, QString *errorMessage)
{
    const QString reason = importTr("导入：%1").arg(QFileInfo(document.sourcePath()).fileName());
    arp::db::Database *db = m_backend.arpDb();
    if (db == nullptr) {
        m_versionSync.bumpForImport(reason);
        return true;
    }
    arp::operate::OnlineModifyRequest request;
    request.summary = reason;
    request.modifyUser = m_operatorName.isEmpty() ? importTr("组态工具") : m_operatorName;
    request.saveUser = request.modifyUser;
    request.source = arp::operate::OnlineModifySourceDbConfig;
    const QList<ImportDbBackend::WrittenRow> written = m_backend.writtenRows();
    for (int i = 0; i < written.size(); ++i) {
        const QString table = QLatin1String(tableName(written.at(i).table));
        request.changes.append(
            written.at(i).inserted ? arp::operate::OnlineModifyChange::insert(table, written.at(i).key)
                                   : arp::operate::OnlineModifyChange::update(table, written.at(i).key));
    }
    if (request.changes.isEmpty()) {
        // 什么也没改（全部行与库里相同）：不记空版本。
        return true;
    }
    arp::operate::OnlineModifyLog log(db);
    qint64 version = 0;
    if (!log.commit(request, &version, errorMessage)) {
        return false;
    }
    m_versionSync.recordVersion(version, reason);
    return true;
}

} // namespace import
} // namespace arp
