/*
 * arp_db_sqlite_check：SQLite 驱动的端到端自检。
 *
 * 用法：arp_db_sqlite_check <arp_db_sqlite 驱动路径> <01_schema.sql> <synthetic_fixture.sql>
 *       arp_db_sqlite_check --help | --version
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

/* 建库脚本：139 张表加 2 个视图，每个都是一条语句。 */
const int kSchemaStatements = 141;

/* 合成夹具：站 1、间隔 2、设备 3、装置 1、遥测 3、遥信 2、遥控 1、端口 1，共 14 条。 */
const int kFixtureStatements = 14;

const char kProgramName[] = "arp_db_sqlite_check";
const char kVersionText[] = "arp_db_sqlite_check 1.0";

/* 一条查询及其期望结果。每行的列用 | 连接，SQL NULL 写成 <NULL>。 */
struct Expectation {
    QString label;
    QString sql;
    QStringList rows;
};

Expectation expect(const QString &label, const QString &sql, const QStringList &rows) {
    Expectation item;
    item.label = label;
    item.sql = sql;
    item.rows = rows;
    return item;
}

/* 错误写到 stderr，格式为「程序名: 内容」。 */
int fail(const QString &message) {
    std::fprintf(stderr, "%s: %s\n", kProgramName, message.toUtf8().constData());
    return 1;
}

void printUsage() {
    std::printf("用法: arp_db_sqlite_check <驱动路径> <01_schema.sql> <synthetic_fixture.sql>\n"
                "      arp_db_sqlite_check --help | --version\n"
                "在临时目录建 SQLite 库，经 C ABI 加载驱动，执行建库脚本和合成夹具并核对。\n");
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

/* 按行读脚本：跳过空行和 -- 注释，语句以行末分号结束。一行不允许放两条语句。 */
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

/* C ABI 的 exec 一次只跑一条语句，所以脚本要在这里拆开逐条执行。 */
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
    if (columnCount <= 0 || values == nullptr) {
        return 0;
    }
    QStringList row;
    for (int i = 0; i < columnCount; ++i) {
        if (values[i] == nullptr) {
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

/* 逐项按下标比较。QStringList 的 operator!= 在 MSVC 的 STL 下会报弃用警告。 */
bool sameRows(const QStringList &a, const QStringList &b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (int i = 0; i < a.size(); ++i) {
        if (a.at(i) != b.at(i)) {
            return false;
        }
    }
    return true;
}

bool checkExpectation(arp::ArpDb &db, const Expectation &item, QString *error) {
    QList<QStringList> rows;
    if (!queryRows(db, item.sql, &rows, error)) {
        *error = QString::fromUtf8("%1: 查询失败 %2").arg(item.label, *error);
        return false;
    }
    QStringList got;
    for (int i = 0; i < rows.size(); ++i) {
        got << rows.at(i).join(QLatin1String("|"));
    }
    if (!sameRows(got, item.rows)) {
        *error = QString::fromUtf8("%1: 期望 [%2]，实际 [%3]")
                     .arg(item.label,
                          item.rows.join(QLatin1String(", ")),
                          got.join(QLatin1String(", ")));
        return false;
    }
    return true;
}

bool checkAll(arp::ArpDb &db, const QList<Expectation> &items, QString *error) {
    for (int i = 0; i < items.size(); ++i) {
        if (!checkExpectation(db, items.at(i), error)) {
            return false;
        }
    }
    return true;
}

/* 结构核对：139 张业务表、2 个视图，ISA300BAK 已去掉。 */
QList<Expectation> schemaExpectations() {
    QList<Expectation> items;
    items.append(expect(QStringLiteral("表数"),
                        QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table'"),
                        QStringList() << QStringLiteral("139")));
    items.append(expect(QStringLiteral("视图数"),
                        QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'view'"),
                        QStringList() << QStringLiteral("2")));
    items.append(expect(QStringLiteral("视图名"),
                        QStringLiteral("SELECT name FROM sqlite_master "
                                       "WHERE type = 'view' ORDER BY name"),
                        QStringList() << QStringLiteral("ANALOGLINKVIEW")
                                      << QStringLiteral("POWERLINKVIEW")));
    items.append(expect(QStringLiteral("ISA300BAK 已去掉"),
                        QStringLiteral("SELECT COUNT(*) FROM sqlite_master "
                                       "WHERE name = 'ISA300BAK'"),
                        QStringList() << QStringLiteral("0")));
    return items;
}

/* 夹具核对：行数、文本、数值和 SQL NULL 都经 C ABI 传出。 */
QList<Expectation> fixtureExpectations() {
    QList<Expectation> items;
    items.append(expect(QStringLiteral("站"),
                        QStringLiteral("SELECT SITENAME FROM CFGSITE"),
                        QStringList() << QString::fromUtf8("测试站")));
    items.append(expect(QStringLiteral("间隔"),
                        QStringLiteral("SELECT BAYNAME FROM CFGBAY ORDER BY BAYID"),
                        QStringList() << QString::fromUtf8("测试间隔1")
                                      << QString::fromUtf8("测试间隔2")));
    items.append(expect(QStringLiteral("间隔的 NULL 与空串"),
                        QStringLiteral("SELECT BAYID, BAYNAME, PT, BREAKEROPENALARMMSG "
                                       "FROM CFGBAY ORDER BY BAYID"),
                        QStringList() << QString::fromUtf8("1|测试间隔1|<NULL>|")
                                      << QString::fromUtf8("2|测试间隔2|10|<NULL>")));
    items.append(expect(QStringLiteral("设备数"),
                        QStringLiteral("SELECT COUNT(*) FROM CFGEQUIP"),
                        QStringList() << QStringLiteral("3")));
    items.append(expect(QStringLiteral("装置"),
                        QStringLiteral("SELECT UNITNAME FROM RTUNITINFO"),
                        QStringList() << QString::fromUtf8("测试装置1")));
    items.append(expect(QStringLiteral("遥测与数值"),
                        QStringLiteral("SELECT YCSIGNALNAME, REALVALUE FROM RTANALOG "
                                       "ORDER BY YCSIGNALID"),
                        QStringList() << QString::fromUtf8("测试遥测1|12.5")
                                      << QString::fromUtf8("测试遥测2|<NULL>")
                                      << QString::fromUtf8("测试遥测3|<NULL>")));
    items.append(expect(QStringLiteral("遥信"),
                        QStringLiteral("SELECT YXSIGNALNAME FROM RTDIGITAL "
                                       "ORDER BY YXSIGNALID"),
                        QStringList() << QString::fromUtf8("测试遥信1")
                                      << QString::fromUtf8("测试遥信2")));
    items.append(expect(QStringLiteral("遥控"),
                        QStringLiteral("SELECT CTRLSIGNALNAME FROM RTCONTROL"),
                        QStringList() << QString::fromUtf8("测试遥控1")));
    items.append(expect(QStringLiteral("通信端口"),
                        QStringLiteral("SELECT PORTNAME FROM CFGCOMMPORT"),
                        QStringList() << QString::fromUtf8("测试端口1")));
    items.append(expect(QStringLiteral("视图可查询"),
                        QStringLiteral("SELECT COUNT(*) FROM ANALOGLINKVIEW"),
                        QStringList() << QStringLiteral("0")));
    return items;
}

/* 在临时目录写 ini，经 QLibrary 加载驱动，打开库。 */
bool openDatabase(arp::ArpDb &db,
                  const QString &driverPath,
                  const QString &dbPath,
                  const QString &iniPath,
                  QString *error) {
    if (!writeIni(iniPath, driverPath, dbPath, error)) {
        return false;
    }
    if (!db.loadFromIni(iniPath, error)) {
        return false;
    }
    if (db.driver() != QLatin1String("sqlite") || db.libraryName() != driverPath) {
        *error = QStringLiteral("加载的驱动信息不对");
        return false;
    }
    return db.open(error);
}

bool buildSchema(arp::ArpDb &db, const QString &schemaPath, QString *error) {
    int statements = 0;
    if (!runScript(db, schemaPath, &statements, error)) {
        *error = QStringLiteral("建库脚本: ") + *error;
        return false;
    }
    if (statements != kSchemaStatements) {
        *error = QString::fromUtf8("建库脚本语句数 %1，期望 %2")
                     .arg(statements)
                     .arg(kSchemaStatements);
        return false;
    }
    return checkAll(db, schemaExpectations(), error);
}

bool loadFixture(arp::ArpDb &db, const QString &fixturePath, QString *error) {
    int statements = 0;
    if (!runScript(db, fixturePath, &statements, error)) {
        *error = QStringLiteral("合成夹具: ") + *error;
        return false;
    }
    if (statements != kFixtureStatements) {
        *error = QString::fromUtf8("合成夹具语句数 %1，期望 %2")
                     .arg(statements)
                     .arg(kFixtureStatements);
        return false;
    }
    return checkAll(db, fixtureExpectations(), error);
}

/* 出错路径：查不存在的表必须失败，并且给出错误文本。 */
bool checkErrorPath(arp::ArpDb &db, QString *error) {
    QList<QStringList> unused;
    QString message;
    const QString missingTable = QStringLiteral("SELECT * FROM NO_SUCH_TABLE_FOR_CHECK");
    if (queryRows(db, missingTable, &unused, &message)) {
        *error = QStringLiteral("查询不存在的表应当失败");
        return false;
    }
    if (message.isEmpty()) {
        *error = QStringLiteral("查询失败时没有错误文本");
        return false;
    }
    return true;
}

} // namespace

int runSqliteCheck(const QString &driverPath, const QString &schemaPath, const QString &fixturePath) {
    /* SQLite 不用口令，但 ArpDb::open 要求 password_env 指向的变量已设置。
       未设置时放一个占位值，驱动忽略它。 */
    if (!qEnvironmentVariableIsSet("ARP_DB_PASSWORD")) {
        qputenv("ARP_DB_PASSWORD", QByteArray("unused-by-sqlite"));
    }

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        return fail(QStringLiteral("无法创建临时目录"));
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("synthetic_arp.sqlite"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("sqlite_check.ini"));

    arp::ArpDb db;
    QString error;
    if (!openDatabase(db, driverPath, dbPath, iniPath, &error)
        || !buildSchema(db, schemaPath, &error)
        || !loadFixture(db, fixturePath, &error)
        || !checkErrorPath(db, &error)) {
        return fail(error);
    }
    db.close();
    return 0;
}

/* 命令行入口的逻辑。--help、--version 输出到 stdout 并返回 0。 */
int runSqliteCheckMain(const QStringList &args) {
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help")) {
            printUsage();
            return 0;
        }
        if (args.at(i) == QLatin1String("--version")) {
            std::printf("%s\n", kVersionText);
            return 0;
        }
    }
    if (args.size() != 4) {
        return fail(QStringLiteral("参数个数不对，用 --help 查看用法"));
    }
    const int rc = runSqliteCheck(args.at(1), args.at(2), args.at(3));
    if (rc == 0) {
        std::printf("arp_db_sqlite_check ok\n");
    }
    return rc;
}

} // namespace db
} // namespace arp

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    return arp::db::runSqliteCheckMain(QCoreApplication::arguments());
}
