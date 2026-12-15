#ifndef ARP_OPERATE_ONLINE_MODIFY_H
#define ARP_OPERATE_ONLINE_MODIFY_H

#include "arp/operate/export.h"

#include <QCoreApplication>
#include <QString>
#include <QVector>
#include <QtGlobal>

#include <functional>

namespace arp {

namespace db {
class Database;
}

namespace operate {

/*
 * 在线修改的统一提交入口：组态工具改了配置，经这里在同一个事务里写版本记录
 * （CFGMODIFYINDEXLOG、CFGMODIFYLOG、RTMODIFYONLINE、TABLEMODIFYTIME、DBMODIFYVERSION）。
 * 一次提交一个版本，写法满足主备节点装库日志的规则（ModifyServer::applySync）。
 * 各列的填法和暂定取值见 docs/data/online-modify.md。
 */

// RTMODIFYONLINE.MODIFYTYPE（暂定，原系统取值待用户提供）。
enum OnlineModifyType {
    OnlineModifyInsert = 1,
    OnlineModifyUpdate = 2,
    OnlineModifyDelete = 3
};

// CFGMODIFYINDEXLOG.INDEXTYPE：改动来自哪里（暂定，画布原来就写 2）。
enum OnlineModifySource {
    OnlineModifySourceDbConfig = 1,
    OnlineModifySourcePicture = 2,
    OnlineModifySourceMaintenance = 3
};

// 一张表里一行的改动。recordId 是这一行的主键值；主键不是单个整数列时写 0。
struct ARP_OPERATE_MODIFY_EXPORT OnlineModifyChange {
    QString tableName;
    qint64 recordId;
    int modifyType;
    // CFGMODIFYLOG.CONTENTBEFORE / CONTENTAFTER。原系统格式未知，空串写 NULL（现在调用方都给空串）。
    QString contentBefore;
    QString contentAfter;

    OnlineModifyChange();
    static OnlineModifyChange insert(const QString &tableName, qint64 recordId);
    static OnlineModifyChange update(const QString &tableName, qint64 recordId);
    static OnlineModifyChange remove(const QString &tableName, qint64 recordId);
};

struct ARP_OPERATE_MODIFY_EXPORT OnlineModifyRequest {
    // CFGMODIFYINDEXLOG.MODIFYCONTENT，超过 80 字截断。
    QString summary;
    // 修改人、保存人，不能为空。
    QString modifyUser;
    QString saveUser;
    int source;
    // CFGMODIFYINDEXLOG.SAVEHISTORY。缺省保存：历史清理不删，版本才连续。
    bool saveHistory;
    QVector<OnlineModifyChange> changes;

    OnlineModifyRequest();
};

// 表号（TABLETYPE、TABLEMODIFYTIME.TABLEID）：表在 oracle_structure.sql 里的建表顺序，从 1 起。
// 表名不在结构文件里时返回 0。原系统表号未知（待用户提供）。
ARP_OPERATE_MODIFY_EXPORT qint64 tableTypeOf(const QString &tableName);
// 按表号反查表名；越界或未知表号返回空串。
ARP_OPERATE_MODIFY_EXPORT QString tableNameOf(qint64 tableType);
// 结构文件里的全部表名，按建表顺序（自检拿它对照导出）。
ARP_OPERATE_MODIFY_EXPORT QVector<QString> knownTableNames();

class ARP_OPERATE_MODIFY_EXPORT OnlineModifyLog {
    Q_DECLARE_TR_FUNCTIONS(OnlineModifyLog)

public:
    // db 由调用方持有，必须已经打开。
    explicit OnlineModifyLog(db::Database *db);

    // 只写版本记录（数据已经由调用方写好）。成功时 version 是新版本号（可为空）。
    bool commit(const OnlineModifyRequest &request, qint64 *version, QString *error);
    // 先执行 apply（调用方写配置表，失败时给出原因并返回假），再写版本记录，全部在一个事务里：
    // 任何一步失败整体回滚。调用方已经开了事务时不另开，记录随调用方的事务提交或回滚。
    // 驱动不支持事务时按顺序执行，失败可能留下一半，错误里写明。
    bool commit(const OnlineModifyRequest &request, const std::function<bool(QString *)> &apply,
                qint64 *version, QString *error);

private:
    OnlineModifyLog(const OnlineModifyLog &) = delete;
    OnlineModifyLog &operator=(const OnlineModifyLog &) = delete;

    bool validate(const OnlineModifyRequest &request, QString *error) const;
    bool writeRecords(const OnlineModifyRequest &request, qint64 *version, QString *error);

    db::Database *m_db;
};

} // namespace operate
} // namespace arp

#endif // ARP_OPERATE_ONLINE_MODIFY_H
