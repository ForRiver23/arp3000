#include "sld_view.h"

#include "element_card.h"

#include "arp/canvas/control_action.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/name_label_item.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/shape_item.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"
#include "arp/ui/widgets.h"
#include "arp/wf/wf_convention.h"

#include <QApplication>
#include <QDateTime>
#include <QFont>
#include <QGraphicsObject>
#include <QGuiApplication>
#include <QHideEvent>
#include <QContextMenuEvent>
#include <QInputDialog>
#include <QMenu>
#include <QMouseEvent>
#include <QScreen>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QTransform>
#include <QPainter>
#include <QPalette>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShowEvent>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

namespace arp {
namespace client {

namespace {

/* 视口短边不到这么多像素时（窗口还没展开）不按它给挂牌角标定缩放。 */
const int kMinFitViewport = 160;

/* 悬停多久弹信息卡；卡开着时多久按最新读数刷新一次（与刷新器的缺省周期一致）。 */
const int kHoverDelayMs = 500;
const int kCardRefreshMs = 1000;

/* 「定位」的框：比白底块再大一圈的空心框。 */
class LocateFrame : public QGraphicsObject {
public:
    explicit LocateFrame(const QRectF &rect) : m_rect(rect) {}

    QRectF boundingRect() const override { return m_rect.adjusted(-4.0, -4.0, 4.0, 4.0); }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option,
               QWidget *widget) override {
        Q_UNUSED(option);
        Q_UNUSED(widget);
        QPen pen(arp::ui::SymbolColors::locateFrame(), 3.0);
        pen.setCosmetic(true);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(m_rect);
    }

private:
    QRectF m_rect;
};

}  // namespace

SldView::SldView(QWidget *parent)
    : QWidget(parent),
      m_scene(new arp::canvas::WiringScene(this)),
      m_view(new QGraphicsView(this)),
      m_offline(new QLabel(tr("实时数据中断"), this)),
      m_interruptBar(new QWidget(this)),
      m_interruptText(new QLabel(m_interruptBar)),
      m_locate(new QPushButton(tr("定位"), m_interruptBar)),
      m_connected(true),
      m_interruptedPoints(0),
      m_locateIndex(-1),
      m_frameTimer(new QTimer(this)),
      m_frameTicks(0),
      m_refresher(nullptr),
      m_card(new ElementCard(this)),
      m_hoverTimer(new QTimer(this)),
      m_cardTimer(new QTimer(this)),
      m_manualAllowed(false),
      m_emptyNotice(new QLabel(this)),
      m_panning(false),
      m_panMoved(false),
      m_zoomed(false),
      m_simulationBar(nullptr),
      m_simulationTitle(nullptr),
      m_simulationCountdown(nullptr),
      m_simulationExit(nullptr),
      m_simulationTimer(new QTimer(this)),
      m_simDeadline(0),
      m_siteSignBar(new QLabel(this)),
      m_simulating(false) {
    setObjectName(QStringLiteral("sld.view"));
    connect(m_scene, &arp::canvas::WiringScene::elementSelectionChanged, this,
            &SldView::onElementSelected);
    m_view->setObjectName(QStringLiteral("sld.canvas"));
    m_view->setScene(m_scene);
    m_view->setRenderHint(QPainter::Antialiasing, true);
    m_view->setRenderHint(QPainter::TextAntialiasing, true);
    m_view->setAcceptDrops(false);
    m_view->setDragMode(QGraphicsView::NoDrag);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // 画面四周留出的空白也是黑色（sld-style 第 1 节：居中留黑边）。
    m_view->setBackgroundBrush(QBrush(arp::ui::SymbolColors::runtimeBackground()));
    m_view->setFrameShape(QFrame::NoFrame);
    m_scene->setRuntimeLook(true);

    // 断链提示：红底白字，放在画面顶部，正常时隐藏（sld-runtime 第 2 节）。
    m_offline->setObjectName(QStringLiteral("sld.offline"));
    m_offline->setAlignment(Qt::AlignCenter);
    m_offline->setAutoFillBackground(true);
    QPalette offlinePalette = m_offline->palette();
    offlinePalette.setColor(QPalette::Window, arp::ui::SymbolColors::linkLost());
    offlinePalette.setColor(QPalette::WindowText, arp::ui::SymbolColors::linkLostText());
    m_offline->setPalette(offlinePalette);
    QFont offlineFont = m_offline->font();
    offlineFont.setPointSize(16);
    offlineFont.setBold(true);
    m_offline->setFont(offlineFont);
    m_offline->setContentsMargins(0, 4, 0, 4);
    m_offline->hide();

    // 部分点通讯中断：画面顶部一条提示，状态色用「通讯中断」，旁边「定位」按钮（sld-runtime 第 2
    // 节）。
    m_interruptBar->setObjectName(QStringLiteral("sld.interrupt"));
    m_interruptText->setObjectName(QStringLiteral("sld.interruptText"));
    m_locate->setObjectName(QStringLiteral("sld.locate"));
    m_locate->setToolTip(tr("跳到下一个通讯中断的图元"));
    m_interruptBar->setAutoFillBackground(true);
    arp::ui::StatusColors::apply(m_interruptBar, arp::ui::StatusTone::CommBreak, true);
    QFont noticeFont = m_interruptText->font();
    noticeFont.setBold(true);
    m_interruptText->setFont(noticeFont);
    const int gap = arp::ui::Metrics::gap();
    QHBoxLayout *bar = new QHBoxLayout(m_interruptBar);
    bar->setContentsMargins(gap * 2, gap, gap * 2, gap);
    bar->setSpacing(gap * 2);
    bar->addStretch(1);
    bar->addWidget(m_interruptText);
    bar->addWidget(m_locate);
    bar->addStretch(1);
    m_interruptBar->hide();
    connect(m_locate, &QPushButton::clicked, this, [this]() { locateNextInterrupted(); });
    m_frameTimer->setInterval(250);
    connect(m_frameTimer, &QTimer::timeout, this, [this]() { onFrameTick(); });

    buildSimulationBar();

    // 全站作用的标示牌（CFGSIGNMODEL.BANOBJECT 全站）：只挂在一台设备上，却闭锁全站，画面顶部
    // 一条安全红底白字提示（sld-runtime 第 8.3 节）。
    m_siteSignBar->setObjectName(QStringLiteral("sld.siteSigns"));
    m_siteSignBar->setAlignment(Qt::AlignCenter);
    m_siteSignBar->setWordWrap(true);
    m_siteSignBar->setAutoFillBackground(true);
    QPalette sitePalette = m_siteSignBar->palette();
    sitePalette.setColor(QPalette::Window, arp::ui::SymbolColors::signBan());
    sitePalette.setColor(QPalette::WindowText, arp::ui::SymbolColors::signBanText());
    m_siteSignBar->setPalette(sitePalette);
    QFont siteFont = m_siteSignBar->font();
    siteFont.setBold(true);
    m_siteSignBar->setFont(siteFont);
    m_siteSignBar->setContentsMargins(gap * 2, gap, gap * 2, gap);
    m_siteSignBar->hide();

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_offline);
    layout->addWidget(m_interruptBar);
    layout->addWidget(m_siteSignBar);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_emptyNotice, 1);

    // 没有画面可显示时：黑底上居中一行浅色字，与画面留边同色，不弹框打断值班。
    m_emptyNotice->setObjectName(QStringLiteral("sld.emptyNotice"));
    m_emptyNotice->setAlignment(Qt::AlignCenter);
    m_emptyNotice->setWordWrap(true);
    m_emptyNotice->setAutoFillBackground(true);
    QPalette emptyPalette = m_emptyNotice->palette();
    emptyPalette.setColor(QPalette::Window, arp::ui::SymbolColors::runtimeBackground());
    emptyPalette.setColor(QPalette::WindowText, arp::ui::SymbolColors::runtimeNoticeText());
    m_emptyNotice->setPalette(emptyPalette);
    QFont emptyFont = m_emptyNotice->font();
    emptyFont.setPointSize(16);
    m_emptyNotice->setFont(emptyFont);
    m_emptyNotice->hide();

    // 悬停信息卡（sld-runtime 第 6 节）：截图时不上屏。
    if (QApplication::instance()->property("arp.client.snap").toBool()) {
        m_card->setAttribute(Qt::WA_DontShowOnScreen, true);
    }
    m_card->hide();
    m_view->viewport()->setMouseTracking(true);
    m_view->viewport()->installEventFilter(this);
    m_hoverTimer->setSingleShot(true);
    m_hoverTimer->setInterval(kHoverDelayMs);
    connect(m_hoverTimer, &QTimer::timeout, this,
            [this]() { showCardFor(m_hoverId, m_view->viewport()->mapToGlobal(m_hoverPos)); });
    m_cardTimer->setInterval(kCardRefreshMs);
    connect(m_cardTimer, &QTimer::timeout, this, [this]() { refreshCard(); });
    loadSampleStation();
}

/* 模拟预演态提示条（sld-runtime 第 8.4 节）：浮在画面区顶部（不占布局，进出预演整图不跳），紫底
 * 白字粗体，与合红分绿、检修黄、通讯中断白、断链红都分得开；左边标题，中间倒计时，右边
 * 「恢复实时断面」。只在预演期间显示。 */
void SldView::buildSimulationBar() {
    const int gap = arp::ui::Metrics::gap();
    m_simulationBar = new QWidget(m_view);
    m_simulationBar->setObjectName(QStringLiteral("sld.simulation"));
    m_simulationBar->setAutoFillBackground(true);
    QPalette palette = m_simulationBar->palette();
    palette.setColor(QPalette::Window, arp::ui::SymbolColors::simulationBar());
    palette.setColor(QPalette::WindowText, arp::ui::SymbolColors::simulationText());
    m_simulationBar->setPalette(palette);
    m_simulationTitle = new QLabel(m_simulationBar);
    m_simulationTitle->setObjectName(QStringLiteral("sld.simulationTitle"));
    m_simulationTitle->setWordWrap(true);
    QFont titleFont = m_simulationTitle->font();
    titleFont.setPointSize(16);
    titleFont.setBold(true);
    m_simulationTitle->setFont(titleFont);
    m_simulationCountdown = new QLabel(m_simulationBar);
    m_simulationCountdown->setObjectName(QStringLiteral("sld.simulationCountdown"));
    QFont countFont = m_simulationCountdown->font();
    countFont.setBold(true);
    m_simulationCountdown->setFont(countFont);
    m_simulationExit = new arp::ui::CommandButton(tr("恢复实时断面"), arp::ui::CommandRole::Primary,
                                                  m_simulationBar);
    m_simulationExit->setObjectName(QStringLiteral("sld.simulationExit"));
    m_simulationExit->setAutoDefault(false);
    m_simulationExit->setToolTip(tr("结束模拟预演，主接线图马上按实时断面显示"));
    QHBoxLayout *row = new QHBoxLayout(m_simulationBar);
    row->setContentsMargins(gap * 3, gap, gap * 3, gap);
    row->setSpacing(gap * 3);
    row->addWidget(m_simulationTitle, 1);
    row->addWidget(m_simulationCountdown);
    row->addWidget(m_simulationExit);
    m_simulationBar->hide();
    m_simulationTimer->setInterval(1000);
    connect(m_simulationTimer, &QTimer::timeout, this, [this]() { updateSimulationCountdown(); });
    connect(m_simulationExit, &QPushButton::clicked, this, [this]() {
        emit simulationExitRequested();
        // 没有操作票窗口接（自检、单独用视图）时自己恢复。
        if (m_simulating) {
            endSimulation();
        }
    });
}

void SldView::placeSimulationBar() {
    if (m_simulationBar == nullptr) {
        return;
    }
    const int height = m_simulationBar->heightForWidth(m_view->width());
    m_simulationBar->setGeometry(0, 0, m_view->width(),
                                 qMax(height, m_simulationBar->sizeHint().height()));
    m_simulationBar->raise();
}

void SldView::updateSimulationCountdown() {
    if (!m_simulating) {
        m_simulationTimer->stop();
        m_simulationCountdown->clear();
        return;
    }
    QString text;
    if (m_simDeadline < 0) {
        text = tr("保持到手动恢复");
        m_simulationTimer->stop();
    } else if (m_simDeadline == 0) {
        text = m_simResult.isEmpty() ? tr("预演进行中…") : QString();
    } else {
        const qint64 left = m_simDeadline - QDateTime::currentMSecsSinceEpoch();
        const qint64 seconds = qMax<qint64>(0, (left + 999) / 1000);
        text = tr("%1 秒后恢复实时").arg(seconds);
    }
    m_simulationCountdown->setText(m_simResult.isEmpty() || text.isEmpty()
                                       ? m_simResult + text
                                       : tr("%1 · %2").arg(m_simResult, text));
    placeSimulationBar();
}

void SldView::loadSampleStation()
{
    arp::canvas::MockCanvasData::fillSampleDocument(&m_document);
    m_scene->setDocument(&m_document);
    const QMap<QString, arp::symbols::SymbolState> states =
        arp::canvas::MockCanvasData::sampleElementStates(m_document.sceneData());
    for (QMap<QString, arp::symbols::SymbolState>::const_iterator it = states.constBegin();
         it != states.constEnd(); ++it) {
        m_scene->setElementState(it.key(), it.value());
    }
    applySignBadges();
}

void SldView::showDocument(const arp::canvas::CanvasDocument &document)
{
    m_document = document;
    m_scene->setDocument(&m_document);
    m_emptyNotice->hide();
    m_emptyNotice->clear();
    m_view->show();
    resetForNewPicture();
    applySignBadges();
}

void SldView::showEmpty(const QString &message)
{
    m_document = arp::canvas::CanvasDocument();
    m_scene->setDocument(&m_document);
    m_view->hide();
    m_emptyNotice->setText(message);
    m_emptyNotice->show();
    resetForNewPicture();
}

QString SldView::emptyNotice() const
{
    return m_emptyNotice->isHidden() ? QString() : m_emptyNotice->text();
}

/* 换画面后旧画面的信息卡、定位框、中断提示都不再对得上，一并收掉；刷新器按新画面重新给中断点数。 */
void SldView::resetForNewPicture()
{
    hideCard();
    m_hoverTimer->stop();
    m_hoverId.clear();
    m_frameTimer->stop();
    if (m_frame) {
        delete m_frame.data();
    }
    m_framedElement.clear();
    m_interruptedPoints = 0;
    m_interruptedElements.clear();
    m_locateIndex = -1;
    updateInterruptBar();
    fitDiagram();
    // 场景重建了，旧画面上被模拟盖住的图元都没了；模拟位置按遥信套到新画面上。
    m_simSaved.clear();
    m_simWithoutState.clear();
    if (m_simulating) {
        for (QHash<qint64, bool>::const_iterator it = m_simPositions.constBegin();
             it != m_simPositions.constEnd(); ++it) {
            applySimulatedPosition(it.key(), it.value());
        }
    }
}

void SldView::onElementSelected(const QString &elementId)
{
    const QList<arp::canvas::CanvasElement> &elements = m_document.sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        const arp::canvas::CanvasElement &element = elements.at(i);
        if (element.id != elementId) {
            continue;
        }
        // 控件的动态数据连接（用户 2026-11-17，NS3000「动态数据连接」）：画面跳转或系统量。
        const arp::canvas::ControlLink link = arp::canvas::controlLinkOf(element);
        if (link == arp::canvas::ControlLink::Picture && element.style.targetPicId > 0) {
            emit pictureRequested(element.style.targetPicId);
            return;
        }
        if (link == arp::canvas::ControlLink::System) {
            const arp::canvas::SystemFunction function = arp::canvas::systemFunctionOf(element);
            if (!arp::canvas::systemFunctionShowsText(function)) {
                emit systemFunctionRequested(static_cast<int>(function));
            }
            return;
        }
        break;
    }
    emit elementClicked(elementId);
}

int SldView::itemCount() const
{
    return m_scene != nullptr ? m_scene->items().size() : 0;
}

const arp::canvas::CanvasDocument &SldView::document() const
{
    return m_document;
}

void SldView::setFlashPhase(bool on)
{
    m_scene->setFlashPhase(on);
}

void SldView::setConnected(bool connected)
{
    m_connected = connected;
    m_offline->setVisible(!connected);
    updateInterruptBar();
}

void SldView::setInterruption(int points, const QStringList &elements) {
    m_interruptedPoints = points;
    m_interruptedElements = elements;
    if (m_locateIndex >= elements.size()) {
        m_locateIndex = -1;
    }
    updateInterruptBar();
}

/* 整库断链时只显示「实时数据中断」；连着库且有点中断时显示点数和「定位」；全部恢复后收起。 */
void SldView::updateInterruptBar() {
    const bool show = m_connected && m_interruptedPoints > 0;
    m_interruptText->setText(tr("本画面 %1 个点通讯中断").arg(m_interruptedPoints));
    m_locate->setEnabled(!m_interruptedElements.isEmpty());
    m_interruptBar->setVisible(show);
}

bool SldView::interruptNoticeVisible() const { return !m_interruptBar->isHidden(); }

QString SldView::interruptNoticeText() const { return m_interruptText->text(); }

QString SldView::locateNextInterrupted() {
    if (m_interruptedElements.isEmpty()) {
        return QString();
    }
    m_locateIndex = (m_locateIndex + 1) % m_interruptedElements.size();
    return frameElement(m_interruptedElements.at(m_locateIndex));
}

QString SldView::locatePoint(bool digital, qint64 pointId) {
    QStringList elements =
        m_refresher != nullptr ? m_refresher->elementsOfPoint(digital, pointId) : QStringList();
    // 没接刷新器（自检、刚换画面）时按画面的绑定找。
    const arp::canvas::PointTableKind kind =
        digital ? arp::canvas::PointTableKind::RtDigital : arp::canvas::PointTableKind::RtAnalog;
    const QList<arp::canvas::CanvasElement> &all = m_document.sceneData().elements();
    for (int i = 0; elements.isEmpty() && i < all.size(); ++i) {
        const arp::canvas::PointBinding *binding =
            m_document.sceneData().bindingForElement(all.at(i).id);
        if (binding != nullptr && binding->tableKind == kind && binding->signalId == pointId) {
            elements << all.at(i).id;
        }
    }
    return elements.isEmpty() ? QString() : frameElement(elements.first());
}

QString SldView::locateControl(qint64 ctrlId) {
    const QList<arp::canvas::CanvasElement> &all = m_document.sceneData().elements();
    for (int i = 0; ctrlId > 0 && i < all.size(); ++i) {
        const arp::canvas::PointBinding *binding =
            m_document.sceneData().bindingForElement(all.at(i).id);
        if (binding != nullptr && binding->tableKind == arp::canvas::PointTableKind::RtControl &&
            binding->signalId == ctrlId) {
            return frameElement(all.at(i).id);
        }
    }
    return QString();
}

QString SldView::locateEquip(qint64 EQUIPID) {
    const QList<arp::canvas::CanvasElement> &all = m_document.sceneData().elements();
    for (int i = 0; EQUIPID > 0 && i < all.size(); ++i) {
        if (equipOfElement(all.at(i).id) == EQUIPID) {
            return frameElement(all.at(i).id);
        }
    }
    return QString();
}

QString SldView::frameElement(const QString &id) {
    QRectF target;
    const QList<QGraphicsItem *> all = m_scene->items();
    for (int i = 0; i < all.size(); ++i) {
        const arp::canvas::NodeGraphicsItem *node =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(all.at(i));
        if (node != nullptr && node->elementId() == id) {
            target = node->mapRectToScene(node->symbolRect());
        }
    }
    if (target.isNull()) {
        if (const arp::canvas::ShapeItem *shape = m_scene->runtimeShape(id)) {
            target = shape->mapRectToScene(shape->body());
        }
    }
    if (target.isNull()) {
        return QString();
    }
    // 看得见：整幅铺满时本来就在视图里；放大看局部时滚过去。框比白底块再大一圈，闪两下（亮灭各两次）。
    m_view->ensureVisible(target, 40, 40);
    delete m_frame.data();
    m_frame = new LocateFrame(target.adjusted(-10.0, -10.0, 10.0, 10.0));
    m_frame->setZValue(1.0e9);
    m_scene->addItem(m_frame);
    m_framedElement = id;
    m_frameTicks = 0;
    m_frameTimer->start();
    return id;
}

QString SldView::framedElement() const { return m_framedElement; }

void SldView::onFrameTick() {
    ++m_frameTicks;
    if (m_frameTicks >= 4 || m_frame.isNull()) {
        m_frameTimer->stop();
        delete m_frame.data();
        m_framedElement.clear();
        return;
    }
    m_frame->setVisible(m_frameTicks % 2 == 0);
}

void SldView::setPointNames(const arp::canvas::RuntimeCatalog &catalog) {
    m_catalog = catalog;
    m_scene->setPointNames(arp::canvas::PointTableKind::RtDigital, catalog.digitalNames);
    m_scene->setPointNames(arp::canvas::PointTableKind::RtAnalog, catalog.analogNames);
    // 信号表格里描述、单位留空的行按点表显示（用户 2026-11-23）。
    m_scene->setAnalogUnits(catalog.analogUnits);
}

void SldView::setRefresher(const arp::canvas::SldRefresher *refresher) { m_refresher = refresher; }

void SldView::setAlarmLookup(
    const std::function<QList<arp::canvas::ElementAlarmInfo>(const QList<qint64> &)> &lookup) {
    m_alarmLookup = lookup;
}

arp::canvas::ElementInfo SldView::describe(const QString &elementId) const {
    arp::canvas::ElementInfo info =
        arp::canvas::describeElement(m_document.sceneData(), m_catalog, m_refresher, elementId);
    if (info.equipId > 0) {
        info.signs = m_signs.value(info.equipId);
        info.tagged = info.tagged || !info.signs.isEmpty();
    }
    if (!info.lines.isEmpty() && m_alarmLookup) {
        info.alarms = m_alarmLookup(info.digitalIds);
    }
    if (!info.lines.isEmpty() && m_manualNoteLookup) {
        info.manualNote = m_manualNoteLookup(info);
    }
    return info;
}

QString SldView::elementAtViewPos(const QPoint &viewPos) const {
    const QList<QGraphicsItem *> hits = m_view->items(viewPos);
    for (int i = 0; i < hits.size(); ++i) {
        // 角标不收鼠标，但停在角标上看的是这个设备的牌：信息卡认它的图元。
        if (const arp::canvas::SignBadgeItem *badge =
                dynamic_cast<arp::canvas::SignBadgeItem *>(hits.at(i))) {
            return badge->elementId();
        }
        if (const arp::canvas::NodeGraphicsItem *node =
                dynamic_cast<arp::canvas::NodeGraphicsItem *>(hits.at(i))) {
            return node->elementId();
        }
        if (const arp::canvas::NameLabelItem *label =
                dynamic_cast<arp::canvas::NameLabelItem *>(hits.at(i))) {
            return label->elementId();
        }
        if (const arp::canvas::ShapeItem *shape =
                dynamic_cast<arp::canvas::ShapeItem *>(hits.at(i))) {
            if (arp::canvas::shapeKindOf(shape->element()) == QLatin1String("analog")) {
                return shape->elementId();
            }
        }
    }
    return QString();
}

QPoint SldView::viewPosOf(const QString &elementId) const {
    const arp::canvas::NodeGraphicsItem *node = nodeOf(elementId);
    if (node != nullptr) {
        return m_view->mapFromScene(node->sceneSymbolRect().center());
    }
    // 基本图形（控件、文字……）在运行画面上不是图元，按它自己的范围。
    const arp::canvas::ShapeItem *shape = m_scene->runtimeShape(elementId);
    return shape != nullptr ? m_view->mapFromScene(shape->mapRectToScene(shape->body()).center())
                            : QPoint(-1, -1);
}

void SldView::setManualAllowed(bool allowed) { m_manualAllowed = allowed; }

void SldView::setCurrentValueLookup(const std::function<bool(const QString &, double *)> &lookup) {
    m_currentValue = lookup;
}

void SldView::setManualNoteLookup(
    const std::function<QString(const arp::canvas::ElementInfo &)> &lookup) {
    m_manualNoteLookup = lookup;
}

int SldView::manualStateOf(const QString &elementId) const {
    const arp::canvas::NodeGraphicsItem *node = nodeOf(elementId);
    if (node != nullptr) {
        return node->hasDisplayState() ? node->displayState().manual : 0;
    }
    const arp::canvas::ShapeItem *shape = m_scene->runtimeShape(elementId);
    return shape != nullptr && shape->hasDisplayState() ? shape->displayState().manual : 0;
}

QMenu *SldView::buildManualMenu(const QString &elementId, QWidget *parent) {
    arp::canvas::ElementBinding binding;
    if (elementId.isEmpty() || m_refresher == nullptr ||
        !m_refresher->bindingOf(elementId, &binding) ||
        binding.kind == arp::canvas::RuntimeKind::Unbound ||
        binding.kind == arp::canvas::RuntimeKind::Chart ||
        binding.kind == arp::canvas::RuntimeKind::DualNet ||
        binding.kind == arp::canvas::RuntimeKind::Gauge ||
        binding.kind == arp::canvas::RuntimeKind::Table) {
        // 信号表格（用户 2026-11-23）一个图元多个点，人工置数、封锁到点表里对单个点做。
        return nullptr;
    }
    const bool isSwitch = binding.kind == arp::canvas::RuntimeKind::Switch;
    const bool analog = binding.kind == arp::canvas::RuntimeKind::Telemetry;
    const int state = manualStateOf(elementId);
    QMenu *menu = new QMenu(parent);
    menu->setObjectName(QStringLiteral("sld.manualMenu"));
    // 模拟预演态：图上画的是模拟位置，不许按它人工置数、封锁（菜单项全部置灰，写明原因）。
    const bool usable = m_manualAllowed && !m_simulating;
    if (m_simulating) {
        QAction *hint = menu->addAction(simulationBlockedText());
        hint->setObjectName(QStringLiteral("sld.simulationHint"));
        hint->setEnabled(false);
        menu->addSeparator();
    } else if (!m_manualAllowed) {
        QAction *hint = menu->addAction(tr("人工置数、封锁要先用值班员或维护用户登录"));
        hint->setEnabled(false);
        menu->addSeparator();
    }
    const auto add = [this, menu, elementId, usable](const QString &text, const char *name,
                                                     int action, double value,
                                                     bool enabled) -> QAction * {
        QAction *item = menu->addAction(text);
        item->setObjectName(QLatin1String(name));
        item->setEnabled(enabled && usable);
        connect(item, &QAction::triggered, this, [this, elementId, action, value]() {
            emit manualRequested(elementId, action, value);
        });
        return item;
    };
    if (isSwitch) {
        add(tr("置合"), "manual.close", 1, 1.0, state != 2);
        add(tr("置分"), "manual.open", 1, 0.0, state != 2);
    }
    QAction *set = menu->addAction(tr("人工置数…"));
    set->setObjectName(QStringLiteral("manual.set"));
    set->setEnabled(state != 2 && usable);
    connect(set, &QAction::triggered, this, [this, elementId, analog]() {
        bool ok = false;
        double value = 0.0;
        const QString title = tr("人工置数");
        // 缺省填现在的值（与点表页的人工置数一致）：直接回车不会把点置成 0 或「合」。
        double current = 0.0;
        const bool known = m_currentValue && m_currentValue(elementId, &current);
        if (analog) {
            value = QInputDialog::getDouble(this, title, tr("置数值："), known ? current : 0.0, -1.0e9,
                                            1.0e9, 3, &ok);
        } else {
            const QStringList choices = QStringList()
                                        << tr("0（分 / 复归）") << tr("1（合 / 动作）")
                                        << tr("2（不定）") << tr("3（无效）");
            const int now = known ? qRound(current) : 0;
            const QString picked = QInputDialog::getItem(this, title, tr("置数值："), choices,
                                                         now >= 0 && now < choices.size() ? now : 0,
                                                         false, &ok);
            value = choices.indexOf(picked);
        }
        if (ok) {
            emit manualRequested(elementId, 1, value);
        }
    });
    add(tr("取消置数"), "manual.cancel", 2, 0.0, state == 1);
    menu->addSeparator();
    add(tr("封锁"), "manual.block", 3, 0.0, state == 0);
    add(tr("解除封锁"), "manual.unblock", 4, 0.0, state == 2);
    return menu;
}

void SldView::setExtraMenu(const std::function<void(QMenu *, const QString &)> &extra) {
    m_extraMenu = extra;
}

void SldView::setBlankMenu(const std::function<void(QMenu *)> &blank) { m_blankMenu = blank; }

QMenu *SldView::buildContextMenu(const QString &elementId, QWidget *parent) {
    if (elementId.isEmpty()) {
        QMenu *blank = new QMenu(parent);
        blank->setObjectName(QStringLiteral("sld.blankMenu"));
        // 放大看局部时，空白处右键可以回到整图。
        if (m_zoomed) {
            QAction *whole = blank->addAction(tr("全图显示"));
            whole->setObjectName(QStringLiteral("sld.wholeDiagram"));
            connect(whole, &QAction::triggered, this, [this]() { fitDiagram(); });
        }
        if (m_blankMenu) {
            m_blankMenu(blank);
        }
        if (blank->actions().isEmpty()) {
            delete blank;
            return nullptr;
        }
        return blank;
    }
    QMenu *menu = buildManualMenu(elementId, parent);
    if (!m_extraMenu) {
        return menu;
    }
    if (menu == nullptr) {
        menu = new QMenu(parent);
        menu->setObjectName(QStringLiteral("sld.contextMenu"));
    }
    m_extraMenu(menu, elementId);
    if (menu->actions().isEmpty()) {
        delete menu;
        return nullptr;
    }
    return menu;
}

QWidget *SldView::canvasViewport() const { return m_view->viewport(); }

/* 卡摆在鼠标右下方，放不下时翻到左边、上边，不出屏幕。 */
bool SldView::showCardFor(const QString &elementId, const QPoint &globalPos) {
    const arp::canvas::ElementInfo info = describe(elementId);
    if (info.lines.isEmpty() && info.signs.isEmpty()) {
        hideCard();
        return false;
    }
    m_card->setInfo(info);
    const QSize size = m_card->sizeHint();
    const int offset = fontMetrics().height();
    QPoint at = globalPos + QPoint(offset, offset);
    const QScreen *screen = QGuiApplication::screenAt(globalPos);
    const QRect area = screen != nullptr ? screen->availableGeometry()
                                         : QRect(mapToGlobal(QPoint(0, 0)), this->size());
    if (at.x() + size.width() > area.right()) {
        at.setX(globalPos.x() - offset - size.width());
    }
    if (at.y() + size.height() > area.bottom()) {
        at.setY(globalPos.y() - offset - size.height());
    }
    at.setX(qMax(area.left(), at.x()));
    at.setY(qMax(area.top(), at.y()));
    m_card->resize(size);
    m_card->move(at);
    m_card->show();
    m_cardTimer->start();
    return true;
}

void SldView::hideCard() {
    m_cardTimer->stop();
    m_card->hide();
}

bool SldView::cardVisible() const { return m_card->isVisible(); }

QString SldView::cardElement() const {
    return m_card->isVisible() ? m_card->elementId() : QString();
}

QString SldView::cardText() const { return m_card->plainText(); }

/* 卡开着时按最新读数重填（品质、值、告警变了跟着变）；关联没了就收起。 */
void SldView::refreshCard() {
    if (!m_card->isVisible()) {
        m_cardTimer->stop();
        return;
    }
    const arp::canvas::ElementInfo info = describe(m_card->elementId());
    if (info.lines.isEmpty() && info.signs.isEmpty()) {
        hideCard();
        return;
    }
    m_card->setInfo(info);
    m_card->resize(m_card->sizeHint());
}

/* 鼠标换到另一个图元（或空白处）时先收起卡，在同一个图元上停 0.5 s 再弹。 */
void SldView::onHover(const QPoint &viewPos) {
    const QString id = elementAtViewPos(viewPos);
    if (id == m_hoverId) {
        return;
    }
    m_hoverId = id;
    m_hoverPos = viewPos;
    hideCard();
    m_hoverTimer->stop();
    if (!id.isEmpty()) {
        m_hoverTimer->start();
    }
}

bool SldView::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_view->viewport()) {
        switch (event->type()) {
            case QEvent::Wheel: {
                const QWheelEvent *wheel = static_cast<QWheelEvent *>(event);
                hideCard();
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
                const QPoint at = wheel->position().toPoint();
#else
                const QPoint at = wheel->pos();
#endif
                zoomAt(at, wheel->angleDelta().y() / 120.0);
                return true;
            }
            case QEvent::MouseButtonDblClick: {
                const QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
                if (mouse->button() == Qt::LeftButton && elementAtViewPos(mouse->pos()).isEmpty()) {
                    fitDiagram();
                    return true;
                }
                break;
            }
            case QEvent::MouseMove: {
                const QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
                if (m_panning) {
                    const QPoint delta = mouse->pos() - m_panFrom;
                    if (m_panMoved || delta.manhattanLength() >= QApplication::startDragDistance()) {
                        m_panMoved = true;
                        m_view->viewport()->setCursor(Qt::ClosedHandCursor);
                        m_view->horizontalScrollBar()->setValue(m_view->horizontalScrollBar()->value() - delta.x());
                        m_view->verticalScrollBar()->setValue(m_view->verticalScrollBar()->value() - delta.y());
                        m_panFrom = mouse->pos();
                    }
                    return true;
                }
                onHover(mouse->pos());
                break;
            }
            case QEvent::MouseButtonRelease:
                if (m_panning) {
                    const bool moved = m_panMoved;
                    m_panning = false;
                    m_panMoved = false;
                    m_view->viewport()->unsetCursor();
                    // 拖过的松开不当点击；没拖动的照常交给画面（点击确认、点空白）。
                    if (moved) {
                        return true;
                    }
                }
                break;
            case QEvent::ContextMenu: {
                hideCard();
                const QContextMenuEvent *menuEvent = static_cast<QContextMenuEvent *>(event);
                QMenu *menu = buildContextMenu(elementAtViewPos(menuEvent->pos()), this);
                if (menu != nullptr) {
                    menu->setAttribute(Qt::WA_DeleteOnClose, true);
                    menu->popup(menuEvent->globalPos());
                }
                return true;
            }
            case QEvent::MouseButtonPress: {
                m_hoverTimer->stop();
                m_hoverId.clear();
                hideCard();
                const QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
                const bool blank = elementAtViewPos(mouse->pos()).isEmpty();
                if (mouse->button() == Qt::MiddleButton ||
                    (mouse->button() == Qt::LeftButton && blank)) {
                    m_panning = true;
                    m_panMoved = false;
                    m_panFrom = mouse->pos();
                    if (mouse->button() == Qt::MiddleButton) {
                        return true;
                    }
                }
                break;
            }
            case QEvent::Leave:
                m_hoverTimer->stop();
                m_hoverId.clear();
                hideCard();
                break;
            default:
                break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void SldView::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    m_hoverTimer->stop();
    m_hoverId.clear();
    hideCard();
}

arp::canvas::NodeGraphicsItem *SldView::nodeOf(const QString &elementId) const {
    const QList<QGraphicsItem *> all = m_scene->items();
    for (int i = 0; i < all.size(); ++i) {
        arp::canvas::NodeGraphicsItem *node =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(all.at(i));
        if (node != nullptr && node->elementId() == elementId) {
            return node;
        }
    }
    return nullptr;
}

QString SldView::toolTipOf(const QString &elementId) const {
    const QList<QGraphicsItem *> all = m_scene->items();
    for (int i = 0; i < all.size(); ++i) {
        const arp::canvas::NodeGraphicsItem *node =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(all.at(i));
        if (node != nullptr && node->elementId() == elementId) {
            return node->toolTip();
        }
    }
    return QString();
}

bool SldView::offlineNoticeVisible() const
{
    return !m_offline->isHidden();
}

void SldView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    placeSimulationBar();
    // 放大看局部时改窗口大小不复位；否则整图跟着铺满。
    if (!m_zoomed) {
        fitDiagram();
    }
}

void SldView::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    fitDiagram();
}

void SldView::fitDiagram()
{
    // 按画面属性的比例显示（格式版本 15）：自适应时长与宽都铺满且不变形（居中留黑边，sld-style 第 1 节）、
    // 只按长铺满或只按宽铺满；自定义时按设的百分比。画面设了长宽就按长宽，没设按图元范围。
    m_zoomed = false;
    const arp::canvas::CanvasPictureProps &props = m_document.sceneData().props();
    // 画面边界不算挂牌角标：角标按视图缩放比放缩，视口没展开时会很大（连库时整幅图被挤到左下角）。
    const QRectF bounds = props.width > 0.0 && props.height > 0.0
                              ? QRectF(0.0, 0.0, props.width, props.height)
                              : m_scene->diagramBoundingRect().adjusted(-24.0, -24.0, 24.0, 24.0);
    if (!bounds.isValid()) {
        return;
    }
    m_scene->setSceneRect(bounds);
    if (props.customScale) {
        m_view->setTransform(QTransform::fromScale(props.scaleX / 100.0, props.scaleY / 100.0));
        m_view->centerOn(bounds.center());
        updateSignBadgeScale();
        return;
    }
    const QRect port = m_view->viewport()->rect();
    if (props.fitMode == 1 && bounds.width() > 0.0) {
        const double s = (port.width() - 4.0) / bounds.width();
        m_view->setTransform(QTransform::fromScale(s, s));
        m_view->centerOn(bounds.center());
    } else if (props.fitMode == 2 && bounds.height() > 0.0) {
        const double s = (port.height() - 4.0) / bounds.height();
        m_view->setTransform(QTransform::fromScale(s, s));
        m_view->centerOn(bounds.center());
    } else {
        m_view->fitInView(bounds, Qt::KeepAspectRatio);
    }
    updateSignBadgeScale();
}

/* 挂牌角标按视图缩放比保底字号（sld-runtime 第 8.3 节）。视口还没展开（窗口刚建、还没摆到屏幕上）
 * 时缩放比没有意义，不传，等真正铺满时再给。 */
void SldView::updateSignBadgeScale()
{
    const QSize port = m_view->viewport()->size();
    if (port.width() < kMinFitViewport || port.height() < kMinFitViewport) {
        return;
    }
    m_scene->setSignBadgeViewScale(m_view->transform().m11());
}

const double SldView::kMaxZoom = 8.0;

double SldView::fitScale() const
{
    const QRectF bounds = m_scene->sceneRect();
    const QRect port = m_view->viewport()->rect();
    if (!bounds.isValid() || bounds.width() <= 0.0 || bounds.height() <= 0.0 || port.isEmpty()) {
        return 1.0;
    }
    // 与 QGraphicsView::fitInView 一样四周各让 2 个像素。
    const double margin = 2.0;
    return qMin((port.width() - 2.0 * margin) / bounds.width(), (port.height() - 2.0 * margin) / bounds.height());
}

double SldView::zoomFactor() const
{
    const double fit = fitScale();
    return fit > 0.0 ? m_view->transform().m11() / fit : 1.0;
}

void SldView::zoomAt(const QPoint &viewPos, double steps)
{
    const double fit = fitScale();
    const double current = m_view->transform().m11();
    if (fit <= 0.0 || current <= 0.0) {
        return;
    }
    // 每格 1.2 倍；缩到整图为止，放大到 kMaxZoom 倍为止。
    const double wanted = qBound(fit, current * std::pow(1.2, steps), fit * kMaxZoom);
    if (qFuzzyCompare(wanted, current)) {
        return;
    }
    if (qFuzzyCompare(wanted, fit)) {
        fitDiagram();
        return;
    }
    // 以鼠标下的那一点为中心：缩放前后它在视口里的位置不变。
    const QPointF anchor = m_view->mapToScene(viewPos);
    const double factor = wanted / current;
    m_view->scale(factor, factor);
    const QPointF moved = m_view->mapToScene(viewPos);
    const QPointF center = m_view->mapToScene(m_view->viewport()->rect().center());
    m_view->centerOn(center + (anchor - moved));
    m_zoomed = true;
    updateSignBadgeScale();
}

void SldView::showWholeDiagram()
{
    fitDiagram();
}

void SldView::applyChartSeries(const QString &elementId,
                               const QList<arp::canvas::ChartSeries> &series, qint64 endMs) {
    m_scene->applyChartSeries(elementId, series, endMs);
}

void SldView::applyDisplayState(const arp::canvas::DisplayState &state)
{
    // 模拟预演盖住的图元：实时状态记下来不画，预演结束时按它恢复。
    if (m_simulating &&
        (m_simSaved.contains(state.elementId) || m_simWithoutState.contains(state.elementId))) {
        m_simSaved.insert(state.elementId, state);
        m_simWithoutState.remove(state.elementId);
        return;
    }
    m_scene->applyDisplayState(state);
    if (m_card->isVisible() && state.elementId == m_card->elementId()) {
        refreshCard();
    }
}

void SldView::setEquipSigns(const QHash<qint64, QList<arp::canvas::ElementSignInfo> > &signs) {
    m_signs = signs;
    applySignBadges();
    updateSiteSignBar();
    if (m_card->isVisible()) {
        refreshCard();
    }
}

void SldView::applySignBadges() {
    const QList<arp::canvas::CanvasElement> &elements = m_document.sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        const qint64 equip = equipOfElement(elements.at(i).id);
        m_scene->setElementSigns(elements.at(i).id,
                                 equip > 0 ? arp::canvas::signBadgesOf(m_signs.value(equip))
                                           : QList<arp::canvas::SignBadge>());
    }
}

void SldView::updateSiteSignBar() {
    QStringList parts;
    for (QHash<qint64, QList<arp::canvas::ElementSignInfo> >::const_iterator it =
             m_signs.constBegin();
         it != m_signs.constEnd(); ++it) {
        for (int i = 0; i < it.value().size(); ++i) {
            const arp::canvas::ElementSignInfo &sign = it.value().at(i);
            if (sign.BANOBJECT == wf::kSignBanObjectSite) {
                parts << tr("「%1」（%2，%3）")
                             .arg(sign.SIGNNAME, sign.shortText,
                                  sign.CREATEPERSON.trimmed().isEmpty() ? tr("未记名")
                                                                        : sign.CREATEPERSON);
            }
        }
    }
    parts.sort();
    m_siteSignBar->setText(parts.isEmpty() ? QString()
                                           : tr("全站挂牌 %1 块：%2，全站设备按牌闭锁")
                                                 .arg(parts.size())
                                                 .arg(parts.join(QStringLiteral("、"))));
    m_siteSignBar->setVisible(!parts.isEmpty());
}

QString SldView::siteSignNoticeText() const {
    return m_siteSignBar->isHidden() ? QString() : m_siteSignBar->text();
}

QList<arp::canvas::SignBadge> SldView::signBadgesOf(const QString &elementId) const {
    return m_scene->elementSigns(elementId);
}

qint64 SldView::equipOfElement(const QString &elementId) const {
    const arp::canvas::CanvasElement *element = m_document.sceneData().findElement(elementId);
    if (element == nullptr) {
        return 0;
    }
    if (element->equipId > 0) {
        return element->equipId;
    }
    const arp::canvas::PointBinding *binding = m_document.sceneData().bindingForElement(elementId);
    return binding != nullptr && binding->equipId > 0 ? binding->equipId : 0;
}

QPointF SldView::elementPos(const QString &elementId) const {
    const arp::canvas::CanvasElement *element = m_document.sceneData().findElement(elementId);
    return element != nullptr ? QPointF(element->x, element->y) : QPointF();
}

void SldView::beginSimulation(const QString &title) {
    if (m_simulating) {
        endSimulation();
    }
    m_simulating = true;
    m_simResult.clear();
    m_simulationTitle->setText(title.isEmpty() ? tr("模拟预演态（未下发真实遥控）")
                                               : tr("模拟预演态（未下发真实遥控）：%1").arg(title));
    m_simDeadline = 0;
    updateSimulationCountdown();
    m_simulationBar->show();
    placeSimulationBar();
    hideCard();
}

void SldView::setSimulationHold(int holdMs, const QString &result) {
    if (!m_simulating) {
        return;
    }
    m_simResult = result;
    m_simDeadline =
        holdMs > 0 ? QDateTime::currentMSecsSinceEpoch() + holdMs : (holdMs < 0 ? -1 : 0);
    updateSimulationCountdown();
    if (m_simDeadline > 0) {
        m_simulationTimer->start();
    }
}

QString SldView::simulationBlockedText() { return tr("模拟预演态，先恢复实时断面"); }

QString SldView::simulationCountdownText() const {
    return m_simulating ? m_simulationCountdown->text() : QString();
}

void SldView::setSimulatedPosition(qint64 YXSIGNALID, bool closed) {
    if (!m_simulating || YXSIGNALID <= 0) {
        return;
    }
    m_simPositions.insert(YXSIGNALID, closed);
    applySimulatedPosition(YXSIGNALID, closed);
}

void SldView::applySimulatedPosition(qint64 YXSIGNALID, bool closed) {
    const QList<arp::canvas::CanvasElement> &elements = m_document.sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        const QString &id = elements.at(i).id;
        const arp::canvas::PointBinding *binding = m_document.sceneData().bindingForElement(id);
        if (binding == nullptr || binding->tableKind != arp::canvas::PointTableKind::RtDigital ||
            binding->signalId != YXSIGNALID) {
            continue;
        }
        const arp::canvas::NodeGraphicsItem *node = nodeOf(id);
        if (node == nullptr) {
            continue;
        }
        if (!m_simSaved.contains(id) && !m_simWithoutState.contains(id)) {
            if (node->hasDisplayState()) {
                m_simSaved.insert(id, node->displayState());
            } else {
                m_simWithoutState.insert(id);
            }
        }
        // 模拟断面上的位置是确定的：不闪、不画通讯中断，其余（挂牌、人工标记、策略色）照实时的。
        arp::canvas::DisplayState state =
            m_simSaved.contains(id) ? m_simSaved.value(id) : arp::canvas::DisplayState();
        state.elementId = id;
        state.position =
            closed ? arp::canvas::SwitchPosition::Closed : arp::canvas::SwitchPosition::Open;
        state.credibility = arp::canvas::Credibility::Normal;
        state.interrupted = false;
        state.blink = false;
        state.unconfirmed = false;
        state.visible = true;
        m_scene->applyDisplayState(state);
    }
}

void SldView::endSimulation() {
    if (!m_simulating) {
        return;
    }
    m_simulating = false;
    m_simulationTimer->stop();
    m_simDeadline = 0;
    m_simResult.clear();
    m_simulationBar->hide();
    m_simulationTitle->clear();
    m_simulationCountdown->clear();
    for (QHash<QString, arp::canvas::DisplayState>::const_iterator it = m_simSaved.constBegin();
         it != m_simSaved.constEnd(); ++it) {
        m_scene->applyDisplayState(it.value());
    }
    for (QSet<QString>::const_iterator it = m_simWithoutState.constBegin();
         it != m_simWithoutState.constEnd(); ++it) {
        m_scene->clearDisplayState(*it);
    }
    m_simSaved.clear();
    m_simWithoutState.clear();
    m_simPositions.clear();
    if (m_card->isVisible()) {
        refreshCard();
    }
}

QString SldView::simulationNoticeText() const {
    return m_simulating && !m_simulationBar->isHidden() ? m_simulationTitle->text() : QString();
}

arp::canvas::DisplayState SldView::shownStateOf(const QString &elementId) const {
    const arp::canvas::NodeGraphicsItem *node = nodeOf(elementId);
    if (node != nullptr) {
        return node->hasDisplayState() ? node->displayState() : arp::canvas::DisplayState();
    }
    // 数值量这类基本图形在运行画面上不是图元，状态在它自己身上。
    const arp::canvas::ShapeItem *shape = m_scene->runtimeShape(elementId);
    return shape != nullptr && shape->hasDisplayState() ? shape->displayState()
                                                        : arp::canvas::DisplayState();
}

} // namespace client
} // namespace arp
