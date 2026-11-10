#include "demo_data.h"

#include "dbmaint_text.h"

namespace arp {
namespace dbmaint {

namespace {

/* 示例语句按 Oracle 写 TO_DATE。SQLite 里日期是文本，去掉这层包装。
 * SQLite 建库脚本已去掉 ISA300BAK，这条示例只在内存示例里写，返回空串表示跳过。 */
QString demoSql(const char *statement, SqlDialect dialect)
{
    QString sql = QString::fromUtf8(statement);
    if (dialect == SqlDialectSqlite) {
        if (sql.contains(QString::fromLatin1("\"ISA300BAK\""))) {
            return QString();
        }
        sql.replace(QString::fromLatin1("TO_DATE('"), QString::fromLatin1("'"));
        sql.replace(QString::fromLatin1("','YYYY-MM-DD HH24:MI:SS')"), QString::fromLatin1("'"));
    }
    return sql;
}

} // namespace

bool seedDemo(Session *session, QString *errorMessage)
{
    if (session == 0) {
        if (errorMessage != 0) {
            *errorMessage = trLine("会话未打开");
        }
        return false;
    }
    const char *const statements[] = {
        "INSERT INTO \"CFGSITE\" (\"SITEID\", \"SITENAME\", \"SITETYPE\") VALUES (1, '示例厂站', 0)",
        "INSERT INTO \"CFGBAY\" (\"BAYID\", \"BAYNAME\", \"SITEID\", \"ABNORMALFLASHFLAG\") VALUES (1, '示例间隔', 1, 0)",
        "INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\") VALUES (1, '示例断路器', 1)",
        "INSERT INTO \"CFGSECTION\" (\"SECTID\", \"SECTNAME\", \"SITEID\", \"NODEALIAID\", \"SEQINNODE\", \"SECTTYPE\") VALUES (1, '示例屏柜', 1, 0, 1, 0)",
        "INSERT INTO \"CFGHOST\" (\"ID\", \"SITEID\", \"HOSTNO\") VALUES (1, 1, 1)",
        "INSERT INTO \"SYSINFOTABLE\" (\"ID\", \"SERVERMODE\", \"CONTROLSTATE\", \"CFGVERSION\", \"UPDATETIME\", \"VERSION\", \"HISTORYDATASTOREYEAR\") VALUES (1, 0, 0, 3, TO_DATE('2024-06-01 08:00:00','YYYY-MM-DD HH24:MI:SS'), 7, 2)",
        "INSERT INTO \"DBMODIFYVERSION\" (\"ID\", \"MODIFYFLAG\", \"DBVERSION\", \"MODIFYRESULT\") VALUES (1, 0, TO_DATE('2024-06-01 08:00:00','YYYY-MM-DD HH24:MI:SS'), 0)",
        "INSERT INTO \"HTDAYSTORE\" (\"ID\", \"SIGTYPE\", \"SIGID\", \"SIGNAME\", \"STOREMODE\", \"STOREPERIOD\") VALUES (1, 1, 1, '示例遥测', 1, 5)",
        "INSERT INTO \"HTDAYSTORE_DATA\" (\"ID\", \"LINKID\", \"YMD\", \"MAXVALUE\") VALUES (1, 1, TO_DATE('2020-01-01 00:00:00','YYYY-MM-DD HH24:MI:SS'), 10)",
        "INSERT INTO \"HTDAYSTORE_DATA\" (\"ID\", \"LINKID\", \"YMD\", \"MAXVALUE\") VALUES (2, 1, TO_DATE('2026-08-01 00:00:00','YYYY-MM-DD HH24:MI:SS'), 12)",
        "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", \"SIGNONLINE\", \"CREATETIME\", \"OVERTIME\") VALUES (1, 1, 1, 0, 0, 1, 1, 1, TO_DATE('2020-05-01 00:00:00','YYYY-MM-DD HH24:MI:SS'), TO_DATE('2020-05-02 00:00:00','YYYY-MM-DD HH24:MI:SS'))",
        "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", \"SIGNONLINE\", \"CREATETIME\") VALUES (2, 1, 1, 0, 0, 1, 1, 1, TO_DATE('2020-05-01 00:00:00','YYYY-MM-DD HH24:MI:SS'))",
        "INSERT INTO \"CFGMODIFYINDEXLOG\" (\"ID\", \"INDEXID\", \"MODIFYTIME\", \"MODIFYCONTENT\", \"SAVEHISTORY\", \"MODIFYUSER\", \"SAVEUSER\", \"INDEXTYPE\") VALUES (1, 1, TO_DATE('2020-01-02 00:00:00','YYYY-MM-DD HH24:MI:SS'), '旧记录', 0, '示例用户', '示例用户', 1)",
        "INSERT INTO \"CFGMODIFYINDEXLOG\" (\"ID\", \"INDEXID\", \"MODIFYTIME\", \"MODIFYCONTENT\", \"SAVEHISTORY\", \"MODIFYUSER\", \"SAVEUSER\", \"INDEXTYPE\") VALUES (2, 2, TO_DATE('2020-01-02 00:00:00','YYYY-MM-DD HH24:MI:SS'), '保留记录', 1, '示例用户', '示例用户', 1)",
        "INSERT INTO \"CFGMODIFYLOG\" (\"ID\", \"INDEXID\", \"TABLETYPE\", \"RECORDID\", \"CONTENTBEFORE\", \"CONTENTAFTER\") VALUES (1, 2, 1, 1, '旧值', '新值')",
        "INSERT INTO \"HTMODIFYINFO\" (\"TABLEID\", \"RECORDID\", \"ISACK\") VALUES (1, 1, 0)",
        "INSERT INTO \"TABLEMODIFYTIME\" (\"TABLEID\", \"TABLENAME\", \"MODIFYTIME\") VALUES (1, 'CFGSITE', TO_DATE('2026-03-01 10:00:00','YYYY-MM-DD HH24:MI:SS'))",
        "INSERT INTO \"HTUSERLOG\" (\"LOCALID\", \"USERNAME\", \"STARTTIME\", \"LOGTYPE\", \"LOGTYPENAME\") VALUES (1, '示例用户', TO_DATE('2026-03-01 10:00:00','YYYY-MM-DD HH24:MI:SS'), 1, '登录')",
        "INSERT INTO \"HTOPERATIONLOG\" (\"LOCALID\", \"CTRLSIGNAME\", \"STARTTIME\", \"OPERATORNAME\", \"OPERATIONRESULT\") VALUES (1, '示例遥控', TO_DATE('2026-04-01 10:00:00','YYYY-MM-DD HH24:MI:SS'), '示例用户', '成功')",
        "INSERT INTO \"USERLOGINFO\" (\"LOGID\", \"USERID\", \"USERNAME\", \"LOGTIME\", \"LOGSTATUS\") VALUES (1, 1, '示例用户', TO_DATE('2026-03-01 10:00:00','YYYY-MM-DD HH24:MI:SS'), 1)",
        "INSERT INTO \"SERVEREXITLOG\" (\"ID\", \"EXITDATE\") VALUES (1, TO_DATE('2026-05-01 00:00:00','YYYY-MM-DD HH24:MI:SS'))",
        "INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", \"STARTTIME\", \"MSEC\", \"SITEID\", \"FLAGACK\", \"YXNAME\") VALUES (1, 1, TO_DATE('2020-02-02 00:00:00','YYYY-MM-DD HH24:MI:SS'), 0, 1, 0, '示例遥信')",
        "INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", \"STARTTIME\", \"MSEC\", \"SITEID\", \"FLAGACK\", \"YXNAME\") VALUES (2, 2, TO_DATE('2026-02-02 00:00:00','YYYY-MM-DD HH24:MI:SS'), 0, 1, 0, '示例遥信')",
        "INSERT INTO \"RTMODIFYONLINE\" (\"ID\", \"TABLETYPE\", \"TABLENAME\", \"RECORDID\", \"MODIFYTIME\", \"UPDATEDBVERSION\", \"MODIFYTYPE\", \"DBTYPE\") VALUES (1, 1, 'CFGSITE', 1, TO_DATE('2026-03-01 10:00:00','YYYY-MM-DD HH24:MI:SS'), 7, 1, 0)",
        "INSERT INTO \"ISA300BAK\" (\"PROCESS_ORDER\", \"DUPLICATE\", \"JOB_MODE\", \"OPERATION\", \"STATE\", \"OBJECT_NAME\", \"COMPLETED_ROWS\", \"ERROR_COUNT\") VALUES (1, 0, '全库', '导出', '完成', '示例对象', 1, 0)"
    };
    const int count = int(sizeof(statements) / sizeof(statements[0]));
    const SqlDialect dialect = session->dialect();
    for (int i = 0; i < count; ++i) {
        const QString sql = demoSql(statements[i], dialect);
        if (sql.isEmpty()) {
            continue;
        }
        if (!session->exec(sql, errorMessage)) {
            return false;
        }
    }
    return true;
}

} // namespace dbmaint
} // namespace arp
