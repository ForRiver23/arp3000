#include "arp/ui/icons.h"

#include "arp/ui/palette.h"

#include <QAction>
#include <QGuiApplication>
#include <QImage>
#include <QKeySequence>
#include <QPixmap>
#include <QSize>

// arp_ui 是静态库，库里的资源要显式登记；Q_INIT_RESOURCE 只能在全局命名空间里用。
static bool registerIconResources() {
    Q_INIT_RESOURCE(arp_ui_icons);
    return true;
}

namespace arp {
namespace ui {

namespace {

struct IconFile {
    IconKind kind;
    const char *name;
};

const IconFile kIconFiles[] = {
    {IconKind::New, "new"},
    {IconKind::Open, "open"},
    {IconKind::Save, "save"},
    {IconKind::Undo, "undo"},
    {IconKind::Redo, "redo"},
    {IconKind::Cut, "cut"},
    {IconKind::Copy, "copy"},
    {IconKind::Paste, "paste"},
    {IconKind::Delete, "delete"},
    {IconKind::Check, "check"},
    {IconKind::AlignLeft, "align_left"},
    {IconKind::AlignRight, "align_right"},
    {IconKind::AlignTop, "align_top"},
    {IconKind::AlignBottom, "align_bottom"},
    {IconKind::AlignHorizontalCenter, "align_hcenter"},
    {IconKind::AlignVerticalCenter, "align_vcenter"},
    {IconKind::DistributeHorizontal, "distribute_h"},
    {IconKind::DistributeVertical, "distribute_v"},
    {IconKind::Rotate, "rotate"},
    {IconKind::FlipHorizontal, "flip_h"},
    {IconKind::FlipVertical, "flip_v"},
    {IconKind::ZoomIn, "zoom_in"},
    {IconKind::ZoomOut, "zoom_out"},
    {IconKind::ZoomFit, "zoom_fit"},
    {IconKind::ZoomActual, "zoom_actual"},
    {IconKind::Grid, "grid"},
    {IconKind::Snap, "snap"},
    {IconKind::Ruler, "ruler"},
    {IconKind::Preview, "preview"},
    {IconKind::AddRow, "add_row"},
    {IconKind::CopyRow, "copy_row"},
    {IconKind::RemoveRow, "remove_row"},
    {IconKind::RecordDetail, "record_detail"},
    {IconKind::Export, "export"},
    {IconKind::Import, "import"},
    {IconKind::Reload, "reload"},
    {IconKind::AcknowledgeAll, "acknowledge_all"},
    {IconKind::Pause, "pause"},
    {IconKind::Print, "print"},
    {IconKind::History, "history"},
    {IconKind::Settings, "settings"},
    {IconKind::Hide, "hide"},
    {IconKind::Sort, "sort"},
    {IconKind::Table, "table"},
    {IconKind::Diagram, "diagram"},
    {IconKind::Alarm, "alarm"},
    {IconKind::Monitor, "monitor"},
    {IconKind::Studio, "studio"},
    {IconKind::Apps, "apps"},
    {IconKind::User, "user"},
    {IconKind::Power, "power"},
    {IconKind::Mute, "mute"},
    {IconKind::Folder, "folder"},
    {IconKind::Document, "document"},
    {IconKind::ShapeLine, "shape_line"},
    {IconKind::ShapePolyline, "shape_polyline"},
    {IconKind::ShapeRect, "shape_rect"},
    {IconKind::ShapeRoundRect, "shape_roundrect"},
    {IconKind::ShapeEllipse, "shape_ellipse"},
    {IconKind::ShapeArc, "shape_arc"},
    {IconKind::ShapePolygon, "shape_polygon"},
    {IconKind::ShapeText, "shape_text"},
    {IconKind::ShapeImage, "shape_image"},
    {IconKind::ShapeButton, "shape_button"},
    {IconKind::ShapeValue, "shape_value"},
    {IconKind::TextBold, "text_bold"},
    {IconKind::TextItalic, "text_italic"},
    {IconKind::TextUnderline, "text_underline"},
};

const int kIconCount = int(sizeof(kIconFiles) / sizeof(kIconFiles[0]));

struct AppFile {
    AppIcon kind;
    const char *name;
};

const AppFile kAppFiles[] = {
    {AppIcon::Client, "client"},
    {AppIcon::Studio, "studio"},
    {AppIcon::Launcher, "launcher"},
    {AppIcon::DbConfig, "dbcfg"},
    {AppIcon::Maint, "maint"},
    {AppIcon::FepView, "fep_view"},
    {AppIcon::RealtimeDb, "rtdb"},
    {AppIcon::Front, "front"},
    {AppIcon::Scada, "scada"},
    {AppIcon::Calc, "calc"},
    {AppIcon::History, "history"},
    {AppIcon::Standby, "standby"},
    {AppIcon::Sound, "sound"},
    {AppIcon::Archive, "archive"},
};

const int kAppCount = int(sizeof(kAppFiles) / sizeof(kAppFiles[0]));

/* 菜单和表格里的图标 16 像素、工具条 24 像素，开了系统缩放后 Qt 按「逻辑尺寸 × 缩放比」取图：
 * 100%、150%、200% 下都有原尺寸的图；125% 之类取大一档的图缩小。 */
const int kSides[] = {16, 24, 32, 36, 48};
const int kSideCount = int(sizeof(kSides) / sizeof(kSides[0]));

/* .ico 的常用尺寸，与 arp_ui_icon_check --export-ico 写进 .ico 的一致。 */
const int kAppSides[] = {16, 24, 32, 48, 64, 128, 256};
const int kAppSideCount = int(sizeof(kAppSides) / sizeof(kAppSides[0]));

void ensureResources() {
    static const bool registered = registerIconResources();
    Q_UNUSED(registered);
}

QList<int> listOf(const int *values, int count) {
    QList<int> list;
    for (int i = 0; i < count; ++i) {
        list.append(values[i]);
    }
    return list;
}

/* Qt 缺省的悬停提示：去掉「...」和 &，用来判断动作是否已有自定的提示。 */
QString qtDefaultToolTip(const QString &text) {
    QString s = text;
    s.remove(QStringLiteral("..."));
    for (int i = 0; i < s.size(); ++i) {
        if (s.at(i) == QLatin1Char('&')) {
            s.remove(i, 1);
        }
    }
    return s.trimmed();
}

/* 单色墨线图标重新上色：每个像素只换颜色、保留透明度（抗锯齿边缘照旧）。 */
QPixmap tinted(const QString &resource, const QColor &ink) {
    QImage image = QImage(resource).convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            line[x] = qRgba(ink.red(), ink.green(), ink.blue(), qAlpha(line[x]));
        }
    }
    return QPixmap::fromImage(image);
}

}  // namespace

QIcon Icons::icon(IconKind kind) { return icon(kind, QGuiApplication::palette()); }

QIcon Icons::icon(IconKind kind, const QPalette &palette) {
    QIcon result;
    // 纸面上用提交的 PNG 原图（与 arp_ui_icon_check 逐像素核对的一致）；深色底上墨色 #303030
    // 几乎看不见，染成亮色。
    const bool paper = Palette::isPaper(palette);
    const QColor ink = Palette::iconInkFor(palette);
    for (int i = 0; i < kSideCount; ++i) {
        const QString file = resource(kind, kSides[i]);
        if (paper) {
            result.addFile(file, QSize(kSides[i], kSides[i]));
        } else {
            result.addPixmap(tinted(file, ink));
        }
    }
    return result;
}

QList<IconKind> Icons::all() {
    QList<IconKind> kinds;
    for (int i = 0; i < kIconCount; ++i) {
        kinds.append(kIconFiles[i].kind);
    }
    return kinds;
}

QIcon Icons::appIcon(AppIcon kind) {
    QIcon result;
    for (int i = 0; i < kAppSideCount; ++i) {
        result.addFile(resource(kind, kAppSides[i]), QSize(kAppSides[i], kAppSides[i]));
    }
    return result;
}

QList<AppIcon> Icons::allApps() {
    QList<AppIcon> kinds;
    for (int i = 0; i < kAppCount; ++i) {
        kinds.append(kAppFiles[i].kind);
    }
    return kinds;
}

QList<int> Icons::sides() { return listOf(kSides, kSideCount); }

QList<int> Icons::appSides() { return listOf(kAppSides, kAppSideCount); }

QString Icons::fileName(IconKind kind) {
    for (int i = 0; i < kIconCount; ++i) {
        if (kIconFiles[i].kind == kind) {
            return QLatin1String(kIconFiles[i].name);
        }
    }
    return QString();
}

QString Icons::fileName(AppIcon kind) {
    for (int i = 0; i < kAppCount; ++i) {
        if (kAppFiles[i].kind == kind) {
            return QLatin1String(kAppFiles[i].name);
        }
    }
    return QString();
}

QString Icons::resource(IconKind kind, int side) {
    ensureResources();
    return QStringLiteral(":/arp/ui/icons/%1/%2.png").arg(side).arg(fileName(kind));
}

QString Icons::resource(AppIcon kind, int side) {
    ensureResources();
    return QStringLiteral(":/arp/ui/icons/apps/%1/%2.png").arg(side).arg(fileName(kind));
}

QString Icons::plainText(const QString &actionText) {
    QString text;
    const int n = actionText.size();
    for (int i = 0; i < n; ++i) {
        const QChar c = actionText.at(i);
        const bool mnemonicGroup = c == QLatin1Char('(') && i + 3 < n &&
                                   actionText.at(i + 1) == QLatin1Char('&') &&
                                   actionText.at(i + 3) == QLatin1Char(')');
        if (mnemonicGroup) {
            i += 3;
        } else if (c == QLatin1Char('&')) {
            if (i + 1 < n && actionText.at(i + 1) == QLatin1Char('&')) {
                text.append(c);
                ++i;
            }
        } else {
            text.append(c);
        }
    }
    text = text.trimmed();
    if (text.endsWith(QChar(0x2026))) {
        text.chop(1);
    } else if (text.endsWith(QStringLiteral("..."))) {
        text.chop(3);
    }
    return text.trimmed();
}

void Icons::attach(QAction *action, IconKind kind) {
    if (action == nullptr) {
        return;
    }
    action->setIcon(icon(kind));
    const bool custom = action->toolTip() != qtDefaultToolTip(action->text());
    QString tip = custom ? action->toolTip() : plainText(action->text());
    const QKeySequence shortcut = action->shortcut();
    if (!shortcut.isEmpty()) {
        tip = QStringLiteral("%1 (%2)").arg(tip, shortcut.toString(QKeySequence::NativeText));
    }
    action->setToolTip(tip);
}

}  // namespace ui
}  // namespace arp
