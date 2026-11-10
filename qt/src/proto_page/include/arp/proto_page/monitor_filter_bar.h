#ifndef ARP_PROTO_PAGE_MONITOR_FILTER_BAR_H
#define ARP_PROTO_PAGE_MONITOR_FILTER_BAR_H

#include <QWidget>

#include "arp/proto_page/monitor_view_filter.h"

class QComboBox;
class QGridLayout;
class QLabel;

namespace arp {
namespace proto_page {

class MonitorFilterBar : public QWidget {
    Q_OBJECT

public:
    explicit MonitorFilterBar(QWidget* parent = 0);

    MonitorViewFilter filter() const;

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
    void tuneCombo(QComboBox* combo);
    void tuneLabel(QLabel* label, const QString& sampleText);

    QGridLayout* layout_;
    QComboBox* direction_combo_;
    QComboBox* module_combo_;
    QComboBox* bound_net_combo_;
    QComboBox* card1_status_combo_;
    QComboBox* card2_status_combo_;
    QComboBox* double_net_combo_;
};

}  // namespace proto_page
}  // namespace arp

#endif
