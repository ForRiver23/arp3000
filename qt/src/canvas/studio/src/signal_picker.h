#ifndef ARP_CANVAS_SIGNAL_PICKER_H
#define ARP_CANVAS_SIGNAL_PICKER_H

#include "arp/canvas/scene_association.h"
#include "arp/canvas/signal_point_records.h"

#include <QDialog>
#include <QList>

class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace arp {
namespace studio {
class StudioStore;
}

namespace canvas {

/*
 * 图元属性窗「数据库链接」弹出的选点窗（模态）：厂站 → 间隔 → 装置 → 四遥类别 → 点，
 * 只列 kinds 里的点表。上面的搜索框按名称或点号筛选。数据取自组态工具的配置库缓存；
 * 厂站、间隔、装置的名称取 CFGSITE、CFGBAY、RTUNITINFO，点按自己的 SITEID、BAYID、UNITID 挂。
 */
class SignalPickerDialog : public QDialog {
    Q_OBJECT
public:
    /* channel：控制点只列这一路（遥控元件只列遥控，遥调元件只列遥调），见 scene_association.h。 */
    SignalPickerDialog(const arp::studio::StudioStore *store, const QList<PointTableKind> &kinds,
                       QWidget *parent = nullptr, ControlChannel channel = ControlChannel::Any);

    QTreeWidget *tree() const;
    /* 选中的点；没有选中点时返回 false。 */
    bool selected(PointTableKind *kind, qint64 *signalId) const;
    /* 自检用：选中某个点。 */
    bool selectPoint(PointTableKind kind, qint64 signalId);

private:
    void fill(const arp::studio::StudioStore *store, const QList<PointTableKind> &kinds,
              ControlChannel channel);
    void applyFilter();
    bool filterItem(QTreeWidgetItem *item, const QString &needle);

    QLineEdit *m_search;
    QTreeWidget *m_tree;
    QPushButton *m_ok;
};

}  // namespace canvas
}  // namespace arp

#endif
