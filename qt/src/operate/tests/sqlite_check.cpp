/*
 * arp_db_sqlite_check：SQLite 驱动的端到端自检。
 *
 * 用法：arp_db_sqlite_check <arp_db_sqlite 驱动路径> <01_schema.sql> <synthetic_fixture.sql>
 *
 * 流程：在临时目录写一份 ini，用 arp::ArpDb 经 QLibrary 加载驱动并走 C ABI，
 * 逐条执行建库脚本，核对 139 张表和 2 个视图，再写入合成夹具并查询核对。
 * 夹具是虚构数据，站名、间隔名等都是测试名。返回 0 表示通过。
 */

#include "arp_db.h"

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

namespace arp {
namespace db {

namespace {

/* SQL NULL 在结果里写成这个标记，和空串区分开。 */
const char kNullMarker[] = "<NULL>";

/* 建库脚本应当有 139 张表和 2 个视图，每个都是一条语句。 */
const int kSchemaStatements = 141;

int fail(const QString &message) {
    std::fprintf(stderr, "arp_db_sqlite_check 失败: %s\n", message.toUtf8().constData());
    return 1;
}

bool writeIni(const QString &path,
              const QString &library,
              const QString &database,
              QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QString::fromUtf8("无法写入临时配置: %1").arg(path);
        return false;
    }
    QString body;
    body += QLatin1String("driver=sqlite\n");
    body += QLatin1String("library=") + library + QLatin1Char('\n');
    body += QLatin1String("host=\n");
    body += QLatin1String("port=0\n");
    body += QLatin1String("database=") + database + QLatin1Char('\n');
    body += QLatin1String("user=\n");
    body += QLatin1String("password_env=ARP_DB_PASSWORD\n");
    file.write(body.toUtf8());
    file.close();
    return true;
}

/* 按行读脚本：跳过空行和 -- 注释，语句以行末分号结束。脚本里不允许一行放两条语句。 */
bool splitStatements(const QString &path, QStringList *statements, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QString::fromUtf8("无法读取脚本: %1").arg(path);
        return false;
    }
    const QString text = QString::fromUtf8(file.readAll());
    const QStringList lines = text.split(QLatin1Char('\n'));
    QString current;
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1String("--"))) {
            continue;
        }
        const bool ends = line.endsWith(QLatin1Char(';'));
        const QString body = ends ? line.left(line.size() - 1) : line;
        if (body.contains(QLatin1Char(';'))) {
            *error = QString::fromUtf8("脚本第 %1 行有多条语句").arg(i + 1);
            return false;
        }
        if (ends) {
            current += body;
            statements->append(current.trimmed());
            current.clear();
        } else {
            current += body + QLatin1Char(' ');
        }
    }
    if (!current.trimmed().isEmpty()) {
        *error = QString::fromUtf8("脚本末尾语句缺少分号");
        return false;
    }
    return true;
}

bool runScript(arp::ArpDb &db, const QString &path, int *count, QString *error) {
    QStringList statements;
    if (!splitStatements(path, &statements, error)) {
        return false;
    }
    for (int i = 0; i < statements.size(); ++i) {
        if (!db.exec(statements.at(i), error)) {
            *error = QString::fromUtf8("第 %1 条语句失败: %2 (%3)")
                         .arg(QString::number(i + 1), statements.at(i).left(60), *error);
            return false;
        }
    }
    *count = statements.size();
    return true;
}

int collectRow(void *userData,
               int columnCount,
               const char *const *columnNames,
               const char *const *values) {
    (void)columnNames;
    QList<QStringList> *rows = static_cast<QList<QStringList> *>(userData);
    if (columnCount <= 0 || values == 0) {
        return 0;
    }
    QStringList row;
    for (int i = 0; i < columnCount; ++i) {
        if (values[i] == 0) {
            row << QString::fromLatin1(kNullMarker);
        } else {
            row << QString::fromUtf8(values[i]);
        }
    }
    rows->append(row);
    return 0;
}

bool queryRows(arp::ArpDb &db, const QString &sql, QList<QStringList> *rows, QString *error) {
    rows->clear();
    return db.query(sql, collectRow, rows, error);
}

/* 每行的列用 | 连接，逐行比较。 */
bool expectRows(arp::ArpDb &db,
                const QString &label,
                const QString &sql,
                const QStringList &expected,
                QString *error) {
    QList<QStringList> rows;
    if (!queryRows(db, sql, &rows, error)) {
        *error = QString::fromUtf8("%1: 查询失败 %2").arg(label, *error);
        return false;
    }
    QStringList got;
    for (int i = 0; i < rows.size(); ++i) {
        got << rows.at(i).join(QLatin1String("|"));
    }
    if (got != expected) {
        *error = QString::fromUtf8("%1: 期望 [%2]，实际 [%3]")
                     .arg(label, expected.join(QLatin1String(", ")), got.join(QLatin1String(", ")));
        return false;
    }
    return true;
}

} // namespace

int runSqliteCheck(const QString &driverPath, const QString &schemaPath, const QString &fixturePath) {

    /* SQLite 不用口令，但 ArpDb::open 要求 password_env 指向的变量已设置。未设置时放占位值，驱动忽略它。 */
    if (!qEnvironmentVariableIsSet("ARP_DB_PASSWORD")) {
        qputenv("ARP_DB_PASSWORD", QByteArray("unused-by-sqlite"));
    }

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        return fail(QStringLiteral("无法创建临时目录"));
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("synthetic_arp.sqlite"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("sqlite_check.ini"));

    QString error;
    if (!writeIni(iniPath, driverPath, dbPath, &error)) {
        return fail(error);
    }

    arp::ArpDb db;
    if (!db.loadFromIni(iniPath, &error)) {
        return fail(error);
    }
    if (db.driver() != QLatin1String("sqlite") || db.libraryName() != driverPath) {
        return fail(QStringLiteral("加载的驱动信息不对"));
    }
    if (!db.open(&error)) {
        return fail(error);
    }

    int statements = 0;
    if (!runScript(db, schemaPath, &statements, &error)) {
        return fail(QStringLiteral("建库脚本: ") + error);
    }
    if (statements != kSchemaStatements) {
        return fail(QString::fromUtf8("建库脚本语句数 %1，期望 %2").arg(statements).arg(kSchemaStatements));
    }

    /* 结构核对：139 张业务表、2 个视图，ISA300BAK 不在库里。 */
    if (!expectRows(db, QStringLiteral("表数"),
                    QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table'"),
                    QStringList() << QStringLiteral("139"), &error)
        || !expectRows(db, QStringLiteral("视图数"),
                       QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'view'"),
                       QStringList() << QStringLiteral("2"), &error)
        || !expectRows(db, QStringLiteral("视图名"),
                       QStringLiteral("SELECT name FROM sqlite_master WHERE type = 'view' ORDER BY name"),
                       QStringList() << QStringLiteral("ANALOGLINKVIEW") << QStringLiteral("POWERLINKVIEW"),
                       &error)
        || !expectRows(db, QStringLiteral("ISA300BAK 已去掉"),
                       QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE name = 'ISA300BAK'"),
                       QStringList() << QStringLiteral("0"), &error)) {
        return fail(error);
    }

    /* 写入合成夹具。 */
    int fixtureStatements = 0;
    if (!runScript(db, fixturePath, &fixtureStatements, &error)) {
        return fail(QStringLiteral("合成夹具: ") + error);
    }
    if (fixtureStatements != 14) {
        return fail(QString::fromUtf8("合成夹具语句数 %1，期望 14").arg(fixtureStatements));
    }

    /* 夹具核对：行数、文本、数值和 SQL NULL 都经 C ABI 传出。 */
    if (!expectRows(db, QStringLiteral("站"),
                    QStringLiteral("SELECT SITENAME FROM CFGSITE"),
                    QStringList() << QString::fromUtf8("测试站"), &error)
        || !expectRows(db, QStringLiteral("间隔"),
                       QStringLiteral("SELECT BAYNAME FROM CFGBAY ORDER BY BAYID"),
                       QStringList() << QString::fromUtf8("测试间隔1") << QString::fromUtf8("测试间隔2"), &error)
        || !expectRows(db, QStringLiteral("间隔 NULL 与空串"),
                       QStringLiteral("SELECT BAYID, BAYNAME, PT, BREAKEROPENALARMMSG FROM CFGBAY ORDER BY BAYID"),
                       QStringList() << QString::fromUtf8("1|测试间隔1|<NULL>|")
                                     << QString::fromUtf8("2|测试间隔2|10|<NULL>"), &error)
        || !expectRows(db, QStringLiteral("设备数"),
                       QStringLiteral("SELECT COUNT(*) FROM CFGEQUIP"),
                       QStringList() << QStringLiteral("3"), &error)
        || !expectRows(db, QStringLiteral("装置"),
                       QStringLiteral("SELECT UNITNAME FROM RTUNITINFO"),
                       QStringList() << QString::fromUtf8("测试装置1"), &error)
        || !expectRows(db, QStringLiteral("遥测与数值"),
                       QStringLiteral("SELECT YCSIGNALNAME, REALVALUE FROM RTANALOG ORDER BY YCSIGNALID"),
                       QStringList() << QString::fromUtf8("测试遥测1|12.5")
                                     << QString::fromUtf8("测试遥测2|<NULL>")
                                     << QString::fromUtf8("测试遥测3|<NULL>"), &error)
        || !expectRows(db, QStringLiteral("遥信"),
                       QStringLiteral("SELECT YXSIGNALNAME FROM RTDIGITAL ORDER BY YXSIGNALID"),
                       QStringList() << QString::fromUtf8("测试遥信1") << QString::fromUtf8("测试遥信2"), &error)
        || !expectRows(db, QStringLiteral("遥控"),
                       QStringLiteral("SELECT CTRLSIGNALNAME FROM RTCONTROL"),
                       QStringList() << QString::fromUtf8("测试遥控1"), &error)
        || !expectRows(db, QStringLiteral("通信端口"),
                       QStringLiteral("SELECT PORTNAME FROM CFGCOMMPORT"),
                       QStringList() << QString::fromUtf8("测试端口1"), &error)
        || !expectRows(db, QStringLiteral("视图可查询"),
                       QStringLiteral("SELECT COUNT(*) FROM ANALOGLINKVIEW"),
                       QStringList() << QStringLiteral("0"), &error)) {
        return fail(error);
    }

    /* 出错路径：查不存在的表必须失败，并给出错误文本。 */
    QList<QStringList> unused;
    if (queryRows(db, QStringLiteral("SELECT * FROM NO_SUCH_TABLE_FOR_CHECK"), &unused, &error)) {
        return fail(QStringLiteral("查询不存在的表应当失败"));
    }
    if (error.isEmpty()) {
        return fail(QStringLiteral("查询失败时没有错误文本"));
    }

    db.close();
    return 0;
}

} // namespace db
} // namespace arp

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    if (argc != 4) {
        std::fprintf(stderr, "用法: arp_db_sqlite_check <驱动路径> <01_schema.sql> <synthetic_fixture.sql>\n");
        return 1;
    }
    const int rc = arp::db::runSqliteCheck(QString::fromLocal8Bit(argv[1]),
                                           QString::fromLocal8Bit(argv[2]),
                                           QString::fromLocal8Bit(argv[3]));
    if (rc == 0) {
        std::printf("arp_db_sqlite_check ok\n");
    }
    return rc;
}
