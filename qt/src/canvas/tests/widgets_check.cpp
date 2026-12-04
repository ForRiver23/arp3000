/*
 * arp_canvas_widgets_check：图形组态的公共小部件（2026-12-04 组件样式审查整改，
 * docs/ui/studio-frame.md 2.1「颜色按钮与文字样式」）。
 *   - 颜色按钮：色样加颜色值；有空值时右边一格下拉「选择颜色… / 空值」，选空值是无效颜色、
 *     发一次信号；没有空值时不带下拉；程序里设颜色不发信号。
 *   - 线型下拉框：实线、虚线、点线、点划线四项，点划线读进来写回去还是点划线（原来属性窗只有
 *     三项，把点划线读成点线）；表里没有的线型按实线。
 *   - 文字样式的四行：字体、字号（磅，可缺省时 0 写「缺省」）、字形、颜色，行名带冒号；
 *     名称标注不带下划线。
 *   - 模板预览按设备像素比画（150% 缩放下 40×40 的格子画 60×60 像素）。
 */
#include "color_button.h"
#include "style_fields.h"
#include "template_palette.h"

#include "arp/canvas/template_repository.h"
#include "arp/core/version.h"
#include "arp/ui/palette.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFontComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QSpinBox>
#include <QTextStream>
#include <QWidget>

namespace {

using arp::canvas::ColorButton;

const char kProgram[] = "arp_canvas_widgets_check";

int g_failures = 0;
int g_passes = 0;

QTextStream &out() {
    static QTextStream stream(stdout);
    stream.setCodec("UTF-8");
    return stream;
}

void expect(bool condition, const QString &what) {
    if (condition) {
        ++g_passes;
        return;
    }
    ++g_failures;
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << kProgram << QStringLiteral(": 失败：") << what << QStringLiteral("\n");
}

void checkColorButton() {
    QWidget host;
    ColorButton button(QStringLiteral("缺省"), QStringLiteral("线条颜色"), &host);
    int emitted = 0;
    QColor last(1, 2, 3);
    QObject::connect(&button, &ColorButton::colorChanged, [&emitted, &last](const QColor &color) {
        ++emitted;
        last = color;
    });
    button.setColor(QColor(0x12, 0x34, 0x56));
    expect(button.color() == QColor(0x12, 0x34, 0x56) &&
               button.text() == QStringLiteral("#123456") && !button.icon().isNull() &&
               emitted == 0,
           QStringLiteral("颜色按钮写颜色值、有色样，程序里设颜色不发信号"));
    expect(button.toolButtonStyle() == Qt::ToolButtonTextBesideIcon,
           QStringLiteral("颜色按钮色样在左、字在右"));
    QMenu *menu = button.menu();
    expect(menu != nullptr && button.popupMode() == QToolButton::MenuButtonPopup &&
               menu->actions().size() == 2 &&
               menu->actions().at(0)->text() == QStringLiteral("选择颜色…") &&
               menu->actions().at(1)->text() == QStringLiteral("缺省"),
           QStringLiteral("有空值的颜色按钮右边一格下拉「选择颜色… / 缺省」"));
    if (menu != nullptr && menu->actions().size() == 2) {
        menu->actions().at(1)->trigger();
    }
    expect(!button.color().isValid() && button.text() == QStringLiteral("缺省") && emitted == 1 &&
               !last.isValid(),
           QStringLiteral("选空值：颜色无效、按钮写空值的叫法、发一次信号"));

    ColorButton plain(QString(), QStringLiteral("曲线颜色"), &host);
    plain.setColor(QColor(Qt::red));
    expect(plain.menu() == nullptr && plain.popupMode() == QToolButton::DelayedPopup &&
               plain.text() == QStringLiteral("#ff0000"),
           QStringLiteral("没有空值的颜色按钮不带下拉"));
}

void checkLineStyle() {
    QWidget host;
    QComboBox *combo = arp::canvas::createLineStyleCombo(&host);
    expect(combo->count() == 4 && combo->itemData(3).toInt() == int(Qt::DashDotLine),
           QStringLiteral("线型四项：实线、虚线、点线、点划线"));
    bool icons = true;
    for (int i = 0; i < combo->count(); ++i) {
        icons = icons && !combo->itemIcon(i).isNull();
    }
    expect(icons, QStringLiteral("线型每项前面有样例"));
    arp::canvas::setLineStyle(combo, int(Qt::DashDotLine));
    expect(arp::canvas::lineStyleOf(combo) == int(Qt::DashDotLine),
           QStringLiteral("点划线读进来写回去还是点划线"));
    arp::canvas::setLineStyle(combo, int(Qt::DashDotDotLine));
    expect(arp::canvas::lineStyleOf(combo) == int(Qt::SolidLine),
           QStringLiteral("表里没有的线型按实线"));
}

QString rowLabel(QFormLayout *form, int row) {
    QLayoutItem *item = form->itemAt(row, QFormLayout::LabelRole);
    const QLabel *label = item != nullptr ? qobject_cast<QLabel *>(item->widget()) : nullptr;
    return label != nullptr ? label->text() : QString();
}

void checkTextStyle() {
    QWidget host;
    QFormLayout *form = new QFormLayout(&host);
    arp::canvas::TextStyleOptions options;
    options.defaultSize = true;
    options.noColor = QStringLiteral("缺省");
    const arp::canvas::TextStyleFields fields = arp::canvas::addTextStyleRows(form, &host, options);
    expect(form->rowCount() == 4 && rowLabel(form, 0) == QStringLiteral("字体：") &&
               rowLabel(form, 1) == QStringLiteral("字号：") &&
               rowLabel(form, 2) == QStringLiteral("字形：") &&
               rowLabel(form, 3) == QStringLiteral("颜色："),
           QStringLiteral("文字样式四行：字体、字号、字形、颜色，行名带冒号"));
    expect(fields.family != nullptr && fields.bold != nullptr && fields.italic != nullptr &&
               fields.underline != nullptr && fields.color != nullptr,
           QStringLiteral("文字样式有字体、粗体、斜体、下划线、颜色"));
    fields.size->setValue(0);
    expect(fields.size->minimum() == 0 && fields.size->text() == QStringLiteral("缺省") &&
               fields.size->suffix() == QStringLiteral(" 磅"),
           QStringLiteral("能取缺省的字号 0 写「缺省」，其余带「磅」"));

    QWidget labelHost;
    QFormLayout *labelForm = new QFormLayout(&labelHost);
    arp::canvas::TextStyleOptions labelOptions;
    labelOptions.underline = false;
    labelOptions.noColor = QStringLiteral("缺省");
    const arp::canvas::TextStyleFields label =
        arp::canvas::addTextStyleRows(labelForm, &labelHost, labelOptions);
    expect(label.underline == nullptr && label.size->minimum() > 0 &&
               label.size->specialValueText().isEmpty(),
           QStringLiteral("名称标注的文字样式没有下划线、字号没有缺省"));
}

/* 目检用：文字样式四行、几种颜色按钮和线型下拉框排在一张表单里截图。 */
bool snap(const QString &dir) {
    QWidget sheet;
    QFormLayout *form = new QFormLayout(&sheet);
    arp::canvas::TextStyleOptions options;
    options.defaultSize = true;
    options.noColor = QStringLiteral("缺省");
    const arp::canvas::TextStyleFields fields =
        arp::canvas::addTextStyleRows(form, &sheet, options);
    fields.color->setColor(QColor(0xD8, 0xE0, 0xEA));
    ColorButton *line = new ColorButton(QStringLiteral("缺省"), QStringLiteral("线条颜色"), &sheet);
    ColorButton *keep =
        new ColorButton(QStringLiteral("不改颜色"), QStringLiteral("图形颜色"), &sheet);
    keep->setColor(QColor(Qt::red));
    QComboBox *style = arp::canvas::createLineStyleCombo(&sheet);
    arp::canvas::setLineStyle(style, int(Qt::DashDotLine));
    form->addRow(QStringLiteral("线条颜色："), line);
    form->addRow(QStringLiteral("图形颜色："), keep);
    form->addRow(QStringLiteral("线型："), style);
    sheet.adjustSize();
    return sheet.grab().save(dir + QStringLiteral("/canvas-widgets.png"));
}

void checkTemplatePreview() {
    arp::canvas::TemplateEntry entry;
    const QPixmap normal = arp::canvas::TemplatePalette::preview(entry, QSize(40, 40), 1.0);
    const QPixmap scaled = arp::canvas::TemplatePalette::preview(entry, QSize(40, 40), 1.5);
    expect(normal.size() == QSize(40, 40) && scaled.size() == QSize(60, 60) &&
               qFuzzyCompare(scaled.devicePixelRatio(), 1.5),
           QStringLiteral("模板预览按设备像素比画，150% 缩放下不发虚"));
}

}  // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    arp::ui::Palette::applyPaper(&app);
    const QStringList args = app.arguments();
    QString snapDir;
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help")) {
            out() << QStringLiteral(
                "用法：arp_canvas_widgets_check [--snap <目录>]\n"
                "核对图形组态的公共小部件：颜色按钮、线型下拉框、文字样式的几行、\n"
                "模板预览的像素比。\n"
                "  --snap <目录>  另存这些小部件排在一张表单里的截图 canvas-widgets.png（目检用，\n"
                "                 Windows 上要用 windows 平台才有字）\n");
            return 0;
        }
        if (args.at(i) == QLatin1String("--snap") && i + 1 < args.size()) {
            snapDir = args.at(++i);
            QDir().mkpath(snapDir);
            continue;
        }
        if (args.at(i) == QLatin1String("--version")) {
            out() << kProgram << QStringLiteral(" ")
                  << QString::fromLatin1(ARP_CORE_VERSION_STRING) << QStringLiteral("\n");
            return 0;
        }
        QTextStream err(stderr);
        err.setCodec("UTF-8");
        err << kProgram << QStringLiteral(": 未知选项：") << args.at(i)
            << QStringLiteral("（用 --help 查看用法）\n");
        return 2;
    }
    checkColorButton();
    checkLineStyle();
    checkTextStyle();
    checkTemplatePreview();
    if (!snapDir.isEmpty()) {
        expect(snap(snapDir), QStringLiteral("存截图到 ") + snapDir);
    }
    out() << kProgram << QStringLiteral(": %1 项通过，%2 项失败\n").arg(g_passes).arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}
