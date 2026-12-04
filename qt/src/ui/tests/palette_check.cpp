#include "arp/ui/csv_text.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/page_registry.h"
#include "arp/ui/palette.h"
#include "arp/ui/session.h"
#include "arp/ui/layout_audit.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/style.h"
#include "arp/ui/symbol_colors.h"
#include "arp/ui/text_role.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"

#include <QAction>
#include <QApplication>
#include <QAbstractItemView>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QCursor>
#include <QElapsedTimer>
#include <QEvent>
#include <QFontComboBox>
#include <QFontMetrics>
#include <QImage>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QString>
#include <QStyleOption>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QWidget>

#include <cstdio>

namespace {

int failures = 0;

void expect(bool condition, const char *what)
{
    if (!condition) {
        std::fprintf(stderr, "arp_ui_palette_check: 失败 %s\n", what);
        ++failures;
    }
}

void checkPalette()
{
    using arp::ui::Palette;
    const QPalette palette = Palette::monitorPalette();
    expect(palette.color(QPalette::Active, QPalette::Window) == Palette::window(), "窗口底色");
    expect(Palette::window().lightness() < 80, "深色底");
    expect(palette.color(QPalette::Disabled, QPalette::Text) != palette.color(QPalette::Active, QPalette::Text),
           "禁用组字色与活动组不同");
    expect(palette.color(QPalette::Inactive, QPalette::Highlight) != palette.color(QPalette::Active, QPalette::Highlight),
           "非活动组选中色与活动组不同");
    expect(qApp->styleSheet().isEmpty(), "全程无样式表");

    const QPalette paper = Palette::paperPalette();
    expect(paper.color(QPalette::Active, QPalette::Base) == QColor(255, 255, 255), "纸面底色为白");
    expect(paper.color(QPalette::Active, QPalette::Text) == QColor(0, 0, 0), "纸面字色为黑");
    expect(paper.color(QPalette::Disabled, QPalette::Text) != paper.color(QPalette::Active, QPalette::Text),
           "纸面禁用组字色与活动组不同");
    using arp::ui::StatusColors;
    using arp::ui::StatusTone;
    expect(StatusColors::paperBackground(StatusTone::Alarm, true).lightness() > 160, "纸面告警底色是浅色");
    expect(StatusColors::paperBackground(StatusTone::Alarm, false) == QColor(255, 255, 255),
           "纸面已恢复告警退回白底");
}

void checkStatusColors()
{
    using arp::ui::StatusColors;
    using arp::ui::StatusTone;
    const QColor normal = StatusColors::background(StatusTone::Normal, true);
    expect(StatusColors::background(StatusTone::Alarm, true) != normal, "未复归告警有告警底色");
    expect(StatusColors::background(StatusTone::Alarm, false) == normal, "已恢复告警退回正常色");
    expect(StatusColors::foreground(StatusTone::LowAlarm, false) == StatusColors::foreground(StatusTone::Normal, true),
           "已恢复超下限退回正常字色");
    expect(StatusColors::background(StatusTone::CommBreak, false) != normal, "通讯中断不受复归影响");
}

void checkSession()
{
    using arp::ui::Role;
    using arp::ui::Session;
    Session session;
    expect(session.allows(Role::Anonymous), "匿名页未登录可见");
    expect(!session.allows(Role::Monitor), "监视页未登录不可见");
    session.begin(QStringLiteral("监视"), Role::Monitor);
    expect(session.allows(Role::Monitor), "监视角色可进监视页");
    expect(!session.allows(Role::Maintenance), "监视角色不可进维护页");
    session.end();
    expect(!session.isLoggedIn() && !session.allows(Role::Monitor), "退出后回到未登录");
}

void checkRegistry()
{
    using arp::ui::PageRegistry;
    using arp::ui::PageSpec;
    using arp::ui::Role;
    PageRegistry registry;
    PageSpec spec;
    spec.id = QStringLiteral("sld.main");
    spec.menuGroup = QStringLiteral("监控");
    spec.menuTitle = QStringLiteral("主接线图");
    spec.requiredRole = Role::Anonymous;
    spec.create = [](QWidget *) -> QWidget * { return nullptr; };
    expect(registry.add(spec), "首次注册成功");
    expect(!registry.add(spec), "重复 id 被拒绝");
    PageSpec empty = spec;
    empty.id.clear();
    expect(!registry.add(empty), "空 id 被拒绝");
    expect(registry.find(QStringLiteral("sld.main")) != nullptr, "按 id 查找");
    expect(registry.pages().size() == 1, "页数正确");
}

void checkSymbolColors()
{
    using arp::ui::SymbolColors;
    expect(SymbolColors::closed() != SymbolColors::open(), "合位与分位颜色不同");
    expect(SymbolColors::indeterminate() != SymbolColors::closed(), "不定态与合位颜色不同");
    expect(SymbolColors::ink(true) != SymbolColors::ink(false), "深底与浅底墨色不同");
    const double levels[] = {1000.0, 800.0, 750.0, 500.0, 330.0, 220.0, 110.0, 66.0, 60.0,
                             35.0, 20.0, 10.0, 6.0, 0.4};
    for (unsigned i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        expect(SymbolColors::hasVoltage(levels[i]), "电压等级有配色");
    }
    expect(!SymbolColors::hasVoltage(154.0), "表外电压等级无配色");
    // 有 RGB 出处的几级按 DL/T 1230 送审稿逐值核对（docs/ui/sld-style.md 第 3 节）。
    expect(SymbolColors::voltage(500.0) == QColor(255, 0, 0), "500 kV 为红");
    expect(SymbolColors::voltage(220.0) == QColor(128, 0, 128), "220 kV 为紫");
    expect(SymbolColors::voltage(110.0) == QColor(240, 65, 85), "110 kV 为朱红");
    expect(SymbolColors::voltage(35.0) == QColor(255, 255, 0), "35 kV 为鲜黄");
    expect(SymbolColors::voltage(750.0) == QColor(250, 128, 10), "750 kV 为橙");
    expect(SymbolColors::voltage(110.0) != SymbolColors::voltage(10.0), "110 kV 与 10 kV 配色不同");
    // 安全标示牌与模拟预演（sld-style 第 13 节）：闭锁牌红与合位纯红分开，提示牌就是检修黄，
    // 模拟预演紫条与红、绿、黄、白、品红都不同。
    expect(SymbolColors::signBan() == QColor(204, 0, 0), "闭锁牌为安全红 #CC0000");
    expect(SymbolColors::signBan() != SymbolColors::closed(), "闭锁牌红与合位红不同");
    expect(SymbolColors::signBanText() == QColor(255, 255, 255) &&
               SymbolColors::signNoticeText() == QColor(0, 0, 0),
           "闭锁牌白字、提示牌黑字");
    expect(SymbolColors::signOutline() == QColor(255, 255, 255), "标示牌白描边");
    expect(SymbolColors::simulationBar() == QColor(106, 27, 154) &&
               SymbolColors::simulationText() == QColor(255, 255, 255),
           "模拟预演提示条紫底白字");
    const QColor taken[] = {SymbolColors::closed(), SymbolColors::open(),
                            SymbolColors::indeterminate(), SymbolColors::maintenanceTag(),
                            SymbolColors::interruptedBlock(), SymbolColors::signBan()};
    for (const QColor &color : taken) {
        expect(SymbolColors::simulationBar() != color, "模拟预演紫条不与状态色重复");
    }
}

void checkGatedCreate()
{
    using arp::ui::PageRegistry;
    using arp::ui::PageSpec;
    using arp::ui::Role;
    using arp::ui::Session;
    PageRegistry registry;
    PageSpec open;
    open.id = QStringLiteral("realtime.six");
    open.menuGroup = QStringLiteral("监控");
    open.menuTitle = QStringLiteral("实时数据");
    open.requiredRole = Role::Anonymous;
    open.create = [](QWidget *parent) -> QWidget * { return new QWidget(parent); };
    PageSpec maintenance = open;
    maintenance.id = QStringLiteral("canvas.edit");
    maintenance.requiredRole = Role::Maintenance;
    registry.add(open);
    registry.add(maintenance);

    Session anonymous;
    QString error;
    expect(registry.visibleTo(anonymous).size() == 1, "匿名只看到匿名页");
    expect(registry.create(QStringLiteral("realtime.six"), anonymous, nullptr, &error) != nullptr,
           "匿名页可创建");
    expect(registry.create(QStringLiteral("canvas.edit"), anonymous, nullptr, &error) == nullptr
               && !error.isEmpty(), "匿名强行创建维护页被拒");
    expect(registry.create(QStringLiteral("no.such"), anonymous, nullptr, &error) == nullptr,
           "未知页面不创建");

    Session monitor;
    monitor.begin(QStringLiteral("监视"), Role::Monitor);
    expect(registry.visibleTo(monitor).size() == 1, "监视角色看不到维护页");
    expect(registry.create(QStringLiteral("canvas.edit"), monitor, nullptr, &error) == nullptr,
           "监视角色强行创建维护页被拒");

    Session maint;
    maint.begin(QStringLiteral("维护"), Role::Maintenance);
    expect(registry.visibleTo(maint).size() == 2, "维护角色看到全部页");
    QWidget *page = registry.create(QStringLiteral("canvas.edit"), maint, nullptr, &error);
    expect(page != nullptr, "维护角色可创建维护页");
    delete page;
}

int inkedPixels(const QImage &image)
{
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) > 64) {
                ++count;
            }
        }
    }
    return count;
}

void checkIcons()
{
    using arp::ui::IconKind;
    using arp::ui::Icons;
    const QList<IconKind> kinds = Icons::all();
    expect(kinds.size() == int(IconKind::TextUnderline) + 1, "每种图标都有画法");
    QList<QImage> normals;
    for (int i = 0; i < kinds.size(); ++i) {
        const QIcon icon = Icons::icon(kinds.at(i));
        const QImage normal = icon.pixmap(QSize(24, 24)).toImage();
        const QImage disabled = icon.pixmap(QSize(24, 24), QIcon::Disabled).toImage();
        const QImage small = icon.pixmap(QSize(16, 16)).toImage();
        expect(!icon.isNull() && normal.size() == QSize(24, 24), "图标按要求的尺寸出图");
        expect(inkedPixels(normal) > 24 && inkedPixels(small) > 12, "图标有笔画");
        expect(inkedPixels(normal) < 24 * 24 * 9 / 10, "图标留有透明底，不是一整块");
        expect(normal != disabled, "禁用态与正常态画法不同");
        for (int j = 0; j < normals.size(); ++j) {
            expect(normals.at(j) != normal, "图标两两不同");
        }
        normals.append(normal);
    }

    QAction plain(QStringLiteral("检查当前页(&K)"), nullptr);
    plain.setShortcut(QKeySequence(Qt::Key_F7));
    Icons::attach(&plain, IconKind::Check);
    expect(!plain.icon().isNull(), "动作配上图标");
    expect(plain.toolTip() == QStringLiteral("检查当前页 (%1)").arg(plain.shortcut().toString(QKeySequence::NativeText)),
           "悬停提示是去掉助记符的文字加快捷键");
    QAction custom(QStringLiteral("打开(&O)"), nullptr);
    custom.setToolTip(QStringLiteral("打开选中的节点"));
    Icons::attach(&custom, IconKind::Open);
    expect(custom.toolTip() == QStringLiteral("打开选中的节点"), "已有自定提示时保留");
    expect(Icons::plainText(QStringLiteral("导出模板…")) == QStringLiteral("导出模板"), "提示去掉省略号");
    expect(Icons::plainText(QStringLiteral("A&&B(&X)")) == QStringLiteral("A&B"), "提示去掉助记符，保留 &&");
}

/* 统一组件：状态色、命令按钮、文字角色、工具条按调色板明暗取色，各模块不再自己写。 */
void checkComponents()
{
    using arp::ui::CommandButton;
    using arp::ui::CommandRole;
    using arp::ui::IconKind;
    using arp::ui::Palette;
    using arp::ui::StatusColors;
    using arp::ui::StatusTone;
    using arp::ui::TextRole;
    using arp::ui::TextRoles;
    using arp::ui::ToolBar;

    QWidget paper;
    paper.setPalette(Palette::paperPalette());
    QLabel label(&paper);
    StatusColors::apply(&label, StatusTone::Alarm, true);
    expect(label.palette().color(QPalette::Window) == StatusColors::paperBackground(StatusTone::Alarm, true)
               && label.autoFillBackground(),
           "纸面上的告警取纸面状态色");
    StatusColors::apply(&label, StatusTone::Alarm, false);
    expect(label.palette().color(QPalette::Window) == paper.palette().color(QPalette::Window)
               && !label.autoFillBackground(),
           "告警复归后恢复继承的底色");
    QWidget dark;
    dark.setPalette(Palette::monitorPalette());
    QLabel darkLabel(&dark);
    StatusColors::apply(&darkLabel, StatusTone::Alarm, true);
    expect(darkLabel.palette().color(QPalette::Window) == StatusColors::background(StatusTone::Alarm, true),
           "深色底上的告警取深色状态色");

    QPushButton button(QStringLiteral("执行"), &paper);
    CommandButton::applyRole(&button, CommandRole::Primary);
    expect(button.font().bold() && button.palette().color(QPalette::Button) == QColor(255, 255, 255)
               && button.palette().color(QPalette::ButtonText) == QColor(0, 0, 0),
           "纸面主操作是白底黑字粗体");
    CommandButton::applyRole(&button, CommandRole::Cancel);
    expect(!button.font().bold() && button.palette().color(QPalette::Button) == paper.palette().color(QPalette::Button),
           "撤销是普通按钮");

    QLabel hint(&paper);
    TextRoles::apply(&hint, TextRole::Hint);
    expect(hint.palette().color(QPalette::WindowText) == Palette::paperMuted(), "说明文字用弱化色");
    QLabel title(&paper);
    TextRoles::apply(&title, TextRole::Title);
    expect(title.font().bold(), "分节标题加粗");

    ToolBar bar(QStringLiteral("测试"), QStringLiteral("toolbar.test"), &paper);
    QAction *save = bar.addCommand(QStringLiteral("保存(&S)"), IconKind::Save);
    QAction *kind = bar.addAction(QStringLiteral("四遥"));
    QToolButton *saveButton = qobject_cast<QToolButton *>(bar.widgetForAction(save));
    expect(saveButton != nullptr && saveButton->toolButtonStyle() == Qt::ToolButtonIconOnly && !save->icon().isNull()
               && save->toolTip() == QStringLiteral("保存"),
           "统一工具条：只显示图标，悬停是文字");
    expect(kind->icon().isNull(), "没配图标的动作照常显示文字");

    // 禁用的按钮悬停也要显示文字（Qt 自己不给禁用控件弹提示）。离屏平台下移光标不动真鼠标。
    save->setEnabled(false);
    paper.resize(300, 80);
    paper.show();
    QApplication::processEvents();
    QCursor::setPos(saveButton->mapToGlobal(saveButton->rect().center()));
    QEvent enter(QEvent::Enter);
    QApplication::sendEvent(saveButton, &enter);
    QElapsedTimer waited;
    waited.start();
    while (waited.elapsed() < 2000 && !QToolTip::isVisible()) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expect(QToolTip::isVisible() && QToolTip::text() == QStringLiteral("保存"), "禁用的工具条按钮悬停显示文字");
    QToolTip::hideText();
}

/* 版面检查本身要能查出问题：放不下的标签、下拉框和超出屏幕的窗口要报，放得下的不报。 */
void checkLayoutAudit()
{
    using arp::ui::LayoutAudit;
    QWidget host;
    host.resize(400, 200);
    QLabel label(QStringLiteral("一段放不下的说明文字"), &host);
    QComboBox combo(&host);
    combo.addItem(QStringLiteral("时间轴横向"));
    host.show();
    QApplication::processEvents();

    label.setGeometry(0, 0, label.sizeHint().width() / 2, label.sizeHint().height());
    combo.setGeometry(0, 40, combo.minimumSizeHint().height(), combo.sizeHint().height());
    const QStringList narrow = LayoutAudit::findProblems(&host, QSize(800, 600));
    expect(narrow.size() == 2, "版面检查查出放不下的标签和下拉框");

    label.resize(label.sizeHint());
    combo.resize(combo.sizeHint());
    expect(LayoutAudit::findProblems(&host, QSize(800, 600)).isEmpty(), "放得下时版面检查不报");
    expect(LayoutAudit::findProblems(&host, QSize(300, 600)).size() == 1, "窗口超出屏幕要报");
    host.hide();
}

void checkMetrics()
{
    const QFont font;
    const QFontMetrics metrics(font);
    expect(arp::ui::Metrics::rowHeight(metrics) == metrics.height() + 6, "行高 = 字高 + 6");
    expect(arp::ui::Metrics::gap() == 4, "间距为 4");
    expect(arp::ui::Metrics::bodyPointSize() == 10, "正文字号为 10pt");
}

} // namespace

/* 分区标题（QToolBox 页签）是整行平底：未选中取按钮面，当前分区取 Midlight，底边一条 Mid 色分隔线。 */
void checkStyle()
{
    expect(dynamic_cast<arp::ui::Style *>(qApp->style()) != nullptr, "applyPaper 设置 arp_ui 的 Style");
    QImage image(120, 24, QImage::Format_ARGB32);
    QStyleOptionToolBox option;
    option.rect = image.rect();
    option.palette = arp::ui::Palette::paperPalette();
    option.state = QStyle::State_Enabled;
    {
        QPainter painter(&image);
        qApp->style()->drawControl(QStyle::CE_ToolBoxTabShape, &option, &painter);
    }
    expect(image.pixelColor(60, 12) == option.palette.color(QPalette::Button),
           "分区标题平底，底色取按钮面");
    option.state |= QStyle::State_Selected;
    {
        QPainter painter(&image);
        qApp->style()->drawControl(QStyle::CE_ToolBoxTabShape, &option, &painter);
    }
    expect(image.pixelColor(60, 12) == option.palette.color(QPalette::Midlight),
           "当前分区底色略深");
    expect(image.pixelColor(60, 23) == option.palette.color(QPalette::Mid),
           "分区标题底边一条分隔线");
}

/* 下拉框弹出成有行数上限的下拉列表：三百个条目也只摆 maxVisibleItems 行，多的滚动，
 * 不像 Fusion 的菜单式弹出那样铺满整屏（「字体选择下拉框过高」）。 */
void checkComboPopup()
{
    QComboBox combo;
    for (int i = 0; i < 300; ++i) {
        combo.addItem(QStringLiteral("字体 %1").arg(i));
    }
    combo.setCurrentIndex(150);
    combo.show();
    QCoreApplication::processEvents();
    combo.showPopup();
    QCoreApplication::processEvents();
    const QWidget *popup = combo.view()->window();
    const int row = combo.view()->sizeHintForRow(0);
    expect(popup != &combo && popup->isVisible() && row > 0 &&
               popup->height() <= row * (combo.maxVisibleItems() + 2),
           "下拉框弹出列表最多摆 maxVisibleItems 行");
    combo.hidePopup();
    QCoreApplication::processEvents();
}

/* 灰色（含墨色、灰色、白色）：红绿蓝三个分量差不多。 */
bool grayish(QRgb pixel)
{
    return qAbs(qRed(pixel) - qGreen(pixel)) <= 12 && qAbs(qGreen(pixel) - qBlue(pixel)) <= 12;
}

/* 有笔画的像素都是灰的（单色细线，不带颜色）。 */
bool inkIsGray(const QImage &image)
{
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = image.pixel(x, y);
            if (qAlpha(pixel) > 128 && !grayish(pixel)) {
                return false;
            }
        }
    }
    return true;
}

/* 有笔画的像素平均亮度。 */
int inkLightness(const QImage &image)
{
    qint64 sum = 0;
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = image.pixel(x, y);
            if (qAlpha(pixel) > 128) {
                sum += qGray(pixel);
                ++count;
            }
        }
    }
    return count == 0 ? -1 : int(sum / count);
}

/* 画一个复选框指示（25 像素见方，透明底），widget 是菜单时只画勾。 */
QImage checkIndicator(QStyle::State state, const QWidget *widget)
{
    QImage image(25, 25, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    QStyleOptionButton option;
    option.rect = image.rect();
    option.palette = arp::ui::Palette::paperPalette();
    option.state = QStyle::State_Enabled | state;
    QPainter painter(&image);
    qApp->style()->drawPrimitive(QStyle::PE_IndicatorCheckBox, &option, &painter, widget);
    return image;
}

bool darkAt(const QImage &image, int x, int y)
{
    return qAlpha(image.pixel(x, y)) > 128 && qGray(image.pixel(x, y)) < 128;
}

/* 方框里面（让开边框两个像素）深色像素落在哪几行：返回个数，rows 记最上、最下一行。 */
int innerInk(const QImage &image, int *top, int *bottom)
{
    int count = 0;
    *top = image.height();
    *bottom = -1;
    for (int y = 2; y < image.height() - 2; ++y) {
        for (int x = 2; x < image.width() - 2; ++x) {
            if (darkAt(image, x, y)) {
                ++count;
                *top = qMin(*top, y);
                *bottom = qMax(*bottom, y);
            }
        }
    }
    return count;
}

/* Qt 自带控件按细线风格画（用户 2026-11-26「图标统一风格重新设计」）：标准图标是单色细线、两两
 * 不同、禁用变浅；复选框的勾、部分选中的横线、菜单里只画勾；数字框和单行输入框一样高；
 * 滚动条、进度条平的、没有颜色和渐变；提示框白底。 */
void checkLineControls()
{
    QStyle *style = qApp->style();
    const QStyle::StandardPixmap kinds[] = {
        QStyle::SP_MessageBoxWarning, QStyle::SP_MessageBoxInformation,
        QStyle::SP_MessageBoxQuestion, QStyle::SP_MessageBoxCritical,
        QStyle::SP_ArrowLeft, QStyle::SP_ArrowRight, QStyle::SP_ArrowUp, QStyle::SP_ArrowDown,
        QStyle::SP_ToolBarHorizontalExtensionButton, QStyle::SP_ToolBarVerticalExtensionButton,
        QStyle::SP_DockWidgetCloseButton, QStyle::SP_TitleBarNormalButton};
    QList<QImage> seen;
    bool allGray = true;
    bool allInked = true;
    bool allDistinct = true;
    bool disabledLighter = true;
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
        const QIcon icon = style->standardIcon(kinds[i]);
        const QImage normal = icon.pixmap(QSize(32, 32)).toImage();
        const QImage disabled = icon.pixmap(QSize(32, 32), QIcon::Disabled).toImage();
        allGray = allGray && inkIsGray(normal);
        allInked = allInked && inkedPixels(normal) > 30 && inkedPixels(normal) < 32 * 32 / 2;
        disabledLighter = disabledLighter && inkLightness(disabled) > inkLightness(normal) + 40;
        for (int j = 0; j < seen.size(); ++j) {
            allDistinct = allDistinct && seen.at(j) != normal;
        }
        seen.append(normal);
    }
    expect(allGray, "标准图标是单色（消息框、箭头、溢出、停靠窗按钮都不带颜色）");
    expect(allInked, "标准图标是细线，有笔画、不成块");
    expect(allDistinct, "标准图标两两不同");
    expect(disabledLighter, "标准图标禁用时变浅");
    const QImage clear =
        style->standardIcon(QStyle::SP_LineEditClearButton).pixmap(QSize(16, 16)).toImage();
    const QImage close =
        style->standardIcon(QStyle::SP_DockWidgetCloseButton).pixmap(QSize(16, 16)).toImage();
    expect(clear == close, "搜索框清除钮是细线叉，同停靠窗关闭");
    expect(style->pixelMetric(QStyle::PM_MessageBoxIconSize) == 32, "消息框图标 32");

    const QImage checked = checkIndicator(QStyle::State_On, nullptr);
    const QImage unchecked = checkIndicator(QStyle::State_Off, nullptr);
    const QImage partial = checkIndicator(QStyle::State_NoChange, nullptr);
    int top = 0;
    int bottom = 0;
    expect(darkAt(unchecked, 0, 12) && darkAt(unchecked, 12, 0) && !darkAt(unchecked, 1, 12) &&
               qGray(unchecked.pixel(12, 12)) == 255 && innerInk(unchecked, &top, &bottom) == 0,
           "复选框是一圈一个像素的细边、白底");
    expect(innerInk(checked, &top, &bottom) > 8 && bottom - top >= 6 && inkIsGray(checked),
           "勾选是细线勾，不带颜色");
    expect(innerInk(partial, &top, &bottom) > 5 && bottom - top <= 2 && top >= 10 && bottom <= 14,
           "部分选中是正中一道横线");
    QMenu menu;
    const QImage menuOff = checkIndicator(QStyle::State_Off, &menu);
    const QImage menuOn = checkIndicator(QStyle::State_On, &menu);
    expect(inkedPixels(menuOff) == 0 && !darkAt(menuOn, 0, 12) && inkedPixels(menuOn) > 10,
           "菜单里只画勾、不画方框");

    QLineEdit line;
    QSpinBox spin;
    expect(spin.sizeHint().height() == line.sizeHint().height(), "数字框和单行输入框一样高");
    QStyleOptionSpinBox spinOption;
    spinOption.initFrom(&spin);
    spinOption.rect = QRect(0, 0, 120, spin.sizeHint().height());
    spinOption.frame = true;
    spinOption.buttonSymbols = QAbstractSpinBox::UpDownArrows;
    const QRect up =
        style->subControlRect(QStyle::CC_SpinBox, &spinOption, QStyle::SC_SpinBoxUp);
    const QRect down =
        style->subControlRect(QStyle::CC_SpinBox, &spinOption, QStyle::SC_SpinBoxDown);
    const QRect edit =
        style->subControlRect(QStyle::CC_SpinBox, &spinOption, QStyle::SC_SpinBoxEditField);
    expect(up.bottom() < down.top() && up.left() == down.left() && edit.right() < up.left() &&
               spinOption.rect.contains(up) && spinOption.rect.contains(down),
           "数字框的上下按钮在右边一格，上下各半");

    QScrollBar bar(Qt::Horizontal);
    bar.setRange(0, 100);
    bar.resize(200, style->pixelMetric(QStyle::PM_ScrollBarExtent));
    const QImage barImage = bar.grab().toImage();
    expect(inkIsGray(barImage) && barImage.pixelColor(barImage.width() * 3 / 4, 1) ==
                                      arp::ui::Palette::paperPalette().color(QPalette::Window),
           "滚动条是平的灰色，没有颜色和渐变");

    QProgressBar progress;
    progress.setTextVisible(false);
    progress.setRange(0, 100);
    progress.setValue(50);
    progress.resize(200, 20);
    const QImage progressImage = progress.grab().toImage();
    const QColor fill = progress.palette().color(QPalette::Highlight);
    expect(progressImage.pixelColor(40, 5) == fill && progressImage.pixelColor(40, 14) == fill &&
               progressImage.pixelColor(160, 10) ==
                   progress.palette().color(QPalette::Base),
           "进度条是平的选中色块，不画渐变和斜纹");
    expect(QToolTip::palette().color(QPalette::ToolTipBase) == QColor(255, 255, 255),
           "提示框白底，跟程序调色板走");
}

/* 导出用的 CSV：含逗号、引号、回车、换行的字段加引号、引号写两遍；拆行能还原；引号不成对报错。 */
void checkCsvText()
{
    expect(arp::ui::csvField(QStringLiteral("abc")) == QStringLiteral("abc")
               && arp::ui::csvField(QStringLiteral("a,b")) == QStringLiteral("\"a,b\"")
               && arp::ui::csvField(QStringLiteral("说\"好\"")) == QStringLiteral("\"说\"\"好\"\"\"")
               && arp::ui::csvField(QStringLiteral("a\rb")) == QStringLiteral("\"a\rb\""),
           "CSV 字段按需加引号、引号写两遍");
    const QStringList fields = QStringList() << QStringLiteral("编号") << QStringLiteral("a,b")
                                             << QStringLiteral("x\"y") << QString();
    QStringList back;
    expect(arp::ui::splitCsvLine(arp::ui::csvLine(fields), &back) && back == fields,
           "CSV 一行连起来再拆开能还原");
    expect(!arp::ui::splitCsvLine(QStringLiteral("\"unclosed,1"), &back), "引号不成对报错");
}

/* 选择窗的树筛选：只按叶子的文字找，不分大小写；找到的叶子连同上层留着，没找到的整枝藏起来；
 * 清空搜索字全部显示。 */
void checkTreeFilter()
{
    QTreeWidget tree;
    QTreeWidgetItem *site = new QTreeWidgetItem(&tree, QStringList() << QStringLiteral("厂站一"));
    QTreeWidgetItem *bay = new QTreeWidgetItem(site, QStringList() << QStringLiteral("间隔甲"));
    QTreeWidgetItem *hit = new QTreeWidgetItem(bay, QStringList() << QStringLiteral("101 Breaker"));
    QTreeWidgetItem *miss = new QTreeWidgetItem(bay, QStringList() << QStringLiteral("102 刀闸"));
    QTreeWidgetItem *otherSite = new QTreeWidgetItem(&tree, QStringList() << QStringLiteral("厂站二"));
    new QTreeWidgetItem(otherSite, QStringList() << QStringLiteral("201 母线"));
    arp::ui::TreeFilter::apply(&tree, QStringLiteral("breaker"));
    expect(!hit->isHidden() && miss->isHidden() && !bay->isHidden() && !site->isHidden() &&
               otherSite->isHidden() && bay->isExpanded(),
           "树筛选只留找到的叶子和它的上层，并展开");
    arp::ui::TreeFilter::apply(&tree, QStringLiteral("间隔甲"));
    expect(site->isHidden(), "树筛选不按中间层的名称找");
    arp::ui::TreeFilter::apply(&tree, QString());
    expect(!hit->isHidden() && !miss->isHidden() && !otherSite->isHidden(), "清空搜索字全部显示");
}

/* 字体下拉框（FontBox::create）的弹出列表同普通下拉框，不画 Qt 自带的彩色「TT」字体图标
 * 和示例字。 */
void checkFontBox()
{
    QWidget host;
    QFontComboBox *fonts = arp::ui::FontBox::create(&host);
    fonts->ensurePolished();
    const QAbstractItemDelegate *delegate = fonts->view()->itemDelegate();
    expect(delegate != nullptr && fonts->itemDelegate() == delegate &&
               qstrcmp(delegate->metaObject()->className(), "QItemDelegate") == 0,
           "字体下拉框的条目同普通下拉框（QItemDelegate），不用 Qt 自带的字体条目画法");
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    checkPalette();
    checkStatusColors();
    checkSession();
    checkRegistry();
    checkMetrics();
    checkGatedCreate();
    checkSymbolColors();
    arp::ui::Palette::applyPaper(&app);
    checkStyle();
    checkComboPopup();
    checkFontBox();
    checkLineControls();
    checkTreeFilter();
    checkCsvText();
    checkIcons();
    checkComponents();
    checkLayoutAudit();
    if (failures != 0) {
        return 1;
    }
    std::printf("arp_ui_palette_check: 通过\n");
    return 0;
}
