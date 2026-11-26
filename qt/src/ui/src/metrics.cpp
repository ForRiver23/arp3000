#include "arp/ui/metrics.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QStringList>

namespace arp {
namespace ui {

QString Metrics::fontFamily()
{
    const QStringList preferred = QStringList()
        << QStringLiteral("Microsoft YaHei UI")
        << QStringLiteral("Microsoft YaHei")
        << QStringLiteral("WenQuanYi Micro Hei")
        << QStringLiteral("Noto Sans CJK SC");
    const QStringList installed = QFontDatabase().families();
    for (int i = 0; i < preferred.size(); ++i) {
        if (installed.contains(preferred.at(i))) {
            return preferred.at(i);
        }
    }
    return QStringLiteral("Sans Serif");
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
    // 灰度抗锯齿、只在竖直方向对齐像素（用户 2026-11-25「文字撕裂」「毛边过重」）：Windows 缺省的
    // ClearType 按彩色子像素画，150% 这类非整数缩放下字边发红发蓝、笔画粗细不匀；只做竖直对齐时
    // Qt 改用 DirectWrite 画字，横笔对齐像素、字形不被硬拉，中文笔画匀称。
    font.setStyleHint(QFont::SansSerif,
                      QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    font.setHintingPreference(QFont::PreferVerticalHinting);
    app->setFont(font);
}

void Metrics::prepareHighDpi()
{
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    // Qt 5 缺省把缩放比四舍五入成整数：150% 会按 200% 画（2560x1440 只剩 1280x720 逻辑像素，
    // 外框放不下），125% 又按 100% 画（字比系统小）。不取整才和系统设置一致。
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif
}

} // namespace ui
} // namespace arp
