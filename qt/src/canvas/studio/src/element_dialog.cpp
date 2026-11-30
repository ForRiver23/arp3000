#include "element_dialog.h"

#include "arp/canvas/analog_text.h"
#include "arp/canvas/chart_data_service.h"
#include "arp/canvas/chart_style.h"
#include "arp/canvas/control_action.h"
#include "arp/canvas/picture_repository.h"
#include "arp/canvas/scene_association.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/table_style.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/ui/metrics.h"
#include "arp/ui/symbol_colors.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"
#include "chart_config_panel.h"
#include "color_swatch.h"
#include "editor_scene.h"
#include "equip_picker.h"
#include "picture_panels.h"
#include "signal_picker.h"
#include "store_point_catalog.h"
#include "table_config_panel.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace arp {
namespace canvas {

namespace {

QString trDialog(const char *text) {
    return QCoreApplication::translate("arp::canvas::ElementDialog", text);
}

const int kStateCount = 4;
/* 各状态表里放图符、颜色的一列至少这么多个平均字宽。 */
const int kStateEffectChars = 18;
const int kSlotCount = 3;

// 电压等级下拉里「自动（按接线）」那一项的数据；其余项是千伏数，0 是「不着色」或「同高压侧」。
const double kAutoVoltage = -1.0;

/* 电压等级的来源，写在下拉框下面那一行。 */
QString voltageSourceText(const VoltageSide &side, const CanvasSceneData &data) {
    QString from;
    for (int i = 0; i < data.elements().size(); ++i) {
        const CanvasElement &element = data.elements().at(i);
        if (element.id == side.fromElementId) {
            from = element.label.isEmpty() ? element.id : element.label;
        }
    }
    const QString part = side.fromLowSide ? trDialog("低压侧") : trDialog("高压侧");
    switch (side.source) {
        case VoltageSource::Equipment:
            return trDialog("自动：取所关联设备在库里的电压等级。");
        case VoltageSource::Wiring:
            return side.fromLowSide ? trDialog("自动：与相连的「%1」低压侧相同。").arg(from)
                                    : trDialog("自动：与相连的「%1」相同。").arg(from);
        case VoltageSource::Position:
            return trDialog("自动：没接到电压已知的设备，按位置取「%1」%2的电压。").arg(from, part);
        case VoltageSource::Manual:
        case VoltageSource::None:
            break;
    }
    return trDialog("自动：没接到电压已知的设备，暂按原来的颜色显示。");
}

/* NS3000 关联路径里的表名写法。 */
QString tableTag(PointTableKind kind) {
    switch (kind) {
        case PointTableKind::RtAnalog:
            return QStringLiteral("RTAnalog");
        case PointTableKind::RtDigital:
            return QStringLiteral("RTDigital");
        case PointTableKind::RtControl:
            return QStringLiteral("RTControl");
        case PointTableKind::RtPower:
            return QStringLiteral("RTPower");
        case PointTableKind::ArpSet:
            return QStringLiteral("ARPSet");
        case PointTableKind::NodeStatus:
            return QStringLiteral("RTNodeInfo");
        case PointTableKind::UnitStatus:
            return QStringLiteral("RTUnitInfo");
        case PointTableKind::SysInfo:
            return QStringLiteral("SysInfoTable");
    }
    return QString();
}

/* 路径末尾的字段：遥测、遥信、遥脉是「实测值」（截图如此），遥控、遥设待用户确认。 */
QString fieldTag(PointTableKind kind) {
    switch (kind) {
        case PointTableKind::RtControl:
            return trDialog("控制");
        case PointTableKind::ArpSet:
            return trDialog("设定值");
        case PointTableKind::NodeStatus:
        case PointTableKind::UnitStatus:
            return trDialog("状态");
        default:
            break;
    }
    return trDialog("实测值");
}

QString stateTitle(int state) {
    switch (state) {
        case 0:
            return trDialog("0（分 / 复归）");
        case 1:
            return trDialog("1（合 / 动作）");
        case 2:
            return trDialog("2（不定）");
        default:
            break;
    }
    return trDialog("3（品质无效）");
}

QDoubleSpinBox *coordinate(QWidget *parent, double low, double high) {
    QDoubleSpinBox *box = new QDoubleSpinBox(parent);
    box->setRange(low, high);
    box->setDecimals(2);
    box->setKeyboardTracking(false);
    return box;
}

QWidget *scrolled(QWidget *body, QWidget *parent) {
    QScrollArea *area = new QScrollArea(parent);
    area->setWidget(body);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    return area;
}

QComboBox *alignCombo(int align, QWidget *parent) {
    QComboBox *combo = new QComboBox(parent);
    combo->addItem(trDialog("左对齐"), int(Qt::AlignLeft | Qt::AlignVCenter));
    combo->addItem(trDialog("居中"), int(Qt::AlignCenter));
    combo->addItem(trDialog("右对齐"), int(Qt::AlignRight | Qt::AlignVCenter));
    const int index = combo->findData(align);
    combo->setCurrentIndex(index < 0 ? 0 : index);
    return combo;
}

bool usesPoints(const CanvasElement &element) {
    const QString shape = shapeKindOf(element);
    return shape == QLatin1String("line") || shape == QLatin1String("polyline") ||
           shape == QLatin1String("polygon");
}

/* 「长」「宽」改了：母线改长度（宽不等于设计高度时另记高度），带顶点的图形按比例缩放顶点，其余改宽高。
 * 位置不动，(x, y) 仍是左上角。 */
void resizeElement(CanvasElement *e, const QSizeF &base, const QSizeF &from, const QSizeF &to) {
    if (!shapeKindOf(*e).isEmpty()) {
        if (usesPoints(*e) && !e->points.isEmpty()) {
            for (int i = 0; i < e->points.size(); ++i) {
                const QPointF p = e->points.at(i);
                e->points[i] =
                    QPointF(from.width() > 0.0 ? p.x() * to.width() / from.width() : p.x(),
                            from.height() > 0.0 ? p.y() * to.height() / from.height() : p.y());
            }
        }
        e->width = to.width();
        e->height = to.height();
        return;
    }
    const bool bus = base.width() >= 2.0 * base.height() && base.height() > 0.0;
    if (bus) {
        e->length = to.width();
        e->height = std::fabs(to.height() - base.height()) > 0.005 ? to.height() : 0.0;
        return;
    }
    e->width = to.width();
    e->height = to.height();
}

bool sameContent(const CanvasElement &a, const PointBinding *ab, const CanvasElement &b,
                 const PointBinding *bb) {
    CanvasSceneData left;
    left.elements().append(a);
    if (ab != nullptr) {
        left.bindings().append(*ab);
    }
    CanvasSceneData right;
    right.elements().append(b);
    if (bb != nullptr) {
        right.bindings().append(*bb);
    }
    return left.toQtContent() == right.toQtContent();
}

}  // namespace

ElementDialog::ElementDialog(SceneEditor *editor, EditorScene *scene, StorePointCatalog *catalog,
                             arp::studio::StudioContext *context, const QString &elementId,
                             bool editable, QWidget *parent)
    : QDialog(parent),
      m_editor(editor),
      m_scene(scene),
      m_catalog(catalog),
      m_context(context),
      m_id(elementId),
      m_editable(editable),
      m_hasBinding(false),
      m_statesTouched(false),
      m_loading(true),
      m_tabs(nullptr),
      m_chart(nullptr),
      m_table(nullptr),
      m_applyButton(nullptr),
      m_name(nullptr),
      m_site(nullptr),
      m_bay(nullptr),
      m_equip(nullptr),
      m_voltage(nullptr),
      m_lowVoltage(nullptr),
      m_voltageHint(nullptr),
      m_lowVoltageHint(nullptr),
      m_handcart(nullptr),
      m_format(nullptr),
      m_align(nullptr),
      m_prefix(nullptr),
      m_suffix(nullptr),
      m_showPlus(nullptr),
      m_showMinus(nullptr),
      m_showValue(nullptr),
      m_sample(nullptr),
      m_x(nullptr),
      m_y(nullptr),
      m_width(nullptr),
      m_height(nullptr),
      m_opacity(nullptr),
      m_text(nullptr),
      m_textAlign(nullptr),
      m_lineColor(nullptr),
      m_lineWidth(nullptr),
      m_lineStyle(nullptr),
      m_filled(nullptr),
      m_fillColor(nullptr),
      m_startAngle(nullptr),
      m_spanAngle(nullptr),
      m_image(nullptr),
      m_linkType(nullptr),
      m_target(nullptr),
      m_netModel(nullptr),
      m_netSource(nullptr),
      m_netA(nullptr),
      m_netB(nullptr),
      m_gaugeAux(nullptr),
      m_fullScale(nullptr) {
    setObjectName(QStringLiteral("element.dialog"));
    m_windings[0] = nullptr;
    m_windings[1] = nullptr;
    m_windings[2] = nullptr;
    // 模态：开着时不能动画布，确定、取消关掉后才回到画布（用户 2026-11-13 要求）。
    setWindowModality(Qt::WindowModal);
    load();
    m_profile = elementProfile(m_element);
    setWindowTitle(m_profile.title);
    build();
    m_loading = false;
    refreshLinks();
    refreshPlace();
    refreshSample();
    refreshStates();
    refreshVoltage();
    showEquip();
}

QString ElementDialog::elementId() const { return m_id; }

const ElementProfile &ElementDialog::profile() const { return m_profile; }

QTabWidget *ElementDialog::tabs() const { return m_tabs; }

ChartConfigPanel *ElementDialog::chartPanel() const { return m_chart; }

TableConfigPanel *ElementDialog::tablePanel() const { return m_table; }

void ElementDialog::load() {
    CanvasSceneData &data = m_scene->document()->sceneData();
    const CanvasElement *element = data.findElement(m_id);
    m_element = element != nullptr ? *element : CanvasElement();
    const PointBinding *binding = data.bindingForElement(m_id);
    m_hasBinding = binding != nullptr && binding->signalId > 0;
    m_binding = m_hasBinding ? *binding : PointBinding();
    const RuntimeCatalog runtime = m_catalog->runtimeCatalog();
    if (!m_element.decision.remark.isEmpty()) {
        m_states = DecisionPolicyCodec::decodeRemarkV2(m_element.decision.remark);
    } else {
        m_states = DecisionPolicyCodec::decodeRemarkV2(
            runtime.remarkByPolicy.value(m_element.decision.POLID));
    }
    m_statesTouched = false;
    // 长、宽：图元在画布上的外框（不计旋转）；母线这类可伸长的图元按设计高度和长度。
    QRectF frame = m_scene->elementRect(m_id);
    const bool turned = (m_element.rotation / 90) % 2 != 0;
    m_size = turned ? QSizeF(frame.height(), frame.width()) : frame.size();
    const symbols::SymbolKindInfo info =
        symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(m_element.graId));
    m_baseSize = shapeKindOf(m_element).isEmpty() && info.kind != symbols::SymbolKindNone
                     ? info.size
                     : m_size;
}

void ElementDialog::build() {
    const int gap = arp::ui::Metrics::gap();
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("element.tabs"));
    QSize content;
    for (int i = 0; i < m_profile.tabs.size(); ++i) {
        const PropertyTab tab = m_profile.tabs.at(i);
        QWidget *page = nullptr;
        if (tab == PropertyTab::Basic) {
            page = buildBasicTab();
        } else if (tab == PropertyTab::Chart) {
            m_chart = new ChartConfigPanel(m_context->store(), m_catalog);
            m_chart->setChartStyle(chartStyleOf(m_element));
            m_chart->setEnabled(m_editable);
            page = m_chart;
        } else if (tab == PropertyTab::Table) {
            m_table = new TableConfigPanel(m_context->store(), m_catalog);
            m_table->setTableStyle(tableStyleOf(m_element));
            m_table->setEnabled(m_editable);
            page = m_table;
        } else {
            page = buildDecisionTab(tab);
        }
        page->setObjectName(QStringLiteral("element.tab.") + propertyTabKey(tab));
        content = content.expandedTo(page->sizeHint());
        m_tabs->addTab(scrolled(page, m_tabs), propertyTabTitle(tab));
    }

    QDialogButtonBox *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, this);
    buttons->button(QDialogButtonBox::Ok)->setText(trDialog("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(trDialog("取消"));
    m_applyButton = buttons->button(QDialogButtonBox::Apply);
    m_applyButton->setText(trDialog("应用"));
    m_applyButton->setObjectName(QStringLiteral("element.apply"));
    m_applyButton->setEnabled(m_editable);
    buttons->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("element.ok"));
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        apply();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_applyButton, &QPushButton::clicked, this, [this]() { apply(); });

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    root->setSpacing(gap * 2);
    if (!m_editable) {
        arp::ui::WrapLabel *hint =
            new arp::ui::WrapLabel(trDialog("只读：登录维护角色后才能修改。"), this);
        arp::ui::TextRoles::apply(hint, arp::ui::TextRole::Hint);
        root->addWidget(hint);
    }
    root->addWidget(m_tabs, 1);
    root->addWidget(buttons);
    for (int i = 0; i < m_tabs->count(); ++i) {
        m_tabs->widget(i)->setEnabled(m_editable);
    }

    // 大小按内容和屏幕：放得下最高的那一页，超出屏幕时缩到屏幕里，页里的内容可以滚动。
    const QFontMetrics metrics(font());
    const int scrollBar = style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    QSize size(content.width() + scrollBar + gap * 8, content.height() +
                                                          m_tabs->tabBar()->sizeHint().height() +
                                                          buttons->sizeHint().height() + gap * 12);
    size = size.expandedTo(QSize(metrics.averageCharWidth() * 56, metrics.height() * 20));
    // 截图时按完整内容摆（--snap 读这个属性），平时按屏幕和父窗口收，免得在大于 1080p 的屏幕下
    // 窗口按目标分辨率缩放时弹窗超出窗口范围。
    setProperty("fullSize", size);
    const QScreen *screen = parentWidget() != nullptr ? parentWidget()->screen() : nullptr;
    if (screen != nullptr) {
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    const QWidget *hostWindow = parentWidget() != nullptr ? parentWidget()->window() : nullptr;
    if (hostWindow != nullptr && hostWindow->isVisible() && hostWindow->width() > 0 &&
        hostWindow->height() > 0) {
        size = size.boundedTo(hostWindow->size() * 9 / 10);
    }
    resize(size);
}

QWidget *ElementDialog::buildBasicTab() {
    QWidget *page = new QWidget;
    const int gap = arp::ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    layout->setSpacing(gap * 2);
    for (int i = 0; i < m_profile.groups.size(); ++i) {
        QGroupBox *group = nullptr;
        switch (m_profile.groups.at(i)) {
            case PropertyGroup::Device:
                group = buildDeviceGroup(page);
                break;
            case PropertyGroup::Value:
                group = buildValueGroup(page);
                break;
            case PropertyGroup::Naming:
                group = buildNamingGroup(page);
                break;
            case PropertyGroup::Graphic:
                group = buildGraphicGroup(page);
                break;
            case PropertyGroup::Text:
                group = buildTextGroup(page);
                break;
            case PropertyGroup::Stroke:
                group = buildStrokeGroup(page);
                break;
            case PropertyGroup::Image:
                group = buildImageGroup(page);
                break;
            case PropertyGroup::Jump:
                group = buildJumpGroup(page);
                break;
            case PropertyGroup::Link:
                group = buildLinkGroup(LinkSlot::Primary, m_profile.linkTitle, page);
                group->setObjectName(QStringLiteral("group.link"));
                break;
            case PropertyGroup::HideLink:
                group = buildLinkGroup(LinkSlot::Hide, trDialog("隐藏关联"), page);
                group->setObjectName(QStringLiteral("group.hide"));
                break;
            case PropertyGroup::DualNet:
                group = buildDualNetGroup(page);
                break;
            case PropertyGroup::Gauge:
                group = buildGaugeGroup(page);
                break;
        }
        if (group != nullptr) {
            layout->addWidget(group);
        }
    }
    layout->addStretch(1);
    return page;
}

/* 下拉的项：「自动（按接线）」（文字由 refreshVoltage 补上识别结果）、noneText（不着色或
 * 同高压侧）、各电压等级。 */
QComboBox *ElementDialog::voltageCombo(double kv, bool automatic, const QString &noneText,
                                       QWidget *parent) const {
    QComboBox *combo = new QComboBox(parent);
    combo->addItem(trDialog("自动（按接线）"), kAutoVoltage);
    combo->addItem(noneText, 0.0);
    const QList<double> levels = arp::ui::SymbolColors::voltageLevels();
    for (int i = 0; i < levels.size(); ++i) {
        combo->addItem(
            QIcon(colorSwatch(combo->fontMetrics(), arp::ui::SymbolColors::voltage(levels.at(i)))),
            arp::ui::SymbolColors::voltageName(levels.at(i)), levels.at(i));
    }
    int index = 1;
    for (int i = 2; i < combo->count(); ++i) {
        if (std::fabs(combo->itemData(i).toDouble() - kv) < 1e-6) {
            index = i;
        }
    }
    if (index == 1 && kv > 0.0) {
        // 配色表外的电压照原值保留，不着色。
        combo->addItem(arp::ui::SymbolColors::voltageName(kv), kv);
        index = combo->count() - 1;
    }
    combo->setCurrentIndex(automatic ? 0 : index);
    return combo;
}

QGroupBox *ElementDialog::buildDeviceGroup(QWidget *parent) {
    QGroupBox *group = new QGroupBox(trDialog("设备"), parent);
    group->setObjectName(QStringLiteral("group.device"));
    QFormLayout *form = new QFormLayout(group);
    m_name = new QLineEdit(m_element.label, group);
    m_name->setObjectName(QStringLiteral("device.name"));
    // 厂站、间隔没有本画面的列可存：按关联点（SITEID、BAYID）或设备（CFGEQUIP.BAYID）从库里取，只读。
    m_site = new QLineEdit(group);
    m_site->setObjectName(QStringLiteral("device.site"));
    m_site->setReadOnly(true);
    m_bay = new QLineEdit(group);
    m_bay->setObjectName(QStringLiteral("device.bay"));
    m_bay->setReadOnly(true);
    // 关联设备（用户 2026-11-19「设备页只显示图元」：原先从导航的设备树拖上来，现在在这里选）。
    // 设备的电压等级按「自动」参与识别，厂站、间隔没有关联点时也按它显示。
    QWidget *equipRow = new QWidget(group);
    QHBoxLayout *equipLine = new QHBoxLayout(equipRow);
    equipLine->setContentsMargins(0, 0, 0, 0);
    m_equip = new QLineEdit(equipRow);
    m_equip->setObjectName(QStringLiteral("device.equip"));
    m_equip->setReadOnly(true);
    m_equip->setPlaceholderText(trDialog("未关联"));
    QPushButton *pickEquip = new QPushButton(trDialog("选择…"), equipRow);
    pickEquip->setObjectName(QStringLiteral("device.equip.pick"));
    QPushButton *clearEquip = new QPushButton(trDialog("清除"), equipRow);
    clearEquip->setObjectName(QStringLiteral("device.equip.clear"));
    equipLine->addWidget(m_equip, 1);
    equipLine->addWidget(pickEquip);
    equipLine->addWidget(clearEquip);
    connect(pickEquip, &QPushButton::clicked, this, &ElementDialog::pickEquip);
    connect(clearEquip, &QPushButton::clicked, this, [this]() {
        m_element.equipId = 0;
        showEquip();
    });
    m_voltage = voltageCombo(m_element.voltageKv, m_element.voltageAuto, trDialog("不着色"), group);
    m_voltage->setObjectName(QStringLiteral("device.voltage"));
    m_voltageHint = new arp::ui::WrapLabel(QString(), group);
    m_voltageHint->setObjectName(QStringLiteral("device.voltageHint"));
    arp::ui::TextRoles::apply(m_voltageHint, arp::ui::TextRole::Hint);
    form->addRow(trDialog("名称："), m_name);
    form->addRow(trDialog("设备："), equipRow);
    form->addRow(trDialog("厂站："), m_site);
    form->addRow(trDialog("间隔："), m_bay);
    form->addRow(trDialog("电压等级："), m_voltage);
    form->addRow(QString(), m_voltageHint);
    if (!m_profile.passiveNote.isEmpty()) {
        arp::ui::WrapLabel *passive = new arp::ui::WrapLabel(m_profile.passiveNote, group);
        passive->setObjectName(QStringLiteral("device.passiveNote"));
        arp::ui::TextRoles::apply(passive, arp::ui::TextRole::Hint);
        form->addRow(QString(), passive);
    }
    connect(m_voltage, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this]() { refreshVoltage(); });
    if (m_profile.transformer) {
        m_lowVoltage = voltageCombo(m_element.lowVoltageKv, m_element.lowVoltageAuto,
                                    trDialog("同高压侧"), group);
        m_lowVoltage->setObjectName(QStringLiteral("device.lowVoltage"));
        m_lowVoltageHint = new arp::ui::WrapLabel(QString(), group);
        m_lowVoltageHint->setObjectName(QStringLiteral("device.lowVoltageHint"));
        arp::ui::TextRoles::apply(m_lowVoltageHint, arp::ui::TextRole::Hint);
        form->addRow(trDialog("低压侧电压等级："), m_lowVoltage);
        form->addRow(QString(), m_lowVoltageHint);
        connect(m_lowVoltage,
                static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
                [this]() { refreshVoltage(); });
    }
    if (m_profile.handcart) {
        m_handcart = new QCheckBox(trDialog("手车开关"), group);
        m_handcart->setChecked(m_element.handcart);
        form->addRow(QString(), m_handcart);
    }
    if (m_profile.windings > 0) {
        addWindingRows(form, group);
    }
    return group;
}

/* 变压器各侧的接线方式（用户 2026-11-17）：无、星形 Y、星形带中性点 YN、三角形 Δ，画在绕组圆里。 */
void ElementDialog::addWindingRows(QFormLayout *form, QWidget *group) {
    const int values[] = {m_element.windingHigh, m_element.windingMiddle, m_element.windingLow};
    const char *names[] = {"device.windingHigh", "device.windingMiddle", "device.windingLow"};
    // 双分裂变压器的 1、2 是两路分裂的低压绕组（symbols::SymbolKindTable::windingCount）。
    const bool split = m_element.graId == symbols::SymbolKindSplitTransformer;
    const QString titles[] = {trDialog("高压侧接线："),
                              split ? trDialog("低压分裂 1 接线：") : trDialog("中压侧接线："),
                              split ? trDialog("低压分裂 2 接线：") : trDialog("低压侧接线：")};
    for (int side = 0; side < 3; ++side) {
        if (side == 1 && m_profile.windings < 3) {
            continue;
        }
        QComboBox *combo = new QComboBox(group);
        combo->setObjectName(QLatin1String(names[side]));
        combo->addItem(trDialog("无"), int(symbols::WindingNone));
        combo->addItem(trDialog("星形 Y"), int(symbols::WindingY));
        combo->addItem(trDialog("星形带中性点 YN"), int(symbols::WindingYn));
        combo->addItem(trDialog("三角形 Δ"), int(symbols::WindingDelta));
        combo->setCurrentIndex(qMax(0, combo->findData(values[side])));
        form->addRow(titles[side], combo);
        m_windings[side] = combo;
    }
}

QGroupBox *ElementDialog::buildValueGroup(QWidget *parent) {
    const ShapeStyle &style = m_element.style;
    QGroupBox *group = new QGroupBox(trDialog("属性"), parent);
    group->setObjectName(QStringLiteral("group.value"));
    QGridLayout *grid = new QGridLayout(group);
    m_format = new QLineEdit(
        style.valueFormat.isEmpty() ? QStringLiteral("##.###") : style.valueFormat, group);
    m_format->setObjectName(QStringLiteral("value.format"));
    m_format->setToolTip(
        trDialog("小数点后几个 # 就保留几位小数，整数部分不限位数，例如 ##.### 显示三位小数；"
                 "写 BCD 时原值按 8421 BCD 码解（主变档位的 BCD 采集）"));
    m_align = alignCombo(
        style.textAlign != 0 ? style.textAlign : int(Qt::AlignRight | Qt::AlignVCenter), group);
    m_align->setObjectName(QStringLiteral("value.align"));
    m_prefix = new QLineEdit(style.prefix, group);
    m_prefix->setObjectName(QStringLiteral("value.prefix"));
    m_suffix = new QLineEdit(style.suffix, group);
    m_suffix->setObjectName(QStringLiteral("value.suffix"));
    m_showPlus = new QCheckBox(trDialog("显示\"+\""), group);
    m_showPlus->setObjectName(QStringLiteral("value.showPlus"));
    m_showPlus->setChecked(style.showPlus);
    m_showMinus = new QCheckBox(trDialog("显示\"-\""), group);
    m_showMinus->setObjectName(QStringLiteral("value.showMinus"));
    m_showMinus->setChecked(style.showMinus);
    m_showValue = new QCheckBox(trDialog("显示数值"), group);
    m_showValue->setObjectName(QStringLiteral("value.showValue"));
    m_showValue->setChecked(style.showValue);
    m_sample = new QLabel(group);
    m_sample->setObjectName(QStringLiteral("value.sample"));
    arp::ui::TextRoles::apply(m_sample, arp::ui::TextRole::Hint);
    grid->addWidget(new QLabel(trDialog("显示格式："), group), 0, 0);
    grid->addWidget(m_format, 0, 1);
    grid->addWidget(new QLabel(trDialog("对齐："), group), 0, 2);
    grid->addWidget(m_align, 0, 3);
    grid->addWidget(new QLabel(trDialog("前缀："), group), 1, 0);
    grid->addWidget(m_prefix, 1, 1);
    grid->addWidget(new QLabel(trDialog("后缀："), group), 1, 2);
    grid->addWidget(m_suffix, 1, 3);
    QHBoxLayout *checks = new QHBoxLayout;
    checks->addWidget(m_showPlus);
    checks->addWidget(m_showMinus);
    checks->addWidget(m_showValue);
    checks->addStretch(1);
    grid->addLayout(checks, 2, 0, 1, 4);
    grid->addWidget(m_sample, 3, 0, 1, 4);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    connect(m_format, &QLineEdit::textChanged, this, [this]() { refreshSample(); });
    connect(m_prefix, &QLineEdit::textChanged, this, [this]() { refreshSample(); });
    connect(m_suffix, &QLineEdit::textChanged, this, [this]() { refreshSample(); });
    const QCheckBox *boxes[] = {m_showPlus, m_showMinus, m_showValue};
    for (size_t i = 0; i < sizeof(boxes) / sizeof(boxes[0]); ++i) {
        connect(boxes[i], &QCheckBox::toggled, this, [this]() { refreshSample(); });
    }
    return group;
}

QGroupBox *ElementDialog::buildNamingGroup(QWidget *parent) {
    QGroupBox *group = new QGroupBox(trDialog("属性"), parent);
    group->setObjectName(QStringLiteral("group.naming"));
    QFormLayout *form = new QFormLayout(group);
    m_name = new QLineEdit(m_element.label, group);
    m_name->setObjectName(QStringLiteral("device.name"));
    form->addRow(trDialog("名称："), m_name);
    return group;
}

/* 双网（用户 2026-11-17）：型号；「按装置带出」或「按节点带出」选一个装置（RTUNITINFO 的 AYXID、
 * BYXID）或节点（RTNODEINFO 的 CARD1YXID、CARD2YXID），两路遥信和型号一起带出来；也可以各自用
 * 「选择…」选遥信、「清除」清掉。 */
QGroupBox *ElementDialog::buildDualNetGroup(QWidget *parent) {
    QGroupBox *group = new QGroupBox(trDialog("双网"), parent);
    group->setObjectName(QStringLiteral("group.dualNet"));
    QFormLayout *form = new QFormLayout(group);
    m_netModel = new QLineEdit(m_element.netModel, group);
    m_netModel->setObjectName(QStringLiteral("dualNet.model"));
    m_netSource = new QComboBox(group);
    m_netSource->setObjectName(QStringLiteral("dualNet.source"));
    fillNetSources();
    form->addRow(trDialog("型号："), m_netModel);
    const bool device = m_element.graId == symbols::SymbolKindDualNetDevice;
    form->addRow(device ? trDialog("按装置带出：") : trDialog("按节点带出："), m_netSource);
    connect(m_netSource, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            [this](int index) { useNetSource(index); });
    QLineEdit **fields[2] = {&m_netA, &m_netB};
    const char *names[2] = {"dualNet.a", "dualNet.b"};
    const QString titles[2] = {trDialog("A网信号："), trDialog("B网信号：")};
    for (int n = 0; n < 2; ++n) {
        QWidget *row = new QWidget(group);
        QHBoxLayout *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        QLineEdit *text = new QLineEdit(row);
        text->setObjectName(QLatin1String(names[n]));
        text->setReadOnly(true);
        QPushButton *pick = new QPushButton(trDialog("选择…"), row);
        pick->setObjectName(QLatin1String(names[n]) + QStringLiteral(".pick"));
        QPushButton *clear = new QPushButton(trDialog("清除"), row);
        clear->setObjectName(QLatin1String(names[n]) + QStringLiteral(".clear"));
        line->addWidget(text, 1);
        line->addWidget(pick);
        line->addWidget(clear);
        form->addRow(titles[n], row);
        *fields[n] = text;
        connect(pick, &QPushButton::clicked, this, [this, n]() {
            SignalPickerDialog *picker = new SignalPickerDialog(
                m_context->store(), QList<PointTableKind>() << PointTableKind::RtDigital, this);
            picker->setAttribute(Qt::WA_DeleteOnClose, true);
            picker->setWindowModality(Qt::WindowModal);
            connect(picker, &QDialog::accepted, this, [this, picker, n]() {
                PointTableKind kind = PointTableKind::RtDigital;
                qint64 signalId = 0;
                if (picker->selected(&kind, &signalId) && kind == PointTableKind::RtDigital) {
                    (n == 0 ? m_element.netAYxId : m_element.netBYxId) = signalId;
                    showNetSignals();
                }
            });
            picker->open();
        });
        connect(clear, &QPushButton::clicked, this, [this, n]() {
            (n == 0 ? m_element.netAYxId : m_element.netBYxId) = 0;
            showNetSignals();
        });
    }
    showNetSignals();
    m_netModel->setEnabled(m_editable);
    m_netSource->setEnabled(m_editable);
    return group;
}

/* 装置（双网装置）或节点（双网交换机、双网计算机）的清单，第一项是「不带出」。装置的型号取
 * CFGUNITMODEL.UNITMODELNAME；节点表没有型号列，型号留给手填。 */
void ElementDialog::fillNetSources() {
    const arp::studio::StudioStore *store = m_context->store();
    m_netSources.clear();
    m_netSource->clear();
    m_netSource->addItem(trDialog("不带出"));
    if (store == nullptr) {
        return;
    }
    const bool device = m_element.graId == symbols::SymbolKindDualNetDevice;
    const QString table = device ? QStringLiteral("RTUNITINFO") : QStringLiteral("RTNODEINFO");
    for (int row = 0; row < store->rowCount(table); ++row) {
        NetSource source;
        if (device) {
            source.name = store->cell(table, row, QStringLiteral("UNITNAME"));
            source.aYxId = store->cell(table, row, QStringLiteral("AYXID")).toLongLong();
            source.bYxId = store->cell(table, row, QStringLiteral("BYXID")).toLongLong();
            const int model =
                store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"),
                               store->cell(table, row, QStringLiteral("UNITMODELID")));
            if (model >= 0) {
                source.model = store->cell(QStringLiteral("CFGUNITMODEL"), model,
                                           QStringLiteral("UNITMODELNAME"));
            }
        } else {
            source.name = store->cell(table, row, QStringLiteral("NODENAME"));
            source.aYxId = store->cell(table, row, QStringLiteral("CARD1YXID")).toLongLong();
            source.bYxId = store->cell(table, row, QStringLiteral("CARD2YXID")).toLongLong();
        }
        m_netSources.append(source);
        m_netSource->addItem(source.name);
    }
}

void ElementDialog::useNetSource(int index) {
    if (index <= 0 || index > m_netSources.size()) {
        return;
    }
    const NetSource &source = m_netSources.at(index - 1);
    m_element.netAYxId = source.aYxId;
    m_element.netBYxId = source.bYxId;
    if (!source.model.isEmpty()) {
        m_netModel->setText(source.model);
    }
    if (m_name != nullptr && m_name->text().trimmed().isEmpty()) {
        m_name->setText(source.name);
    }
    showNetSignals();
}

void ElementDialog::showNetSignals() {
    if (m_netA != nullptr) {
        m_netA->setText(digitalText(m_element.netAYxId));
        m_netB->setText(digitalText(m_element.netBYxId));
    }
}

QString ElementDialog::digitalText(qint64 signalId) const {
    if (signalId <= 0) {
        return QString();
    }
    const QString name = m_catalog->signalName(PointTableKind::RtDigital, signalId);
    return name.isEmpty() ? trDialog("遥信 %1").arg(signalId) : name;
}

/* 新能源动态元件（用户 2026-11-17）：辅助遥测（储能的充放电功率、风向的风速）用「选择…」从遥测里
 * 选、「清除」清掉；量程（光伏、风机的额定容量，日照的辐照度上限）填 0 不画比例条。
 * 没有的项不列。 */
QGroupBox *ElementDialog::buildGaugeGroup(QWidget *parent) {
    const QString auxTitle = gaugeAuxTitle(m_element.graId);
    const QString scaleTitle = gaugeScaleTitle(m_element.graId);
    if (auxTitle.isEmpty() && scaleTitle.isEmpty()) {
        return nullptr;
    }
    QGroupBox *group = new QGroupBox(trDialog("测量"), parent);
    group->setObjectName(QStringLiteral("group.gauge"));
    QFormLayout *form = new QFormLayout(group);
    if (!auxTitle.isEmpty()) {
        QWidget *row = new QWidget(group);
        QHBoxLayout *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        m_gaugeAux = new QLineEdit(row);
        m_gaugeAux->setObjectName(QStringLiteral("gauge.aux"));
        m_gaugeAux->setReadOnly(true);
        QPushButton *pick = new QPushButton(trDialog("选择…"), row);
        pick->setObjectName(QStringLiteral("gauge.aux.pick"));
        QPushButton *clear = new QPushButton(trDialog("清除"), row);
        clear->setObjectName(QStringLiteral("gauge.aux.clear"));
        pick->setEnabled(m_editable);
        clear->setEnabled(m_editable);
        line->addWidget(m_gaugeAux, 1);
        line->addWidget(pick);
        line->addWidget(clear);
        form->addRow(trDialog("%1：").arg(auxTitle), row);
        connect(pick, &QPushButton::clicked, this, [this]() {
            SignalPickerDialog *picker = new SignalPickerDialog(
                m_context->store(), QList<PointTableKind>() << PointTableKind::RtAnalog, this);
            picker->setAttribute(Qt::WA_DeleteOnClose, true);
            picker->setWindowModality(Qt::WindowModal);
            connect(picker, &QDialog::accepted, this, [this, picker]() {
                PointTableKind kind = PointTableKind::RtAnalog;
                qint64 signalId = 0;
                if (picker->selected(&kind, &signalId) && kind == PointTableKind::RtAnalog) {
                    m_element.auxYcId = signalId;
                    showGaugeAux();
                }
            });
            picker->open();
        });
        connect(clear, &QPushButton::clicked, this, [this]() {
            m_element.auxYcId = 0;
            showGaugeAux();
        });
        showGaugeAux();
    }
    if (!scaleTitle.isEmpty()) {
        m_fullScale = new QDoubleSpinBox(group);
        m_fullScale->setObjectName(QStringLiteral("gauge.fullScale"));
        m_fullScale->setRange(0.0, 1e9);
        m_fullScale->setDecimals(3);
        m_fullScale->setKeyboardTracking(false);
        m_fullScale->setValue(m_element.fullScale);
        m_fullScale->setEnabled(m_editable);
        m_fullScale->setToolTip(trDialog("填 0 不画比例条。"));
        form->addRow(trDialog("%1：").arg(scaleTitle), m_fullScale);
    }
    return group;
}

void ElementDialog::showGaugeAux() {
    if (m_gaugeAux == nullptr) {
        return;
    }
    const qint64 id = m_element.auxYcId;
    const QString name = id > 0 ? m_catalog->signalName(PointTableKind::RtAnalog, id) : QString();
    m_gaugeAux->setText(id <= 0 ? QString()
                                : (name.isEmpty() ? trDialog("遥测 %1").arg(id) : name));
}

QGroupBox *ElementDialog::buildGraphicGroup(QWidget *parent) {
    QGroupBox *group = new QGroupBox(trDialog("图形"), parent);
    group->setObjectName(QStringLiteral("group.graphic"));
    QGridLayout *grid = new QGridLayout(group);
    m_x = coordinate(group, -100000.0, 100000.0);
    m_x->setObjectName(QStringLiteral("graphic.x"));
    m_x->setValue(m_element.x);
    m_y = coordinate(group, -100000.0, 100000.0);
    m_y->setObjectName(QStringLiteral("graphic.y"));
    m_y->setValue(m_element.y);
    m_width = coordinate(group, 1.0, 100000.0);
    m_width->setObjectName(QStringLiteral("graphic.width"));
    m_width->setValue(m_size.width());
    m_height = coordinate(group, 0.0, 100000.0);
    m_height->setObjectName(QStringLiteral("graphic.height"));
    m_height->setValue(m_size.height());
    m_opacity = new QSpinBox(group);
    m_opacity->setObjectName(QStringLiteral("graphic.opacity"));
    m_opacity->setRange(0, 100);
    m_opacity->setValue(qBound(0, m_element.opacity, 100));
    grid->addWidget(new QLabel(trDialog("X坐标："), group), 0, 0);
    grid->addWidget(m_x, 0, 1);
    grid->addWidget(new QLabel(trDialog("Y坐标："), group), 0, 2);
    grid->addWidget(m_y, 0, 3);
    grid->addWidget(new QLabel(trDialog("长："), group), 1, 0);
    grid->addWidget(m_width, 1, 1);
    grid->addWidget(new QLabel(trDialog("宽："), group), 1, 2);
    grid->addWidget(m_height, 1, 3);
    grid->addWidget(new QLabel(trDialog("透明度："), group), 2, 0);
    grid->addWidget(m_opacity, 2, 1);
    if (m_profile.graphicButtons) {
        QPushButton *stroke = new QPushButton(trDialog("设置图形…"), group);
        stroke->setObjectName(QStringLiteral("graphic.stroke"));
        QPushButton *text = new QPushButton(trDialog("设置文字…"), group);
        text->setObjectName(QStringLiteral("graphic.text"));
        QHBoxLayout *buttons = new QHBoxLayout;
        buttons->addWidget(stroke);
        buttons->addWidget(text);
        buttons->addStretch(1);
        grid->addLayout(buttons, 2, 2, 1, 2);
        connect(stroke, &QPushButton::clicked, this, [this]() { editStroke(); });
        connect(text, &QPushButton::clicked, this, [this]() { editText(); });
    }
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    return group;
}

QGroupBox *ElementDialog::buildTextGroup(QWidget *parent) {
    QGroupBox *group = new QGroupBox(trDialog("文字"), parent);
    group->setObjectName(QStringLiteral("group.text"));
    QFormLayout *form = new QFormLayout(group);
    m_text = new QLineEdit(m_element.label, group);
    m_text->setObjectName(QStringLiteral("text.content"));
    m_textAlign = alignCombo(m_element.style.textAlign, group);
    form->addRow(trDialog("内容："), m_text);
    form->addRow(trDialog("对齐："), m_textAlign);
    return group;
}

QGroupBox *ElementDialog::buildStrokeGroup(QWidget *parent) {
    const ShapeStyle &style = m_element.style;
    QGroupBox *group = new QGroupBox(trDialog("样式"), parent);
    group->setObjectName(QStringLiteral("group.stroke"));
    QFormLayout *form = new QFormLayout(group);
    m_lineColor = new QToolButton(group);
    paintSwatch(m_lineColor, style.lineColor, trDialog("缺省"));
    m_lineWidth = new QDoubleSpinBox(group);
    m_lineWidth->setRange(0.0, 20.0);
    m_lineWidth->setDecimals(1);
    m_lineWidth->setValue(style.lineWidth);
    m_lineStyle = new QComboBox(group);
    m_lineStyle->addItems(QStringList()
                          << trDialog("实线") << trDialog("虚线") << trDialog("点线"));
    m_lineStyle->setCurrentIndex(qBound(0, style.lineStyle - 1, 2));
    m_filled = new QCheckBox(trDialog("填充"), group);
    m_filled->setChecked(style.filled);
    m_fillColor = new QToolButton(group);
    paintSwatch(m_fillColor, style.fillColor, trDialog("缺省"));
    QHBoxLayout *fill = new QHBoxLayout;
    fill->addWidget(m_filled);
    fill->addWidget(m_fillColor);
    fill->addStretch(1);
    form->addRow(trDialog("线色："), m_lineColor);
    form->addRow(trDialog("线宽："), m_lineWidth);
    form->addRow(trDialog("线型："), m_lineStyle);
    form->addRow(trDialog("填充："), fill);
    if (shapeKindOf(m_element) == QLatin1String("arc")) {
        m_startAngle = new QDoubleSpinBox(group);
        m_startAngle->setRange(-360.0, 360.0);
        m_startAngle->setValue(style.startAngle);
        m_spanAngle = new QDoubleSpinBox(group);
        m_spanAngle->setRange(-360.0, 360.0);
        m_spanAngle->setValue(style.spanAngle);
        form->addRow(trDialog("起始角："), m_startAngle);
        form->addRow(trDialog("张角："), m_spanAngle);
    }
    connect(m_lineColor, &QToolButton::clicked, this, [this]() {
        const QColor color = QColorDialog::getColor(Qt::white, this, trDialog("线色"));
        if (color.isValid()) {
            m_element.style.lineColor = color;
            paintSwatch(m_lineColor, color, trDialog("缺省"));
        }
    });
    connect(m_fillColor, &QToolButton::clicked, this, [this]() {
        const QColor color = QColorDialog::getColor(Qt::white, this, trDialog("填充色"));
        if (color.isValid()) {
            m_element.style.fillColor = color;
            m_filled->setChecked(true);
            paintSwatch(m_fillColor, color, trDialog("缺省"));
        }
    });
    return group;
}

QGroupBox *ElementDialog::buildImageGroup(QWidget *parent) {
    QGroupBox *group = new QGroupBox(trDialog("图片"), parent);
    group->setObjectName(QStringLiteral("group.image"));
    QHBoxLayout *row = new QHBoxLayout(group);
    // 图片原样存进画面（格式版本 23），框里只显示文件名；换图片重新选（用户 2026-11-25）。
    m_imageData = m_element.style.imageData;
    m_image = new QLineEdit(m_element.style.imagePath, group);
    m_image->setReadOnly(true);
    QPushButton *browse = new QPushButton(trDialog("选择…"), group);
    row->addWidget(new QLabel(trDialog("文件："), group));
    row->addWidget(m_image, 1);
    row->addWidget(browse);
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString path =
            QFileDialog::getOpenFileName(this, trDialog("选择图片"), QString(), pictureFileFilter());
        QByteArray bytes;
        if (path.isEmpty()) {
            return;
        }
        if (!readPictureFile(path, &bytes, nullptr)) {
            QMessageBox::warning(this, trDialog("选择图片"), trDialog("读不出这个文件里的图片。"));
            return;
        }
        m_imageData = bytes;
        m_image->setText(QFileInfo(path).fileName());
    });
    return group;
}

/* 控件的「动态数据连接」（照 NS3000 原界面，用户 2026-11-17）：类型是不连接、画面跳转或系统量，
 * 参数随类型列画面或系统量（系统时间、遥控性质、全站总复归、事故试音、报警试音、清音、画面清闪、
 * 全站清闪）。 */
QGroupBox *ElementDialog::buildJumpGroup(QWidget *parent) {
    QGroupBox *group = new QGroupBox(trDialog("动态数据连接"), parent);
    group->setObjectName(QStringLiteral("group.jump"));
    QFormLayout *form = new QFormLayout(group);
    m_text = new QLineEdit(m_element.label, group);
    m_text->setObjectName(QStringLiteral("text.content"));
    m_linkType = new QComboBox(group);
    m_linkType->setObjectName(QStringLiteral("control.type"));
    const ControlLink links[] = {ControlLink::None, ControlLink::Picture, ControlLink::System};
    for (int i = 0; i < 3; ++i) {
        m_linkType->addItem(controlLinkTitle(links[i]), static_cast<int>(links[i]));
    }
    m_linkType->setCurrentIndex(
        qMax(0, m_linkType->findData(static_cast<int>(controlLinkOf(m_element)))));
    m_target = new QComboBox(group);
    m_target->setObjectName(QStringLiteral("control.parameter"));
    form->addRow(trDialog("文字："), m_text);
    form->addRow(trDialog("类型："), m_linkType);
    form->addRow(trDialog("参数："), m_target);
    fillControlParameters();
    connect(m_linkType, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            [this](int) { fillControlParameters(); });
    return group;
}

/* 参数下拉按类型重填：画面跳转列全部画面，系统量列八项，不连接时空着不能选。 */
void ElementDialog::fillControlParameters() {
    const ControlLink link = static_cast<ControlLink>(m_linkType->currentData().toInt());
    m_target->clear();
    if (link == ControlLink::Picture) {
        const QList<PictureEntry> pictures = PictureRepository::of(m_context)->pictures();
        for (int i = 0; i < pictures.size(); ++i) {
            m_target->addItem(pictures.at(i).name, pictures.at(i).picId);
        }
        m_target->setCurrentIndex(qMax(0, m_target->findData(m_element.style.targetPicId)));
    } else if (link == ControlLink::System) {
        const QList<SystemFunction> functions = systemFunctions();
        for (int i = 0; i < functions.size(); ++i) {
            m_target->addItem(systemFunctionTitle(functions.at(i)),
                              static_cast<int>(functions.at(i)));
        }
        m_target->setCurrentIndex(
            qMax(0, m_target->findData(static_cast<int>(systemFunctionOf(m_element)))));
    }
    m_target->setEnabled(link != ControlLink::None);
}

QGroupBox *ElementDialog::buildLinkGroup(LinkSlot slot, const QString &title, QWidget *parent) {
    const int index = static_cast<int>(slot);
    QGroupBox *group = new QGroupBox(title, parent);
    QHBoxLayout *row = new QHBoxLayout(group);
    QPlainTextEdit *path = new QPlainTextEdit(group);
    path->setReadOnly(true);
    path->setObjectName(
        index == 0 ? QStringLiteral("link.path")
                   : (index == 1 ? QStringLiteral("hide.path") : QStringLiteral("decision.path")));
    path->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    path->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    // 两行字高，放得下截图那样折成两行的路径。
    path->setFixedHeight(path->fontMetrics().lineSpacing() * 3 + path->frameWidth() * 2);
    QPushButton *connectButton = new QPushButton(trDialog("数据库链接"), group);
    QPushButton *disconnectButton = new QPushButton(trDialog("取消链接"), group);
    const QString prefix = index == 0
                               ? QStringLiteral("link")
                               : (index == 1 ? QStringLiteral("hide") : QStringLiteral("decision"));
    connectButton->setObjectName(prefix + QStringLiteral(".connect"));
    disconnectButton->setObjectName(prefix + QStringLiteral(".disconnect"));
    QVBoxLayout *buttons = new QVBoxLayout;
    buttons->addWidget(connectButton);
    buttons->addWidget(disconnectButton);
    buttons->addStretch(1);
    row->addWidget(path, 1);
    row->addLayout(buttons);
    if (kindsFor(slot).isEmpty()) {
        connectButton->setEnabled(false);
        connectButton->setToolTip(trDialog("节点状态、装置状态从左侧「信号」页签拖到图元上关联"));
    }
    m_paths[index].append(path);
    m_connect[index].append(connectButton);
    m_disconnect[index].append(disconnectButton);
    connect(connectButton, &QPushButton::clicked, this, [this, slot]() { pickSignal(slot); });
    connect(disconnectButton, &QPushButton::clicked, this, [this, slot]() { unlink(slot); });
    return group;
}

QWidget *ElementDialog::buildDecisionTab(PropertyTab tab) {
    QWidget *page = new QWidget;
    const int gap = arp::ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    layout->setSpacing(gap * 2);
    QGroupBox *link = buildLinkGroup(LinkSlot::Decision, trDialog("决策关联"), page);
    link->setObjectName(QStringLiteral("group.decision"));
    // 字段规则放在悬停提示里，不在页上另写一段说明（用户 2026-11-24）。
    link->setToolTip(trDialog(
        "图符、颜色、背景、显示四种决策共用一个决策信号；不设决策信号时按本图元关联的遥信。"));
    layout->addWidget(link);

    QGroupBox *states = new QGroupBox(trDialog("各状态的效果"), page);
    QVBoxLayout *statesLayout = new QVBoxLayout(states);
    QTableWidget *table = new QTableWidget(kStateCount, 1, states);
    table->setObjectName(QStringLiteral("decision.") + propertyTabKey(tab));
    table->verticalHeader()->setVisible(true);
    QStringList rows;
    for (int s = 0; s < kStateCount; ++s) {
        rows << stateTitle(s);
    }
    table->setVerticalHeaderLabels(rows);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->verticalHeader()->setDefaultSectionSize(
        arp::ui::Metrics::rowHeight(table->fontMetrics()) + gap * 2);
    table->setProperty("decisionTab", int(tab));
    QStringList headers;
    if (tab == PropertyTab::SymbolDecision) {
        headers << trDialog("图符");
    } else if (tab == PropertyTab::ColorDecision) {
        table->setColumnCount(2);
        headers << trDialog("图形颜色") << trDialog("显示");
    } else if (tab == PropertyTab::BackgroundDecision) {
        table->setColumnCount(2);
        headers << trDialog("底色") << trDialog("闪烁");
    } else {
        headers << trDialog("显示");
    }
    table->setHorizontalHeaderLabels(headers);
    statesLayout->addWidget(table);
    if (tab == PropertyTab::ColorDecision && m_profile.switchKind) {
        table->setToolTip(trDialog("开关的颜色由分合位置决定（红合绿分），这里只能设显示与否。"));
    }
    layout->addWidget(states);
    layout->addStretch(1);

    // 各状态的格子：换图符用下拉框，颜色用色块按钮（菜单里选颜色或不改），显示、闪烁用勾选。
    QList<QPair<qint64, QString> > symbols;
    const arp::studio::StudioStore *store = m_context->store();
    const QString files = QStringLiteral("SYMBOLFILEINFO");
    for (int r = 0; r < store->rowCount(files); ++r) {
        const qint64 fileId = store->cell(files, r, QStringLiteral("FILEID")).toLongLong();
        if (fileId > 0) {
            symbols.append(qMakePair(fileId, store->cell(files, r, QStringLiteral("GRANAME"))));
        }
    }
    for (int s = 0; s < kStateCount; ++s) {
        if (tab == PropertyTab::SymbolDecision) {
            QComboBox *combo = new QComboBox(table);
            combo->addItem(trDialog("不换图符"), qint64(0));
            for (int i = 0; i < symbols.size(); ++i) {
                combo->addItem(symbols.at(i).second, symbols.at(i).first);
            }
            if (symbols.isEmpty()) {
                combo->setToolTip(trDialog("图元库里还没有可换的图符"));
            }
            table->setCellWidget(s, 0, combo);
            connect(combo, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
                    [this, combo, s](int index) {
                        m_states[s].morphFileId = combo->itemData(index).toLongLong();
                        m_statesTouched = true;
                    });
            continue;
        }
        if (tab == PropertyTab::ColorDecision || tab == PropertyTab::BackgroundDecision) {
            const bool stroke = tab == PropertyTab::ColorDecision;
            QToolButton *button = new QToolButton(table);
            button->setPopupMode(QToolButton::InstantPopup);
            QMenu *menu = new QMenu(button);
            QAction *pick = menu->addAction(trDialog("选择颜色…"));
            QAction *none = menu->addAction(stroke ? trDialog("不改颜色") : trDialog("无底色"));
            button->setMenu(menu);
            button->setEnabled(!(stroke && m_profile.switchKind));
            table->setCellWidget(s, 0, button);
            connect(pick, &QAction::triggered, this, [this, stroke, s]() {
                const QColor current =
                    stroke ? m_states.at(s).strokeColor : m_states.at(s).fillColor;
                const QColor color = QColorDialog::getColor(
                    current.isValid() ? current : Qt::white, this,
                    stroke ? trDialog("图形颜色") : trDialog("底色"));
                if (color.isValid()) {
                    (stroke ? m_states[s].strokeColor : m_states[s].fillColor) = color;
                    m_statesTouched = true;
                    refreshStates();
                }
            });
            connect(none, &QAction::triggered, this, [this, stroke, s]() {
                (stroke ? m_states[s].strokeColor : m_states[s].fillColor) = QColor();
                m_statesTouched = true;
                refreshStates();
            });
        }
        // 勾选框放在格子正中。
        QWidget *cell = new QWidget(table);
        QHBoxLayout *centered = new QHBoxLayout(cell);
        centered->setContentsMargins(0, 0, 0, 0);
        QCheckBox *check = new QCheckBox(cell);
        check->setObjectName(QStringLiteral("state.check"));
        centered->addWidget(check, 0, Qt::AlignCenter);
        table->setCellWidget(s, table->columnCount() - 1, cell);
        const bool blink = tab == PropertyTab::BackgroundDecision;
        connect(check, &QCheckBox::toggled, this, [this, blink, s](bool on) {
            if (m_loading) {
                return;
            }
            (blink ? m_states[s].blink : m_states[s].visible) = on;
            m_statesTouched = true;
        });
    }
    fitStateColumns(table);
    // 表高正好放下四个状态，不留空白。
    table->setFixedHeight(table->horizontalHeader()->sizeHint().height() +
                          table->verticalHeader()->defaultSectionSize() * kStateCount +
                          table->frameWidth() * 2);
    table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_stateTables.append(table);
    return page;
}

/* 各状态表的列宽（用户 2026-11-25「列宽注意」，照 NS3000 决策表各列都宽绰）：放图符、颜色的第一列至少
 * kStateEffectChars 个字宽，下拉框、色块按钮里的字和箭头不挤；勾选的一列按表头。表格右边多出来的宽度留空
 * （用户 2026-11-17）。 */
void ElementDialog::fitStateColumns(QTableWidget *table) {
    QHeaderView *header = table->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setStretchLastSection(false);
    const QAbstractItemView *items = table;
    const int chars = table->fontMetrics().averageCharWidth();
    for (int c = 0; c < table->columnCount(); ++c) {
        int want = qMax(header->sectionSizeHint(c), items->sizeHintForColumn(c));
        if (c == 0 && table->columnCount() > 0) {
            want = qMax(want, chars * kStateEffectChars);
        }
        header->resizeSection(c, want);
    }
}

void ElementDialog::refreshStates() {
    const bool loading = m_loading;
    m_loading = true;
    for (int t = 0; t < m_stateTables.size(); ++t) {
        QTableWidget *table = m_stateTables.at(t);
        const PropertyTab tab = static_cast<PropertyTab>(table->property("decisionTab").toInt());
        for (int s = 0; s < kStateCount && s < m_states.size(); ++s) {
            const DecisionStateEffect &effect = m_states.at(s);
            if (tab == PropertyTab::SymbolDecision) {
                QComboBox *combo = qobject_cast<QComboBox *>(table->cellWidget(s, 0));
                if (combo != nullptr) {
                    combo->setCurrentIndex(qMax(0, combo->findData(effect.morphFileId)));
                }
                continue;
            }
            if (tab == PropertyTab::ColorDecision || tab == PropertyTab::BackgroundDecision) {
                QToolButton *button = qobject_cast<QToolButton *>(table->cellWidget(s, 0));
                const bool stroke = tab == PropertyTab::ColorDecision;
                if (button != nullptr) {
                    paintSwatch(button, stroke ? effect.strokeColor : effect.fillColor,
                                stroke ? trDialog("不改颜色") : trDialog("无底色"));
                }
            }
            QWidget *cell = table->cellWidget(s, table->columnCount() - 1);
            QCheckBox *check = cell == nullptr
                                   ? nullptr
                                   : cell->findChild<QCheckBox *>(QStringLiteral("state.check"));
            if (check != nullptr) {
                check->setChecked(tab == PropertyTab::BackgroundDecision ? effect.blink
                                                                         : effect.visible);
            }
        }
        // 色块按钮的字（「不改颜色」「#808099」）是上面 paintSwatch 才填的：填完按按钮的实际
        // 大小重定列宽，不截成「不...色」。
        fitStateColumns(table);
    }
    m_loading = loading;
}

void ElementDialog::editStroke() {
    QDialog sub(this);
    sub.setWindowTitle(trDialog("设置图形"));
    QFormLayout *form = new QFormLayout;
    QToolButton *line = new QToolButton(&sub);
    QToolButton *fill = new QToolButton(&sub);
    QDoubleSpinBox *width = new QDoubleSpinBox(&sub);
    width->setRange(0.0, 20.0);
    width->setDecimals(1);
    width->setValue(m_element.style.lineWidth);
    QComboBox *style = new QComboBox(&sub);
    style->addItems(QStringList() << trDialog("实线") << trDialog("虚线") << trDialog("点线"));
    style->setCurrentIndex(qBound(0, m_element.style.lineStyle - 1, 2));
    QCheckBox *filled = new QCheckBox(trDialog("填充"), &sub);
    filled->setChecked(m_element.style.filled);
    QColor lineColor = m_element.style.lineColor;
    QColor fillColor = m_element.style.fillColor;
    paintSwatch(line, lineColor, trDialog("缺省"));
    paintSwatch(fill, fillColor, trDialog("缺省"));
    connect(line, &QToolButton::clicked, &sub, [&]() {
        const QColor color = QColorDialog::getColor(
            lineColor.isValid() ? lineColor : Qt::white, &sub, trDialog("外框颜色"));
        if (color.isValid()) {
            lineColor = color;
            paintSwatch(line, color, trDialog("缺省"));
        }
    });
    connect(fill, &QToolButton::clicked, &sub, [&]() {
        const QColor color = QColorDialog::getColor(
            fillColor.isValid() ? fillColor : Qt::white, &sub, trDialog("填充色"));
        if (color.isValid()) {
            fillColor = color;
            filled->setChecked(true);
            paintSwatch(fill, color, trDialog("缺省"));
        }
    });
    form->addRow(trDialog("外框颜色："), line);
    form->addRow(trDialog("线宽："), width);
    form->addRow(trDialog("线型："), style);
    form->addRow(filled, fill);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &sub);
    buttons->button(QDialogButtonBox::Ok)->setText(trDialog("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(trDialog("取消"));
    connect(buttons, &QDialogButtonBox::accepted, &sub, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &sub, &QDialog::reject);
    QVBoxLayout *root = new QVBoxLayout(&sub);
    root->addLayout(form);
    root->addWidget(buttons);
    if (sub.exec() == QDialog::Accepted) {
        m_element.style.lineColor = lineColor;
        m_element.style.fillColor = fillColor;
        m_element.style.lineWidth = width->value();
        m_element.style.lineStyle = style->currentIndex() + 1;
        m_element.style.filled = filled->isChecked();
    }
}

void ElementDialog::editText() {
    QDialog sub(this);
    sub.setWindowTitle(trDialog("设置文字"));
    QFormLayout *form = new QFormLayout;
    QFontComboBox *family = new QFontComboBox(&sub);
    if (!m_element.style.fontFamily.isEmpty()) {
        family->setCurrentFont(QFont(m_element.style.fontFamily));
    }
    QSpinBox *size = new QSpinBox(&sub);
    size->setRange(0, 200);
    size->setSpecialValueText(trDialog("缺省"));
    size->setValue(m_element.style.fontPointSize);
    QCheckBox *bold = new QCheckBox(trDialog("粗体"), &sub);
    bold->setChecked(m_element.style.bold);
    QCheckBox *italic = new QCheckBox(trDialog("斜体"), &sub);
    italic->setChecked(m_element.style.italic);
    QCheckBox *underline = new QCheckBox(trDialog("下划线"), &sub);
    underline->setChecked(m_element.style.underline);
    QToolButton *color = new QToolButton(&sub);
    QColor textColor = m_element.style.textColor;
    paintSwatch(color, textColor, trDialog("缺省"));
    connect(color, &QToolButton::clicked, &sub, [&]() {
        const QColor picked = QColorDialog::getColor(
            textColor.isValid() ? textColor : Qt::white, &sub, trDialog("文字颜色"));
        if (picked.isValid()) {
            textColor = picked;
            paintSwatch(color, picked, trDialog("缺省"));
        }
    });
    QHBoxLayout *styles = new QHBoxLayout;
    styles->addWidget(bold);
    styles->addWidget(italic);
    styles->addWidget(underline);
    styles->addStretch(1);
    form->addRow(trDialog("字体："), family);
    form->addRow(trDialog("字号："), size);
    form->addRow(QString(), styles);
    form->addRow(trDialog("颜色："), color);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &sub);
    buttons->button(QDialogButtonBox::Ok)->setText(trDialog("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(trDialog("取消"));
    connect(buttons, &QDialogButtonBox::accepted, &sub, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &sub, &QDialog::reject);
    QVBoxLayout *root = new QVBoxLayout(&sub);
    root->addLayout(form);
    root->addWidget(buttons);
    if (sub.exec() == QDialog::Accepted) {
        m_element.style.fontFamily = family->currentFont().family();
        m_element.style.fontPointSize = size->value();
        m_element.style.bold = bold->isChecked();
        m_element.style.italic = italic->isChecked();
        m_element.style.underline = underline->isChecked();
        m_element.style.textColor = textColor;
    }
}

QList<PointTableKind> ElementDialog::kindsFor(LinkSlot slot) const {
    if (slot == LinkSlot::Primary) {
        return m_profile.linkKinds;
    }
    return QList<PointTableKind>() << PointTableKind::RtDigital;
}

/* 「数据库链接」：模态的选点窗（不阻塞事件循环，选好后关联）。 */
void ElementDialog::pickSignal(LinkSlot slot) {
    SignalPickerDialog *picker =
        new SignalPickerDialog(m_context->store(), kindsFor(slot), this,
                               slot == LinkSlot::Primary ? controlChannelFor(m_element.graId) : ControlChannel::Any);
    picker->setAttribute(Qt::WA_DeleteOnClose, true);
    picker->setWindowModality(Qt::WindowModal);
    connect(picker, &QDialog::accepted, this, [this, picker, slot]() {
        PointTableKind kind = PointTableKind::RtDigital;
        qint64 signalId = 0;
        QString reason;
        if (picker->selected(&kind, &signalId) && !link(slot, kind, signalId, &reason) &&
            !reason.isEmpty()) {
            m_context->report(arp::studio::MessageLevel::Warning, trDialog("图形组态"), reason);
        }
    });
    picker->open();
}

bool ElementDialog::link(LinkSlot slot, PointTableKind kind, qint64 signalId, QString *reason) {
    if (!kindsFor(slot).contains(kind)) {
        if (reason != nullptr) {
            *reason = trDialog("%1 不能用作「%2」的%3")
                          .arg(pointTableTitle(kind), m_profile.title,
                               slot == LinkSlot::Primary
                                   ? m_profile.linkTitle
                                   : (slot == LinkSlot::Hide ? trDialog("隐藏关联")
                                                             : trDialog("决策关联")));
        }
        return false;
    }
    if (slot == LinkSlot::Primary && !bindingAllowed(m_element, kind, reason)) {
        return false;
    }
    // 遥控、遥调分通道：遥控元件不接遥调点，遥调元件不接遥控点。
    qint64 controlType = 0;
    if (slot == LinkSlot::Primary && kind == PointTableKind::RtControl &&
        m_catalog->controlType(signalId, &controlType) &&
        !controlChannelAllowed(m_element.graId, controlType, reason)) {
        return false;
    }
    PointBinding binding;
    binding.elementId = m_id;
    binding.tableKind = kind;
    binding.signalId = signalId;
    binding.signalName = m_catalog->signalName(kind, signalId);
    m_catalog->lookupBindingMeta(kind, signalId, &binding.equipId, &binding.pointId,
                                 &binding.unitId, &binding.unitModelId);
    if (slot == LinkSlot::Primary) {
        m_binding = binding;
        m_hasBinding = true;
        // 光字牌、信号灯、压板、投入退出：选了遥信，名称跟着换成信号描述，与拖到画面上一样
        // （用户 2026-11-23「光字牌也是拖动时将描述展示在光字牌」），确定前还可以改。
        if (m_name != nullptr && takesSignalDescription(m_element.graId) &&
            !binding.signalName.isEmpty()) {
            m_name->setText(binding.signalName);
        }
    } else if (slot == LinkSlot::Hide) {
        m_element.hideLink = binding;
    } else {
        m_element.decision.signalKind = kind;
        m_element.decision.signalId = signalId;
    }
    refreshLinks();
    refreshPlace();
    return true;
}

void ElementDialog::unlink(LinkSlot slot) {
    if (slot == LinkSlot::Primary) {
        m_binding = PointBinding();
        m_hasBinding = false;
    } else if (slot == LinkSlot::Hide) {
        m_element.hideLink = PointBinding();
    } else {
        m_element.decision.signalId = 0;
    }
    refreshLinks();
    refreshPlace();
}

QString ElementDialog::pathText(const StorePointCatalog *catalog, LinkPath style,
                                PointTableKind kind, qint64 signalId, const QString &fallbackName) {
    if (signalId <= 0) {
        return QString();
    }
    PointPlace place;
    const bool known = catalog->pointPlace(kind, signalId, &place);
    const QString signal = known && !place.signalName.isEmpty() ? place.signalName : fallbackName;
    QStringList parts;
    parts << tableTag(kind);
    const QString site = place.siteName.isEmpty() ? QString::number(place.siteId) : place.siteName;
    const QString bay = place.bayName.isEmpty() ? QString::number(place.bayId) : place.bayName;
    const QString unit = place.unitName.isEmpty() ? QString::number(place.unitId) : place.unitName;
    if (known) {
        parts << site;
        if (style == LinkPath::SiteUnitBaySignal) {
            parts << unit;
        }
        parts << bay;
    }
    parts << (signal.isEmpty() ? QString::number(signalId) : signal) << fieldTag(kind);
    return parts.join(QLatin1Char('.'));
}

QString ElementDialog::linkPath(LinkSlot slot) const {
    if (slot == LinkSlot::Primary) {
        return m_hasBinding ? pathText(m_catalog, m_profile.linkPath, m_binding.tableKind,
                                       m_binding.signalId, m_binding.signalName)
                            : QString();
    }
    if (slot == LinkSlot::Hide) {
        return pathText(m_catalog, m_profile.linkPath, m_element.hideLink.tableKind,
                        m_element.hideLink.signalId, m_element.hideLink.signalName);
    }
    return pathText(
        m_catalog, m_profile.linkPath, m_element.decision.signalKind, m_element.decision.signalId,
        m_catalog->signalName(m_element.decision.signalKind, m_element.decision.signalId));
}

void ElementDialog::refreshLinks() {
    for (int i = 0; i < kSlotCount; ++i) {
        const LinkSlot slot = static_cast<LinkSlot>(i);
        const QString path = linkPath(slot);
        // 关联的点在库里找不到时（点删了或换了库），路径里缺厂站、间隔，另起一行说明。
        PointTableKind kind = m_binding.tableKind;
        qint64 signalId = m_hasBinding ? m_binding.signalId : 0;
        if (slot == LinkSlot::Hide) {
            kind = m_element.hideLink.tableKind;
            signalId = m_element.hideLink.signalId;
        } else if (slot == LinkSlot::Decision) {
            kind = m_element.decision.signalKind;
            signalId = m_element.decision.signalId;
        }
        PointPlace place;
        const bool missing = signalId > 0 && !m_catalog->pointPlace(kind, signalId, &place);
        const QString text =
            missing ? path + QLatin1Char('\n') + trDialog("（配置库里找不到这个点）") : path;
        for (int k = 0; k < m_paths[i].size(); ++k) {
            m_paths[i].at(k)->setPlainText(text);
            m_disconnect[i].at(k)->setEnabled(!path.isEmpty());
        }
    }
}

/* 关联设备的名称（CFGEQUIP.EQUIPNAME，库里没有时写设备号），跟着改厂站、间隔和电压等级的识别。 */
void ElementDialog::showEquip() {
    if (m_equip == nullptr) {
        return;
    }
    CfgEquipRow row;
    const qint64 equipId = m_element.equipId;
    m_equip->setText(equipId <= 0 ? QString()
                     : m_catalog->findEquip(equipId, &row) && !row.EQUIPNAME.trimmed().isEmpty()
                         ? row.EQUIPNAME.trimmed()
                         : trDialog("设备 %1").arg(equipId));
    refreshPlace();
    refreshVoltage();
}

void ElementDialog::pickEquip() {
    EquipPickerDialog *picker = new EquipPickerDialog(m_context->store(), this);
    picker->setAttribute(Qt::WA_DeleteOnClose, true);
    picker->setWindowModality(Qt::WindowModal);
    if (m_element.equipId > 0) {
        picker->selectEquip(m_element.equipId);
    }
    connect(picker, &QDialog::accepted, this, [this, picker]() {
        const qint64 equipId = picker->selectedEquip();
        if (equipId > 0) {
            m_element.equipId = equipId;
            // 图元还没关联点、设备有位置遥信（CFGEQUIP.STATEYXID）时一并带出，名称空着时带出设备名。
            const arp::studio::StudioStore *store = m_context->store();
            const int row = store->findRow(QStringLiteral("CFGEQUIP"), QStringLiteral("EQUIPID"),
                                           QString::number(equipId));
            const qint64 stateYx =
                row < 0 ? 0
                        : store->cell(QStringLiteral("CFGEQUIP"), row, QStringLiteral("STATEYXID"))
                              .toLongLong();
            QString reason;
            if (!m_hasBinding && stateYx > 0) {
                link(LinkSlot::Primary, PointTableKind::RtDigital, stateYx, &reason);
            }
            if (m_name != nullptr && m_name->text().trimmed().isEmpty() && row >= 0) {
                m_name->setText(
                    store->cell(QStringLiteral("CFGEQUIP"), row, QStringLiteral("EQUIPNAME"))
                        .trimmed());
            }
            showEquip();
        }
    });
    picker->open();
}

/* 厂站、间隔：按关联点的 SITEID、BAYID；没有关联点时按关联设备（CFGEQUIP）。 */
void ElementDialog::refreshPlace() {
    if (m_site == nullptr || m_bay == nullptr) {
        return;
    }
    PointPlace place;
    bool known =
        m_hasBinding && m_catalog->pointPlace(m_binding.tableKind, m_binding.signalId, &place);
    if (!known && m_element.equipId > 0) {
        known = m_catalog->equipPlace(m_element.equipId, &place);
    }
    m_site->setText(known ? place.siteName : QString());
    m_bay->setText(known ? place.bayName : QString());
    m_site->setPlaceholderText(trDialog("关联点或设备后显示"));
    m_bay->setPlaceholderText(trDialog("关联点或设备后显示"));
}

QString ElementDialog::valueSample(double value) const {
    if (m_format == nullptr) {
        return QString();
    }
    AnalogTextFormat format;
    format.format = m_format->text().trimmed();
    format.prefix = m_prefix->text();
    format.suffix = m_suffix->text();
    format.showPlus = m_showPlus->isChecked();
    format.showMinus = m_showMinus->isChecked();
    format.showValue = m_showValue->isChecked();
    return formatAnalogText(value, format);
}

/* 「自动」那一项显示按接线识别出的电压：把本图元当成自动，和画面上别的图元一起识别一遍。下面一行写
 * 来源；选了手工的写「手工指定」；本图元按现在的设置有电压等级冲突时接着写出来。 */
void ElementDialog::refreshVoltage() {
    if (m_voltage == nullptr || m_loading) {
        return;
    }
    const CanvasSceneData &data = m_scene->document()->sceneData();
    const EquipVoltageMap equipKv = m_catalog->equipVoltages();
    CanvasSceneData asAuto = data;
    CanvasElement *self = asAuto.findElement(m_id);
    if (self == nullptr) {
        return;
    }
    // 属性窗里刚选的设备也算上（还没写回画面）。
    self->equipId = m_element.equipId;
    self->voltageAuto = true;
    self->lowVoltageAuto = true;
    const VoltageResult result = inferVoltages(asAuto, equipKv).results.value(m_id);
    QStringList conflicts;
    const QList<AssociationIssue> issues = inferVoltages(data, equipKv).issues;
    for (int i = 0; i < issues.size(); ++i) {
        if (issues.at(i).elementId == m_id) {
            conflicts << trDialog("与接线不一致：%1。").arg(issues.at(i).detail);
        }
    }
    QComboBox *combos[] = {m_voltage, m_lowVoltage};
    QLabel *hints[] = {m_voltageHint, m_lowVoltageHint};
    const VoltageSide sides[] = {result.high, result.low};
    for (int k = 0; k < 2; ++k) {
        if (combos[k] == nullptr) {
            continue;
        }
        const VoltageSide &side = sides[k];
        const bool known = side.source != VoltageSource::None && side.kv > 0.0;
        combos[k]->setItemText(
            0, known
                   ? trDialog("自动（按接线）：%1").arg(arp::ui::SymbolColors::voltageName(side.kv))
                   : trDialog("自动（按接线）：未识别"));
        const QColor color = known ? arp::ui::SymbolColors::voltage(side.kv) : QColor();
        combos[k]->setItemIcon(
            0, color.isValid() ? QIcon(colorSwatch(combos[k]->fontMetrics(), color)) : QIcon());
        QStringList lines;
        lines << (combos[k]->currentIndex() == 0 ? voltageSourceText(side, data)
                                                 : trDialog("手工指定，不随接线改变。"));
        if (k == 0) {
            lines += conflicts;
        }
        hints[k]->setText(lines.join(QLatin1Char('\n')));
    }
}

void ElementDialog::refreshSample() {
    if (m_sample == nullptr) {
        return;
    }
    if (!analogFormatValid(m_format->text())) {
        m_sample->setText(trDialog("显示格式只认 #、d、+ 和一个小数点，例如 ##.###；或者写 BCD"));
        return;
    }
    if (analogFormatIsBcd(m_format->text())) {
        m_sample->setText(trDialog("示例：8421 BCD 原值 0x17（23）显示为「%1」，0x1A 不是 BCD 码，"
                                   "显示为「%2」")
                              .arg(valueSample(23.0), valueSample(26.0)));
        return;
    }
    m_sample->setText(trDialog("示例：12.345 显示为「%1」，-12.345 显示为「%2」")
                          .arg(valueSample(12.345), valueSample(-12.345)));
}

void ElementDialog::collect() {
    if (m_chart != nullptr) {
        // 图元库拖出来的曲线元件只有 GRAID，配置时把种类一起记上。
        m_element.chart.kind = chartKindOf(m_element);
        m_element.chart.style = m_chart->chartStyle();
    }
    if (m_table != nullptr) {
        m_element.table = m_table->tableStyle();
    }
    if (m_name != nullptr) {
        m_element.label = m_name->text().trimmed();
    }
    if (m_text != nullptr) {
        m_element.label = m_text->text();
    }
    // 选「自动」时电压值留给按接线识别去改；选具体等级是手工指定。
    if (m_voltage != nullptr) {
        const double kv = m_voltage->currentData().toDouble();
        m_element.voltageAuto = kv < 0.0;
        m_element.voltageKv = kv < 0.0 ? m_element.voltageKv : kv;
    }
    if (m_lowVoltage != nullptr) {
        const double kv = m_lowVoltage->currentData().toDouble();
        m_element.lowVoltageAuto = kv < 0.0;
        m_element.lowVoltageKv = kv < 0.0 ? m_element.lowVoltageKv : kv;
    }
    if (m_handcart != nullptr) {
        m_element.handcart = m_handcart->isChecked();
    }
    int *windings[] = {&m_element.windingHigh, &m_element.windingMiddle, &m_element.windingLow};
    for (int side = 0; side < 3; ++side) {
        if (m_windings[side] != nullptr) {
            *windings[side] = m_windings[side]->currentData().toInt();
        }
    }
    if (m_format != nullptr) {
        ShapeStyle &style = m_element.style;
        style.valueFormat =
            analogFormatValid(m_format->text()) ? m_format->text().trimmed() : style.valueFormat;
        style.textAlign = m_align->currentData().toInt();
        style.prefix = m_prefix->text();
        style.suffix = m_suffix->text();
        style.showPlus = m_showPlus->isChecked();
        style.showMinus = m_showMinus->isChecked();
        style.showValue = m_showValue->isChecked();
    }
    if (m_textAlign != nullptr) {
        m_element.style.textAlign = m_textAlign->currentData().toInt();
    }
    if (m_x != nullptr) {
        m_element.x = m_x->value();
        m_element.y = m_y->value();
        m_element.opacity = m_opacity->value();
    }
    if (m_lineWidth != nullptr) {
        m_element.style.lineWidth = m_lineWidth->value();
        m_element.style.lineStyle = m_lineStyle->currentIndex() + 1;
        m_element.style.filled = m_filled->isChecked();
    }
    if (m_startAngle != nullptr) {
        m_element.style.startAngle = m_startAngle->value();
        m_element.style.spanAngle = m_spanAngle->value();
    }
    if (m_image != nullptr) {
        m_element.style.imagePath = m_image->text().trimmed();
        m_element.style.imageData = m_imageData;
    }
    if (m_netModel != nullptr) {
        m_element.netModel = m_netModel->text().trimmed();
    }
    if (m_fullScale != nullptr) {
        m_element.fullScale = m_fullScale->value();
    }
    if (m_linkType != nullptr) {
        const ControlLink link = static_cast<ControlLink>(m_linkType->currentData().toInt());
        m_element.style.linkType = static_cast<int>(link);
        m_element.style.targetPicId =
            link == ControlLink::Picture ? m_target->currentData().toLongLong() : 0;
        m_element.style.systemFunction =
            link == ControlLink::System ? m_target->currentData().toInt() : 0;
    }
}

bool ElementDialog::apply() {
    if (!m_editable) {
        return false;
    }
    collect();
    CanvasElement after = m_element;
    if (m_width != nullptr) {
        QSizeF size(m_width->value(), m_height->value());
        // 信号表格改了行数、没改高度时，按原来的行高跟着加高或减矮（用户 2026-11-23），字不缩放。
        const CanvasElement *before = m_scene->document()->sceneData().findElement(m_id);
        if (m_table != nullptr && before != nullptr &&
            std::fabs(size.height() - m_size.height()) <= 0.005) {
            const int oldRows = tableStyleOf(*before).rowCount;
            const int newRows = after.table.rowCount;
            if (oldRows != newRows && oldRows > 0) {
                size.setHeight(qRound(m_size.height() / (oldRows + 1) * (newRows + 1)));
            }
        }
        if (std::fabs(size.width() - m_size.width()) > 0.005 ||
            std::fabs(size.height() - m_size.height()) > 0.005) {
            resizeElement(&after, m_baseSize, m_size, size);
        }
    }
    if (m_statesTouched) {
        // 策略写进画面里的副本，保存画面时写回 SYMBOLGRPPOLICYINFO；本图元还没有策略行时新开一行。
        after.decision.remark = DecisionPolicyCodec::encodeRemarkV2(m_states);
        if (after.decision.policyRowId <= 0) {
            after.decision.policyRowId =
                PictureRepository::of(m_context)->nextPolicyRowId(m_scene->document()->sceneData());
        }
        if (after.decision.POLID <= 0) {
            after.decision.POLID = after.decision.policyRowId;
        }
        if (after.decision.GRPID <= 0) {
            after.decision.GRPID =
                symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(after.graId)).grpId;
        }
    }
    PointBinding binding = m_binding;
    binding.elementId = m_id;
    const bool hasBinding = m_hasBinding;
    const QString id = m_id;
    const StorePointCatalog *catalog = m_catalog;
    const QString name = after.label.isEmpty() ? m_profile.title : after.label;
    const bool changed = m_editor->edit(
        trDialog("修改「%1」的属性").arg(name),
        [id, after, binding, hasBinding, catalog](CanvasSceneData &d) -> int {
            CanvasElement *element = d.findElement(id);
            if (element == nullptr) {
                return 0;
            }
            const CanvasElement before = *element;
            const PointBinding *old = d.bindingForElement(id);
            const bool hadBinding = old != nullptr;
            const PointBinding oldBinding = hadBinding ? *old : PointBinding();
            *element = after;
            d.removeBinding(id);
            if (hasBinding) {
                d.setBinding(binding);
                // 曲线图元关联遥测时，曲线的实时数据跟它，历史曲线和统计图取它的第一条日存储。
                if (element->chart.kind != ChartElementKind::None &&
                    binding.tableKind == PointTableKind::RtAnalog &&
                    ChartDataService(catalog).bindRealtimeFromAnalog(element, binding) &&
                    (element->chart.kind == ChartElementKind::HistoryCurve ||
                     element->chart.kind == ChartElementKind::StatisticChart)) {
                    const QList<HtDayStoreDataRow> days =
                        catalog->dayStoreForLink(element->chart.linkId);
                    if (!days.isEmpty()) {
                        element->chart.dayStoreId = days.first().ID;
                    }
                }
            }
            const PointBinding *now = d.bindingForElement(id);
            return sameContent(before, hadBinding ? &oldBinding : nullptr, *element, now) ? 0 : 1;
        });
    if (changed) {
        // 以写进去的为准重新读一遍，下一次「应用」和它比。
        m_loading = true;
        load();
        if (m_width != nullptr) {
            m_width->setValue(m_size.width());
            m_height->setValue(m_size.height());
        }
        m_loading = false;
        refreshLinks();
        refreshStates();
        refreshVoltage();
        emit applied();
    }
    return changed;
}

}  // namespace canvas
}  // namespace arp
