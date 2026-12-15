#include "arp/report/auto_printer.h"

#include "arp/report/archive.h"
#include "arp/report/constants.h"
#include "arp/report/document.h"
#include "arp/report/period.h"
#include "arp/report/printer.h"
#include "arp/report/repository.h"
#include "arp/report/run_engine.h"

#include <QDir>
#include <QObject>
#include <QPrinter>
#include <QSettings>
#include <QTimer>
#include <QtDebug>

#include <memory>

namespace arp {
namespace report {

namespace {

const char kEnabledKey[] = "report/autoPrint";

/* now 所在周期的起点：日报是当天 0 时，月报是当月 1 日，年报是当年 1 月 1 日。 */
QDate currentPeriodStart(int reportType, const QDate &today)
{
    if (reportType == kReportTypeMonthly) {
        return QDate(today.year(), today.month(), 1);
    }
    if (reportType == kReportTypeYearly) {
        return QDate(today.year(), 1, 1);
    }
    return today;
}

/* 上一个完整周期里的一天（交给 Period 定周期）。 */
QDate previousPeriodDate(int reportType, const QDate &currentStart)
{
    if (reportType == kReportTypeMonthly) {
        return currentStart.addMonths(-1);
    }
    if (reportType == kReportTypeYearly) {
        return currentStart.addYears(-1);
    }
    return currentStart.addDays(-1);
}

/* 操作员只看业务说法（返回值，经信号和信息区显示）；底层原文只写日志，不进界面。 */
QString logFailure(const QString &where, const QString &text, const QString &raw)
{
    qWarning("%s：%s；底层原文：%s", qUtf8Printable(where), qUtf8Printable(text),
             qUtf8Printable(raw));
    return text;
}

} // namespace

AutoPrinter::AutoPrinter(arp::db::Database *db, QObject *parent)
    : QObject(parent)
    , m_db(db)
    , m_settings(nullptr)
    , m_timer(new QTimer(this))
    , m_listFailureShown(false)
{
    connect(m_timer, SIGNAL(timeout()), this, SLOT(onTimer()));
}

AutoPrinter::~AutoPrinter()
{
}

bool AutoPrinter::isEnabledOnThisMachine(QSettings *settings)
{
    if (settings != nullptr) {
        return settings->value(QLatin1String(kEnabledKey), false).toBool();
    }
    QSettings store;
    return store.value(QLatin1String(kEnabledKey), false).toBool();
}

void AutoPrinter::setEnabledOnThisMachine(bool enabled, QSettings *settings)
{
    if (settings != nullptr) {
        settings->setValue(QLatin1String(kEnabledKey), enabled);
        return;
    }
    QSettings store;
    store.setValue(QLatin1String(kEnabledKey), enabled);
}

void AutoPrinter::setPdfDirectory(const QString &directory)
{
    m_pdfDirectory = directory;
}

void AutoPrinter::setSettings(QSettings *settings)
{
    m_settings = settings;
}

void AutoPrinter::start(int intervalMs)
{
    m_timer->start(qMax(1000, intervalMs));
}

void AutoPrinter::stop()
{
    m_timer->stop();
}

void AutoPrinter::onTimer()
{
    checkNow(QDateTime::currentDateTime());
}

int AutoPrinter::checkNow(const QDateTime &now, QStringList *messages)
{
    Repository repo(m_db);
    QList<qint64> ids;
    QString error;
    if (!repo.autoPrintReportIds(&ids, &error)) {
        const QString text = logFailure(QObject::tr("报表清单"),
                                        QObject::tr("自动打印失败：读取报表清单失败"), error);
        if (messages != nullptr) {
            messages->append(text);
        }
        /* 清单读不出来，这一期谁都判断不了：界面只提示一次，连续失败不重复发，读成功后复位。 */
        if (!m_listFailureShown) {
            m_listFailureShown = true;
            emit reportFailed(0, text);
        }
        return 0;
    }
    m_listFailureShown = false;
    int count = 0;
    for (int i = 0; i < ids.size(); ++i) {
        bool printed = false;
        if (!printOne(ids.at(i), now, &error, &printed)) {
            if (messages != nullptr) {
                messages->append(QObject::tr("报表 %1：%2").arg(ids.at(i)).arg(error));
            }
            emit reportFailed(ids.at(i), error);
        }
        if (printed) {
            ++count;
        }
    }
    return count;
}

bool AutoPrinter::printOne(qint64 reportId, const QDateTime &now, QString *error, bool *printed)
{
    *printed = false;
    Repository repo(m_db);
    Document document;
    QString raw;
    const QString where = QObject::tr("报表 %1").arg(reportId);
    if (!repo.loadReport(reportId, &document, &raw)) {
        *error = logFailure(where, QObject::tr("自动打印失败：读取报表失败"), raw);
        return false;
    }
    if (!document.autoPrint()) {
        return true;
    }
    const int type = document.reportType();
    const QDate currentStart = currentPeriodStart(type, now.date());
    const QDateTime due(currentStart, document.printTime());
    if (now < due) {
        return true;
    }
    const QDate prevDate = previousPeriodDate(type, currentStart);
    const Period period = document.minutesOffset() > 0
        ? Period(type, QDateTime(prevDate, QTime(0, 0)), 0, document.minutesOffset())
        : Period(type, prevDate);
    const QString key = QStringLiteral("%1/%2").arg(reportId).arg(period.start().toMSecsSinceEpoch());
    if (m_done.contains(key)) {
        return true;
    }
    const QDateTime retryAfter = m_backoffUntil.value(key);
    if (retryAfter.isValid() && now < retryAfter) {
        return true;
    }
    /* 重启后靠报表存档判断：本周期有打印时刻之后的存档，就是打过了。 */
    Archive archive(m_db);
    QList<WEBREPORT> archives;
    if (!archive.listArchives(reportId, &archives, &raw)) {
        m_backoffUntil.insert(key, now.addSecs(300));
        *error = logFailure(where, QObject::tr("自动打印失败：读取报表存档失败"), raw);
        return false;
    }
    for (int i = 0; i < archives.size(); ++i) {
        if (archives.at(i).DATE_BEGIN == period.start() && archives.at(i).DATE_OPER >= due) {
            m_done.insert(key);
            m_backoffUntil.remove(key);
            return true;
        }
    }

    RunEngine engine(&document, m_db);
    engine.setNow(now.toMSecsSinceEpoch());
    QString runError;
    if (!engine.run(period, &runError)) {
        /* 数据有错（登记表读不出、历史读失败）就不打：残缺的数打出去比不打更糟。不存档，退避后再试。 */
        m_backoffUntil.insert(key, now.addSecs(300));
        *error = logFailure(where, QObject::tr("自动打印失败：计算出错"), runError);
        return false;
    }
    const QString title = QObject::tr("%1 %2").arg(document.meta().REPORTNAME, period.title());
    QPrinter printer(QPrinter::HighResolution);
    if (!m_pdfDirectory.isEmpty()) {
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(QDir(m_pdfDirectory)
                                      .filePath(QStringLiteral("report-%1-%2.pdf")
                                                    .arg(reportId)
                                                    .arg(period.start().toString(QStringLiteral("yyyyMMdd")))));
    }
    Printer::prepare(&printer, document, title, m_settings);
    if (!Printer::print(document, true, title, &printer, &raw)) {
        m_backoffUntil.insert(key, now.addSecs(300));
        *error = logFailure(where, QObject::tr("自动打印失败：打印机不可用"), raw);
        return false;
    }
    m_done.insert(key);
    m_backoffUntil.remove(key);
    *printed = true;
    emit reportPrinted(reportId, title);
    qint64 archiveId = 0;
    if (!archive.archiveRun(document, period, &archiveId, &raw, now)) {
        /* 已经打出来了，存档失败只报告，本进程里不会重打。 */
        *error = logFailure(where, QObject::tr("已打印，但报表存档失败"), raw);
        return false;
    }
    return true;
}

} // namespace report
} // namespace arp
