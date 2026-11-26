#ifndef ARP_STUDIO_RECORD_BUFFER_H
#define ARP_STUDIO_RECORD_BUFFER_H

#include "arp/studio/export.h"

#include "arp/studio/studio_store.h"

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVector>

#include <functional>

class QUndoCommand;

namespace arp {
namespace studio {

struct TableDef;

/*
 * 一页里一张表的编辑副本：从 StudioStore 取出 filterColumn = filterValue 的行，
 * 改动先记在这里（经撤销栈的命令），保存时按差异写回：删掉的行 DELETE，新增的行 INSERT，
 * 改过的行 UPDATE。没有过滤列时取整张表。
 */
class ARP_STUDIO_CORE_EXPORT RecordBuffer : public QObject {
    Q_OBJECT
public:
    typedef std::function<bool(const StudioStore *store, int row)> RowFilter;

    struct Line {
        RecordRow values;
        RecordRow original;
        /* 载入时的主键；新增的行为空。 */
        QString originalKey;
    };

    RecordBuffer(StudioStore *store, const QString &table, const QString &filterColumn,
                 const QString &filterValue, QObject *parent = nullptr);

    QString table() const;
    const TableDef *definition() const;
    StudioStore *store() const;

    /* 再加一个过滤条件（与构造时的条件同时满足），并按新条件重读。 */
    void addFilter(const QString &column, const QString &value);
    /* 按行判定过滤（与列值过滤同时满足），用于多列联合挂接等情形，并按新条件重读。 */
    void setRowFilter(const RowFilter &filter);

    void reload();
    int count() const;
    const Line &line(int index) const;
    QString value(int index, int column) const;
    QString keyOf(int index) const;
    int findKey(const QString &key) const;
    bool lineChanged(int index) const;
    bool cellChanged(int index, int column) const;
    bool isModified() const;
    QStringList keys() const;

    /* 新行：空行加上缺省值，主键取库里和副本里都没用过的下一个号。 */
    RecordRow newRow(const QHash<QString, QString> &defaults) const;
    /* 复制一行：主键换成新号，其余列照抄。 */
    RecordRow copyRow(int index) const;

    /* 下面三个只由撤销命令调用。 */
    void setValue(int index, int column, const QString &value);
    void insertLine(int at, const Line &line);
    Line takeLine(int at);

    /* 逐行按字段规则校验。problems 里每条是「主键: 原因」，lines 是对应的行。 */
    bool validateAll(QStringList *problems, QList<int> *lines) const;
    /* 写回：成功的行立即记成已保存；中途失败时返回 false，剩下的改动仍留在副本里。 */
    bool save(QString *error);
    /* 保存前的记账。一页几张表在同一个事务里保存，外层回滚时各表都退回保存前（改动仍在副本里）。 */
    struct Snapshot {
        QVector<Line> lines;
        QStringList loadedKeys;
    };
    Snapshot snapshot() const;
    void restore(const Snapshot &snapshot);

    static QUndoCommand *makeSetCell(RecordBuffer *buffer, int index, int column,
                                     const QString &value, QUndoCommand *parent = nullptr);
    static QUndoCommand *makeInsert(RecordBuffer *buffer, int at, const RecordRow &values,
                                    QUndoCommand *parent = nullptr);
    static QUndoCommand *makeRemove(RecordBuffer *buffer, int at, QUndoCommand *parent = nullptr);

signals:
    void cellUpdated(int index, int column);
    void aboutToInsert(int at);
    void inserted(int at);
    void aboutToRemove(int at);
    void removed(int at);
    void reloaded();

private:
    int storeRowOf(const Line &line) const;
    bool parentsPresent(QString *error) const;

    StudioStore *m_store;
    QString m_table;
    QStringList m_filterColumns;
    QStringList m_filterValues;
    RowFilter m_rowFilter;
    QVector<Line> m_lines;
    QStringList m_loadedKeys;
};

}  // namespace studio
}  // namespace arp

#endif
