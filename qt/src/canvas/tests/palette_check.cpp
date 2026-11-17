/*
 * arp_canvas_palette_check：图元库预览带颜色（docs/ui/studio-frame.md 4.2，用户 2026-11-13 要求）。
 * 预览底色同编辑画布（黑），一次设备按所选电压等级着色（缺省 35kV，可选「不着色」），曲线、信号灯、
 * 压板、目录型标注不随电压等级变；母线在小预览里保留厚度；拖出去的数据带上电压等级。
 * 有分合位置的图元（开关、压板）按「分」画，是绿色（用户 2026-11-17）。
 * 颜色按色调比（细线抗锯齿后很少有像素正好等于电压色）。--snap <目录> 另存预览总表和面板截图。
 */
#include "symbol_palette.h"

#include "arp/core/version.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/message_log.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/ui/palette.h"
#include "arp/ui/symbol_colors.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QImage>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QTextStream>

namespace {

using arp::canvas::SymbolPalette;

const char kProgram[] = "arp_canvas_palette_check";
const int kSide = 48;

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

/* 色调与 color 相近（差 12 度以内，跨 0 度也算）、饱和、够亮的像素数。 */
int pixelsOfHue(const QImage &image, const QColor &color) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = QColor::fromRgb(image.pixel(x, y));
            const int diff = qAbs(c.hue() - color.hue());
            if (c.saturation() > 120 && c.value() > 120 && qMin(diff, 360 - diff) <= 12) {
                ++count;
            }
        }
    }
    return count;
}

int saturatedPixels(const QImage &image) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = QColor::fromRgb(image.pixel(x, y));
            count += c.saturation() > 120 && c.value() > 120 ? 1 : 0;
        }
    }
    return count;
}

/* 有不暗的像素的行数：母线这种扁长图元在小预览里的厚度。 */
int inkedRows(const QImage &image) {
    int rows = 0;
    for (int y = 0; y < image.height(); ++y) {
        bool inked = false;
        for (int x = 0; x < image.width() && !inked; ++x) {
            inked = QColor::fromRgb(image.pixel(x, y)).value() > 120;
        }
        rows += inked ? 1 : 0;
    }
    return rows;
}

QList<qint64> paletteKinds(SymbolPalette *palette) {
    QList<qint64> kinds;
    for (int i = 0; i < palette->list()->count(); ++i) {
        const QVariant graId = palette->list()->item(i)->data(Qt::UserRole + 2);
        if (graId.isValid() && graId.toLongLong() > 0) {
            kinds << graId.toLongLong();
        }
    }
    return kinds;
}

void checkColors(SymbolPalette *palette) {
    QComboBox *box = palette->voltageBox();
    expect(box->itemText(0) == QStringLiteral("不着色") && palette->voltageKv() == 35.0,
           QStringLiteral("电压等级第一项是「不着色」，缺省 35kV"));
    expect(box->count() == arp::ui::SymbolColors::voltageLevels().size() + 1 &&
               !box->itemIcon(1).isNull(),
           QStringLiteral("电压等级列出全部等级，每项带色块"));

    const QImage breaker = palette->preview(arp::symbols::SymbolKindBreaker, kSide).toImage();
    expect(QColor::fromRgb(breaker.pixel(0, 0)) == QColor(0, 0, 0),
           QStringLiteral("预览底色同编辑画布，是黑的"));
    const QColor green = arp::ui::SymbolColors::open();
    expect(pixelsOfHue(breaker, green) > 20,
           QStringLiteral("断路器预览按分位画，是绿色：%1 个像素").arg(pixelsOfHue(breaker, green)));
    const QImage transformer =
        palette->preview(arp::symbols::SymbolKindTransformer2, kSide).toImage();
    const QColor yellow = arp::ui::SymbolColors::voltage(35.0);
    expect(pixelsOfHue(transformer, yellow) > 20,
           QStringLiteral("35kV 的变压器预览是黄色：%1 个像素")
               .arg(pixelsOfHue(transformer, yellow)));
    const QImage bus = palette->preview(arp::symbols::SymbolKindBusbar, kSide).toImage();
    expect(inkedRows(bus) >= 3, QStringLiteral("母线预览保留厚度：%1 行").arg(inkedRows(bus)));

    // 换 110kV：一次设备跟着变色，没有端子的图元（信号灯、曲线、压板、标注）不变。
    const QList<qint64> kinds = paletteKinds(palette);
    QList<QImage> at35;
    for (int i = 0; i < kinds.size(); ++i) {
        at35 << palette->preview(kinds.at(i), kSide).toImage();
    }
    palette->setVoltageKv(110.0);
    const QColor red = arp::ui::SymbolColors::voltage(110.0);
    const QImage transformer110 =
        palette->preview(arp::symbols::SymbolKindTransformer2, kSide).toImage();
    expect(pixelsOfHue(transformer110, red) > 20 && pixelsOfHue(transformer110, yellow) == 0,
           QStringLiteral("110kV 的变压器预览是红色"));
    int primary = 0;
    int other = 0;
    for (int i = 0; i < kinds.size(); ++i) {
        const arp::symbols::SymbolKind kind = static_cast<arp::symbols::SymbolKind>(kinds.at(i));
        const bool takes = !arp::symbols::SymbolKindTable::info(kind).terminals.isEmpty();
        const QImage now = palette->preview(kinds.at(i), kSide).toImage();
        if (takes) {
            ++primary;
            expect(now != at35.at(i),
                   QStringLiteral("一次设备 %1 随电压等级变色").arg(kinds.at(i)));
        } else {
            ++other;
            expect(now == at35.at(i),
                   QStringLiteral("没有端子的图元 %1 不取电压色").arg(kinds.at(i)));
        }
    }
    expect(primary > 5 && other > 0,
           QStringLiteral("图元库里既有一次设备也有别的图元：%1、%2").arg(primary).arg(other));

    palette->setVoltageKv(0.0);
    const QImage plain = palette->preview(arp::symbols::SymbolKindTransformer2, kSide).toImage();
    expect(saturatedPixels(plain) == 0, QStringLiteral("「不着色」时变压器预览没有彩色"));
    palette->setVoltageKv(35.0);
}

/* 拖出去的数据带上所选电压等级：「GRAID|名称|35」。 */
void checkDrag(SymbolPalette *palette) {
    QListWidget *list = palette->list();
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->data(Qt::UserRole + 2).toLongLong() != arp::symbols::SymbolKindBreaker) {
            continue;
        }
        QMimeData *mime = list->model()->mimeData(QModelIndexList() << list->model()->index(i, 0));
        const QString data =
            mime == nullptr
                ? QString()
                : QString::fromUtf8(mime->data(QLatin1String(arp::studio::kSymbolMimeType)));
        delete mime;
        expect(data.section(QLatin1Char('|'), 2, 2) == QStringLiteral("35"),
               QStringLiteral("拖出的数据带电压等级：") + data);
        return;
    }
    expect(false, QStringLiteral("图元库里有断路器"));
}

/* 截图：全部图元按 35kV 的预览总表，和面板本身。 */
bool snap(SymbolPalette *palette, const QString &dir) {
    const QList<qint64> kinds = paletteKinds(palette);
    const int columns = 8;
    const int rows = (kinds.size() + columns - 1) / columns;
    QImage sheet(columns * (kSide + 4), rows * (kSide + 4), QImage::Format_RGB32);
    sheet.fill(QColor(32, 32, 32));
    QPainter painter(&sheet);
    for (int i = 0; i < kinds.size(); ++i) {
        painter.drawPixmap((i % columns) * (kSide + 4) + 2, (i / columns) * (kSide + 4) + 2,
                           palette->preview(kinds.at(i), kSide));
    }
    painter.end();
    palette->resize(360, 640);
    QApplication::processEvents();
    return sheet.save(QDir(dir).filePath(QStringLiteral("palette-previews.png"))) &&
           palette->grab().save(QDir(dir).filePath(QStringLiteral("palette-panel.png")));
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
                "用法：arp_canvas_palette_check [--snap <目录>]\n"
                "核对图元库预览的颜色：黑底、一次设备按电压等级着色、别的图元不着色、母线厚度、\n"
                "拖出的数据带电压等级。\n"
                "  --snap <目录>  另存预览总表 palette-previews.png 和面板 palette-panel.png\n");
            return 0;
        }
        if (args.at(i) == QLatin1String("--version")) {
            out() << kProgram << QStringLiteral(" ") << QString::fromLatin1(ARP_CORE_VERSION_STRING)
                  << QStringLiteral("\n");
            return 0;
        }
        if (args.at(i) == QLatin1String("--snap") && i + 1 < args.size()) {
            snapDir = args.at(++i);
            QDir().mkpath(snapDir);
            continue;
        }
        QTextStream err(stderr);
        err.setCodec("UTF-8");
        err << kProgram << QStringLiteral(": 未知选项：") << args.at(i)
            << QStringLiteral("（用 --help 查看用法）\n");
        return 2;
    }
    arp::studio::StudioStore store;
    arp::studio::MessageLog log;
    arp::studio::StudioContext context(&store, &log);
    SymbolPalette palette(&context);
    checkColors(&palette);
    checkDrag(&palette);
    if (!snapDir.isEmpty()) {
        expect(snap(&palette, snapDir), QStringLiteral("存截图到 ") + snapDir);
    }
    out() << kProgram << QStringLiteral(": %1 项通过，%2 项失败\n").arg(g_passes).arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}
