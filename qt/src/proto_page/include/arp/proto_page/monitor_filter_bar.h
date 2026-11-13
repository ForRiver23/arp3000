#ifndef ARP_PROTO_PAGE_MONITOR_FILTER_BAR_H
#define ARP_PROTO_PAGE_MONITOR_FILTER_BAR_H

#include <QVector>
#include <QWidget>

#include "arp/proto_page/monitor_view_filter.h"

class QComboBox;
class QHBoxLayout;

namespace arp {
namespace proto_page {

// 报文监视页顶上的一行筛选：方向、模块、端口、端口绑定、A网通道、B网通道、A/B网。
// 端口的选项随报文里见到的端口号增加。
class MonitorFilterBar : public QWidget {
    Q_OBJECT

public:
    explicit MonitorFilterBar(QWidget* parent = 0);

    MonitorViewFilter filter() const;
    // 没见过的端口号按大小插进端口下拉框；当前选中的一项不变，也不发 filterChanged。
    void addPorts(const QVector<qint64>& portIds);

signals:
    void filterChanged();

private slots:
    void emitCurrentFilter();

private:
    void addAnyItem(QComboBox* combo);
    void addNotReportedItem(QComboBox* combo);
    void populateDirection();
    void populateModule();
    void populateBoundNet();
    void populateStatusValues(QComboBox* combo);
    void populateDoubleNet();
    void addFilter(const QString& text, QComboBox* combo);

    QHBoxLayout* layout_;
    QComboBox* direction_combo_;
    QComboBox* module_combo_;
    QComboBox* port_combo_;
    QComboBox* bound_net_combo_;
    QComboBox* card1_status_combo_;
    QComboBox* card2_status_combo_;
    QComboBox* double_net_combo_;
};

}  // namespace proto_page
}  // namespace arp

#endif
