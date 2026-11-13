#ifndef ARP_REPORT_REPORT_REPOSITORY_H
#define ARP_REPORT_REPORT_REPOSITORY_H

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
    /* 只在旧表 REPORTINFO 里有、REPORTINFOU 里没有。打开后另存进 U 表。 */
    bool legacy = false;
};

/*
 * 报表定义的存取，经 arp::db::Database，全部用绑定参数（ABI 版本 2）。
 *
 * 表：REPORTINFOU（定义）、CELLINFOU（单元格）、RPTTIMECELLU（时间单元格）。
 * 旧表 REPORTINFO、CELLINFO、RPTTIMECELL 只读：U 表里没有的报表从旧表读出，保存时写进 U 表，
 * 编号不变；删除报表时新旧两套一起删。REPORTINFO1、REPORTMODEL 的用途没有查证，不读不写。
 *
 * 编号：三张表都没有主键约束。新报表的 REPORTID 取 REPORTINFOU、REPORTINFO 的最大值加一；
 * 新单元格的 CELLID、新时间单元格的 TIMECELLID 取各自表里的最大值加一，全表唯一。
 *
 * 保存不是原子的：arp_db 没有事务接口。所以保存按行比对：已有的行 UPDATE、新行 INSERT、
 * 去掉的行 DELETE，中途失败时每一行要么是旧内容要么是新内容，不会整表清空。
 * 保存前先校验（validate），列长度超限时一行都不写。
 */
class ReportRepository {
public:
    explicit ReportRepository(arp::db::Database *db);

    bool listReports(QList<ReportSummary> *out, QString *error) const;

    /* warnings 收集读出时跳过或改动的内容（坐标越界、同一格有两行等），可为空指针。 */
    bool loadReport(qint64 reportId, ReportDocument *document, QString *error,
                    QStringList *warnings = nullptr) const;

    /*
     * REPORTID 为 0 时新建：分配编号后 INSERT；否则库里有就 UPDATE，没有就 INSERT。
     * 成功后文档带上分配的 REPORTID、CELLID、TIMECELLID。
     */
    bool saveReport(ReportDocument *document, QString *error) const;

    /* 另存为新报表：新编号、新名称，单元格全部作为新行写入。成功后文档就是新报表。 */
    bool saveReportAs(ReportDocument *document, const QString &newName, QString *error) const;

    bool deleteReport(qint64 reportId, QString *error) const;

    /* 打开了自动打印（ISAUTOPRINT = 1）的报表编号。 */
    bool autoPrintReportIds(QList<qint64> *out, QString *error) const;

    /* 保存前的校验：名称为空、COMMENT1 超过 50 个字符等。返回空表示可以保存。 */
    static QStringList validate(const ReportDocument &document);

private:
    ReportRepository(const ReportRepository &) = delete;
    ReportRepository &operator=(const ReportRepository &) = delete;

    bool writeMeta(ReportDocument *document, QString *error) const;
    bool writeCells(ReportDocument *document, QString *error) const;
    bool writeTimeCells(ReportDocument *document, QString *error) const;

    arp::db::Database *m_db;
};

} // namespace report
} // namespace arp

#endif
