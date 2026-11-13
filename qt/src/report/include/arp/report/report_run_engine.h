#ifndef ARP_REPORT_REPORT_RUN_ENGINE_H
#define ARP_REPORT_REPORT_RUN_ENGINE_H

#include <QDate>
#include <QString>
#include <QtGlobal>

#include <memory>

namespace arp {

namespace db {
class Database;
}

namespace report {

class ReportDocument;
class ReportHistoryReader;
class ReportPeriod;
struct ReportCell;

/*
 * 运行一张报表：按周期给时间单元格写时段文字，给信号单元格取历史，再算公式。
 *
 * 信号单元格的时段：时间轴纵向时取同一行的时间单元格，横向时取同一列的（优先取左边、上边最近的）；
 * 时段偏移 = 时间单元格的 OFFSETTIME + 本单元格的 OFFSETTIME（附加偏移，如 -24 表示前一天同一时刻）。
 * 没有对齐的时间单元格时，时段是整个周期，本单元格的 OFFSETTIME 不用。
 *
 * 取值（VALUETYPE）：
 *  0 时刻值、5 曲线点：时段起点的值（阶梯保持，即起点之前最后一个点）；
 *  1 最大、2 最小、3 平均（时间加权）：时段内品质可用的数据；
 *  4 累计：遥脉（SIGTYPE=3）是电量，即时段终点与起点的表底之差；遥测是时间积分，单位为 值·小时。
 * 晚于「现在」的时段不取数，显示为空；包含「现在」的时段只统计到现在。
 * 没有登记、没有数据、品质不可用时为缺数，显示 *，原因写进 runMessage。
 */
class ReportRunEngine {
public:
    ReportRunEngine(ReportDocument *document, arp::db::Database *db);
    ~ReportRunEngine();

    /* 「现在」，毫秒。缺省取系统时间；自检用它固定时间。 */
    void setNow(qint64 nowMs);

    /*
     * 运行 date 所在的周期（日报那一天、月报那一月、年报那一年）。
     * 数据库出错时仍算完其余单元格，返回假，error 是第一条错误。
     */
    bool run(const QDate &date, QString *error);

private:
    ReportRunEngine(const ReportRunEngine &) = delete;
    ReportRunEngine &operator=(const ReportRunEngine &) = delete;

    struct Request;

    void fillTimeCells(const ReportPeriod &period);
    bool alignedOffset(int row, int col, qint64 *offset) const;
    void fillSignalCells(const ReportPeriod &period, QString *firstError);
    void evaluate(const Request &request, ReportCell *cell, QString *firstError);

    ReportDocument *m_document;
    std::unique_ptr<ReportHistoryReader> m_history;
    bool m_hasDatabase;
    qint64 m_nowMs;
};

} // namespace report
} // namespace arp

#endif
