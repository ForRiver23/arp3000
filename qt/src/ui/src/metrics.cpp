#include "arp/ui/metrics.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QStringList>

namespace arp {
namespace ui {

namespace {

QString resolveFontFamily()
{
    // Linux 中文 locale（如 LANG=zh_CN.UTF-8）下，Fontconfig/Qt 返回本地化家族名「文泉驿微米黑」，
    // 同时列出英文名与本地化名，避免跳过已装的文泉驿微米黑而落回 Noto Sans CJK SC。
    const QStringList preferred = QStringList()
        << QStringLiteral("Microsoft YaHei UI")
        << QStringLiteral("Microsoft YaHei")
        << QStringLiteral("微软雅黑")
        << QStringLiteral("WenQuanYi Micro Hei")
        << QStringLiteral("文泉驿微米黑")
        << QStringLiteral("Noto Sans CJK SC");
    const QStringList installed = QFontDatabase().families();
    for (int i = 0; i < preferred.size(); ++i) {
        if (installed.contains(preferred.at(i))) {
            return preferred.at(i);
        }
    }
    return QStringLiteral("Sans Serif");
}

} // namespace

/* 字体名在绘制路径上频繁取（图元名称、角标、遥测字），每次新建 QFontDatabase 在字体多的 Linux 上
 * 很慢：程序里第一次查到就记住（装字体要重启程序才生效，与 Qt 自己的字体库一致）。还没有
 * QGuiApplication 时查不到字体库，不记，下次再查。只在界面线程调用。 */
QString Metrics::fontFamily()
{
    static QString cached;
    if (cached.isEmpty()) {
        const QString family = resolveFontFamily();
        if (QGuiApplication::instance() == nullptr) {
            return family;
        }
        cached = family;
    }
    return cached;
}

int Metrics::bodyPointSize()
{
    return 10;
}

int Metrics::gap()
{
    return 4;
}

int Metrics::rowHeight(const QFontMetrics &metrics)
{
    return metrics.height() + 6;
}

int Metrics::treeRowHeight(const QFontMetrics &metrics)
{
    return metrics.height() + 2;
}

int Metrics::treeBoxSide(const QFontMetrics &metrics)
{
    int side = metrics.height() / 2;
    if (side % 2 == 0) {
        ++side;
    }
    return qBound(9, side, 15);
}

int Metrics::treeIndent(const QFontMetrics &metrics)
{
    return treeBoxSide(metrics) * 2 + 1;
}

void Metrics::applyFont(QApplication *app)
{
    if (app == nullptr) {
        return;
    }
    QFont font(fontFamily());
    font.setPointSize(bodyPointSize());
    applyTextRendering(&font);
    app->setFont(font);
}

void Metrics::applyTextRendering(QFont *font)
{
    // 灰度抗锯齿（用户 2026-11-25「文字撕裂」「毛边过重」，2026-11-27「字体毛边」）：Windows 缺省的
    // ClearType 按彩色子像素画，150% 这类非整数缩放下字边发蓝发橙。Qt 5.15 只做竖直对齐、不对齐时
    // 走 DirectWrite，它不认 NoSubpixelAntialias，照样画彩边（实测黑底白字一半亮像素带彩）；全对齐
    // 走 GDI，认灰度抗锯齿，没有彩边，笔画对齐像素也更清楚。
    font->setStyleHint(QFont::SansSerif,
                       QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    font->setHintingPreference(QFont::PreferFullHinting);
}

void Metrics::prepareHighDpi()
{
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    // Qt 5 在 Windows 上给每个对话框的标题栏加一个「?」，点了什么也不做；全部程序统一去掉，
    // 不再各个对话框自己清 WindowContextHelpButtonHint。
    QCoreApplication::setAttribute(Qt::AA_DisableWindowContextHelpButton);
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    // Qt 5 缺省把缩放比四舍五入成整数：150% 会按 200% 画（2560x1440 只剩 1280x720 逻辑像素，
    // 外框放不下），125% 又按 100% 画（字比系统小）。不取整才和系统设置一致。
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif
}

} // namespace ui
} // namespace arp
