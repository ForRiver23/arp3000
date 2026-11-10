#ifndef ARP_STUDIO_NODE_PAGE_H
#define ARP_STUDIO_NODE_PAGE_H

#include "selection.h"

#include <QWidget>

class QLabel;
class QPushButton;
class QTableView;
namespace arp {
namespace studio {

class RecordModel;
class StudioStore;

class NodePage : public QWidget {
    Q_OBJECT
public:
    explicit NodePage(StudioStore* store, QWidget* parent = nullptr);
    void setContext(const AssetSelection& selection, const UnitScope& scope);
    void setWritable(bool writable);
    RecordModel* model() const;

protected:
    void changeEvent(QEvent* event) override;

private slots:
    void onStoreChanged();
    void onRowChanged();
    void onSwap();

private:
    void updateSummary();
    int currentSource() const;

    StudioStore* m_store;
    RecordModel* m_model;
    QTableView* m_view;
    QLabel* m_role;
    QLabel* m_dual;
    QLabel* m_card1;
    QLabel* m_card2;
    QPushButton* m_swap;
    bool m_writable;
};


}  // namespace studio
}  // namespace arp

#endif
