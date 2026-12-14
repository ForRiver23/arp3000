#ifndef ARP_CLIENT_SLD_VIEW_H
#define ARP_CLIENT_SLD_VIEW_H

#include "arp/canvas/document.h"
#include "arp/canvas/element_info.h"
#include "arp/canvas/sign_badge_item.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_decision.h"
#include "arp/canvas/wiring_scene.h"

#include <QHash>
#include <QList>
#include <QPoint>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QWidget>
#include <QtGlobal>

#include <functional>

class QGraphicsObject;
class QGraphicsView;
class QMenu;
class QLabel;
class QPushButton;
class QTimer;
class QHideEvent;
class QResizeEvent;
class QShowEvent;

namespace arp {
namespace canvas {
class SldRefresher;
}
namespace client {

class ElementCard;

/* 运行态主接线图：复用 WiringView / WiringScene，只读展示，不含编辑侧栏。 */
class SldView : public QWidget {
    Q_OBJECT

public:
    explicit SldView(QWidget *parent = nullptr);

    /* 没接配置库时（开发、自检）用的内置样例画面。 */
    void loadSampleStation();
    /* 显示组态工具存进库的一幅画面（docs/ui/sld-runtime.md 第 8 节）：换场景、收起信息卡和框，
     * 通讯中断提示清零，等刷新器按新画面重新给。 */
    void showDocument(const arp::canvas::Document &document);
    /* 没有画面可显示（库里没有画面，或这幅画面没在组态工具里存过）：画面区只显示 message。 */
    void showEmpty(const QString &message);
    /* 画面区正显示的提示（showEmpty 给的），显示画面时为空。 */
    QString emptyNotice() const;
    int itemCount() const;
    const arp::canvas::Document &document() const;
    /* 刷新器给出的图元状态，画法见 docs/ui/sld-runtime.md 与 sld-style.md。 */
    void applyDisplayState(const arp::canvas::DisplayState &state);
    // 曲线元件的实时取样（刷新器的 chartSampled）。
    void applyChartSeries(const QString &elementId, const QList<arp::canvas::ChartSeries> &series,
                          qint64 endMs);
    /* 全局闪烁相位，500 ms 翻转。 */
    void setFlashPhase(bool on);
    /* 实时库连接状态：断开时在画面顶部显示「实时数据中断」。 */
    void setConnected(bool connected);
    /* 运行目录（信号描述、单位、厂站、间隔、设备），悬停信息卡用。 */
    void setPointNames(const arp::canvas::RuntimeCatalog &catalog);
    /* 刷新器：信息卡上的当前值、品质、时标取它最近一次的读数。不归本类所有，可为空。 */
    void setRefresher(const arp::canvas::SldRefresher *refresher);
    /* 按关联遥信找这个设备的未确认告警（运行程序按告警窗的数据给）。 */
    void setAlarmLookup(
        const std::function<QList<arp::canvas::ElementAlarmInfo>(const QList<qint64> &)> &lookup);
    /* 图元的悬停提示，自检用。运行画面不给提示，由信息卡显示。 */
    QString toolTipOf(const QString &elementId) const;
    /* 图元的信息卡内容；没有关联时 lines 为空，不弹卡。 */
    arp::canvas::ElementInfo describe(const QString &elementId) const;
    /* 立即弹出图元的信息卡，摆在 globalPos 旁边（悬停 0.5 s 后走这里）。没有关联时不弹，返回
     * false。 */
    bool showCardFor(const QString &elementId, const QPoint &globalPos);
    void hideCard();
    bool cardVisible() const;
    QString cardElement() const;
    /* 卡上的全部文字，自检用。 */
    QString cardText() const;
    /* 视口里这个位置下的图元（点在名称上算这个图元），没有时为空。 */
    QString elementAtViewPos(const QPoint &viewPos) const;
    /* 缩放与平移（用户 2026-11-17「主接线图运行界面需要支持鼠标拖动与滚轮缩放」）：滚轮以鼠标处为中心
     * 缩放，最小整图铺满、最大放大 kMaxZoom 倍；空白处按住左键、任意处按住中键拖动平移；空白处双击、
     * 右键「全图显示」回到整图。zoomAt 的 steps 是滚轮格数（正为放大）。 */
    void zoomAt(const QPoint &viewPos, double steps);
    void showWholeDiagram();
    /* 相对整图铺满的放大倍数，1 为整图。 */
    double zoomFactor() const;
    static const double kMaxZoom;
    /* 图元图形中心在视口里的位置（自检模拟鼠标用）；没有这个图元时为 (-1, -1)。 */
    QPoint viewPosOf(const QString &elementId) const;
    QWidget *canvasViewport() const;
    /* 封锁操作（sld-runtime 第 7 节）：能不能操作（值班员、维护登录后）。正常运行态主接线图只保留
     * 封锁与解除封锁，人工置数收敛到「调试工具 → 调试对点」。 */
    void setManualAllowed(bool allowed);
    /* 右键菜单：有关联的图元提供「封锁」「解除封锁」（不显示人工置数）；
     * 没有关联时返回 nullptr。菜单归调用方。按当前的人工状态决定哪几项能点。 */
    QMenu *buildManualMenu(const QString &elementId, QWidget *parent);
    /* 右键菜单里封锁操作之外的项（遥控、加入操作票）：弹出前由调用方往菜单里加。 */
    void setExtraMenu(const std::function<void(QMenu *, const QString &)> &extra);
    /* 画面空白处的右键菜单项（返回上一幅画面）：弹出前由调用方往菜单里加。 */
    void setBlankMenu(const std::function<void(QMenu *)> &blank);
    /* 图元的右键菜单：封锁操作的项加上 setExtraMenu 给的项；空白处是 setBlankMenu 给的项；
     * 都没有时返回 nullptr。菜单归调用方。 */
    QMenu *buildContextMenu(const QString &elementId, QWidget *parent);
    /* 图元关联的点现在的人工状态：0 没有、1 置数、2 封锁。 */
    int manualStateOf(const QString &elementId) const;
    /* 人工操作的说明（谁、什么时候起），信息卡上用；运行程序按 scada 的本机记录给。 */
    void setManualNoteLookup(
        const std::function<QString(const arp::canvas::ElementInfo &)> &lookup);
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
    /* 历史查询双击事件：框出绑到这个点的第一个图元（同「定位」的白框，闪两下）。没有图元用到这个点
     * 时返回空。 */
    QString locatePoint(bool digital, qint64 pointId);
    /* 历史查询双击操作记录：框出关联这个遥控（RTCONTROL.CTRLSIGNALID）的第一个图元（遥控、遥调按钮）。
     * 画面上没有直接关联它的图元时返回空（再由调用方按遥控关联的位置遥信找开关）。 */
    QString locateControl(qint64 ctrlId);
    /* 正在框出的图元（框闪完后为空），自检用。 */
    QString framedElement() const;

    /* 安全标示牌（sld-runtime 第 8.3 节）：各设备在挂的牌（按 CFGEQUIP.EQUIPID）。关联了设备的图元在
     * 图形右上角外侧画角标（闭锁类红底白字、提示类黄底黑字，同类多块写「禁合×2」），图形按挂牌画
     * 黄底块；信息卡列出各块。换画面后照样按设备找。 */
    void setEquipSigns(const QHash<qint64, QList<arp::canvas::ElementSignInfo> > &signs);
    /* 图元现在画的角标（自检用）。 */
    QList<arp::canvas::SignBadge> signBadgesOf(const QString &elementId) const;
    /* 图元关联的一次设备：图元的设备号，没有时取绑定点的设备号；都没有时为 0。 */
    qint64 equipOfElement(const QString &elementId) const;
    /* 图元在画面上的坐标（Element 的 x、y），挂牌写 SIGNDATA 用。 */
    QPointF elementPos(const QString &elementId) const;

    /* 模拟预演（sld-runtime 第 8.4 节）：画面顶部浮着一条「模拟预演态（未下发真实遥控）」提示条
     * （叠在画面上，进出预演时整图不跳），条上有倒计时和「恢复实时断面」按钮；关联了 YXSIGNALID 的
     * 开关按 setSimulatedPosition 给的位置画（不闪、不画通讯中断），实时刷新照收不画；
     * endSimulation 后按收到的最新实时状态恢复。换画面时模拟位置照样套到新画面。
     * 模拟预演态下右键菜单的遥控、封锁、挂牌、摘牌都不能点。 */
    void beginSimulation(const QString &title);
    void setSimulatedPosition(qint64 YXSIGNALID, bool closed);
    /* 模拟预演期间推演挂牌、摘牌项后的模拟角标快照；endSimulation 时自动恢复真实在挂牌。 */
    void setSimulatedEquipSigns(
        const QHash<qint64, QList<arp::canvas::ElementSignInfo> > &signs);
    /* 预演跑完了：holdMs 大于 0 时提示条倒数「N 秒后恢复实时断面」，小于 0 时一直留到值班员点
     * 「恢复实时断面」，0 时不倒数。result 是预演结论（「预演通过」），写在倒计时前面。 */
    void setSimulationHold(int holdMs, const QString &result = QString());
    void endSimulation();
    bool simulating() const { return m_simulating; }
    /* 提示条的标题；不在模拟预演态时为空。 */
    QString simulationNoticeText() const;
    /* 提示条上的倒计时一行（自检用）。 */
    QString simulationCountdownText() const;
    /* 模拟预演态下右键菜单里不能点的项写的原因。 */
    static QString simulationBlockedText();
    /* 「恢复实时断面」按钮（自检用）。 */
    QPushButton *simulationExitButton() const { return m_simulationExit; }
    /* 全站作用的标示牌（BANOBJECT 全站）在画面顶部的提示；没有时为空。 */
    QString siteSignNoticeText() const;
    /* 框出关联了这个设备的第一个图元（同「定位」，闪两下）；没有时返回空。 */
    QString locateEquip(qint64 EQUIPID);
    /* 图元现在画的显示状态（自检用）；没有时 elementId 为空。 */
    arp::canvas::DisplayState shownStateOf(const QString &elementId) const;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    /* 单击图元时发出（由场景的选择变化转出）。elementId 为空表示取消选择。画面跳转按钮不发它。 */
    void elementClicked(const QString &elementId);
    /* 单击画面跳转按钮（按钮的目标画面不为 0）：要换到 picId 这幅画面。 */
    void pictureRequested(qint64 picId);
    /* 单击连了系统量的控件（全站总复归、试音、清音、清闪）：function 是 arp::canvas::SystemFunction
     * 的值。只显示的两项（系统时间、遥控性质）不发。 */
    void systemFunctionRequested(int function);
    /* 右键菜单选了封锁操作：action 3 封锁、4 解除封锁。 */
    void manualRequested(const QString &elementId, int action, double value);
    /* 值班员点了提示条上的「恢复实时断面」：操作票窗口结束模拟预演。没人接时视图自己恢复。 */
    void simulationExitRequested();

private:
    void fitDiagram();
    void updateSignBadgeScale();
    /* 整图铺满视口时的比例。 */
    double fitScale() const;
    void updateInterruptBar();
    /* 视图滚到这个图元并框出来闪两下；返回图元编号，找不到时返回空。 */
    QString frameElement(const QString &id);
    void onFrameTick();
    void onHover(const QPoint &viewPos);
    void refreshCard();
    /* 场景的选择变化：画面跳转按钮发 pictureRequested，其余发 elementClicked。 */
    void onElementSelected(const QString &elementId);
    /* 换了画面以后的收尾：收卡、清框、清中断提示、重新铺满。 */
    void resetForNewPicture();
    /* 按 m_signs 给当前画面的图元画角标。 */
    void applySignBadges();
    /* 把模拟位置套到绑了这个遥信的图元上（先记下它的实时状态）。 */
    void applySimulatedPosition(qint64 YXSIGNALID, bool closed);
    void buildSimulationBar();
    /* 浮动提示条摆在画面区顶部、铺满宽度。 */
    void placeSimulationBar();
    void updateSimulationCountdown();
    void updateSiteSignBar();

    arp::canvas::Document m_document;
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
    // 悬停信息卡：鼠标停在同一个图元上 0.5 s 弹出，移开即收；开着时每秒按最新读数刷新。
    arp::canvas::RuntimeCatalog m_catalog;
    const arp::canvas::SldRefresher *m_refresher;
    std::function<QList<arp::canvas::ElementAlarmInfo>(const QList<qint64> &)> m_alarmLookup;
    ElementCard *m_card;
    QTimer *m_hoverTimer;
    QTimer *m_cardTimer;
    QString m_hoverId;
    QPoint m_hoverPos;
    bool m_manualAllowed;
    std::function<QString(const arp::canvas::ElementInfo &)> m_manualNoteLookup;
    std::function<void(QMenu *, const QString &)> m_extraMenu;
    std::function<void(QMenu *)> m_blankMenu;
    // 没有画面可显示时盖在画面区上的提示（库里没有画面、画面没存过）。
    QLabel *m_emptyNotice;
    // 平移：按下的位置（视口坐标），拖动过没有（拖过的松开不算点击）；放大过以后改窗口大小不复位。
    bool m_panning;
    bool m_panMoved;
    QPoint m_panFrom;
    bool m_zoomed;
    // 安全标示牌：设备号 → 在挂牌；模拟预演期间若有模拟挂摘牌，优先按 m_simSigns 渲染角标，退出预演自动恢复。
    QHash<qint64, QList<arp::canvas::ElementSignInfo> > m_signs;
    bool m_hasSimSigns = false;
    QHash<qint64, QList<arp::canvas::ElementSignInfo> > m_simSigns;
    // 模拟预演：浮动提示条（标题、倒计时、「恢复实时断面」）、各遥信的模拟位置；被模拟盖住的图元
    // 记下的最新实时状态（没有实时状态的另记）。m_simDeadline 是倒数到的时刻（毫秒），0 不倒数、
    // -1 留到手动恢复。
    QWidget *m_simulationBar;
    QLabel *m_simulationTitle;
    QLabel *m_simulationCountdown;
    QPushButton *m_simulationExit;
    QTimer *m_simulationTimer;
    qint64 m_simDeadline;
    QString m_simResult;
    // 全站作用的标示牌：画面顶部一条安全红提示。
    QLabel *m_siteSignBar;
    bool m_simulating;
    QHash<qint64, bool> m_simPositions;
    QHash<QString, arp::canvas::DisplayState> m_simSaved;
    QSet<QString> m_simWithoutState;
};

} // namespace client
} // namespace arp

#endif
