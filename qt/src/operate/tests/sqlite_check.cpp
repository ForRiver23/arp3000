/*
 * arp_db_sqlite_check：SQLite 驱动的端到端自检。
 *
 * 用法：arp_db_sqlite_check <arp_db_sqlite 驱动路径> <01_schema.sql> <synthetic_fixture.sql>
 *       arp_db_sqlite_check --help | --version
 *
 * 流程：在临时目录写一份 ini，用 arp::db::Database 经 QLibrary 加载驱动并走 C ABI，
 * 逐条执行建库脚本，核对 139 张表和 2 个视图，再写入合成夹具并查询核对。
 * 夹具是虚构数据，站名、间隔名等都是测试名。返回 0 表示通过。
 */

#include "arp/db/database.h"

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

/* 建库脚本：142 张表、2 个视图、2 个 HTCOSLOG 二级索引，共 146 条语句。 */
const int kSchemaStatements = 146;

/* 合成夹具：站 1、间隔 2、设备 3、装置 1、遥测 3、遥信 2、遥控 1、遥脉 1、分段 1、端口 1，共 16 条。 */
const int kFixtureStatements = 16;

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

/* passwordEnv 为空时 ini 里不写 password_env 行，用来覆盖「不写口令也能打开」。 */
bool writeIni(const QString &path,
              const QString &library,
              const QString &database,
              const QString &passwordEnv,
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
    if (!passwordEnv.isEmpty()) {
        body += QLatin1String("password_env=") + passwordEnv + QLatin1Char('\n');
    }
    file.write(body.toUtf8());
    file.close();
    return true;
}

/* C ABI 的 exec 一次只跑一条语句，脚本拆分和逐条执行由 arp::db::Database::execScript 完成。 */
bool runScript(arp::db::Database &db, const QString &path, int *count, QString *error) {
    return db.execScript(path, count, error);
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

bool queryRows(arp::db::Database &db, const QString &sql, QList<QStringList> *rows, QString *error) {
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

bool checkExpectation(arp::db::Database &db, const Expectation &item, QString *error) {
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

bool checkAll(arp::db::Database &db, const QList<Expectation> &items, QString *error) {
    for (int i = 0; i < items.size(); ++i) {
        if (!checkExpectation(db, items.at(i), error)) {
            return false;
        }
    }
    return true;
}

/* 结构核对：142 张业务表、2 个视图，ISA300BAK 已去掉。 */
QList<Expectation> schemaExpectations() {
    QList<Expectation> items;
    items.append(expect(QStringLiteral("表数"),
                        QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table'"),
                        QStringList() << QStringLiteral("142")));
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
    items.append(expect(QStringLiteral("HTCOSLOG 二级索引"),
                        QStringLiteral("SELECT name FROM sqlite_master "
                                       "WHERE type = 'index' AND tbl_name = 'HTCOSLOG' "
                                       "AND name NOT LIKE 'sqlite_autoindex_%' ORDER BY name"),
                        QStringList() << QStringLiteral("IDX_HTCOSLOG_UNACK_LOCAL")
                                      << QStringLiteral("IDX_HTCOSLOG_UNACK_YX")));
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
bool openDatabase(arp::db::Database &db,
                  const QString &driverPath,
                  const QString &dbPath,
                  const QString &iniPath,
                  QString *error) {
    if (!writeIni(iniPath, driverPath, dbPath, QString(), error)) {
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

bool buildSchema(arp::db::Database &db, const QString &schemaPath, QString *error) {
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

bool loadFixture(arp::db::Database &db, const QString &fixturePath, QString *error) {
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
bool checkErrorPath(arp::db::Database &db, QString *error) {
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

bool expectTrue(bool ok, const char *label, QString *error) {
    if (ok) {
        return true;
    }
    *error = QString::fromUtf8("%1: 条件不成立").arg(QString::fromUtf8(label));
    return false;
}

/* ABI 版本 4：参数绑定、原生整数/浮点直传与二进制往返。单引号、问号、中文、0 字节、空串、空二进制、NULL 都要分得开。 */
bool checkBinaryAndParams(arp::db::Database &db, QString *error) {
    if (db.apiVersion() != 4) {
        *error = QStringLiteral("驱动应当报告 ABI 版本 4，实际 %1").arg(db.apiVersion());
        return false;
    }
    QString sqlError;
    if (!db.exec(QStringLiteral("CREATE TABLE ABI_CHECK_SCRATCH (ID INTEGER, T TEXT, B BLOB, R REAL)"),
                 &sqlError)) {
        *error = QStringLiteral("建临时表失败: %1").arg(sqlError);
        return false;
    }
    const QString insertSql =
        QStringLiteral("INSERT INTO ABI_CHECK_SCRATCH (ID, T, B, R) VALUES (?, ?, ?, ?)");
    QList<DbParam> first;
    first << DbParam::integerParam(1000000000001LL) << DbParam::text(QString::fromUtf8("O'Brien 测试 ?"))
          << DbParam::bytes(QByteArray::fromHex("00ff0001")) << DbParam::realParam(123.625);
    QList<DbParam> second;
    second << DbParam::integerParam(2) << DbParam::text(QString()) << DbParam::bytes(QByteArray())
           << DbParam::realParam(-0.5);
    QList<DbParam> third;
    third << DbParam::integerParam(3) << DbParam::nullParam() << DbParam::nullParam()
          << DbParam::nullParam();
    if (!db.execParams(insertSql, first, error) || !db.execParams(insertSql, second, error)
        || !db.execParams(insertSql, third, error)) {
        *error = QStringLiteral("参数化写入失败: %1").arg(*error);
        return false;
    }
    const QString selectSql = QStringLiteral("SELECT ID, T, B, R FROM ABI_CHECK_SCRATCH WHERE ID = ?");
    QList<DbRow> rows;
    QList<DbParam> key;
    key << DbParam::integerParam(1000000000001LL);
    if (!db.queryRows(selectSql, key, &rows, error) || rows.size() != 1) {
        *error = QStringLiteral("读第 1 行失败: %1").arg(*error);
        return false;
    }
    qint64 gotId = 0;
    double gotReal = 0.0;
    if (!expectTrue(rows.at(0).at(0).isInteger() && rows.at(0).at(0).readInteger(&gotId)
                        && gotId == 1000000000001LL
                        && rows.at(0).at(0).text() == QStringLiteral("1000000000001"),
                    "整数列以原生 Integer 传出且兼容 text()", error)
        || !expectTrue(rows.at(0).at(1).isText()
                           && rows.at(0).at(1).text() == QString::fromUtf8("O'Brien 测试 ?"),
                       "文本原样读回", error)
        || !expectTrue(rows.at(0).at(2).isBytes()
                           && rows.at(0).at(2).bytes() == QByteArray::fromHex("00ff0001"),
                       "含 0 字节的二进制原样读回", error)
        || !expectTrue(rows.at(0).at(3).isReal() && rows.at(0).at(3).readReal(&gotReal)
                           && gotReal == 123.625
                           && rows.at(0).at(3).text() == QStringLiteral("123.625"),
                       "浮点列以原生 Real 传出且兼容 text()", error)) {
        return false;
    }
    key.clear();
    key << DbParam::integerParam(2);
    if (!db.queryRows(selectSql, key, &rows, error) || rows.size() != 1
        || !expectTrue(rows.at(0).at(1).isText() && rows.at(0).at(1).text().isEmpty(),
                       "空串是文本而不是 NULL", error)
        || !expectTrue(rows.at(0).at(2).isBytes() && rows.at(0).at(2).bytes().isEmpty(),
                       "空二进制是二进制而不是 NULL", error)
        || !expectTrue(rows.at(0).at(3).isReal() && rows.at(0).at(3).toReal() == -0.5,
                       "负浮点原样读回", error)) {
        return false;
    }
    key.clear();
    key << DbParam::integerParam(3);
    if (!db.queryRows(selectSql, key, &rows, error) || rows.size() != 1
        || !expectTrue(rows.at(0).at(1).isNull() && rows.at(0).at(2).isNull()
                           && rows.at(0).at(3).isNull(),
                       "NULL 读回为 NULL", error)) {
        return false;
    }
    if (!db.exec(QStringLiteral("DROP TABLE ABI_CHECK_SCRATCH"), &sqlError)) {
        *error = QStringLiteral("删临时表失败: %1").arg(sqlError);
        return false;
    }
    return true;
}

/* queryEach 的接收方：记下收到的行，收到 limit 行后让查询停下（limit 为 0 表示不限）。 */
class CollectingSink : public DbRowSink {
public:
    explicit CollectingSink(int limit) : m_limit(limit) {}
    bool onRow(const DbRow &row) override {
        rows.append(row);
        return m_limit == 0 || rows.size() < m_limit;
    }
    QList<DbRow> rows;

private:
    int m_limit;
};

/* 逐行查询：与 queryRows 结果相同；接收方提前结束时只收到那几行，查询仍算成功。 */
bool checkQueryEach(arp::db::Database &db, QString *error) {
    const QString sql = QStringLiteral("SELECT YCSIGNALID, YCSIGNALNAME, REALVALUE FROM RTANALOG "
                                       "WHERE SITEID = ? ORDER BY YCSIGNALID");
    QList<DbParam> params;
    params << DbParam::integerParam(1);
    QList<DbRow> all;
    if (!db.queryRows(sql, params, &all, error)) {
        return false;
    }
    CollectingSink every(0);
    if (!db.queryEach(sql, params, &every, error)) {
        *error = QStringLiteral("逐行查询失败: %1").arg(*error);
        return false;
    }
    if (!expectTrue(every.rows.size() == 3 && all.size() == 3, "逐行查询收到 3 行", error)) {
        return false;
    }
    for (int r = 0; r < all.size(); ++r) {
        for (int c = 0; c < all.at(r).size(); ++c) {
            const DbValue &a = all.at(r).at(c);
            const DbValue &b = every.rows.at(r).at(c);
            if (a.kind != b.kind || a.data != b.data || a.integer != b.integer || a.real != b.real) {
                *error = QStringLiteral("逐行查询第 %1 行第 %2 列与 queryRows 不同").arg(r).arg(c);
                return false;
            }
        }
    }
    CollectingSink first(1);
    return expectTrue(db.queryEach(sql, params, &first, error) && first.rows.size() == 1,
                      "接收方提前结束时只收到 1 行且查询成功", error)
        && expectTrue(!db.queryEach(QStringLiteral("SELECT * FROM NO_SUCH_TABLE_FOR_CHECK"),
                                    QList<DbParam>(), &every, error),
                      "逐行查询不存在的表失败", error)
        && expectTrue(!db.queryEach(sql, params, nullptr, error), "接收方为空时失败", error);
}

/* Qt 的警告里出现连接名重复时记下来：两个 Database 同时打开不能撞名。 */
bool g_duplicateConnection = false;
QtMessageHandler g_previousHandler = nullptr;

void watchDuplicateConnection(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    if (message.contains(QLatin1String("duplicate connection name"))) {
        g_duplicateConnection = true;
    }
    if (g_previousHandler != nullptr) {
        g_previousHandler(type, context, message);
    }
}

qint64 siteCountOf(arp::db::Database &db, QString *error) {
    QList<DbRow> rows;
    if (!db.queryRows(QStringLiteral("SELECT COUNT(*) FROM CFGSITE"), QList<DbParam>(), &rows, error) || rows.size() != 1) {
        return -1;
    }
    return rows.first().first().text().toLongLong();
}

/*
 * 同一进程里三个 Database 同时打开（两个连同一个库文件，一个连另一个文件）：交替查询都对，
 * 先后关闭不影响其余的连接，Qt 不报连接名重复。
 */
bool checkConcurrentDatabases(const QString &driverPath, const QString &dbPath, const QString &dir, QString *error) {
    g_duplicateConnection = false;
    g_previousHandler = qInstallMessageHandler(watchDuplicateConnection);
    arp::db::Database first;
    arp::db::Database second;
    arp::db::Database other;
    const QString otherPath = QDir(dir).filePath(QStringLiteral("other.sqlite"));
    bool ok = openDatabase(first, driverPath, dbPath, QDir(dir).filePath(QStringLiteral("first.ini")), error) &&
              openDatabase(second, driverPath, dbPath, QDir(dir).filePath(QStringLiteral("second.ini")), error) &&
              openDatabase(other, driverPath, otherPath, QDir(dir).filePath(QStringLiteral("other.ini")), error) &&
              other.exec(QStringLiteral("CREATE TABLE CFGSITE (SITEID INTEGER)"), error) &&
              other.exec(QStringLiteral("INSERT INTO CFGSITE VALUES (7)"), error) &&
              other.exec(QStringLiteral("INSERT INTO CFGSITE VALUES (8)"), error);
    if (ok) {
        ok = expectTrue(siteCountOf(first, error) == 1 && siteCountOf(other, error) == 2 &&
                            siteCountOf(second, error) == 1 && siteCountOf(first, error) == 1,
                        "三个连接交替查询结果各自正确", error);
    }
    if (ok) {
        first.close();
        ok = expectTrue(siteCountOf(second, error) == 1 && siteCountOf(other, error) == 2,
                        "关掉第一个后其余连接照常", error);
    }
    if (ok) {
        second.close();
        ok = expectTrue(siteCountOf(other, error) == 2 && !first.isOpen() && !second.isOpen(),
                        "再关第二个后另一个文件的连接照常", error);
    }
    other.close();
    qInstallMessageHandler(g_previousHandler);
    g_previousHandler = nullptr;
    return ok && expectTrue(!g_duplicateConnection, "没有出现连接名重复", error);
}

/* 写了 password_env 而变量未设置：打开必须失败，错误信息里要有变量名。 */
bool checkMissingPasswordVariable(const QString &driverPath,
                                  const QString &dbPath,
                                  const QString &iniPath,
                                  QString *error) {
    const QString variable = QStringLiteral("ARP_DB_SQLITE_CHECK_UNSET");
    const QByteArray variableName = variable.toUtf8();
    qunsetenv(variableName.constData());
    if (!writeIni(iniPath, driverPath, dbPath, variable, error)) {
        return false;
    }
    arp::db::Database db;
    if (!db.loadFromIni(iniPath, error)) {
        return false;
    }
    if (db.open(error)) {
        *error = QStringLiteral("写了 password_env 但变量未设置时不应打开");
        return false;
    }
    if (!error->contains(variable)) {
        *error = QStringLiteral("打开失败的错误信息里没有变量名: ") + *error;
        return false;
    }
    return true;
}

bool checkBomAndEmptyStatements(arp::db::Database &db, const QString &tempDir, QString *error) {
    const QString scriptPath = QDir(tempDir).filePath(QStringLiteral("bom_empty.sql"));
    QFile file(scriptPath);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = QStringLiteral("无法创建 BOM 测试脚本");
        return false;
    }
    QByteArray content("\xEF\xBB\xBF");
    content += "CREATE TABLE BOM_CHECK_TMP (ID INTEGER);;\nINSERT INTO BOM_CHECK_TMP VALUES (7); ; \nDROP TABLE BOM_CHECK_TMP;;\n";
    file.write(content);
    file.close();
    int count = 0;
    if (!db.execScript(scriptPath, &count, error)) {
        return false;
    }
    if (count != 3) {
        *error = QStringLiteral("带 BOM 与连续分号脚本的有效语句数期望 3，实际 %1").arg(count);
        return false;
    }
    return true;
}

} // namespace

int runSqliteCheck(const QString &driverPath, const QString &schemaPath, const QString &fixturePath) {
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        return fail(QStringLiteral("无法创建临时目录"));
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("synthetic_arp.sqlite"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("sqlite_check.ini"));

    arp::db::Database db;
    QString error;
    if (!openDatabase(db, driverPath, dbPath, iniPath, &error)
        || !buildSchema(db, schemaPath, &error)
        || !loadFixture(db, fixturePath, &error)
        || !checkErrorPath(db, &error)
        || !checkBinaryAndParams(db, &error)
        || !checkQueryEach(db, &error)
        || !checkConcurrentDatabases(driverPath, dbPath, tempDir.path(), &error)
        || !checkMissingPasswordVariable(driverPath, dbPath, iniPath, &error)
        || !checkBomAndEmptyStatements(db, tempDir.path(), &error)) {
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
