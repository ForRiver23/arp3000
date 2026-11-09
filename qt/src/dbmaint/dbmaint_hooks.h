#ifndef ARP_DBMAINT_HOOKS_H
#define ARP_DBMAINT_HOOKS_H

#include "dbmaint_session.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbmaint {

class ProgressSink {
public:
    virtual ~ProgressSink() {}
    virtual void report(int done, int total, const QString &text) = 0;
    virtual bool cancelled() const = 0;
};

/* 导入、导出、备份、恢复都从这里进入。没有对应任务表时，默认实现只回调，不写库。 */
class MaintenanceHooks {
public:
    virtual ~MaintenanceHooks() {}

    virtual QString importModeLabel() const = 0;
    virtual QString exportModeLabel() const = 0;
    virtual QString backupModeLabel() const = 0;

    virtual bool importRows(Session *session,
                            const QString &table,
                            const QStringList &columns,
                            const QVector<QVector<SqlValue> > &rows,
                            ProgressSink *progress,
                            QString *summary,
                            QString *errorMessage) = 0;

    virtual bool exportTable(Session *session,
                             const QString &table,
                             const QString &filePath,
                             ProgressSink *progress,
                             QString *summary,
                             QString *errorMessage) = 0;

    virtual bool backup(Session *session,
                        const QString &note,
                        ProgressSink *progress,
                        QString *summary,
                        QString *errorMessage) = 0;

    virtual bool restore(Session *session,
                         const QString &note,
                         ProgressSink *progress,
                         QString *summary,
                         QString *errorMessage) = 0;
};

class SchemaGapHooks : public MaintenanceHooks {
public:
    QString importModeLabel() const;
    QString exportModeLabel() const;
    QString backupModeLabel() const;

    bool importRows(Session *session,
                    const QString &table,
                    const QStringList &columns,
                    const QVector<QVector<SqlValue> > &rows,
                    ProgressSink *progress,
                    QString *summary,
                    QString *errorMessage);

    bool exportTable(Session *session,
                     const QString &table,
                     const QString &filePath,
                     ProgressSink *progress,
                     QString *summary,
                     QString *errorMessage);

    bool backup(Session *session,
                const QString &note,
                ProgressSink *progress,
                QString *summary,
                QString *errorMessage);

    bool restore(Session *session,
                 const QString &note,
                 ProgressSink *progress,
                 QString *summary,
                 QString *errorMessage);
};

/* 导入导出写已有配置表。备份和恢复仍是缺表回调。 */
class ConfigTableHooks : public SchemaGapHooks {
public:
    QString importModeLabel() const;
    QString exportModeLabel() const;

    bool importRows(Session *session,
                    const QString &table,
                    const QStringList &columns,
                    const QVector<QVector<SqlValue> > &rows,
                    ProgressSink *progress,
                    QString *summary,
                    QString *errorMessage);

    bool exportTable(Session *session,
                     const QString &table,
                     const QString &filePath,
                     ProgressSink *progress,
                     QString *summary,
                     QString *errorMessage);
};

} // namespace dbmaint
} // namespace arp

#endif
