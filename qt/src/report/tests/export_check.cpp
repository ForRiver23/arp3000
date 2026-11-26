/*
 * arp_report_export_check：报表导出与存档的自检。
 * 核对 CSV（BOM、CRLF、RFC 4180 加引号）、HTML（转义、标题、缺数 *）、PDF（文件头）、
 * 写不了的路径报错，以及在临时 SQLite 库上把运行结果存进 WEBREPORT、列出与读回。
 */

#include "arp/core/cli.h"
#include "arp/db/database.h"
#include "arp/report/report_archive.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"
#include "arp/report/report_exporter.h"
#include "arp/report/report_period.h"

#include <QByteArray>
#include <QFile>
#include <QGuiApplication>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTime>

#include <cstdio>

namespace {

using arp::report::ReportArchive;
using arp::report::ReportCell;
using arp::report::ReportDocument;
using arp::report::ReportExporter;

const char kProgram[] = "arp_report_export_check";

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

/* 已经「运行过」的小报表：第一行是要转义的文字，第二行是时间、有值和缺数的信号。 */
ReportDocument sampleDocument()
{
    using namespace arp::report;
    ReportDocument doc;
    doc.meta().REPORTID = 7;
    doc.meta().REPORTNAME = QStringLiteral("导出<测试>");
    doc.resize(2, 4);
    doc.cellAt(0, 0).text = QStringLiteral("a,\"b\"");
    doc.cellAt(0, 1).text = QStringLiteral("第一行\n第二行");
    doc.cellAt(0, 2).text = QStringLiteral("<x&y>");
    ReportCell &time = doc.cellAt(1, 0);
    time.cellType = kCellTypeTimeLabel;
    time.offsetTime = 1;
    time.displayText = QStringLiteral("01:00");
    ReportCell &value = doc.cellAt(1, 1);
    value.cellType = kCellTypeSignal;
    value.signalName = QStringLiteral("测试遥测");
    value.valueType = kValueTypeAvg;
    value.hasRunValue = true;
    value.runValue = 12.345;
    value.displayText = QStringLiteral("12.35");
    ReportCell &missing = doc.cellAt(1, 2);
    missing.cellType = kCellTypeSignal;
    missing.missing = true;
    missing.displayText = QStringLiteral("*");
    ReportCell &formula = doc.cellAt(1, 3);
    formula.cellType = kCellTypeFormula;
    formula.formula = QStringLiteral("=B2*2");
    formula.hasRunValue = true;
    formula.displayText = QStringLiteral("24.7");
    return doc;
}

void checkFiles(const QString &dir)
{
    const ReportDocument doc = sampleDocument();
    const QByteArray csv = ReportExporter::toCsv(doc, true);
    expect(csv.startsWith("\xEF\xBB\xBF"), QStringLiteral("CSV 以 UTF-8 BOM 开头"));
    const QStringList lines = QString::fromUtf8(csv.mid(3)).split(QStringLiteral("\r\n"));
    expect(lines.size() == 3 && lines.at(2).isEmpty(), QStringLiteral("CSV 两行，行尾 CRLF"));
    expect(lines.value(0) == QStringLiteral("\"a,\"\"b\"\"\",\"第一行\n第二行\",<x&y>,"),
           QStringLiteral("含逗号、引号、换行的字段加引号：") + lines.value(0));
    expect(lines.value(1) == QStringLiteral("01:00,12.35,*,24.7"), QStringLiteral("运行结果与缺数：") + lines.value(1));
    const QStringList design = QString::fromUtf8(ReportExporter::toCsv(doc, false).mid(3)).split(QStringLiteral("\r\n"));
    expect(design.value(1) == QStringLiteral("时段 1,测试遥测·平均,0·时刻值,=B2*2"),
           QStringLiteral("设计内容导出公式原文和信号名：") + design.value(1));

    const QString html = ReportExporter::toHtml(doc, true, QStringLiteral("导出<测试> 2026-01-10"));
    expect(html.contains(QStringLiteral("<meta charset=\"utf-8\">"))
               && html.contains(QStringLiteral("<title>导出&lt;测试&gt; 2026-01-10</title>"))
               && html.contains(QStringLiteral("&lt;x&amp;y&gt;")) && html.contains(QStringLiteral(">*</td>"))
               && html.contains(QStringLiteral("<td align=\"right\">12.35</td>")),
           QStringLiteral("HTML 带编码、转义的标题和内容、缺数与右对齐的数"));

    ReportDocument merged = doc;
    merged.mergeCells(QRect(0, 0, 2, 1));
    merged.cellAt(0, 0).bold = true;
    merged.cellAt(0, 0).hAlign = 2;
    const QString mergedHtml = ReportExporter::toHtml(merged, true, QStringLiteral("合并测试"));
    expect(mergedHtml.contains(QStringLiteral("colspan=\"2\""))
               && mergedHtml.contains(QStringLiteral("align=\"center\""))
               && mergedHtml.contains(QStringLiteral("font-weight:bold")),
           QStringLiteral("HTML 导出保留合并单元格与加粗居中样式"));

    QString error;
    const QString csvPath = dir + QStringLiteral("/out.csv");
    expect(ReportExporter::exportCsv(doc, true, csvPath, &error), QStringLiteral("写 CSV：") + error);
    QFile csvFile(csvPath);
    expect(csvFile.open(QIODevice::ReadOnly) && csvFile.readAll() == csv, QStringLiteral("CSV 文件内容一致"));
    const QString htmlPath = dir + QStringLiteral("/out.html");
    expect(ReportExporter::exportHtml(doc, true, QStringLiteral("t"), htmlPath, &error), QStringLiteral("写 HTML：") + error);
    const QString pdfPath = dir + QStringLiteral("/out.pdf");
    expect(ReportExporter::exportPdf(doc, true, QStringLiteral("导出测试"), pdfPath, &error),
           QStringLiteral("写 PDF：") + error);
    QFile pdf(pdfPath);
    expect(pdf.open(QIODevice::ReadOnly) && pdf.read(5) == "%PDF-" && pdf.size() > 500,
           QStringLiteral("PDF 文件头与大小"));
    expect(!ReportExporter::exportCsv(doc, true, dir + QStringLiteral("/没有这个目录/out.csv"), &error)
               && !error.isEmpty(),
           QStringLiteral("写不了的路径报错"));
}

void checkArchive(const QString &driver, const QString &schema, const QString &dir)
{
    const QString ini = dir + QStringLiteral("/export.ini");
    QFile file(ini);
    expect(file.open(QIODevice::WriteOnly), QStringLiteral("写临时配置"));
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dir + QStringLiteral("/export.sqlite"))
                   .toUtf8());
    file.close();
    arp::db::Database db;
    QString error;
    int statements = 0;
    if (!db.loadFromIni(ini, &error) || !db.open(&error) || !db.execScript(schema, &statements, &error)) {
        expect(false, QStringLiteral("建临时库：") + error);
        return;
    }
    const ReportDocument doc = sampleDocument();
    const arp::report::ReportPeriod period(arp::report::kReportTypeDaily, QDate(2026, 1, 10));
    ReportArchive archive(&db);
    qint64 first = 0;
    qint64 second = 0;
    expect(archive.archiveRun(doc, period, &first, &error) && first == 1, QStringLiteral("第一次存档：") + error);
    expect(archive.archiveRun(doc, period, &second, &error) && second == 2, QStringLiteral("第二次存档：") + error);
    QList<arp::report::WEBREPORT> list;
    expect(archive.listArchives(7, &list, &error) && list.size() == 2, QStringLiteral("列出存档：") + error);
    if (list.size() == 2) {
        const arp::report::WEBREPORT &item = list.first();
        expect(item.DATE_BEGIN == QDateTime(QDate(2026, 1, 10), QTime(0, 0))
                   && item.DATE_END == QDateTime(QDate(2026, 1, 11), QTime(0, 0)) && item.ERRCODE == 1
                   && item.WEBCREATED == 1 && item.DATE_OPER.isValid() && item.WEBFILE.isEmpty(),
               QStringLiteral("存档的周期、缺数个数、生成标志；清单不带文件"));
    }
    arp::report::WEBREPORT loaded;
    expect(archive.loadArchive(1, &loaded, &error)
               && loaded.WEBFILE == ReportExporter::toHtml(doc, true, QStringLiteral("导出<测试> 2026-01-10")).toUtf8(),
           QStringLiteral("读回的 WEBFILE 是运行结果的 HTML：") + error);
    expect(!archive.loadArchive(99, &loaded, &error), QStringLiteral("读不存在的存档报错"));
    ReportArchive offline(nullptr);
    expect(!offline.archiveRun(doc, period, &first, &error), QStringLiteral("没有配置库时存档报错不崩"));
    db.close();
}

} // namespace

int main(int argc, char **argv)
{
    /* 先解析选项再建 QGuiApplication：--help、--version 在没有显示的机器上也能用。 */
    arp::core::Cli cli(kProgram, "用法：arp_report_export_check <arp_db_sqlite 驱动> <01_schema.sql>\n"
                                 "核对报表的 CSV、HTML、PDF 导出和 WEBREPORT 存档。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 2) {
        std::fprintf(stderr, "%s: 需要两个参数：驱动路径和建库脚本，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    QGuiApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    QTemporaryDir dir;
    if (!dir.isValid()) {
        errorStream() << kProgram << QStringLiteral(": 无法建临时目录\n");
        return 1;
    }
    checkFiles(dir.path());
    checkArchive(args.at(args.size() - 2), args.at(args.size() - 1), dir.path());
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
