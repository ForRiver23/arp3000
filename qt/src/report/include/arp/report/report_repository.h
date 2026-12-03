#ifndef ARP_REPORT_REPORT_REPOSITORY_H
#define ARP_REPORT_REPORT_REPOSITORY_H

#include "arp/report/export.h"
#include "arp/report/report_schema.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace arp {

namespace db {
class Database;
}

namespace report {

class ReportDocument;

/* 报表清单的一行。 */
struct ReportSummary {
    qint64 REPORTID = 0;
    QString REPORTNAME;
    qint64 REPORTTYPE = 0;
    qint64 SITEID = 0;
    /* 只在旧表 REPORTINFO 里有、REPORTINFOU 里没有。打开后另存进 U 表。 */
    bool legacy = false;
};

/* 厂站（CFGSITE 的 SITEID、SITENAME）。 */
struct ReportSite {
    qint64 SITEID = 0;
    QString SITENAME;
};

/* 一个厂站下的报表。 */
struct ReportSiteGroup {
    qint64 SITEID = 0;
    QString SITENAME;
    QList<ReportSummary> reports;
};

/*
 * 报表清单按厂站分，同原报表工具的树（厂站 → 日报、月报、年报 → 报表）：CFGSITE 的厂站按给的
 * 次序都列出来（没有报表的也列，好在下面新建）；SITEID 对不上的报表归到「未指定厂站」（编号 0）；
 * 没有厂站时只有一组「报表」。
 */
ARP_REPORT_EXPORT QList<ReportSiteGroup> groupReportsBySite(const QList<ReportSite> &sites,
                                          const QList<ReportSummary> &reports);

/*
 * 报表定义的存取，经 arp::db::Database，全部用绑定参数（ABI 版本 2）。
 *
 * 表：REPORTINFOU（定义）、CELLINFOU（单元格）、RPTTIMECELLU（时间单元格）、
 *     REPORTFILEINFOU（JSON 工作簿版面：合并格、样式、列宽行高、>50 字符公式与文本）。
 * 新建报表用的模板（REPORTMODEL）见 ReportTemplateStore。
 * 旧表 REPORTINFO、CELLINFO、RPTTIMECELL、REPORTFILEINFO 只读兼容；删除时连同 RULEINFOU/RULEINFO 一并清理。
 *
 * 编号：U 表导出均无主键约束。新报表 REPORTID 取 REPORTINFOU、REPORTINFO 的最大值加一；
 * 新单元格 CELLID、新时间单元格 TIMECELLID 取各自表最大值加一，全表唯一。
 */
class ARP_REPORT_EXPORT ReportRepository {
public:
    explicit ReportRepository(arp::db::Database *db);

    bool listReports(QList<ReportSummary> *out, QString *error) const;
    /* CFGSITE 的厂站，按 SITEID 排。 */
    bool listSites(QList<ReportSite> *out, QString *error) const;

    /* warnings 收集读出时跳过或改动的内容（坐标越界、同一格有两行等），可为空指针。 */
    bool loadReport(qint64 reportId, ReportDocument *document, QString *error,
                    QStringList *warnings = nullptr) const;

    /*
     * REPORTID 为 0 时新建：分配编号后 INSERT；否则库里有就 UPDATE，没有就 INSERT。
     * 支持事务的驱动下整份报表（含 REPORTFILEINFOU）在单个事务内原子提交。
     */
    bool saveReport(ReportDocument *document, QString *error) const;

    /* 另存为新报表：新编号、新名称，单元格全部作为新行写入。成功后文档就是新报表。 */
    bool saveReportAs(ReportDocument *document, const QString &newName, QString *error) const;

    /* 仅持久化最近查询的 BASEDATE 与 OFFSETTIME 到 REPORTINFOU（运行报表后调用）。 */
    bool saveQueryParams(qint64 reportId, const QDateTime &baseDateTime, int span, QString *error) const;

    bool deleteReport(qint64 reportId, QString *error) const;

    /* 打开了自动打印（ISAUTOPRINT = 1）的报表编号。 */
    bool autoPrintReportIds(QList<qint64> *out, QString *error) const;

    /* 保存前的校验：名称为空/超长、信号/间隔/设备名超长等。返回空表示可以保存。 */
    static QStringList validate(const ReportDocument &document);

private:
    ReportRepository(const ReportRepository &) = delete;
    ReportRepository &operator=(const ReportRepository &) = delete;

    bool loadWorkbook(qint64 reportId, bool legacy, ReportDocument *document, QString *error) const;
    bool writeMeta(ReportDocument *document, QString *error) const;
    bool writeCells(ReportDocument *document, QString *error) const;
    bool writeTimeCells(ReportDocument *document, QString *error) const;
    bool writeWorkbook(const ReportDocument &document, QString *error) const;

    arp::db::Database *m_db;
};

} // namespace report
} // namespace arp

#endif
