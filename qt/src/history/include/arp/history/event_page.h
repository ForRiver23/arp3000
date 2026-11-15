#ifndef ARP_HISTORY_EVENT_PAGE_H
#define ARP_HISTORY_EVENT_PAGE_H

#include "arp/history/event_query.h"
#include "arp/history/table_output.h"

#include <QList>
#include <QWidget>

class QAbstractItemModel;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTableView;
class QTableWidget;

namespace arp {
namespace db {
class Database;
}

namespace history {

class EventTableModel;
class RangeBar;

/*
 * 历史查询的「事件」页（docs/ui/history-query.md 第 2.2、3、4 节）。左边 14 类事件的勾选表，右边时间、
 * 厂站 → 间隔 → 设备、级别、确认、关键字，结果表一页 kEventPageSize 条、上一页下一页，选中一行时下方
 * 写这一类特有的字段（可复制）。点「时间」表头切换正序、倒序（排序在库里做）；双击一行发 locateRequested。
 */
class EventPage : public QWidget {
    Q_OBJECT

public:
    explicit EventPage(QWidget *parent = nullptr);
    ~EventPage() override;

    void setDatabase(db::Database *db);
    void setCategories(const QList<EventCategory> &categories);
    QList<EventCategory> categories() const;
    void setLevel(EventLevel level);
    void setAck(AckFilter ack);
    void setKeyword(const QString &keyword);
    void setRange(const QDateTime &from, const QDateTime &to);
    /* 厂站、间隔、设备按编号选；-1 为全部。 */
    void setPlace(qint64 siteId, qint64 bayId, qint64 equipId);
    EventFilter filter() const;

    /* 从第一页查询；不弹框，失败时 error 写原因。 */
    bool runQuery(QString *error);
    bool showPage(int offset, QString *error);
    bool nextPage();
    bool previousPage();
    void setAscending(bool ascending);
    qint64 total() const;
    int offset() const;
    QString pageText() const;
    QString statusText() const;
    QAbstractItemModel *tableModel() const;
    QList<EventRow> rows() const;
    /* 选中一行（详情栏随之更新）；自检用。 */
    void selectRow(int row);
    QString detailText() const;
    /* 在页底写一句提示（宿主用，如双击定位找不到画面）。 */
    void showNotice(const QString &text);

    /* 当前全部结果（不只当前页），超过 kEventExportLimit 条时拒绝。 */
    bool outputTable(OutputTable *table, QString *error) const;
    bool exportCsv(const QString &path, QString *error) const;

signals:
    void locateRequested(int pointKind, qint64 pointId);

private:
    QWidget *buildFilters();
    void fillPlaces();
    void refreshBays();
    void refreshEquips();
    void refreshDetail();
    void refreshPager();
    void setStatus(const QString &text, bool problem);
    void onExport();
    void onPrint();

    db::Database *m_db;
    NameLookup m_names;
    QListWidget *m_categories;
    RangeBar *m_range;
    QComboBox *m_site;
    QComboBox *m_bay;
    QComboBox *m_equip;
    QComboBox *m_level;
    QComboBox *m_ack;
    QLineEdit *m_keyword;
    QTableView *m_table;
    QTableWidget *m_detail;
    QLabel *m_pager;
    QPushButton *m_previous;
    QPushButton *m_next;
    QLabel *m_status;
    EventTableModel *m_model;
    EventFilter m_queried;
    qint64 m_total;
    int m_offset;
    bool m_ascending;
};

}  // namespace history
}  // namespace arp

#endif
