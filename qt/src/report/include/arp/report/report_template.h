#ifndef ARP_REPORT_REPORT_TEMPLATE_H
#define ARP_REPORT_REPORT_TEMPLATE_H

#include "arp/report/export.h"
#include "arp/report/report_document.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace arp {

namespace db {
class Database;
}

namespace report {

/* 模板清单的一行。REPORTID 为 0 的是内置模板（程序自带，不在库里），按 REPORTTYPE 区分。 */
struct ReportTemplateSummary {
    qint64 REPORTID = 0;
    QString REPORTNAME;
    qint64 REPORTTYPE = 0;
};

/*
 * 新建报表用的模板（docs/ui/rpt-window.md 第 3 节），同原报表工具 bin/model 下的模板：新建报表时
 * 选周期和模板，按模板生成版面，标题格（A1）写报表名。
 *  - 内置模板：日报、月报、年报各一套，版式照原工具的模板：标题、查询时段、三行表头、时间列。
 *  - 库里的模板：REPORTMODEL 一行是一个模板（名称、周期、新报表的缺省参数），版面存
 *    REPORTFILEINFOU，ID 取 -REPORTID（报表的编号都是正数，不会撞），FILENAME 写模板名。
 *    模板不带信号关联；时间单元格、公式、文字、合并格、样式都在版面里，不写 CELLINFOU、
 *    RPTTIMECELLU。REPORTMODEL 里原有的行（旧系统只存了缺省参数）没有版面，用同周期的内置版面。
 * 模板文档的 meta().REPORTID 总是 0（编号另给），免得被当成报表存进 REPORTINFOU。
 */
class ARP_REPORT_EXPORT ReportTemplateStore {
public:
    explicit ReportTemplateStore(arp::db::Database *db);

    /* 内置模板：日报、月报、年报。 */
    static QList<ReportTemplateSummary> builtIns();
    /* 内置模板的版面，name 写在标题格。 */
    static ReportDocument builtInLayout(int reportType, const QString &name);

    /* 库里的模板（REPORTID 大于 0 的 REPORTMODEL 行），按编号排。 */
    bool list(QList<ReportTemplateSummary> *out, QString *error) const;
    /* 读一个模板。templateId 为 0 时读 reportType 的内置模板，不查库。 */
    bool load(qint64 templateId, int reportType, ReportDocument *document, QString *error) const;
    /*
     * 存模板：名称、周期、行列数和缺省参数写 REPORTMODEL，版面写 REPORTFILEINFOU。*templateId 为 0
     * 时新建并写回新编号。信号格不存（见 templateOf）。支持事务的驱动下两张表一起提交。
     */
    bool save(const ReportDocument &document, qint64 *templateId, QString *error) const;
    /* 删模板：REPORTMODEL 一行和它的版面。用它生成过的报表不受影响。 */
    bool remove(qint64 templateId, QString *error) const;

    /* 按模板生成一张还没存的报表：编号为 0，名称写进 meta 和标题格，厂站写 SITEID。 */
    static ReportDocument createReport(const ReportDocument &source, const QString &name,
                                       qint64 siteId);
    /* 把报表做成模板：信号格清空（样式留着），运行结果、编号、厂站、上次查询的起点去掉。 */
    static ReportDocument templateOf(const ReportDocument &report, const QString &name);

    /* 保存前的校验：名称为空或超过 REPORTMODEL.REPORTNAME 的 80 字节。返回空表示可以保存。 */
    static QStringList validate(const ReportDocument &document);

private:
    ReportTemplateStore(const ReportTemplateStore &) = delete;
    ReportTemplateStore &operator=(const ReportTemplateStore &) = delete;

    bool writeModel(const ReportDocument &document, qint64 templateId, bool exists,
                    QString *error) const;
    bool writeLayout(const ReportDocument &document, qint64 templateId, QString *error) const;

    arp::db::Database *m_db;
};

} // namespace report
} // namespace arp

#endif
