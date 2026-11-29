#include "arp/report/report_template.h"

#include "arp/db/transaction.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_schema.h"

#include "db_values.h"
#include "report_workbook_codec.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QVector>

namespace arp {
namespace report {

namespace {

QString trTemplate(const char *text)
{
    return QCoreApplication::translate("arp::report::ReportTemplateStore", text);
}

/* 内置版面的大小：A～J 十列，同原工具模板的打印区域；时间列下面留几行写统计。 */
const int kTemplateCols = 10;
const int kHeaderRows = 5;
const int kSpareRows = 4;
/* 日报(时刻) 一天的 15 分钟数。 */
const int kQuarterHoursPerDay = 96;
/* 每个间隔三列（Ia、P、Q），同原工具的模板。 */
const int kBayCols = 3;
/* 标题的字号：原工具模板正文 12 磅、标题 22 磅，按界面字号的同样比例取。 */
const int kTitlePointSize = 16;
/* ReportCell::hAlign、vAlign 的居中。 */
const int kAlignCenter = 2;
/* REPORTMODEL.REPORTNAME 是 VARCHAR2(80)，按字节计（UTF-8）。 */
const int kTemplateNameBytes = 80;

const char kModelTable[] = "REPORTMODEL";
const char kFileTable[] = "REPORTFILEINFOU";

QStringList modelColumns()
{
    return QStringList() << QStringLiteral("REPORTID") << QStringLiteral("REPORTNAME")
                         << QStringLiteral("REPORTTYPE") << QStringLiteral("OFFSETTIME")
                         << QStringLiteral("ROWDATA") << QStringLiteral("COLDATA")
                         << QStringLiteral("ROWQUERY") << QStringLiteral("COLQUERY")
                         << QStringLiteral("ISQUERYSHOW") << QStringLiteral("ISAUTOPRINT")
                         << QStringLiteral("PRINTCOPIES");
}

/* 版面在 REPORTFILEINFOU 里的 ID。 */
qint64 layoutId(qint64 templateId)
{
    return -templateId;
}

QList<DbParam> idParam(qint64 id)
{
    return QList<DbParam>() << DbParam::integerParam(id);
}

int slotCount(int reportType)
{
    return reportType == kReportTypeMonthly ? 31 : reportType == kReportTypeYearly ? 12 : 24;
}

bool isPeriodic(int reportType)
{
    return reportType == kReportTypeDaily || reportType == kReportTypeMonthly
           || reportType == kReportTypeYearly;
}

void setCentered(ReportCell *cell, const QString &text)
{
    cell->text = text;
    cell->hAlign = kAlignCenter;
    cell->vAlign = kAlignCenter;
}

/* 编号和运行结果去掉：新报表、新模板的单元格都还没进库。 */
void resetRows(ReportDocument *document)
{
    for (int row = 0; row < document->rowCount(); ++row) {
        for (int col = 0; col < document->colCount(); ++col) {
            ReportCell &cell = document->cellAt(row, col);
            cell.cellId = 0;
            cell.timeCellId = 0;
            cell.clearRun();
        }
    }
}

/* 标题格（A1）是文本格时写上名称，同原工具新建报表时写 A1。 */
void writeTitle(ReportDocument *document, const QString &name)
{
    if (document->contains(0, 0) && document->cellAt(0, 0).cellType == kCellTypeText) {
        document->cellAt(0, 0).text = name;
    }
}

/* REPORTMODEL 的缺省参数套到模板上。版面是内置的（旧系统的行）时，查询时段格按 ROWQUERY、
 * COLQUERY（同原报表工具），数据区起点按 ROWDATA、COLDATA。 */
void applyModel(const REPORTMODEL &model, bool storedLayout, bool hasQueryShow,
                ReportDocument *document)
{
    if (!storedLayout && model.ROWQUERY > 0
        && document->contains(static_cast<int>(model.ROWQUERY), static_cast<int>(model.COLQUERY))) {
        document->setQueryRangeCell(static_cast<int>(model.ROWQUERY),
                                    static_cast<int>(model.COLQUERY));
    }
    if (!storedLayout && model.ROWDATA > 0) {
        document->meta().ROWDATA = model.ROWDATA;
        document->meta().COLDATA = model.COLDATA;
    }
    if (model.OFFSETTIME > 0) {
        document->setQuerySpan(static_cast<int>(model.OFFSETTIME));
    }
    if (model.PRINTCOPIES > 1) {
        document->setPrintCopies(static_cast<int>(model.PRINTCOPIES));
    }
    document->setAutoPrint(model.ISAUTOPRINT == 1);
    if (hasQueryShow) {
        document->setShowQueryRange(model.ISQUERYSHOW == 1);
    }
}

} // namespace

ReportTemplateStore::ReportTemplateStore(arp::db::Database *db) : m_db(db) {}

QList<ReportTemplateSummary> ReportTemplateStore::builtIns()
{
    QList<ReportTemplateSummary> out;
    const int types[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly,
                         kReportTypeDailyLegacy20};
    for (int i = 0; i < 4; ++i) {
        ReportTemplateSummary summary;
        summary.REPORTTYPE = types[i];
        summary.REPORTNAME = reportTypeTitle(types[i]);
        out.append(summary);
    }
    return out;
}

/*
 * 内置版面，照原工具 bin/model 的日报、月报、年报模板：
 *   第 1 行 A1:J1 合并，标题（报表名）；第 2 行 A2:J2 合并，运行时写查询的起止时间；
 *   第 3～5 行表头：A3:A5 合并写「时间」，三个间隔各占三列（B3:D3、E3:G3、H3:J3 合并），
 *   第 4 行写 Ia、P、Q，第 5 行空着写单位；
 *   第 6 行起 A 列是一个周期的时间单元格（日报 0～23 时、月报 1～31 日、年报 1～12 月），
 *   下面留几行写统计。间隔名和量名只是样子，按现场改。
 */
ReportDocument ReportTemplateStore::builtInLayout(int reportType, const QString &name)
{
    const int type = isPeriodic(normalizeReportType(reportType)) ? normalizeReportType(reportType)
                                                                 : kReportTypeDaily;
    // 日报(时刻)：原工具 ArpRPTModel.xls 的「日报模版2」，一天 96 行、15 分钟一行，存成日报。
    const bool quarterHour = reportType == kReportTypeDailyLegacy20;
    ReportDocument doc;
    doc.meta().REPORTTYPE = type;
    doc.meta().REPORTNAME = name;
    doc.setTimeAxisOrientation(kTimeAxisVertical);
    // 原工具缺省（CReportInfo 的构造）：数据区从 B6 起，标题区从 A3 起。
    doc.meta().ROWDATA = kHeaderRows;
    doc.meta().COLDATA = 1;
    doc.keptMetaColumns().insert(QStringLiteral("ROWCAPTION"), 2);
    doc.keptMetaColumns().insert(QStringLiteral("COLCAPTION"), 0);
    const int periods = quarterHour ? kQuarterHoursPerDay : slotCount(type);
    doc.resize(kHeaderRows + periods + kSpareRows, kTemplateCols);
    QVector<CellSpan> merges;
    setCentered(&doc.cellAt(0, 0), name);
    doc.cellAt(0, 0).fontSize = kTitlePointSize;
    merges << CellSpan(0, 0, 1, kTemplateCols);
    doc.cellAt(1, 0).hAlign = kAlignCenter;
    merges << CellSpan(1, 0, 1, kTemplateCols);
    doc.setQueryRangeCell(1, 0);
    doc.setShowQueryRange(true);
    setCentered(&doc.cellAt(2, 0), trTemplate("时间"));
    merges << CellSpan(2, 0, 3, 1);
    const QString quantities[kBayCols] = {QStringLiteral("Ia"), QStringLiteral("P"),
                                          QStringLiteral("Q")};
    for (int bay = 0; bay < (kTemplateCols - 1) / kBayCols; ++bay) {
        const int first = 1 + bay * kBayCols;
        setCentered(&doc.cellAt(2, first), trTemplate("间隔%1").arg(bay + 1));
        merges << CellSpan(2, first, 1, kBayCols);
        for (int i = 0; i < kBayCols; ++i) {
            setCentered(&doc.cellAt(3, first + i), quantities[i]);
        }
    }
    for (int i = 0; i < periods; ++i) {
        ReportCell &cell = doc.cellAt(kHeaderRows + i, 0);
        cell.cellType = kCellTypeTimeLabel;
        cell.offsetTime = quarterHour ? kTimeOffset15MinBase + i : i;
        cell.hAlign = kAlignCenter;
    }
    doc.setMergedRanges(merges);
    return doc;
}

bool ReportTemplateStore::list(QList<ReportTemplateSummary> *out, QString *error) const
{
    out->clear();
    if (!dbReady(m_db, error)) {
        return false;
    }
    QList<DbRow> rows;
    const QString sql =
        QStringLiteral("SELECT %1 FROM %2 ORDER BY %3")
            .arg(dbNameList(QStringList()
                            << QStringLiteral("REPORTID") << QStringLiteral("REPORTNAME")
                            << QStringLiteral("REPORTTYPE")),
                 dbName(QLatin1String(kModelTable)), dbName(QStringLiteral("REPORTID")));
    if (!m_db->queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        ReportTemplateSummary summary;
        summary.REPORTID = dbInteger(rows.at(i).at(0));
        summary.REPORTNAME = rows.at(i).at(1).text();
        // 原工具的「日报模版2」（类型 20）是日报(时刻)，列表里留着 20，按它的版面建。
        const int rawType = static_cast<int>(dbInteger(rows.at(i).at(2)));
        summary.REPORTTYPE =
            rawType == kReportTypeDailyLegacy20 ? rawType : normalizeReportType(rawType);
        // 编号不是正数的行版面没处放（ID 取负数），事件报表也没有版面，都不当模板用。
        if (summary.REPORTID > 0 && isPeriodic(normalizeReportType(rawType))) {
            out->append(summary);
        }
    }
    return true;
}

bool ReportTemplateStore::load(qint64 templateId, int reportType, ReportDocument *document,
                               QString *error) const
{
    if (templateId == 0) {
        *document = builtInLayout(reportType, reportTypeTitle(reportType));
        return true;
    }
    if (!dbReady(m_db, error)) {
        return false;
    }
    QList<DbRow> rows;
    const QString sql = QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ?")
                            .arg(dbNameList(modelColumns()), dbName(QLatin1String(kModelTable)),
                                 dbName(QStringLiteral("REPORTID")));
    if (!m_db->queryRows(sql, idParam(templateId), &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        *error = trTemplate("模板 %1 不存在。").arg(templateId);
        return false;
    }
    const DbRow &row = rows.first();
    REPORTMODEL model;
    model.REPORTID = templateId;
    model.REPORTNAME = row.at(1).text();
    const int rawType = static_cast<int>(dbInteger(row.at(2)));
    model.REPORTTYPE = normalizeReportType(rawType);
    model.OFFSETTIME = dbInteger(row.at(3));
    model.ROWDATA = qBound<qint64>(0, dbInteger(row.at(4)), ReportDocument::kMaxRows - 1);
    model.COLDATA = qBound<qint64>(0, dbInteger(row.at(5)), ReportDocument::kMaxCols - 1);
    model.ROWQUERY = qBound<qint64>(0, dbInteger(row.at(6)), ReportDocument::kMaxRows - 1);
    model.COLQUERY = qBound<qint64>(0, dbInteger(row.at(7)), ReportDocument::kMaxCols - 1);
    model.ISQUERYSHOW = dbInteger(row.at(8));
    model.ISAUTOPRINT = dbInteger(row.at(9));
    model.PRINTCOPIES = dbInteger(row.at(10));

    QList<DbRow> files;
    const QString fileSql =
        QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ?")
            .arg(dbName(QStringLiteral("CONTENT")), dbName(QLatin1String(kFileTable)),
                 dbName(QStringLiteral("ID")));
    if (!m_db->queryRows(fileSql, idParam(layoutId(templateId)), &files, error)) {
        return false;
    }
    ReportDocument doc;
    doc.meta().REPORTTYPE = model.REPORTTYPE;
    doc.meta().REPORTNAME = model.REPORTNAME;
    bool stored = false;
    if (!files.isEmpty() && !files.first().isEmpty() && !files.first().at(0).isNull()) {
        const DbValue &blob = files.first().at(0);
        stored = decodeReportWorkbook(blob.isBytes() ? blob.bytes() : blob.text().toUtf8(), &doc);
    }
    if (!stored) {
        doc = builtInLayout(rawType, model.REPORTNAME);
    }
    applyModel(model, stored, stored || !row.at(8).isNull(), &doc);
    doc.meta().REPORTID = 0;
    *document = doc;
    return true;
}

QStringList ReportTemplateStore::validate(const ReportDocument &document)
{
    QStringList problems;
    const QString name = document.meta().REPORTNAME.trimmed();
    if (name.isEmpty()) {
        problems.append(trTemplate("模板名称不能为空。"));
    } else if (document.meta().REPORTNAME.toUtf8().size() > kTemplateNameBytes) {
        problems.append(trTemplate("模板名称太长：最多 %1 个汉字。").arg(kTemplateNameBytes / 3));
    }
    return problems;
}

bool ReportTemplateStore::writeModel(const ReportDocument &document, qint64 templateId, bool exists,
                                     QString *error) const
{
    ReportDocument layout = document;
    layout.syncLayoutColumns();
    const QStringList columns = modelColumns();
    QList<DbParam> values;
    values << DbParam::integerParam(templateId) << DbParam::text(document.meta().REPORTNAME)
           << DbParam::integerParam(
                  normalizeReportType(static_cast<int>(document.meta().REPORTTYPE)))
           << (document.querySpan() > 0 ? DbParam::integerParam(document.querySpan())
                                        : DbParam::nullParam())
           << DbParam::integerParam(layout.meta().ROWDATA)
           << DbParam::integerParam(layout.meta().COLDATA)
           << DbParam::integerParam(layout.meta().ROWQUERY)
           << DbParam::integerParam(layout.meta().COLQUERY)
           << DbParam::integerParam(document.showQueryRange() ? 1 : 0)
           << DbParam::integerParam(document.autoPrint() ? 1 : 0)
           << DbParam::integerParam(document.printCopies());
    if (!exists) {
        return m_db->execParams(QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
                                    .arg(dbName(QLatin1String(kModelTable)), dbNameList(columns),
                                         dbPlaceholders(columns.size())),
                                values, error);
    }
    QStringList assignments;
    for (int i = 1; i < columns.size(); ++i) {
        assignments.append(dbName(columns.at(i)) + QStringLiteral(" = ?"));
    }
    QList<DbParam> params = values.mid(1);
    params << DbParam::integerParam(templateId);
    return m_db->execParams(
        QStringLiteral("UPDATE %1 SET %2 WHERE %3 = ?")
            .arg(dbName(QLatin1String(kModelTable)), assignments.join(QStringLiteral(", ")),
                 dbName(QStringLiteral("REPORTID"))),
        params, error);
}

bool ReportTemplateStore::writeLayout(const ReportDocument &document, qint64 templateId,
                                      QString *error) const
{
    const QString table = dbName(QLatin1String(kFileTable));
    if (!m_db->execParams(
            QStringLiteral("DELETE FROM %1 WHERE %2 = ?").arg(table, dbName(QStringLiteral("ID"))),
            idParam(layoutId(templateId)), error)) {
        return false;
    }
    // FILENAME 空着：原报表工具（NS3000 的 JavaReport）按 FILENAME 取、改、删报表文件
    // （select / update / delete ... where filename = 报表名），模板版面写了名字，同名的报表一存
    // 一删就会改掉、删掉它。这里只按 ID 找。
    const QStringList cols = QStringList() << QStringLiteral("ID") << QStringLiteral("VERSION")
                                           << QStringLiteral("CONTENT")
                                           << QStringLiteral("LASTSAVETIME");
    QList<DbParam> params;
    params << DbParam::integerParam(layoutId(templateId)) << DbParam::integerParam(1)
           << DbParam::bytes(encodeReportWorkbook(document, true))
           << dbDateParam(QDateTime::currentMSecsSinceEpoch());
    return m_db->execParams(QStringLiteral("INSERT INTO %1 (%2) VALUES (?, ?, ?, %3)")
                                .arg(table, dbNameList(cols), dbDateSlot(m_db)),
                            params, error);
}

bool ReportTemplateStore::save(const ReportDocument &document, qint64 *templateId,
                               QString *error) const
{
    if (!dbReady(m_db, error)) {
        return false;
    }
    const QStringList problems = validate(document);
    if (!problems.isEmpty()) {
        *error = problems.join(QLatin1Char('\n'));
        return false;
    }
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(error)) {
        return false;
    }
    qint64 id = *templateId;
    bool exists = false;
    if (id <= 0) {
        if (!dbNextId(m_db, QStringList() << QLatin1String(kModelTable), QStringLiteral("REPORTID"),
                      &id, error)) {
            return false;
        }
    } else {
        QList<DbRow> counted;
        if (!m_db->queryRows(
                QStringLiteral("SELECT COUNT(*) FROM %1 WHERE %2 = ?")
                    .arg(dbName(QLatin1String(kModelTable)), dbName(QStringLiteral("REPORTID"))),
                idParam(id), &counted, error)) {
            return false;
        }
        exists = !counted.isEmpty() && dbInteger(counted.at(0).at(0)) > 0;
    }
    if (!writeModel(document, id, exists, error) || !writeLayout(document, id, error)) {
        return false;
    }
    if (transactional && !transaction.commit(error)) {
        return false;
    }
    *templateId = id;
    return true;
}

bool ReportTemplateStore::remove(qint64 templateId, QString *error) const
{
    if (!dbReady(m_db, error)) {
        return false;
    }
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(error)) {
        return false;
    }
    if (!m_db->execParams(
            QStringLiteral("DELETE FROM %1 WHERE %2 = ?")
                .arg(dbName(QLatin1String(kModelTable)), dbName(QStringLiteral("REPORTID"))),
            idParam(templateId), error)
        || !m_db->execParams(
            QStringLiteral("DELETE FROM %1 WHERE %2 = ?")
                .arg(dbName(QLatin1String(kFileTable)), dbName(QStringLiteral("ID"))),
            idParam(layoutId(templateId)), error)) {
        return false;
    }
    return !transactional || transaction.commit(error);
}

ReportDocument ReportTemplateStore::createReport(const ReportDocument &source, const QString &name,
                                                 qint64 siteId)
{
    ReportDocument doc = source;
    doc.meta().REPORTID = 0;
    doc.meta().REPORTNAME = name;
    if (siteId > 0) {
        doc.keptMetaColumns().insert(QStringLiteral("SITEID"), QString::number(siteId));
    } else {
        doc.keptMetaColumns().remove(QStringLiteral("SITEID"));
    }
    doc.keptMetaColumns().remove(QStringLiteral("BASEDATE"));
    writeTitle(&doc, name);
    resetRows(&doc);
    return doc;
}

ReportDocument ReportTemplateStore::templateOf(const ReportDocument &report, const QString &name)
{
    ReportDocument doc = report;
    doc.meta().REPORTID = 0;
    doc.meta().REPORTNAME = name;
    doc.keptMetaColumns().remove(QStringLiteral("SITEID"));
    doc.keptMetaColumns().remove(QStringLiteral("BASEDATE"));
    for (int row = 0; row < doc.rowCount(); ++row) {
        for (int col = 0; col < doc.colCount(); ++col) {
            ReportCell &cell = doc.cellAt(row, col);
            if (cell.cellType == kCellTypeSignal) {
                cell.clearKeepingStyle();
            }
        }
    }
    writeTitle(&doc, name);
    resetRows(&doc);
    return doc;
}

} // namespace report
} // namespace arp
