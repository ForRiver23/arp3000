/*
 * arp_report_store_check：报表定义存取的自检。
 * 在临时目录建 SQLite 库（arp_db_sqlite + 01_schema.sql），经 arp::db::Database 走 C ABI，核对：
 * 新报表 INSERT 与编号分配、读回一致、改动按行同步（CELLID 不变、去掉的行删除）、
 * RPTTIMECELLU 写入、不解释的列原样保留（含 NULL）、COMMENT1 超长拒绝保存且库不变、
 * 另存为、清单、旧表 REPORTINFO 读入后写进 U 表、坐标越界与重号行的处理、删除，
 * 以及保存中途写失败时整份报表在事务里整体回滚；模板（REPORTMODEL 与 REPORTFILEINFOU 里 ID 取负数
 * 的版面）：旧系统只有缺省参数的行、存模板、读回、按模板新建报表、报表另存为模板、删模板。
 */

#include "arp/core/cli.h"
#include "arp/db/database.h"
#include "arp/report/constants.h"
#include "arp/report/document.h"
#include "arp/report/repository.h"
#include "arp/report/template_store.h"

#include <QCoreApplication>
#include <QFile>
#include <QList>
#include <QPoint>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstdio>

namespace {

using arp::DbParam;
using arp::DbRow;
using arp::report::Cell;
using arp::report::Document;
using arp::report::Repository;
using arp::report::ReportSummary;

const char kProgram[] = "arp_report_store_check";

int g_failures = 0;
int g_checks = 0;

QTextStream &errorStream()
{
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

void expect(bool condition, const QString &what)
{
    ++g_checks;
    if (!condition) {
        errorStream() << kProgram << QStringLiteral(": 失败：") << what << "\n";
        errorStream().flush();
        ++g_failures;
    }
}

bool buildDatabase(const QString &driver, const QString &schema, const QString &dir,
                   arp::db::Database *db, QString *error)
{
    const QString ini = dir + QStringLiteral("/report.ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dir + QStringLiteral("/report.sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    return db->loadFromIni(ini, error) && db->open(error) && db->execScript(schema, &statements, error);
}

/* 一条只返回一个数的查询。 */
qint64 number(arp::db::Database *db, const QString &sql, const QList<DbParam> &params = QList<DbParam>())
{
    QList<DbRow> rows;
    QString error;
    if (!db->queryRows(sql, params, &rows, &error) || rows.isEmpty() || rows.at(0).isEmpty()) {
        expect(false, QStringLiteral("查询失败：%1 %2").arg(sql, error));
        return -1;
    }
    return rows.at(0).at(0).text().toLongLong();
}

QString text(arp::db::Database *db, const QString &sql)
{
    QList<DbRow> rows;
    QString error;
    if (!db->queryRows(sql, QList<DbParam>(), &rows, &error) || rows.isEmpty()) {
        expect(false, QStringLiteral("查询失败：%1 %2").arg(sql, error));
        return QString();
    }
    return rows.at(0).at(0).isNull() ? QStringLiteral("<NULL>") : rows.at(0).at(0).text();
}

void exec(arp::db::Database *db, const QString &sql)
{
    QString error;
    expect(db->exec(sql, &error), QStringLiteral("执行失败：%1 %2").arg(sql, error));
}

/* 日报样例：A 列时间（纵向时间轴），B 列一个信号，C 列公式，D 列数值。 */
Document sampleDocument(const QString &name)
{
    Document doc;
    doc.meta().REPORTNAME = name;
    doc.meta().REPORTTYPE = arp::report::kReportTypeDaily;
    doc.setTimeAxisOrientation(arp::report::kTimeAxisVertical);
    doc.resize(6, 5);
    doc.cellAt(0, 0).text = QStringLiteral("时间");
    doc.cellAt(0, 1).text = QStringLiteral("负荷");
    for (int hour = 0; hour < 3; ++hour) {
        Cell &time = doc.cellAt(1 + hour, 0);
        time.cellType = arp::report::kCellTypeTimeLabel;
        time.offsetTime = hour;
    }
    Cell &signal = doc.cellAt(1, 1);
    signal.cellType = arp::report::kCellTypeSignal;
    signal.linkId = 7;
    signal.signalId = 101;
    signal.sigType = arp::report::kSigTypeAnalog;
    signal.valueType = arp::report::kValueTypeAvg;
    signal.signalName = QStringLiteral("1号主变有功");
    signal.bayName = QStringLiteral("主变间隔");
    signal.equipName = QStringLiteral("1号主变");
    signal.decimalPlaces = 2;
    Cell &formula = doc.cellAt(1, 2);
    formula.cellType = arp::report::kCellTypeFormula;
    formula.formula = QStringLiteral("=B2*2");
    formula.decimalPlaces = 0;
    Cell &value = doc.cellAt(1, 3);
    value.cellType = arp::report::kCellTypeStaticNumber;
    value.text = QStringLiteral("5");
    return doc;
}

QString cellCount(qint64 reportId)
{
    return QStringLiteral("SELECT COUNT(*) FROM CELLINFOU WHERE REPORTID = %1").arg(reportId);
}

QString timeCount(qint64 reportId)
{
    return QStringLiteral("SELECT COUNT(*) FROM RPTTIMECELLU WHERE REPORTID = %1").arg(reportId);
}

void checkNewAndReload(arp::db::Database *db)
{
    Repository repo(db);
    QString error;
    Document doc = sampleDocument(QStringLiteral("测试日报"));
    expect(repo.saveReport(&doc, &error), QStringLiteral("新报表保存：") + error);
    expect(doc.meta().REPORTID == 1, QStringLiteral("空库里第一张报表编号为 1"));
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTINFOU")) == 1,
           QStringLiteral("新报表 INSERT 进 REPORTINFOU（旧实现只做 UPDATE）"));
    expect(number(db, QStringLiteral("SELECT REPORTTYPE FROM REPORTINFOU WHERE REPORTID = 1"))
               == arp::report::kReportTypeDaily,
           QStringLiteral("REPORTINFOU.REPORTTYPE 按 NS3000-S 编码存 17"));
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTFILEINFOU WHERE ID = 1")) == 1,
           QStringLiteral("工作簿 JSON 写进 REPORTFILEINFOU"));
    // 同原报表工具：ROWDATA、COLDATA 是数据区左上格（信号格 B2），ROWQUERY、COLQUERY 是查询
    // 时段格（样例没有，都是 0）；网格大小、时间轴方向在工作簿里。
    expect(
        number(db, QStringLiteral("SELECT ROWDATA FROM REPORTINFOU WHERE REPORTID = 1")) == 1
            && number(db, QStringLiteral("SELECT COLDATA FROM REPORTINFOU WHERE REPORTID = 1")) == 1
            && number(db, QStringLiteral("SELECT ROWQUERY FROM REPORTINFOU WHERE REPORTID = 1"))
                   == 0
            && number(db, QStringLiteral("SELECT COLQUERY FROM REPORTINFOU WHERE REPORTID = 1"))
                   == 0,
        QStringLiteral("REPORTINFOU 的 ROWDATA、COLDATA、ROWQUERY、COLQUERY 同原报表工具"));
    Document queried = doc;
    queried.setQueryRangeCell(4, 0);
    queried.setShowQueryRange(true);
    expect(repo.saveReport(&queried, &error)
               && number(db, QStringLiteral("SELECT ROWQUERY FROM REPORTINFOU WHERE REPORTID = 1"))
                      == 4
               && number(db, QStringLiteral("SELECT COLQUERY FROM REPORTINFOU WHERE REPORTID = 1"))
                      == 0,
           QStringLiteral("查询时段格写进 ROWQUERY、COLQUERY：") + error);
    expect(repo.saveReport(&doc, &error), QStringLiteral("改回没有查询时段格：") + error);
    expect(number(db, cellCount(1)) == 5, QStringLiteral("只写非空单元格：5 行 CELLINFOU"));
    expect(number(db, timeCount(1)) == 3, QStringLiteral("时间单元格写进 RPTTIMECELLU：3 行"));
    expect(number(db, QStringLiteral("SELECT COUNT(DISTINCT CELLID) FROM CELLINFOU")) == 5,
           QStringLiteral("CELLID 不重复"));

    Document loaded;
    QStringList warnings;
    expect(repo.loadReport(1, &loaded, &error, &warnings), QStringLiteral("读回：") + error);
    expect(warnings.isEmpty(), QStringLiteral("读回没有警告：") + warnings.join(QLatin1Char(';')));
    expect(loaded.meta().REPORTNAME == QStringLiteral("测试日报")
               && loaded.timeAxisOrientation() == arp::report::kTimeAxisVertical
               && loaded.rowCount() == 6 && loaded.colCount() == 5,
           QStringLiteral("读回名称、时间轴、网格"));
    const Cell &signal = loaded.cellAt(1, 1);
    expect(signal.cellType == arp::report::kCellTypeSignal && signal.linkId == 7 && signal.signalId == 101
               && signal.valueType == arp::report::kValueTypeAvg && signal.decimalPlaces == 2
               && signal.signalName == QStringLiteral("1号主变有功")
               && signal.bayName == QStringLiteral("主变间隔") && signal.cellId > 0,
           QStringLiteral("读回信号单元格的全部列"));
    expect(loaded.cellAt(1, 2).formula == QStringLiteral("=B2*2") && loaded.cellAt(1, 2).decimalPlaces == 0,
           QStringLiteral("读回公式，小数位 0 不被改成 1"));
    expect(loaded.cellAt(3, 0).cellType == arp::report::kCellTypeTimeLabel
               && loaded.cellAt(3, 0).offsetTime == 2 && loaded.cellAt(3, 0).timeCellId > 0,
           QStringLiteral("读回时间单元格的偏移"));
    expect(loaded.cellAt(1, 3).text == QStringLiteral("5"), QStringLiteral("读回数值单元格"));

    Document second = sampleDocument(QStringLiteral("第二张"));
    expect(repo.saveReport(&second, &error), QStringLiteral("第二张保存：") + error);
    expect(second.meta().REPORTID == 2, QStringLiteral("第二张报表编号为 2"));
    expect(number(db, QStringLiteral("SELECT COUNT(DISTINCT CELLID) FROM CELLINFOU")) == 10,
           QStringLiteral("两张报表的 CELLID 互不重复（旧实现每张都从 1 编起）"));
}

void checkUpdate(arp::db::Database *db)
{
    Repository repo(db);
    QString error;
    Document doc;
    expect(repo.loadReport(1, &doc, &error), QStringLiteral("改动前读入：") + error);
    const qint64 signalId = doc.cellAt(1, 1).cellId;
    doc.cellAt(0, 1).text = QStringLiteral("有功");
    doc.cellAt(1, 3).cellType = arp::report::kCellTypeText;
    doc.cellAt(1, 3).text.clear();
    doc.cellAt(4, 4).text = QStringLiteral("备注");
    doc.cellAt(2, 0).offsetTime = 12;
    expect(repo.saveReport(&doc, &error), QStringLiteral("改动后保存：") + error);
    expect(number(db, cellCount(1)) == 5, QStringLiteral("清空 D2、新增 E5 后仍是 5 行"));
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU WHERE REPORTID = 1 AND ROW1 = 1 AND COL = 3"))
               == 0,
           QStringLiteral("清空的 D2 从 CELLINFOU 删除"));
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU WHERE CELLID = %1").arg(signalId)) == 1,
           QStringLiteral("没改的单元格 CELLID 不变"));
    expect(text(db, QStringLiteral("SELECT COMMENT1 FROM CELLINFOU WHERE REPORTID = 1 AND ROW1 = 0 AND COL = 1"))
               == QStringLiteral("有功"),
           QStringLiteral("改过的文字写回"));
    expect(number(db, QStringLiteral("SELECT OFFSETTIME FROM RPTTIMECELLU WHERE REPORTID = 1 AND CELLROW = 2"))
               == 12,
           QStringLiteral("时间单元格偏移写回 RPTTIMECELLU"));
    expect(number(db, timeCount(1)) == 3, QStringLiteral("时间单元格仍是 3 行"));
}

void checkKeptColumns(arp::db::Database *db)
{
    exec(db, QStringLiteral("UPDATE CELLINFOU SET BAYID = 33, UP = NULL, LOW = 7, CELLVALUE = 2.5 "
                            "WHERE REPORTID = 1 AND ROW1 = 1 AND COL = 1"));
    exec(db, QStringLiteral("UPDATE REPORTINFOU SET SITEID = 9, PRINTCOPIES = 2, ISAUTOPRINT = NULL, "
                            "PRINTTIME = 0.25 WHERE REPORTID = 1"));
    Repository repo(db);
    QString error;
    Document doc;
    expect(repo.loadReport(1, &doc, &error), QStringLiteral("读入带不解释列的报表：") + error);
    doc.meta().REPORTNAME = QStringLiteral("测试日报（改）");
    expect(repo.saveReport(&doc, &error), QStringLiteral("保存带不解释列的报表：") + error);
    const QString where = QStringLiteral(" FROM CELLINFOU WHERE REPORTID = 1 AND ROW1 = 1 AND COL = 1");
    expect(number(db, QStringLiteral("SELECT BAYID") + where) == 33
               && number(db, QStringLiteral("SELECT LOW") + where) == 7
               && text(db, QStringLiteral("SELECT UP") + where) == QStringLiteral("<NULL>")
               && text(db, QStringLiteral("SELECT CELLVALUE") + where) == QStringLiteral("2.5"),
           QStringLiteral("CELLINFOU 的 BAYID、LOW、CELLVALUE 原样保留，UP 仍为 NULL"));
    expect(number(db, QStringLiteral("SELECT SITEID FROM REPORTINFOU WHERE REPORTID = 1")) == 9
               && number(db, QStringLiteral("SELECT PRINTCOPIES FROM REPORTINFOU WHERE REPORTID = 1")) == 2
               && text(db, QStringLiteral("SELECT ISAUTOPRINT FROM REPORTINFOU WHERE REPORTID = 1"))
                      == QStringLiteral("<NULL>")
               && text(db, QStringLiteral("SELECT PRINTTIME FROM REPORTINFOU WHERE REPORTID = 1"))
                      == QStringLiteral("0.25"),
           QStringLiteral("REPORTINFOU 的 SITEID、PRINTCOPIES、PRINTTIME 原样保留，ISAUTOPRINT 仍为 NULL"));
    expect(text(db, QStringLiteral("SELECT REPORTNAME FROM REPORTINFOU WHERE REPORTID = 1"))
               == QStringLiteral("测试日报（改）"),
           QStringLiteral("改名写回"));
}

void checkValidation(arp::db::Database *db)
{
    Repository repo(db);
    QString error;
    Document doc;
    expect(repo.loadReport(1, &doc, &error), QStringLiteral("校验前读入：") + error);
    /* 超出 50 字符的复杂公式与版面属性（合并格、样式、列宽、NS3000-S 统计码与 UP/LOW）经 REPORTFILEINFOU 完整往返。 */
    const QString longFormula = QStringLiteral(
        "=IF(ISNUMBER(B2), IF(B2>100, ROUND(SUM(B2:B4)/3, 2), ROUND(AVERAGE(B2:B4), 2)), \"*\")");
    expect(longFormula.size() > 50, QStringLiteral("测试公式长度大于 50 字符"));
    doc.cellAt(2, 2).cellType = arp::report::kCellTypeFormula;
    doc.cellAt(2, 2).formula = longFormula;
    doc.cellAt(0, 0).bold = true;
    doc.cellAt(0, 0).hAlign = 2;
    doc.mergeCells(QRect(0, 0, 2, 1));
    doc.columnWidths().insert(1, 140);
    doc.setMaxMinMode(arp::report::kStatModeHourlyClock);
    doc.setMinutesOffset(15);
    Cell &statCell = doc.cellAt(2, 1);
    statCell.cellType = arp::report::kCellTypeSignal;
    statCell.statType = arp::report::kStatDayAnalogOkRatio;
    statCell.linkId = 7;
    statCell.sigType = arp::report::kSigTypeAnalog;
    statCell.hasUpLimit = true;
    statCell.upLimit = 110.5;
    statCell.hasLowLimit = true;
    statCell.lowLimit = 90.25;
    expect(repo.saveReport(&doc, &error), QStringLiteral("长公式与工作簿版面保存成功：") + error);
    expect(text(db, QStringLiteral("SELECT COMMENT1 FROM CELLINFOU WHERE REPORTID = 1 AND ROW1 = 2 AND COL = 2"))
               .size() <= 50,
           QStringLiteral("CELLINFOU.COMMENT1 不超 50 字符限制"));
    expect(number(db, QStringLiteral("SELECT CELLTYPE FROM CELLINFOU WHERE REPORTID = 1 AND ROW1 = 2 AND COL = 1"))
               == arp::report::kStatDayAnalogOkRatio,
           QStringLiteral("NS3000-S 统计码直接存进 CELLINFOU.CELLTYPE"));
    Document reloaded;
    expect(repo.loadReport(1, &reloaded, &error), QStringLiteral("长公式与版面读回：") + error);
    expect(reloaded.cellAt(2, 2).formula == longFormula,
           QStringLiteral("超过 50 字符的公式经 REPORTFILEINFOU 完整还原"));
    expect(reloaded.mergedRanges().size() == 1 && reloaded.spanAt(0, 0).colSpan == 2
               && reloaded.cellAt(0, 0).bold && reloaded.cellAt(0, 0).hAlign == 2
               && reloaded.columnWidths().value(1) == 140
               && reloaded.maxMinMode() == arp::report::kStatModeHourlyClock
               && reloaded.minutesOffset() == 15,
           QStringLiteral("合并格、样式、列宽、统计口径与分钟偏移往返一致"));
    expect(reloaded.cellAt(2, 1).statType == arp::report::kStatDayAnalogOkRatio
               && reloaded.cellAt(2, 1).hasUpLimit && reloaded.cellAt(2, 1).upLimit == 110.5
               && reloaded.cellAt(2, 1).hasLowLimit && reloaded.cellAt(2, 1).lowLimit == 90.25,
           QStringLiteral("NS3000-S 统计码与 UP/LOW 限值往返一致"));

    /* 非法校验：空名称、超 80 字符信号名仍拒绝保存。 */
    doc.cellAt(1, 1).signalName = QString(81, QChar(0x4fe1));
    expect(!repo.saveReport(&doc, &error) && error.contains(QStringLiteral("80")),
           QStringLiteral("超过 80 字符的信号名拒绝保存：") + error);
    doc.cellAt(1, 1).signalName = QStringLiteral("1号主变有功");
    doc.meta().REPORTNAME = QStringLiteral("  ");
    expect(!repo.saveReport(&doc, &error), QStringLiteral("空名称拒绝保存"));
    expect(Repository::validate(sampleDocument(QStringLiteral("ok"))).isEmpty(),
           QStringLiteral("样例报表通过校验"));
}

/*
 * 模板：旧系统的 REPORTMODEL 行没有版面，用同周期的内置版面加它的缺省参数；存一个新模板以后版面
 * （含时间单元格、合并格、标题字号）从 REPORTFILEINFOU 的 -REPORTID 读回，不写 CELLINFOU、
 * RPTTIMECELLU；按模板新建的报表标题格写报表名、存进 REPORTINFOU；报表另存为模板不带信号；删模板
 * 两张表一起删，生成过的报表还在。
 */
void checkTemplates(arp::db::Database *db)
{
    using arp::report::TemplateStore;
    using arp::report::TemplateSummary;
    TemplateStore store(db);
    QString error;
    exec(db,
         QStringLiteral("INSERT INTO REPORTMODEL (REPORTID, REPORTNAME, REPORTTYPE, OFFSETTIME, "
                        "ROWDATA, COLDATA, ROWQUERY, COLQUERY, PRINTCOPIES) "
                        "VALUES (1, '旧日报模板', 17, 24, 5, 1, 1, 0, 2)"));
    exec(db, QStringLiteral("INSERT INTO REPORTMODEL (REPORTID, REPORTNAME, REPORTTYPE) "
                            "VALUES (0, '编号为零', 17)"));
    QList<TemplateSummary> listed;
    expect(store.list(&listed, &error) && listed.size() == 1 && listed.first().REPORTID == 1,
           QStringLiteral("模板清单只列编号为正的周期模板：") + error);
    Document old;
    expect(store.load(1, 0, &old, &error) && old.rowCount() == 33 && old.colCount() == 10
               && old.queryRangeCell() == QPoint(0, 1) && old.meta().ROWDATA == 5
               && old.meta().COLDATA == 1 && old.querySpan() == 24 && old.printCopies() == 2
               && old.cellAt(0, 0).text == QStringLiteral("旧日报模板")
               && old.cellAt(5, 0).cellType == arp::report::kCellTypeTimeLabel
               && old.cellAt(28, 0).offsetTime == 23 && old.meta().REPORTID == 0,
           QStringLiteral("旧系统的模板行用内置日报版面加它的缺省参数：") + error);

    Document monthly = TemplateStore::builtInLayout(arp::report::kReportTypeMonthly,
                                                                QStringLiteral("月报样板"));
    monthly.cellAt(37, 1).cellType = arp::report::kCellTypeFormula;
    monthly.cellAt(37, 1).formula = QStringLiteral("=MAX(B6:B36)");
    qint64 templateId = 0;
    const qint64 cellsBefore = number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU"));
    const qint64 timesBefore = number(db, QStringLiteral("SELECT COUNT(*) FROM RPTTIMECELLU"));
    expect(
        store.save(monthly, &templateId, &error) && templateId == 2
            && number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTFILEINFOU WHERE ID = -2")) == 1
            && number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU")) == cellsBefore
            && number(db, QStringLiteral("SELECT COUNT(*) FROM RPTTIMECELLU")) == timesBefore,
        QStringLiteral("存模板：REPORTMODEL 新编号 2，版面在 REPORTFILEINFOU 的 -2，不写单元格表：")
            + error);
    // 原报表工具按 FILENAME 取、改、删报表文件，模板版面的 FILENAME 空着，同名报表碰不到它。
    expect(text(db, QStringLiteral("SELECT FILENAME FROM REPORTFILEINFOU WHERE ID = -2"))
               == QStringLiteral("<NULL>"),
           QStringLiteral("模板版面的 FILENAME 空着"));
    Document back;
    expect(store.load(templateId, 0, &back, &error)
               && back.reportType() == arp::report::kReportTypeMonthly
               && back.cellAt(35, 0).cellType == arp::report::kCellTypeTimeLabel
               && back.cellAt(35, 0).offsetTime == 30
               && back.cellAt(37, 1).formula == QStringLiteral("=MAX(B6:B36)")
               && back.spanAt(0, 0).colSpan == 10 && back.cellAt(0, 0).fontSize > 0
               && back.showQueryRange() && back.queryRangeCell() == QPoint(0, 1),
           QStringLiteral("模板读回：时间单元格、公式、合并格、标题字号、查询时段格：") + error);

    Document report = TemplateStore::createReport(back, QStringLiteral("全站月报"), 3);
    expect(report.meta().REPORTID == 0 && report.cellAt(0, 0).text == QStringLiteral("全站月报")
               && report.keptMetaColumns().value(QStringLiteral("SITEID")).toString()
                      == QStringLiteral("3"),
           QStringLiteral("按模板新建：标题格写报表名，厂站写 SITEID"));
    Repository repo(db);
    expect(repo.saveReport(&report, &error) && report.meta().REPORTID > 0
               && number(db, QStringLiteral("SELECT COUNT(*) FROM RPTTIMECELLU WHERE REPORTID = %1")
                                 .arg(report.meta().REPORTID))
                      == 31,
           QStringLiteral("按模板新建的报表存进 REPORTINFOU，31 个时间单元格进 RPTTIMECELLU：")
               + error);

    Document withSignal = report;
    withSignal.cellAt(5, 1).cellType = arp::report::kCellTypeSignal;
    withSignal.cellAt(5, 1).linkId = 7;
    withSignal.cellAt(5, 1).bold = true;
    const Document stripped =
        TemplateStore::templateOf(withSignal, QStringLiteral("月报二"));
    expect(stripped.cellAt(5, 1).cellType == arp::report::kCellTypeText
               && stripped.cellAt(5, 1).linkId == 0 && stripped.cellAt(5, 1).bold
               && stripped.cellAt(0, 0).text == QStringLiteral("月报二")
               && !stripped.keptMetaColumns().contains(QStringLiteral("SITEID")),
           QStringLiteral("报表另存为模板：信号去掉、样式留着，厂站不带"));
    qint64 secondId = 0;
    expect(store.save(stripped, &secondId, &error) && secondId == 3,
           QStringLiteral("存第二个模板：") + error);

    Document tooLong = back;
    tooLong.meta().REPORTNAME = QString(30, QChar(0x6a21));
    qint64 rejected = 0;
    expect(!store.save(tooLong, &rejected, &error) && rejected == 0,
           QStringLiteral("模板名超过 80 字节拒绝保存：") + error);

    expect(
        store.remove(templateId, &error)
            && number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTMODEL WHERE REPORTID = 2"))
                   == 0
            && number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTFILEINFOU WHERE ID = -2")) == 0
            && number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTINFOU WHERE REPORTID = %1")
                              .arg(report.meta().REPORTID))
                   == 1,
        QStringLiteral("删模板：两张表一起删，用它生成的报表还在：") + error);
    QString missing;
    expect(!store.load(templateId, 0, &back, &missing) && !missing.isEmpty(),
           QStringLiteral("删掉的模板读不出来"));
    expect(repo.deleteReport(report.meta().REPORTID, &error),
           QStringLiteral("清掉这张报表：") + error);
    exec(db, QStringLiteral("DELETE FROM REPORTMODEL"));
    exec(db, QStringLiteral("DELETE FROM REPORTFILEINFOU WHERE ID < 0"));

    // 日报(时刻)：原工具的「日报模版2」，96 行 15 分钟一格，存成日报；旧系统类型 20 的模板行
    // 同样画。
    const Document quarter = TemplateStore::builtInLayout(
        arp::report::kReportTypeDailyLegacy20, QStringLiteral("日报(时刻)"));
    expect(quarter.reportType() == arp::report::kReportTypeDaily && quarter.rowCount() == 105
               && quarter.cellAt(100, 0).cellType == arp::report::kCellTypeTimeLabel
               && quarter.cellAt(100, 0).offsetTime == arp::report::kTimeOffset15MinBase + 95,
           QStringLiteral("内置日报(时刻)：96 行 15 分钟时间格，类型存日报"));
    exec(db, QStringLiteral("INSERT INTO REPORTMODEL (REPORTID, REPORTNAME, REPORTTYPE) "
                            "VALUES (3, '日报模版2', 20)"));
    QList<TemplateSummary> quarterList;
    Document quarterModel;
    expect(store.list(&quarterList, &error) && quarterList.size() == 1
               && quarterList.first().REPORTTYPE == arp::report::kReportTypeDailyLegacy20
               && store.load(3, 0, &quarterModel, &error) && quarterModel.rowCount() == 105,
           QStringLiteral("旧系统类型 20 的模板行按日报(时刻)的版面：") + error);
    exec(db, QStringLiteral("DELETE FROM REPORTMODEL"));
}

/* 报表清单按厂站分（同原报表工具的树）：厂站按给的次序都列，对不上的归「未指定厂站」。 */
void checkSiteGroups()
{
    using arp::report::ReportSite;
    using arp::report::ReportSiteGroup;
    using arp::report::ReportSummary;
    QList<ReportSite> sites;
    ReportSite a;
    a.SITEID = 2;
    a.SITENAME = QStringLiteral("甲站");
    ReportSite b;
    b.SITEID = 5;
    b.SITENAME = QStringLiteral("乙站");
    sites << a << b;
    QList<ReportSummary> reports;
    ReportSummary r1;
    r1.REPORTID = 1;
    r1.SITEID = 5;
    ReportSummary r2;
    r2.REPORTID = 2;
    r2.SITEID = 9;
    reports << r1 << r2;
    const QList<ReportSiteGroup> groups = arp::report::groupReportsBySite(sites, reports);
    expect(groups.size() == 3 && groups.at(0).SITENAME == QStringLiteral("甲站")
               && groups.at(0).reports.isEmpty() && groups.at(1).reports.size() == 1
               && groups.at(1).reports.first().REPORTID == 1 && groups.at(2).SITEID == 0
               && groups.at(2).reports.first().REPORTID == 2,
           QStringLiteral("报表按厂站分，对不上的归未指定厂站"));
    const QList<ReportSiteGroup> bare =
        arp::report::groupReportsBySite(QList<ReportSite>(), reports);
    expect(bare.size() == 1 && bare.first().reports.size() == 2,
           QStringLiteral("没有厂站时只有一组"));
}

void checkSaveAsAndList(arp::db::Database *db)
{
    Repository repo(db);
    QString error;
    Document doc;
    expect(repo.loadReport(1, &doc, &error), QStringLiteral("另存前读入：") + error);
    const qint64 oldCellId = doc.cellAt(1, 1).cellId;
    expect(repo.saveReportAs(&doc, QStringLiteral("另存日报"), &error), QStringLiteral("另存为：") + error);
    expect(doc.meta().REPORTID == 3 && doc.cellAt(1, 1).cellId != oldCellId,
           QStringLiteral("另存为得到新编号和新 CELLID"));
    expect(number(db, cellCount(3)) == number(db, cellCount(1)) && number(db, timeCount(3)) == 3,
           QStringLiteral("另存为复制全部单元格"));
    expect(number(db, QStringLiteral("SELECT BAYID FROM CELLINFOU WHERE REPORTID = 3 AND ROW1 = 1 AND COL = 1"))
               == 33,
           QStringLiteral("另存为带上不解释的列"));
    QList<ReportSummary> list;
    expect(repo.listReports(&list, &error) && list.size() == 3, QStringLiteral("清单有 3 张报表：") + error);
    expect(list.size() == 3 && list.at(2).REPORTNAME == QStringLiteral("另存日报") && !list.at(2).legacy,
           QStringLiteral("清单按编号排序并带名称"));
}

void checkLegacy(arp::db::Database *db)
{
    exec(db, QStringLiteral("INSERT INTO REPORTINFO (REPORTID, REPORTNAME, REPORTTYPE, ROWDATA, COLDATA, "
                            "ROWQUERY, COLQUERY, SITEID) VALUES (50, '旧日报', 2, 4, 3, 1, 0, 5)"));
    exec(db, QStringLiteral("INSERT INTO CELLINFO (CELLID, REPORTID, COL, ROW1, CELLTYPE, COMMENT1) "
                            "VALUES (1, 50, 0, 0, 0, '标题')"));
    exec(db, QStringLiteral("INSERT INTO CELLINFO (CELLID, REPORTID, COL, ROW1, CELLTYPE, COMMENT1) "
                            "VALUES (2, 50, 1, 1, 1, '=1+1')"));
    exec(db, QStringLiteral("INSERT INTO RPTTIMECELL (TIMECELLID, REPORTID, CELLROW, CELLCOL, OFFSETTIME) "
                            "VALUES (1, 50, 0, 2, 4)"));
    Repository repo(db);
    QString error;
    QList<ReportSummary> list;
    expect(repo.listReports(&list, &error) && list.size() == 4 && list.last().REPORTID == 50
               && list.last().legacy,
           QStringLiteral("清单列出只在旧表里的报表"));
    Document doc;
    QStringList warnings;
    expect(repo.loadReport(50, &doc, &error, &warnings), QStringLiteral("读入旧表报表：") + error);
    expect(doc.meta().REPORTTYPE == arp::report::kReportTypeMonthly && doc.cellAt(0, 0).text == QStringLiteral("标题")
               && doc.cellAt(1, 1).formula == QStringLiteral("=1+1") && doc.cellAt(1, 1).decimalPlaces == 1
               && doc.cellAt(0, 2).cellType == arp::report::kCellTypeTimeLabel && doc.cellAt(0, 2).offsetTime == 4,
           QStringLiteral("旧表的单元格、公式、时间单元格读入，小数位取默认 1"));
    expect(!warnings.isEmpty() && warnings.last().contains(QStringLiteral("旧版")),
           QStringLiteral("读入旧表报表时提示保存会写进 U 表"));
    expect(repo.saveReport(&doc, &error), QStringLiteral("旧表报表保存：") + error);
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTINFOU WHERE REPORTID = 50")) == 1
               && number(db, cellCount(50)) == 2 && number(db, timeCount(50)) == 1
               && number(db, QStringLiteral("SELECT SITEID FROM REPORTINFOU WHERE REPORTID = 50")) == 5,
           QStringLiteral("旧表报表以原编号写进 U 表，SITEID 带过去"));
    expect(repo.listReports(&list, &error) && list.size() == 4 && !list.last().legacy,
           QStringLiteral("保存后清单里不再标旧表"));
}

void checkDamagedRows(arp::db::Database *db)
{
    exec(db, QStringLiteral("INSERT INTO CELLINFOU (CELLID, REPORTID, COL, ROW1, CELLTYPE, COMMENT1) "
                            "VALUES (900, 1, 0, -1, 0, '越界')"));
    exec(db, QStringLiteral("INSERT INTO CELLINFOU (CELLID, REPORTID, COL, ROW1, CELLTYPE, COMMENT1) "
                            "VALUES (999, 1, 0, 5, 0, '甲')"));
    exec(db, QStringLiteral("INSERT INTO CELLINFOU (CELLID, REPORTID, COL, ROW1, CELLTYPE, COMMENT1) "
                            "VALUES (999, 1, 1, 5, 0, '乙')"));
    Repository repo(db);
    QString error;
    Document doc;
    QStringList warnings;
    expect(repo.loadReport(1, &doc, &error, &warnings), QStringLiteral("读入带坏行的报表：") + error);
    expect(warnings.join(QLatin1Char(';')).contains(QStringLiteral("位置不对")),
           QStringLiteral("坐标越界的行被跳过并提示"));
    expect(doc.cellAt(5, 0).text == QStringLiteral("甲") && doc.cellAt(5, 1).text == QStringLiteral("乙"),
           QStringLiteral("同号的两行都读入"));
    expect(repo.saveReport(&doc, &error), QStringLiteral("保存带坏行的报表：") + error);
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU WHERE CELLID = 900")) == 0,
           QStringLiteral("越界的行保存后删除"));
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU WHERE CELLID = 999")) == 1
               && number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU WHERE REPORTID = 1 AND ROW1 = 5")) == 2,
           QStringLiteral("同号的两行保存后各有自己的编号"));
}

void checkDelete(arp::db::Database *db)
{
    Repository repo(db);
    QString error;
    /* RPT-02 回归：拒绝删除 <= 0 的保留模板编号，且删除报表绝不动只读旧版 REPORTFILEINFO 表（ID 为文件流水号而非 REPORTID）。 */
    exec(db, QStringLiteral("INSERT INTO REPORTFILEINFOU (ID, FILENAME, VERSION) VALUES (-2, '保留模板', 1)"));
    expect(!repo.deleteReport(0, &error) && !repo.deleteReport(-2, &error),
           QStringLiteral("RPT-02：拒绝删除 reportId <= 0 的系统保留模板行"));
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTFILEINFOU WHERE ID = -2")) == 1,
           QStringLiteral("RPT-02：REPORTFILEINFOU 负 ID 模板行在拒绝删除后完好保留"));
    exec(db, QStringLiteral("DELETE FROM REPORTFILEINFOU WHERE ID = -2"));
    exec(db, QStringLiteral("INSERT INTO REPORTFILEINFO (ID, FILENAME, VERSION) VALUES (2, '只读旧版归档流水2.f1j', 1)"));

    /* RPT-06 回归：无 JSON 工作簿的报表显式设置 ISQUERYSHOW = 0 时，加载不得被 ROWQUERY/COLQUERY 默认覆盖为 true。 */
    exec(db, QStringLiteral("INSERT INTO REPORTINFOU (REPORTID, SITEID, REPORTNAME, REPORTTYPE, ROWDATA, COLDATA, "
                            "ISQUERYSHOW, ROWQUERY, COLQUERY) VALUES (60, 1, '不展示时段测试', 17, 10, 4, 0, 1, 1)"));
    Document noQueryDoc;
    expect(repo.loadReport(60, &noQueryDoc, &error) && !noQueryDoc.showQueryRange(),
           QStringLiteral("RPT-06：ISQUERYSHOW=0 加载后保持 showQueryRange() == false"));
    expect(repo.deleteReport(60, &error), QStringLiteral("清理测试报表 60：") + error);

    expect(repo.deleteReport(2, &error), QStringLiteral("删除报表 2：") + error);
    expect(number(db, cellCount(2)) == 0 && number(db, timeCount(2)) == 0
               && number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTINFOU WHERE REPORTID = 2")) == 0
               && number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTFILEINFOU WHERE ID = 2")) == 0
               && number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTFILEINFO WHERE ID = 2")) == 1,
           QStringLiteral("报表 2 的定义、工作簿、单元格、时间单元格都删除，且只读 REPORTFILEINFO 同 ID 行不被误删"));
    expect(repo.deleteReport(50, &error), QStringLiteral("删除报表 50：") + error);
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTINFO WHERE REPORTID = 50")) == 0
               && number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFO WHERE REPORTID = 50")) == 0
               && number(db, QStringLiteral("SELECT COUNT(*) FROM RPTTIMECELL WHERE REPORTID = 50")) == 0,
           QStringLiteral("旧表里的同号报表一起删除"));
    QList<ReportSummary> list;
    expect(repo.listReports(&list, &error) && list.size() == 2, QStringLiteral("删除后清单剩 2 张"));
    Document doc;
    expect(!repo.loadReport(2, &doc, &error) && error.contains(QStringLiteral("不存在")),
           QStringLiteral("读不存在的报表报错"));
    Repository offline(nullptr);
    expect(!offline.listReports(&list, &error), QStringLiteral("没有连接时报错而不是崩溃"));
}

/* 报表的三张表按报表编号转成文本，用来核对保存失败前后库里的内容是否一样。 */
QString reportRows(arp::db::Database *db, qint64 reportId)
{
    const QStringList queries =
        QStringList()
        << QStringLiteral("SELECT * FROM REPORTINFOU WHERE REPORTID = %1 ORDER BY REPORTID")
        << QStringLiteral("SELECT * FROM CELLINFOU WHERE REPORTID = %1 ORDER BY CELLID")
        << QStringLiteral("SELECT * FROM RPTTIMECELLU WHERE REPORTID = %1 ORDER BY TIMECELLID");
    QString dump;
    for (int q = 0; q < queries.size(); ++q) {
        QList<DbRow> rows;
        QString error;
        if (!db->queryRows(queries.at(q).arg(reportId), QList<DbParam>(), &rows, &error)) {
            expect(false, QStringLiteral("读取报表内容失败：") + error);
            return QString();
        }
        for (int r = 0; r < rows.size(); ++r) {
            for (int c = 0; c < rows.at(r).size(); ++c) {
                const auto &value = rows.at(r).at(c);
                dump += value.isNull() ? QStringLiteral("<NULL>") : value.text();
                dump += QLatin1Char('|');
            }
            dump += QLatin1Char('\n');
        }
        dump += QStringLiteral("--\n");
    }
    return dump;
}

const char kFailTrigger[] = "arp_check_fail_cell_insert";

/*
 * 让保存中的第 N 条 CELLINFOU 新增失败：触发器在库里数到 base + successfulInserts
 * 行后挡住下一条插入。 只在这张临时库上建，核对完由调用方删掉。
 */
void failInsertAfter(arp::db::Database *db, int successfulInserts)
{
    const qint64 base = number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU"));
    exec(db, QStringLiteral("CREATE TRIGGER %1 BEFORE INSERT ON CELLINFOU "
                            "WHEN (SELECT COUNT(*) FROM CELLINFOU) >= %2 "
                            "BEGIN SELECT RAISE(ABORT, 'injected write failure'); END")
                 .arg(QLatin1String(kFailTrigger))
                 .arg(base + successfulInserts));
}

/* 整份保存在一个事务里：中途写失败时，库里的报表与保存前完全一致，调用方的文档也不改编号。 */
void checkAtomicSave(arp::db::Database *db)
{
    expect(db->supportsTransactions(),
           QStringLiteral("SQLite 驱动支持事务（ABI 版本 3），下面的核对才走事务路径"));
    Repository repo(db);
    QString error;
    Document doc = sampleDocument(QStringLiteral("原子保存"));
    expect(repo.saveReport(&doc, &error), QStringLiteral("原子保存的报表先存一份：") + error);
    const qint64 reportId = doc.meta().REPORTID;
    const QString before = reportRows(db, reportId);

    /* 改动：三个已有单元格改文字和时间偏移（UPDATE），两个空格新增（INSERT），一个清空（DELETE）。
     */
    doc.cellAt(0, 0).text = QStringLiteral("时刻");
    doc.cellAt(0, 1).text = QStringLiteral("整体回滚");
    doc.cellAt(2, 0).offsetTime = 9;
    doc.cellAt(3, 4).text = QStringLiteral("新增甲");
    doc.cellAt(4, 4).text = QStringLiteral("新增乙");
    doc.cellAt(1, 2).cellType = arp::report::kCellTypeText;
    doc.cellAt(1, 2).formula.clear();
    doc.cellAt(1, 2).text.clear();

    /* 第二条新增失败：前面的更新、第一条新增都已经写进了事务，必须整体回滚。 */
    failInsertAfter(db, 1);
    const bool saved = repo.saveReport(&doc, &error);
    exec(db, QStringLiteral("DROP TRIGGER %1").arg(QLatin1String(kFailTrigger)));
    expect(!saved && !error.isEmpty(), QStringLiteral("第二条新增被挡住，保存应当报错"));
    expect(reportRows(db, reportId) == before,
           QStringLiteral("保存失败后库里的报表与保存前完全一致"));
    expect(doc.meta().REPORTID == reportId && doc.cellAt(3, 4).cellId == 0,
           QStringLiteral("保存失败时调用方的文档不改编号"));

    expect(repo.saveReport(&doc, &error), QStringLiteral("去掉触发器后再存，成功：") + error);
    expect(number(db, cellCount(reportId)) == 6
               && text(db, QStringLiteral("SELECT COMMENT1 FROM CELLINFOU WHERE REPORTID = %1 AND "
                                          "ROW1 = 0 AND COL = 1")
                               .arg(reportId))
                      == QStringLiteral("整体回滚"),
           QStringLiteral("重存后：2 行新增、1 行删除，内容写进库里"));

    /* 新报表的定义行也在事务里：第二条单元格写失败时，定义行和第一条单元格都回滚，编号不留给调用方。
     */
    Document fresh = sampleDocument(QStringLiteral("整体回滚的新报表"));
    const qint64 reportsBefore = number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTINFOU"));
    const qint64 cellsBefore = number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU"));
    failInsertAfter(db, 1);
    const bool freshSaved = repo.saveReport(&fresh, &error);
    exec(db, QStringLiteral("DROP TRIGGER %1").arg(QLatin1String(kFailTrigger)));
    expect(!freshSaved, QStringLiteral("新报表的第二条单元格被挡住，保存应当报错"));
    expect(fresh.meta().REPORTID == 0, QStringLiteral("新报表保存失败，编号没有留给调用方"));
    expect(number(db, QStringLiteral("SELECT COUNT(*) FROM REPORTINFOU")) == reportsBefore
               && number(db, QStringLiteral("SELECT COUNT(*) FROM CELLINFOU")) == cellsBefore,
           QStringLiteral("新报表的定义行和单元格都已回滚"));
    expect(repo.saveReport(&fresh, &error) && fresh.meta().REPORTID > 0,
           QStringLiteral("去掉触发器后新报表保存成功：") + error);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgram, "用法：arp_report_store_check <arp_db_sqlite 驱动> <01_schema.sql>\n"
                                 "在临时 SQLite 库上核对报表定义的存取。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 2) {
        std::fprintf(stderr, "%s: 需要两个参数：驱动路径和建库脚本，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    const QStringList args = QCoreApplication::arguments();
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    if (!dir.isValid() || !buildDatabase(args.at(args.size() - 2), args.at(args.size() - 1), dir.path(), &db,
                                         &error)) {
        errorStream() << kProgram << QStringLiteral(": 建临时库失败：") << error << "\n";
        return 1;
    }
    checkNewAndReload(&db);
    checkUpdate(&db);
    checkKeptColumns(&db);
    checkValidation(&db);
    checkTemplates(&db);
    checkSiteGroups();
    checkSaveAsAndList(&db);
    checkLegacy(&db);
    checkDamagedRows(&db);
    checkDelete(&db);
    checkAtomicSave(&db);
    db.close();
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
