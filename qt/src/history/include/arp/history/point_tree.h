#ifndef ARP_HISTORY_POINT_TREE_H
#define ARP_HISTORY_POINT_TREE_H

#include "arp/history/registrations.h"

#include <QList>
#include <QWidget>

class QButtonGroup;
class QLabel;
class QLineEdit;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace arp {
namespace history {

/*
 * 选点树（历史查询的采样值页、曲线查询共用）：厂站 → 间隔 → 设备 → 点，来源是历史登记，同一点的
 * 分钟级、秒级登记各一行。上面按名称搜索，按遥测、遥脉筛；勾选的点按勾选的先后排，最多 maxChecked 个，
 * 超出时不让勾并提示。勾选变了发 checkedChanged。
 */
class PointTree : public QWidget {
    Q_OBJECT

public:
    explicit PointTree(QWidget *parent = nullptr);

    void setRegistrations(const QList<HTDAYSTORE> &registrations);
    void setMaxChecked(int count);
    /* 勾选的登记，按勾选的先后。 */
    QList<HTDAYSTORE> checked() const;
    QList<qint64> checkedIds() const;
    /* 宿主和自检用：勾上或去掉一个登记；超出上限时返回假。 */
    bool setChecked(qint64 registrationId, bool on);
    void setFilterText(const QString &text);
    /* 0 全部、1 遥测、3 遥脉。 */
    void setTypeFilter(int sigType);
    int visiblePoints() const;
    QString hintText() const;

signals:
    void checkedChanged();

private:
    void rebuild();
    void addLeaf(QTreeWidgetItem *parent, const QString &ancestorText, const HTDAYSTORE &item);
    void applyFilter();
    void onItemChanged(QTreeWidgetItem *item);
    QTreeWidgetItem *itemOf(qint64 registrationId) const;

    QLineEdit *m_search;
    QTimer *m_filterTimer;
    QButtonGroup *m_types;
    QTreeWidget *m_tree;
    QLabel *m_hint;
    QList<HTDAYSTORE> m_registrations;
    QList<qint64> m_checked;
    int m_maxChecked;
    bool m_updating;
};

}  // namespace history
}  // namespace arp

#endif
