#ifndef ARP_CLIENT_SLD_VIEW_H
#define ARP_CLIENT_SLD_VIEW_H

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/sld_decision.h"
#include "arp/canvas/wiring_scene.h"

#include <QPointer>
#include <QStringList>
#include <QWidget>

class QGraphicsObject;
class QGraphicsView;
class QLabel;
class QPushButton;
class QTimer;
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
    /* 图元在画面上的图元项，自检用；没有时为 nullptr。 */
    arp::canvas::NodeGraphicsItem *nodeOf(const QString &elementId) const;
    bool offlineNoticeVisible() const;
    /* 本画面通讯中断的点数和图元（刷新器给）：连着实时库且有中断时，画面顶部显示
     * 「本画面 N 个点通讯中断」和「定位」按钮；全部恢复后收起。整库断链时只显示「实时数据中断」。
     */
    void setInterruption(int points, const QStringList &elements);
    bool interruptNoticeVisible() const;
    QString interruptNoticeText() const;
    /* 「定位」：跳到下一个通讯中断的图元，让它在视图里看得见，框出来闪两下。返回定位到的图元。 */
    QString locateNextInterrupted();
    /* 正在框出的图元（框闪完后为空），自检用。 */
    QString framedElement() const;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

signals:
    /* 单击图元时发出（由场景的选择变化转出）。elementId 为空表示取消选择。 */
    void elementClicked(const QString &elementId);

private:
    void fitDiagram();
    void updateInterruptBar();
    void onFrameTick();

    arp::canvas::CanvasDocument m_document;
    arp::canvas::WiringScene *m_scene;
    QGraphicsView *m_view;
    QLabel *m_offline;
    QWidget *m_interruptBar;
    QLabel *m_interruptText;
    QPushButton *m_locate;
    bool m_connected;
    int m_interruptedPoints;
    QStringList m_interruptedElements;
    int m_locateIndex;
    // 定位框是场景里的图元，场景重建时会被删掉，用 QPointer 跟着。
    QPointer<QGraphicsObject> m_frame;
    QString m_framedElement;
    QTimer *m_frameTimer;
    int m_frameTicks;
};

} // namespace client
} // namespace arp

#endif
