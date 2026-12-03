#ifndef ARP_REPORT_REPORT_SOURCE_PANEL_H
#define ARP_REPORT_REPORT_SOURCE_PANEL_H

#include "arp/report/export.h"
#include "arp/report/report_schema.h"

#include <QList>
#include <QString>
#include <QWidget>
#include <QtGlobal>

class QComboBox;
class QLineEdit;
class QMimeData;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;

namespace arp {

namespace db {
class Database;
}

namespace report {

/* 报表组态「数据」页签里拖出来的东西的 mime 类型。 */
const char kReportSourceMime[] = "application/x-arp-report-source";

/* 时间项：日报整点 24 个、日报 15 分钟 96 个、月报 31 日、年报 12 月，和查询时段格。 */
enum SourceTimeKind {
    SourceTimeHour = 1,
    SourceTimeQuarter = 2,
    SourceTimeDay = 3,
    SourceTimeMonth = 4,
    SourceTimeQueryRange = 5
};

/* 拖放的内容：时间项一个，或信号一批（按选的次序；拖设备时是它下面看得见的全部信号）。
 * valueChoice 为 -1 时按报表周期和遥测、遥脉自动定统计类别，否则是 kValueType*；decimals 是小数位。 */
struct ReportDropPayload {
    bool isTime = false;
    int timeKind = 0;
    QList<HTDAYSTORE> signalList;
    int valueChoice = -1;
    int decimals = 2;
};

ARP_REPORT_EXPORT QMimeData *encodeDropPayload(const ReportDropPayload &payload);
ARP_REPORT_EXPORT bool decodeDropPayload(const QMimeData *mime, ReportDropPayload *payload);
/* 时间项的名字（「日报整点 00:00～23:00」）、时段个数、对应的报表周期（查询时段为 0）。 */
ARP_REPORT_EXPORT QString sourceTimeTitle(int timeKind);
ARP_REPORT_EXPORT int sourceTimeSlots(int timeKind);
ARP_REPORT_EXPORT int sourceTimeReportType(int timeKind);

/*
 * 报表组态的数据源面板（docs/ui/rpt-window.md 第 4 节，用户 2026-11-30「报表组态改为列拖动关联时间与
 * 信号点」）：上面是时间项，下面是历史存储登记（HTDAYSTORE）按 厂站 → 间隔 → 设备 → 信号点 的树，
 * 可搜索，可按遥测/遥脉、分钟/秒级筛；点可单选、Ctrl/Shift 多选，也可以直接拖「设备」节点一次拖入
 * 它下面的全部信号。底部是拖入时的统计类别（缺省按周期和遥测、遥脉自动）与小数位。
 * 拖到报表编辑页网格的列头或该列任意格上（ReportPage::dropPayload）。
 */
class ARP_REPORT_EXPORT ReportSourcePanel : public QWidget {
    Q_OBJECT

public:
    explicit ReportSourcePanel(QWidget *parent = nullptr);

    void setRegistrations(const QList<HTDAYSTORE> &registrations);
    /* 从库里读 HTDAYSTORE 的全部登记；db 为空时清空。 */
    bool loadRegistrations(arp::db::Database *db, QString *error);
    const QList<HTDAYSTORE> &registrations() const { return m_registrations; }

    /* 筛选：名称搜索；信号类别（0 全部、kSigTypeAnalog、kSigTypePower）；存储（0 全部、分钟、秒级）。 */
    void setFilterText(const QString &text);
    void setKindFilter(int sigType);
    void setModeFilter(int storeMode);
    int visiblePoints() const;

    /* 选中（自检用，同鼠标点选、Ctrl 多选）：一个时间项、几个信号（按 HTDAYSTORE.ID）、一个设备。 */
    bool selectTime(int timeKind);
    bool selectSignals(const QList<qint64> &registrationIds);
    bool selectEquipment(const QString &equipName);
    /* 现在选中的东西拖出去时的内容。 */
    ReportDropPayload selectionPayload() const;
    /* 这几项拖出去时的内容：有时间项时是第一个时间项；否则是信号点，设备节点展开成它下面看得见的点。 */
    ReportDropPayload payloadFor(const QList<QTreeWidgetItem *> &items) const;

    int valueChoice() const;
    void setValueChoice(int valueType);
    int decimals() const;
    void setDecimals(int decimals);
    QTreeWidget *tree() const { return m_tree; }

private:
    void rebuild();
    void applyFilter();

    QList<HTDAYSTORE> m_registrations;
    QLineEdit *m_search;
    QComboBox *m_kind;
    QComboBox *m_mode;
    QTreeWidget *m_tree;
    QTreeWidgetItem *m_signalRoot;
    QComboBox *m_value;
    QSpinBox *m_decimals;
};

} // namespace report
} // namespace arp

#endif
