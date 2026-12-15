// arp_scada_event_store_check：事件入库缓冲的变位确认语句自检（ctest scada_event_store）。返回 0 表示通过。
//
// SCADA-08：遗留库或外部程序写进 HTCOSLOG 的未确认行 FLAGACK 可能是 NULL（旧库该列可空）。
// 确认（单点固定语句与多点 YXID IN (...) 合并语句）都要把 FLAGACK 为 0 或 NULL 的本机行写成已确认，
// 已确认的行不动。临时 SQLite 库按遗留库的写法建 HTCOSLOG（列与 oracle_structure.sql 一致，FLAGACK 可空）。
//
// 用法：arp_scada_event_store_check --driver <arp_db_sqlite 驱动路径>

#include "scada_event_store.h"

#include "arp/db/database.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <cstdio>

namespace {

const char kProgramName[] = "arp_scada_event_store_check";
const char kProgramVersion[] = "2.01beta";

int g_failed = 0;

void expectTrue(bool cond, const char *name)
{
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

struct RowSet {
    QList<QStringList> rows;
};

int onRow(void *user, int columns, const char *const *names, const char *const *values)
{
    (void)names;
    RowSet *out = static_cast<RowSet *>(user);
    QStringList row;
    for (int i = 0; i < columns; ++i) {
        row << (values[i] == nullptr ? QStringLiteral("<null>") : QString::fromUtf8(values[i]));
    }
    out->rows << row;
    return 0;
}

QList<QStringList> query(arp::db::Database *db, const QString &sql)
{
    RowSet set;
    QString error;
    if (!db->query(sql, onRow, &set, &error)) {
        std::fprintf(stderr, "%s: query failed: %s\n", kProgramName, error.toUtf8().constData());
    }
    return set.rows;
}

bool writeIni(const QString &path, const QString &driverPath, const QString &dbPath)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    QByteArray text;
    text += "driver=sqlite\n";
    text += "library=" + driverPath.toUtf8() + "\n";
    text += "host=\nport=0\n";
    text += "database=" + dbPath.toUtf8() + "\n";
    text += "user=\n";
    return file.write(text) == text.size();
}

int runCheck(const QString &driverPath)
{
    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::fprintf(stderr, "%s: cannot create a temporary directory\n", kProgramName);
        return 1;
    }
    const QString iniPath = QDir(dir.path()).filePath(QStringLiteral("db.ini"));
    const QString dbPath = QDir(dir.path()).filePath(QStringLiteral("legacy.db"));
    expectTrue(writeIni(iniPath, driverPath, dbPath), "ini written");
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(iniPath, &error) || !db.open(&error)) {
        std::fprintf(stderr, "%s: cannot open database: %s\n", kProgramName,
                     error.toUtf8().constData());
        return 1;
    }
    // 遗留库写法：FLAGACK 可空。列名与 oracle_structure.sql 的 HTCOSLOG 一致。
    expectTrue(db.exec(QStringLiteral(
                           "CREATE TABLE \"HTCOSLOG\" (\"LOCALID\" NUMERIC NOT NULL, "
                           "\"REMOTEID\" NUMERIC NOT NULL, \"SITENAME\" TEXT, \"BAYNAME\" TEXT, "
                           "\"EQUIPNAME\" TEXT, \"YXID\" NUMERIC, \"YXNAME\" TEXT, "
                           "\"OLDVALUE\" NUMERIC, \"NEWVALUE\" NUMERIC, \"STARTTIME\" TEXT, "
                           "\"BAYID\" NUMERIC, \"EQUIPID\" NUMERIC, \"MSEC\" NUMERIC NOT NULL, "
                           "\"SITEID\" NUMERIC NOT NULL, \"FLAGACK\" NUMERIC, \"ACKPERSON\" TEXT)"),
                       &error),
               "legacy HTCOSLOG created");
    const QString insert = QStringLiteral(
        "INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", \"YXID\", \"MSEC\", \"SITEID\", "
        "\"FLAGACK\", \"ACKPERSON\") VALUES (%1, %2, %3, 0, 1, %4, %5)");
    const char *rows[][5] = {
        {"1", "0", "5", "NULL", "NULL"},  {"2", "0", "5", "0", "NULL"},
        {"3", "0", "5", "1", "'old'"},    {"4", "0", "6", "NULL", "NULL"},
        {"5", "0", "7", "NULL", "NULL"},  {"6", "9", "5", "NULL", "NULL"},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        expectTrue(db.exec(insert.arg(QLatin1String(rows[i][0]), QLatin1String(rows[i][1]),
                                      QLatin1String(rows[i][2]), QLatin1String(rows[i][3]),
                                      QLatin1String(rows[i][4])),
                           &error),
                   "legacy rows inserted");
    }

    // 单点确认：走固定的单点语句。
    arp::scada::ScadaEventStore single;
    single.addAck(5, QStringLiteral("p1"));
    expectTrue(single.flush(&db, &error), "single-point ack flushed");
    QList<QStringList> got = query(&db, QStringLiteral(
        "SELECT \"LOCALID\", \"FLAGACK\", \"ACKPERSON\" FROM \"HTCOSLOG\" "
        "WHERE \"YXID\" = 5 ORDER BY \"LOCALID\""));
    expectTrue(got.size() == 4, "four rows for yx 5");
    if (got.size() == 4) {
        expectTrue(got[0][1].toDouble() == 1.0 && got[0][2] == QStringLiteral("p1"),
                   "NULL FLAGACK row acknowledged by the single-point ack");
        expectTrue(got[1][1].toDouble() == 1.0 && got[1][2] == QStringLiteral("p1"),
                   "FLAGACK 0 row acknowledged by the single-point ack");
        expectTrue(got[2][2] == QStringLiteral("old"), "already acknowledged row untouched");
        expectTrue(got[3][1] == QStringLiteral("<null>"), "remote row (REMOTEID <> 0) untouched");
    }

    // 多点确认：同一确认人连续两点合并为 YXID IN (...)。
    arp::scada::ScadaEventStore batch;
    batch.addAck(6, QStringLiteral("p2"));
    batch.addAck(7, QStringLiteral("p2"));
    expectTrue(batch.flush(&db, &error), "batched ack flushed");
    got = query(&db, QStringLiteral(
        "SELECT COUNT(*) FROM \"HTCOSLOG\" WHERE \"YXID\" IN (6, 7) AND \"FLAGACK\" = 1 "
        "AND \"ACKPERSON\" = 'p2'"));
    expectTrue(!got.isEmpty() && got[0][0].toInt() == 2,
               "NULL FLAGACK rows acknowledged by the batched YXID IN ack");
    got = query(&db, QStringLiteral(
        "SELECT COUNT(*) FROM \"HTCOSLOG\" WHERE \"REMOTEID\" = 0 "
        "AND (\"FLAGACK\" = 0 OR \"FLAGACK\" IS NULL)"));
    expectTrue(!got.isEmpty() && got[0][0].toInt() == 0, "no unacknowledged local row left");
    db.close();
    if (g_failed == 0) {
        std::printf("%s ok\n", kProgramName);
        return 0;
    }
    std::fprintf(stderr, "%s failed %d\n", kProgramName, g_failed);
    return 1;
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(kProgramVersion));
    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "main", "变位确认语句兼容 FLAGACK 为 NULL 的遗留未确认行。通过返回 0。"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption driverOption(
        QStringLiteral("driver"), QCoreApplication::translate("main", "arp_db_sqlite 驱动路径"),
        QStringLiteral("path"));
    parser.addOption(driverOption);
    if (!parser.parse(QCoreApplication::arguments())) {
        std::fprintf(stderr, "%s: %s\n", kProgramName, parser.errorText().toUtf8().constData());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        const QByteArray text = parser.helpText().toUtf8();
        std::fwrite(text.constData(), 1, static_cast<std::size_t>(text.size()), stdout);
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        parser.showVersion();
    }
    const QString driver = parser.value(driverOption);
    if (driver.isEmpty()) {
        std::fprintf(stderr, "%s: --driver is required\n", kProgramName);
        return 2;
    }
    return runCheck(driver);
}
