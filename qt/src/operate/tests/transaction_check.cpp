/*
 * arp_db_transaction_check：ABI 版本 3（事务与受影响行数）的自检。
 *
 * 用法：arp_db_transaction_check <arp_db_sqlite 驱动> <旧驱动 arp_db_legacy_v2_driver> <01_schema.sql>
 *
 * SQLite 上核对：提交后数据留下、回滚后数据不留；中途一条失败整体回滚；
 * INSERT、UPDATE（值没变的行也算）、DELETE 的受影响行数；不支持嵌套、没有事务时提交报错；
 * 事务守卫离开作用域自动回滚；关闭连接时进行中的事务被回滚；事务里写含 0 字节的二进制。
 * 旧驱动（只认到版本 2）：版本报告 2，事务和带行数的执行返回错误且不执行语句，
 * 原来的版本 2 接口照常可用；声称版本 3 却缺函数的驱动加载时被拒绝。
 * 用到的表 CFGSITE、FILECONF 来自建库脚本，库文件在临时目录里。返回 0 表示通过。
 */

#include "arp/db/database.h"
#include "arp/db/transaction.h"

#include "arp/core/cli.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QtGlobal>

#include <cstdio>

namespace {

const char kProgram[] = "arp_db_transaction_check";

int g_checks = 0;
int g_failures = 0;

void expect(bool ok, const QString &label) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "%s: 不通过: %s\n", kProgram, label.toUtf8().constData());
    }
}

bool writeIni(const QString &path, const QString &library, const QString &database) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    QString body;
    body += QLatin1String("driver=sqlite\n");
    body += QLatin1String("library=") + library + QLatin1Char('\n');
    body += QLatin1String("host=\nport=0\n");
    body += QLatin1String("database=") + database + QLatin1Char('\n');
    body += QLatin1String("user=\n");
    file.write(body.toUtf8());
    return true;
}

bool openWith(arp::db::Database *db, const QString &library, const QString &dbPath,
              const QString &iniPath, QString *error) {
    if (!writeIni(iniPath, library, dbPath)) {
        *error = QStringLiteral("无法写临时配置");
        return false;
    }
    return db->loadFromIni(iniPath, error) && db->open(error);
}

qint64 siteCount(arp::db::Database *db) {
    QList<arp::DbRow> rows;
    QString error;
    if (!db->queryRows(QStringLiteral("SELECT COUNT(*) FROM CFGSITE"), QList<arp::DbParam>(),
                       &rows, &error)
        || rows.size() != 1) {
        return -100;
    }
    return rows.at(0).at(0).text().toLongLong();
}

QString siteName(arp::db::Database *db, qint64 id) {
    QList<arp::DbRow> rows;
    QString error;
    QList<arp::DbParam> key;
    key << arp::DbParam::integerParam(id);
    if (!db->queryRows(QStringLiteral("SELECT SITENAME FROM CFGSITE WHERE SITEID = ?"), key, &rows,
                       &error)
        || rows.size() != 1) {
        return QString();
    }
    return rows.at(0).at(0).text();
}

bool insertSite(arp::db::Database *db, qint64 id, const QString &name, qint64 *affected,
                QString *error) {
    QList<arp::DbParam> params;
    params << arp::DbParam::integerParam(id) << arp::DbParam::text(name)
           << arp::DbParam::integerParam(1);
    return db->execParams(
        QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, SITETYPE) VALUES (?, ?, ?)"), params,
        affected, error);
}

/* 提交、回滚、中途失败整体回滚。 */
void checkCommitAndRollback(arp::db::Database *db) {
    QString error;
    qint64 affected = 0;
    expect(db->apiVersion() == 3, QStringLiteral("SQLite 驱动报告 ABI 版本 3"));
    expect(db->supportsTransactions(), QStringLiteral("SQLite 驱动支持事务"));
    expect(!db->inTransaction(), QStringLiteral("打开后不在事务里"));

    expect(db->beginTransaction(&error), QStringLiteral("开始事务: ") + error);
    expect(db->inTransaction(), QStringLiteral("开始后在事务里"));
    expect(insertSite(db, 1, QString::fromUtf8("合成站甲"), &affected, &error),
           QStringLiteral("事务里写一行: ") + error);
    expect(affected == 1, QStringLiteral("INSERT 行数为 1，实际 %1").arg(affected));
    expect(siteCount(db) == 1, QStringLiteral("事务里读得到自己写的行"));
    expect(db->commitTransaction(&error), QStringLiteral("提交: ") + error);
    expect(!db->inTransaction(), QStringLiteral("提交后不在事务里"));
    expect(siteCount(db) == 1, QStringLiteral("提交后行留下"));

    expect(db->beginTransaction(&error), QStringLiteral("再开始事务: ") + error);
    expect(insertSite(db, 2, QString::fromUtf8("合成站乙"), &affected, &error),
           QStringLiteral("事务里再写一行: ") + error);
    expect(db->rollbackTransaction(&error), QStringLiteral("回滚: ") + error);
    expect(siteCount(db) == 1, QStringLiteral("回滚后第二行不在"));

    /* 中途失败：第二条主键冲突，回滚后第一条也不留。 */
    expect(db->beginTransaction(&error), QStringLiteral("第三次开始事务: ") + error);
    expect(insertSite(db, 3, QString::fromUtf8("合成站丙"), &affected, &error),
           QStringLiteral("写第三行: ") + error);
    expect(!insertSite(db, 1, QString::fromUtf8("重复"), &affected, &error),
           QStringLiteral("主键冲突应当失败"));
    expect(affected == -1, QStringLiteral("失败时行数为 -1"));
    expect(db->inTransaction(), QStringLiteral("语句失败后事务仍在"));
    expect(db->rollbackTransaction(&error), QStringLiteral("失败后回滚: ") + error);
    expect(siteCount(db) == 1 && siteName(db, 1) == QString::fromUtf8("合成站甲"),
           QStringLiteral("中途失败整体回滚，原有行不变"));
}

/* 受影响行数：UPDATE 按匹配的行计，值没变的行也算；DELETE；没有匹配时为 0。 */
void checkAffectedRows(arp::db::Database *db) {
    QString error;
    qint64 affected = -5;
    insertSite(db, 2, QString::fromUtf8("合成站乙"), &affected, &error);
    insertSite(db, 3, QString::fromUtf8("合成站丙"), &affected, &error);
    QList<arp::DbParam> none;
    expect(db->execParams(QStringLiteral("UPDATE CFGSITE SET SITETYPE = 2 WHERE SITEID >= 2"), none,
                          &affected, &error)
               && affected == 2,
           QStringLiteral("UPDATE 两行，实际 %1 %2").arg(affected).arg(error));
    expect(db->execParams(QStringLiteral("UPDATE CFGSITE SET SITETYPE = 2 WHERE SITEID >= 2"), none,
                          &affected, &error)
               && affected == 2,
           QStringLiteral("值没变的 UPDATE 仍按匹配行数计，实际 %1").arg(affected));
    QList<arp::DbParam> key;
    key << arp::DbParam::integerParam(99);
    expect(db->execParams(QStringLiteral("UPDATE CFGSITE SET SITETYPE = 3 WHERE SITEID = ?"), key,
                          &affected, &error)
               && affected == 0,
           QStringLiteral("没有匹配的 UPDATE 行数为 0，实际 %1").arg(affected));
    expect(db->execParams(QStringLiteral("DELETE FROM CFGSITE WHERE SITEID >= 2"), none, &affected,
                          &error)
               && affected == 2,
           QStringLiteral("DELETE 两行，实际 %1").arg(affected));
    expect(db->execParams(QStringLiteral("DELETE FROM CFGSITE WHERE SITEID = 1"), none, nullptr,
                          &error)
               && siteCount(db) == 0,
           QStringLiteral("行数指针可为空: ") + error);
}

/* 误用：嵌套开始、没有事务时提交或回滚都报错，不改状态。 */
void checkMisuse(arp::db::Database *db) {
    QString error;
    expect(!db->commitTransaction(&error) && !error.isEmpty(),
           QStringLiteral("没有事务时提交应当失败"));
    expect(!db->rollbackTransaction(&error) && !error.isEmpty(),
           QStringLiteral("没有事务时回滚应当失败"));
    expect(db->beginTransaction(&error), QStringLiteral("开始事务: ") + error);
    expect(!db->beginTransaction(&error) && error.contains(QString::fromUtf8("嵌套")),
           QStringLiteral("嵌套开始应当失败: ") + error);
    expect(db->inTransaction(), QStringLiteral("嵌套失败后原事务仍在"));
    expect(db->rollbackTransaction(&error), QStringLiteral("回滚: ") + error);
}

/* 守卫：没提交就离开作用域时回滚；提交后析构不回滚。 */
void checkGuard(arp::db::Database *db) {
    QString error;
    qint64 affected = 0;
    {
        arp::db::Transaction tx(db);
        expect(tx.begin(&error), QStringLiteral("守卫开始: ") + error);
        expect(tx.isActive(), QStringLiteral("守卫开始后进行中"));
        insertSite(db, 10, QString::fromUtf8("守卫未提交"), &affected, &error);
    }
    expect(!db->inTransaction() && siteCount(db) == 0,
           QStringLiteral("守卫析构时回滚"));
    {
        arp::db::Transaction tx(db);
        expect(tx.begin(&error), QStringLiteral("守卫再开始: ") + error);
        insertSite(db, 11, QString::fromUtf8("守卫已提交"), &affected, &error);
        expect(tx.commit(&error), QStringLiteral("守卫提交: ") + error);
        expect(!tx.isActive(), QStringLiteral("守卫提交后不在进行中"));
        expect(!tx.commit(&error), QStringLiteral("守卫重复提交应当失败"));
    }
    expect(siteCount(db) == 1, QStringLiteral("守卫提交的行留下"));
}

/* 事务里写含 0 字节的二进制，提交后原样读回。 */
void checkBlobInTransaction(arp::db::Database *db) {
    QString error;
    QByteArray blob;
    for (int i = 0; i < 1024; ++i) {
        blob.append(static_cast<char>(i % 256));
    }
    QList<arp::DbParam> params;
    params << arp::DbParam::integerParam(1) << arp::DbParam::text(QStringLiteral("check.bin"))
           << arp::DbParam::bytes(blob);
    qint64 affected = 0;
    expect(db->beginTransaction(&error), QStringLiteral("开始事务: ") + error);
    expect(db->execParams(QStringLiteral("INSERT INTO FILECONF (FILEID, FILENAME, FILECONTENT) "
                                         "VALUES (?, ?, ?)"),
                          params, &affected, &error)
               && affected == 1,
           QStringLiteral("事务里写二进制: ") + error);
    expect(db->commitTransaction(&error), QStringLiteral("提交: ") + error);
    QList<arp::DbRow> rows;
    expect(db->queryRows(QStringLiteral("SELECT FILECONTENT FROM FILECONF WHERE FILEID = 1"),
                         QList<arp::DbParam>(), &rows, &error)
               && rows.size() == 1 && rows.at(0).at(0).isBytes()
               && rows.at(0).at(0).bytes() == blob,
           QStringLiteral("含 0 字节的二进制原样读回"));
}

/* 关闭连接时进行中的事务被回滚：重新打开后看不到没提交的行。 */
void checkCloseRollsBack(const QString &driver, const QString &dbPath, const QString &iniPath) {
    QString error;
    qint64 affected = 0;
    {
        arp::db::Database db;
        expect(openWith(&db, driver, dbPath, iniPath, &error), QStringLiteral("打开: ") + error);
        const qint64 before = siteCount(&db);
        expect(db.beginTransaction(&error), QStringLiteral("开始事务: ") + error);
        insertSite(&db, 20, QString::fromUtf8("关闭前未提交"), &affected, &error);
        db.close();
        expect(!db.inTransaction(), QStringLiteral("关闭后不在事务里"));
        expect(db.open(&error), QStringLiteral("重新打开: ") + error);
        expect(siteCount(&db) == before, QStringLiteral("关闭时未提交的行被回滚"));
    }
}

/* 旧驱动：只认到版本 2，事务与带行数的执行返回错误且不执行，版本 2 接口照常可用。 */
void checkLegacyDriver(const QString &legacy, const QString &dbPath, const QString &iniPath) {
    QString error;
    qunsetenv("ARP_DB_LEGACY_MODE");
    arp::db::Database db;
    expect(openWith(&db, legacy, dbPath, iniPath, &error), QStringLiteral("旧驱动打开: ") + error);
    expect(db.apiVersion() == 2, QStringLiteral("旧驱动报告 ABI 版本 2，实际 %1").arg(db.apiVersion()));
    expect(!db.supportsTransactions(), QStringLiteral("旧驱动不支持事务"));
    expect(!db.beginTransaction(&error) && error.contains(QStringLiteral("2")),
           QStringLiteral("旧驱动开始事务应当失败并说明版本: ") + error);
    expect(!db.inTransaction(), QStringLiteral("旧驱动不在事务里"));
    arp::db::Transaction tx(&db);
    expect(!tx.begin(&error) && !tx.isActive(), QStringLiteral("旧驱动上守卫开始失败"));

    const qint64 before = siteCount(&db);
    qint64 affected = 7;
    expect(!insertSite(&db, 30, QString::fromUtf8("旧驱动"), &affected, &error),
           QStringLiteral("旧驱动带行数的执行应当失败"));
    expect(affected == -1, QStringLiteral("旧驱动失败时行数为 -1"));
    expect(siteCount(&db) == before, QStringLiteral("旧驱动带行数的执行没有执行语句"));

    QList<arp::DbParam> params;
    params << arp::DbParam::integerParam(30) << arp::DbParam::text(QString::fromUtf8("旧驱动"))
           << arp::DbParam::integerParam(1);
    expect(db.execParams(QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, SITETYPE) "
                                        "VALUES (?, ?, ?)"),
                         params, &error)
               && siteCount(&db) == before + 1,
           QStringLiteral("旧驱动的版本 2 执行照常可用: ") + error);
    db.close();

    /* 声称版本 3 却缺函数：加载必须失败，不能留下半套接口。 */
    qputenv("ARP_DB_LEGACY_MODE", QByteArray("broken3"));
    arp::db::Database broken;
    expect(!broken.loadFromIni(iniPath, &error) && error.contains(QString::fromUtf8("不完整")),
           QStringLiteral("缺函数的版本 3 驱动应当被拒绝: ") + error);
    qunsetenv("ARP_DB_LEGACY_MODE");
}

int run(const QString &driver, const QString &legacy, const QString &schema) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::fprintf(stderr, "%s: 无法创建临时目录\n", kProgram);
        return 1;
    }
    const QString dbPath = QDir(dir.path()).filePath(QStringLiteral("transaction_check.sqlite"));
    const QString iniPath = QDir(dir.path()).filePath(QStringLiteral("transaction_check.ini"));
    QString error;
    {
        arp::db::Database db;
        if (!openWith(&db, driver, dbPath, iniPath, &error)
            || !db.execScript(schema, nullptr, &error)) {
            std::fprintf(stderr, "%s: 建库失败: %s\n", kProgram, error.toUtf8().constData());
            return 1;
        }
        checkCommitAndRollback(&db);
        checkAffectedRows(&db);
        checkMisuse(&db);
        checkGuard(&db);
        checkBlobInTransaction(&db);
    }
    checkCloseRollsBack(driver, dbPath, iniPath);
    checkLegacyDriver(legacy, dbPath, iniPath);
    if (g_failures > 0) {
        std::fprintf(stderr, "%s: %d 项失败，共 %d 项\n", kProgram, g_failures, g_checks);
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    arp::core::Cli cli(kProgram,
                       "用法：arp_db_transaction_check <SQLite 驱动> <旧驱动> <01_schema.sql>\n"
                       "核对 arp_db 的事务与受影响行数接口（ABI 版本 3），以及旧驱动上的行为。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 3) {
        std::fprintf(stderr, "%s: 需要 3 个参数，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    return run(args.at(args.size() - 3), args.at(args.size() - 2), args.at(args.size() - 1));
}
