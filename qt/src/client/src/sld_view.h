#ifndef ARP_CLIENT_SLD_VIEW_H
#define ARP_CLIENT_SLD_VIEW_H

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/sld_decision.h"
#include "arp/canvas/wiring_scene.h"

#include <QWidget>

class QGraphicsView;

class QLabel;
class QResizeEvent;
class QShowEvent;

namespace arp {
namespace canvas {
struct RuntimeCatalog;
}
namespace client {

/* 运行态主接线图：复用 WiringCanvasView / WiringScene，只读展示，不含编辑侧栏。 */
class SldView : public QWidget {
    Q_OBJECT

public:
    explicit SldView(QWidget *parent = nullptr);

    void loadSampleStation();
    int itemCount() const;
    const arp::canvas::CanvasDocument &document() const;
    /* 刷新器给出的图元状态，画法见 docs/ui/sld-runtime.md 与 sld-style.md。 */
    void applyDisplayState(const arp::canvas::DisplayState &state);
    /* 全局闪烁相位，500 ms 翻转。 */
    void setFlashPhase(bool on);
    /* 实时库连接状态：断开时在画面顶部显示「实时数据中断」。 */
    void setConnected(bool connected);
    /* 运行目录里的遥信、遥测描述，鼠标停在图元上时显示。 */
    void setPointNames(const arp::canvas::RuntimeCatalog &catalog);
    /* 图元的悬停提示，自检用。 */
    QString toolTipOf(const QString &elementId) const;
    bool offlineNoticeVisible() const;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

signals:
    /* 单击图元时发出（由场景的选择变化转出）。elementId 为空表示取消选择。 */
    void elementClicked(const QString &elementId);

private:
    void fitDiagram();

    arp::canvas::CanvasDocument m_document;
    arp::canvas::WiringScene *m_scene;
    QGraphicsView *m_view;
    QLabel *m_offline;
};

} // namespace client
} // namespace arp

#endif
