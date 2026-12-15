/*
 * arp_db_dialect_check：各库写法不同的地方（arp/db/sql_dialect.h）的自检（ctest db_dialect）。
 *
 * 用法：arp_db_dialect_check <arp_db_sqlite 驱动路径> <arp_db_mysql 驱动路径>
 *       arp_db_dialect_check --help | --version
 *
 * 一、四种库生成的写法逐条核对：种类、日期参数、只到日的日期参数、读日期列、分页、引号转义、IN 上限；
 *     读回日期的几种写法（空格、带 T、带毫秒和时区、只到日）都认。
 * 二、真库上跑一遍：建一张带保留字列名（"MAXVALUE"、"WHEN"）的表，按方言写入日期、按日期筛选、读日期列、
 *     分页，核对结果。SQLite 总是跑；设了 ARP_MYSQL_HOST 时（CI 起一个 MySQL 容器）再在 MySQL 上跑，
 *     核对驱动把会话设成 ANSI_QUOTES 之后双引号是标识符。MySQL 的库名、用户取 ARP_MYSQL_DATABASE、
 *     ARP_MYSQL_USER，端口取 ARP_MYSQL_PORT（缺省 3306），这个服务端不用口令。
 * 表名带进程号和随机数，跑完删表；SQLite 的库在 QTemporaryDir 里（CLAUDE.md「自检隔离」）。
 */

#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QList>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <cstdio>

namespace {

const char kProgram[] = "arp_db_dialect_check";
const char kVersionText[] = "arp_db_dialect_check 1.0";

int g_failures = 0;
int g_passed = 0;

void expect(bool ok, const QString &what) {
    if (ok) {
        ++g_passed;
        return;
    }
    ++g_failures;
    std::fprintf(stderr, "%s: 失败：%s\n", kProgram, what.toUtf8().constData());
}

using arp::DbValue;
using arp::db::SqlDialect;

/* 结果值读整数与浮点（DbValue::toInteger、readInteger、toReal、readReal）：
 * 原生 Integer/Real 直出，文本兼容带空白和 NUMBER 读成的「12.0」；NULL/二进制/非法文本不动输出。 */
void checkIntegers() {
    qint64 out = -7;
    double realOut = -3.5;
    expect(DbValue::integerValue(42).isInteger() && DbValue::integerValue(42).isNumber() &&
               DbValue::integerValue(42).toInteger() == 42 &&
               DbValue::integerValue(42).text() == QStringLiteral("42") &&
               DbValue::realValue(12.5).isReal() && DbValue::realValue(12.5).isNumber() &&
               DbValue::realValue(12.5).toReal() == 12.5 &&
               DbValue::realValue(12.0).toInteger() == 12 &&
               DbValue::realValue(12.5).text() == QStringLiteral("12.5"),
           QStringLiteral("原生 Integer 与 Real 值直出且 text() 兼容"));
    expect(DbValue::textValue(QStringLiteral("42")).toInteger() == 42 &&
               DbValue::textValue(QStringLiteral(" 15 ")).toInteger() == 15 &&
               DbValue::textValue(QStringLiteral("12.0")).toInteger() == 12 &&
               DbValue::textValue(QStringLiteral("-3")).toInteger(9) == -3 &&
               DbValue::textValue(QStringLiteral(" 3.25 ")).toReal() == 3.25 &&
               DbValue::integerValue(7).readReal(&realOut) && realOut == 7.0,
           QStringLiteral("整数文本、带空白、12.0 及实数解析正确"));
    expect(DbValue::nullValue().toInteger(5) == 5 &&
               DbValue::textValue(QStringLiteral("abc")).toInteger(6) == 6 &&
               DbValue::bytesValue(QByteArray("12")).toInteger(8) == 8 &&
               !DbValue::nullValue().readInteger(&out) && out == -7 &&
               DbValue::textValue(QStringLiteral("99")).readInteger(&out) && out == 99 &&
               !DbValue::textValue(QStringLiteral("abc")).readReal(&realOut) && realOut == 7.0 &&
               DbValue::nullValue().toReal(2.5) == 2.5,
           QStringLiteral("NULL、不是数、二进制给缺省值；readInteger/readReal 读不出时不动输出"));
    qint64 bigInt = 0;
    expect(DbValue::textValue(QStringLiteral("1234567890123456789.0000000000")).readInteger(&bigInt)
               && bigInt == 1234567890123456789LL
               && !DbValue::textValue(QStringLiteral("12.5000000000")).readInteger(&bigInt)
               && bigInt == 1234567890123456789LL,
           QStringLiteral("MySQL DECIMAL(38,10) 全零小数尾 >2^53 整数无损解析，非零小数拒绝"));
}

void checkStrings() {
    const SqlDialect oracle(QStringLiteral("Oracle"));
    const SqlDialect dameng(QStringLiteral("dameng"));
    const SqlDialect mysql(QStringLiteral("mysql"));
    const SqlDialect sqlite(QStringLiteral("sqlite"));
    const SqlDialect unknown(QStringLiteral("db2"));
    expect(oracle.kind() == SqlDialect::Kind::Oracle && oracle.oracleLike(), QStringLiteral("认出 Oracle"));
    expect(dameng.kind() == SqlDialect::Kind::Dameng && dameng.oracleLike(), QStringLiteral("认出达梦"));
    expect(mysql.kind() == SqlDialect::Kind::MySql && !mysql.oracleLike(), QStringLiteral("认出 MySQL"));
    expect(sqlite.kind() == SqlDialect::Kind::Sqlite && !sqlite.oracleLike(), QStringLiteral("认出 SQLite"));
    expect(unknown.kind() == SqlDialect::Kind::Unknown, QStringLiteral("不认识的库是 Unknown"));

    expect(oracle.dateSlot() == QLatin1String("TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')")
               && dameng.dateSlot() == oracle.dateSlot(),
           QStringLiteral("Oracle、达梦的日期参数用 TO_DATE"));
    expect(mysql.dateSlot() == QLatin1String("?") && sqlite.dateSlot() == QLatin1String("?"),
           QStringLiteral("MySQL、SQLite 的日期参数直接是 ?（以前有处把 MySQL 当成 Oracle）"));
    expect(oracle.daySlot() == QLatin1String("TO_DATE(?, 'YYYY-MM-DD')")
               && mysql.daySlot() == QLatin1String("?"),
           QStringLiteral("只到日的日期参数"));
    expect(oracle.dateText(QStringLiteral("\"T\"")) == QLatin1String("TO_CHAR(\"T\", 'YYYY-MM-DD HH24:MI:SS')")
               && mysql.dateText(QStringLiteral("\"T\"")) == QLatin1String("\"T\""),
           QStringLiteral("读日期列：Oracle、达梦用 TO_CHAR，其余就是列"));
    expect(oracle.paged(QStringLiteral("SELECT 1 FROM DUAL ORDER BY 1"), 20, 10)
               == QLatin1String("SELECT * FROM (SELECT PAGED_Q.*, ROWNUM PAGED_RN FROM (SELECT 1 FROM "
                                "DUAL ORDER BY 1) PAGED_Q WHERE ROWNUM <= 30) WHERE PAGED_RN > 20"),
           QStringLiteral("Oracle 分页用 ROWNUM"));
    expect(oracle.paged(
               QStringLiteral("SELECT \"ID\", TO_CHAR(\"T\", 'YYYY-MM-DD') AS \"TS\" FROM \"X\""),
               20, 10)
               == QLatin1String("SELECT \"ID\", \"TS\" FROM (SELECT PAGED_Q.*, ROWNUM PAGED_RN FROM "
                                "(SELECT \"ID\", TO_CHAR(\"T\", 'YYYY-MM-DD') AS \"TS\" FROM \"X\") "
                                "PAGED_Q WHERE ROWNUM <= 30) WHERE PAGED_RN > 20")
               && oracle.paged(QStringLiteral("SELECT \"ID\" FROM \"X\""), -5, -3)
                      == QLatin1String("SELECT * FROM (SELECT \"ID\" FROM \"X\") WHERE ROWNUM <= 0")
               && mysql.paged(QStringLiteral("SELECT 1"), -5, -3)
                      == QLatin1String("SELECT 1 LIMIT 0 OFFSET 0"),
           QStringLiteral("Oracle 分页剥离 PAGED_RN 且负 offset/count 钳制到 0"));
    expect(mysql.paged(QStringLiteral("SELECT 1"), 20, 10) == QLatin1String("SELECT 1 LIMIT 10 OFFSET 20"),
           QStringLiteral("MySQL、SQLite 分页用 LIMIT … OFFSET"));
    expect(SqlDialect::quote(QStringLiteral("MAXVALUE")) == QLatin1String("\"MAXVALUE\"")
               && SqlDialect::quote(QStringLiteral("A\"B")) == QLatin1String("\"A\"\"B\""),
           QStringLiteral("标识符加双引号，名字里的双引号重写成两个"));
    expect(oracle.inListLimit() <= 1000 && sqlite.inListLimit() <= 999 && mysql.inListLimit() > 0,
           QStringLiteral("IN 上限不超过 Oracle、旧 SQLite 的限制"));

    const QDateTime when(QDate(2026, 11, 17), QTime(10, 20, 30));
    expect(SqlDialect::dateOf(QStringLiteral("2026-11-17 10:20:30")) == when
               && SqlDialect::dateOf(QStringLiteral("2026-11-17T10:20:30")) == when
               && SqlDialect::dateOf(QStringLiteral(" 2026-11-17 10:20:30 ")) == when,
           QStringLiteral("读回日期：空格和带 T 的写法"));
    const QDateTime withZone = SqlDialect::dateOf(QStringLiteral("2026-11-17T10:20:30.000Z"));
    expect(withZone.date() == when.date() && withZone.time() == when.time()
               && withZone.timeSpec() == Qt::LocalTime,
           QStringLiteral("读回日期：带毫秒、时区后缀的按同一个钟面时间、本机时间解释"));
    expect(SqlDialect::dateOf(QStringLiteral("2026-11-17")) == QDateTime(QDate(2026, 11, 17), QTime(0, 0))
               && !SqlDialect::dateOf(QString()).isValid()
               && !SqlDialect::dateOf(QStringLiteral("not a date")).isValid(),
           QStringLiteral("读回日期：只到日、空、认不出"));
    expect(SqlDialect::dateParam(when).kind == arp::DbParam::Text
               && SqlDialect::dateParam(when).data == QByteArray("2026-11-17 10:20:30")
               && SqlDialect::dateParam(QDateTime()).kind == arp::DbParam::Null
               && SqlDialect::dayParam(when.date()).data == QByteArray("2026-11-17"),
           QStringLiteral("日期参数写成 yyyy-MM-dd HH:mm:ss，无效时是 NULL"));
}

QStringList idsOf(const QList<arp::DbRow> &rows) {
    QStringList ids;
    for (int i = 0; i < rows.size(); ++i) {
        ids << QString::number(rows.at(i).at(0).text().toDouble());
    }
    return ids;
}

/* 真库：带保留字列名的表，按方言写日期、筛选、读日期、分页。 */
void checkLive(arp::db::Database *db, const QString &label) {
    const SqlDialect dialect = db->dialect();
    const QString table = QStringLiteral("ARP_DIALECT_%1_%2")
                              .arg(QCoreApplication::applicationPid())
                              .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'))
                              .toUpper();
    const QString t = SqlDialect::quote(table);
    const QString id = SqlDialect::quote(QStringLiteral("ID"));
    const QString value = SqlDialect::quote(QStringLiteral("MAXVALUE"));
    const QString when = SqlDialect::quote(QStringLiteral("WHEN"));
    QString numberType = QStringLiteral("NUMERIC");
    QString dateType = QStringLiteral("DATETIME");
    if (dialect.kind() == SqlDialect::Kind::MySql) {
        numberType = QStringLiteral("DECIMAL(38,10)");
    } else if (dialect.oracleLike()) {
        numberType = QStringLiteral("NUMBER");
        dateType = QStringLiteral("DATE");
    }
    QString error;
    const bool created = db->exec(QStringLiteral("CREATE TABLE %1 (%2 %3, %4 %3, %5 %6)")
                                      .arg(t, id, numberType, value, when, dateType),
                                  &error);
    expect(created, label + QStringLiteral("：建带保留字列名的表 ") + error);
    if (!created) {
        return;
    }
    const QDateTime base(QDate(2026, 11, 17), QTime(1, 0, 0));
    bool inserted = true;
    for (int i = 0; i < 5 && inserted; ++i) {
        QList<arp::DbParam> params;
        params << arp::DbParam::integerParam(i) << arp::DbParam::realParam(1.5 * i)
               << SqlDialect::dateParam(base.addSecs(3600 * i));
        inserted = db->execParams(QStringLiteral("INSERT INTO %1 (%2, %3, %4) VALUES (?, ?, %5)")
                                      .arg(t, id, value, when, dialect.dateSlot()),
                                  params, &error);
    }
    expect(inserted, label + QStringLiteral("：按方言写入日期 ") + error);

    QList<arp::DbRow> rows;
    QList<arp::DbParam> from;
    from << SqlDialect::dateParam(base.addSecs(3600 * 2));
    const bool selected =
        db->queryRows(QStringLiteral("SELECT %1, %2, %3 FROM %4 WHERE %5 >= %6 ORDER BY %1")
                          .arg(id, value, dialect.dateText(when), t, when, dialect.dateSlot()),
                      from, &rows, &error);
    bool datesOk = selected && rows.size() == 3;
    for (int i = 0; datesOk && i < rows.size(); ++i) {
        datesOk = SqlDialect::dateOf(rows.at(i).at(2)) == base.addSecs(3600 * (i + 2))
                  && qAbs(rows.at(i).at(1).text().toDouble() - 1.5 * (i + 2)) < 1e-9;
    }
    expect(datesOk && idsOf(rows) == (QStringList() << QStringLiteral("2") << QStringLiteral("3")
                                                    << QStringLiteral("4")),
           label + QStringLiteral("：按日期筛选、读回日期和数值 ") + error);

    QList<arp::DbParam> day;
    day << SqlDialect::dayParam(base.date());
    rows.clear();
    expect(db->queryRows(QStringLiteral("SELECT COUNT(*) FROM %1 WHERE %2 >= %3")
                             .arg(t, when, dialect.daySlot()),
                         day, &rows, &error)
               && rows.size() == 1 && rows.at(0).at(0).text().toDouble() == 5.0,
           label + QStringLiteral("：只到日的日期参数 ") + error);

    rows.clear();
    expect(db->queryRows(dialect.paged(QStringLiteral("SELECT %1 FROM %2 ORDER BY %1").arg(id, t), 1, 2),
                         QList<arp::DbParam>(), &rows, &error)
               && idsOf(rows) == (QStringList() << QStringLiteral("1") << QStringLiteral("2")),
           label + QStringLiteral("：分页取第 2、3 行 ") + error);

    expect(db->exec(QStringLiteral("DROP TABLE %1").arg(t), &error),
           label + QStringLiteral("：删表 ") + error);
}

bool openDatabase(arp::db::Database *db, const arp::db::DatabaseConfig &config, const QString &label) {
    QString error;
    const bool ok = db->loadFromConfig(config, QString(), &error) && db->open(&error);
    expect(ok, label + QStringLiteral("：连上 ") + error);
    return ok;
}

}  // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--help"))) {
        std::printf("用法: %s <arp_db_sqlite 驱动路径> <arp_db_mysql 驱动路径>\n"
                    "      %s --help | --version\n"
                    "核对各库写法不同的地方；SQLite 上总是真跑一遍，设了 ARP_MYSQL_HOST 时再在 MySQL 上跑。\n",
                    kProgram, kProgram);
        return 0;
    }
    if (args.contains(QStringLiteral("--version")) || args.contains(QStringLiteral("-v"))) {
        std::printf("%s\n", kVersionText);
        return 0;
    }
    if (args.size() != 3) {
        std::fprintf(stderr, "%s: 参数个数不对，用 --help 查看用法\n", kProgram);
        return 2;
    }

    checkStrings();
    checkIntegers();

    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::fprintf(stderr, "%s: 无法创建临时目录\n", kProgram);
        return 1;
    }
    {
        arp::db::DatabaseConfig config;
        config.driver = QStringLiteral("sqlite");
        config.library = args.at(1);
        config.database = QDir(dir.path()).filePath(QStringLiteral("dialect.db"));
        arp::db::Database db;
        if (openDatabase(&db, config, QStringLiteral("SQLite"))) {
            checkLive(&db, QStringLiteral("SQLite"));
        }
    }
    const QString mysqlHost = qEnvironmentVariable("ARP_MYSQL_HOST");
    if (mysqlHost.isEmpty()) {
        std::printf("%s: 没设 ARP_MYSQL_HOST，MySQL 这一遍不跑\n", kProgram);
    } else {
        arp::db::DatabaseConfig config;
        config.driver = QStringLiteral("mysql");
        config.library = args.at(2);
        config.host = mysqlHost;
        config.port = qEnvironmentVariableIsEmpty("ARP_MYSQL_PORT")
            ? 3306
            : qEnvironmentVariableIntValue("ARP_MYSQL_PORT");
        config.database = qEnvironmentVariable("ARP_MYSQL_DATABASE");
        config.user = qEnvironmentVariable("ARP_MYSQL_USER");
        arp::db::Database db;
        if (openDatabase(&db, config, QStringLiteral("MySQL"))) {
            checkLive(&db, QStringLiteral("MySQL"));
        }
    }

    std::printf("%s: 通过 %d 项，失败 %d 项\n", kProgram, g_passed, g_failures);
    return g_failures == 0 ? 0 : 1;
}
