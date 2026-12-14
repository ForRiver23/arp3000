#ifndef ARP_REPORT_RUN_ENGINE_H
#define ARP_REPORT_RUN_ENGINE_H

#include "arp/report/export.h"

#include <QDate>
#include <QString>
#include <QtGlobal>

#include <memory>

namespace arp {

namespace db {
class Database;
}

namespace report {

class Document;
class HistoryReader;
class Period;
struct Cell;

/* 一次运行的取数诊断，便于在界面提示「关联了 N 个信号但所选时段内没有数据」等情况。 */
struct ARP_REPORT_EXPORT RunDiagnostics {
    int linkedSignalCells;
    int resolvedSignalCells;
    int valueCells;
    int missingCells;
    QString rangeText;

    RunDiagnostics()
        : linkedSignalCells(0)
        , resolvedSignalCells(0)
        , valueCells(0)
        , missingCells(0)
    {
    }

    bool hasEmptyDataWarning() const { return linkedSignalCells > 0 && valueCells == 0; }
    QString emptyDataMessage() const;
};

/*
 * 运行一张报表：按周期给时间单元格写时段文字，给信号单元格取历史，再算公式。
 *
 * 兼容两套信号绑定：
 *  1. NS3000-S 16 位统计码（cell.statType 为 4352～8966）：直接按 cell.offsetTime（小时、15 分钟、日、月）
 *     调用二级统计引擎（StatEngine），支持 Mode 0 全采样与 Mode 1 整点统计、极值时刻与合格率；
 *  2. 旧版 VALUETYPE（cell.statType == 0）：按对齐的时间单元格偏移 + 附加偏移取时刻值/极值/均值/累计。
 * 晚于「现在」的时段不取数，显示为空；包含「现在」的时段只统计到现在。
 */
class ARP_REPORT_EXPORT RunEngine {
public:
    RunEngine(Document *document, arp::db::Database *db);
    ~RunEngine();

    /* 「现在」，毫秒。缺省取系统时间；自检用它固定时间。 */
    void setNow(qint64 nowMs);

    /* 覆盖统计口径（kStatModeFullSamples=0 / kStatModeHourlyClock=1）；未设时取文档设置。 */
    void setMaxMinMode(int mode);

    /* 覆盖整点分钟偏移（0～59）；未设时取文档设置。 */
    void setMinutesOffset(int minutes);

    /*
     * 运行 date 所在的完整周期（日报那一天、月报那一月、年报那一年）。
     * 数据库出错时仍算完其余单元格，返回假，error 是第一条错误。
     */
    bool run(const QDate &date, QString *error);

    /* 运行指定周期（支持自定义起始时刻、跨度与分钟偏移）。 */
    bool run(const Period &period, QString *error);

    const RunDiagnostics &diagnostics() const { return m_diagnostics; }

private:
    RunEngine(const RunEngine &) = delete;
    RunEngine &operator=(const RunEngine &) = delete;

    struct Request;

    void fillTimeCells(const Period &period);
    void fillQueryRangeCell(const Period &period);
    bool alignedOffset(int row, int col, qint64 *offset) const;
    void fillSignalCells(const Period &period, QString *firstError);
    void evaluateLegacy(const Request &request, Cell *cell, QString *firstError);

    Document *m_document;
    std::unique_ptr<HistoryReader> m_history;
    bool m_hasDatabase;
    qint64 m_nowMs;
    int m_maxMinModeOverride;
    int m_minutesOffsetOverride;
    RunDiagnostics m_diagnostics;
};

} // namespace report
} // namespace arp

#endif
