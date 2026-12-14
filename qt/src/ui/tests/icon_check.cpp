/*
 * arp_ui_icon_check：图标自检。
 * 缺省：每种界面图标和启动图标各边长的 PNG 齐全、可读、尺寸对、有笔画、互不相同；--ico-dir 给出时
 * 核对提交的 .ico 与 PNG 一致。
 * --export-ico <目录>：从启动图标的 PNG 生成 .ico（换了 PNG 后运行，再提交）。
 * --export-png <文件>：全部图标的样张（各边长和禁用态），目检用。
 */
#include "app_icon_painter.h"
#include "icon_painter.h"

#include "arp/ui/icons.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QByteArray>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QStringList>
#include <QTextStream>

namespace {

using arp::ui::AppIcon;
using arp::ui::IconKind;
using arp::ui::Icons;

const char kProgram[] = "arp_ui_icon_check";

int failures = 0;

QTextStream &errorStream() {
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

QTextStream &outStream() {
    static QTextStream stream(stdout);
    stream.setCodec("UTF-8");
    return stream;
}

void expect(bool condition, const QString &what) {
    if (!condition) {
        errorStream() << kProgram << QStringLiteral(": 失败 ") << what << QStringLiteral("\n");
        errorStream().flush();
        ++failures;
    }
}

int inked(const QImage &image) {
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

QImage loaded(const QString &resource) {
    return QImage(resource).convertToFormat(QImage::Format_ARGB32);
}

/* QPixmap 内部按预乘存，比较 QIcon 出的图和原图时两边都换成预乘，免得来回换算的舍入差。 */
QImage premultiplied(const QImage &image) {
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

/* 一张图片：读得出、边长对、带透明通道、有笔画（不透明的像素超过 1/20）。 */
bool checkImage(const QString &resource, int side, const QString &name) {
    const QImage image(resource);
    if (image.isNull()) {
        expect(false, QStringLiteral("%1 读不出来（%2）").arg(name, resource));
        return false;
    }
    expect(image.size() == QSize(side, side), QStringLiteral("%1 的 %2 像素图片是 %3x%4")
                                                  .arg(name)
                                                  .arg(side)
                                                  .arg(image.width())
                                                  .arg(image.height()));
    expect(image.hasAlphaChannel(),
           QStringLiteral("%1 的 %2 像素图片没有透明通道").arg(name).arg(side));
    expect(inked(image) * 20 > side * side,
           QStringLiteral("%1 的 %2 像素图片几乎是空的").arg(name).arg(side));
    return true;
}

/* 界面图标：各边长都有图片；QIcon 原尺寸取图不缩放，中间尺寸取大一档缩小，禁用态变灰；
 * 24 像素的图互不相同。 */
void checkInterfaceIcons() {
    const QList<IconKind> kinds = Icons::all();
    const QList<int> sides = Icons::sides();
    expect(kinds.size() == int(IconKind::TextUnderline) + 1,
           QStringLiteral("每种界面图标都登记了文件名"));
    expect(sides.contains(16) && sides.contains(24),
           QStringLiteral("菜单 16、工具条 24 像素都有原图"));
    QList<QImage> seen;
    for (int i = 0; i < kinds.size(); ++i) {
        const QString name = Icons::fileName(kinds.at(i));
        for (int k = 0; k < sides.size(); ++k) {
            checkImage(Icons::resource(kinds.at(i), sides.at(k)), sides.at(k), name);
        }
        const QIcon icon = Icons::icon(kinds.at(i));
        expect(icon.availableSizes().size() == sides.size(),
               name + QStringLiteral(" 的 QIcon 登记了全部边长"));
        const QImage normal = premultiplied(icon.pixmap(QSize(24, 24)).toImage());
        expect(normal == premultiplied(loaded(Icons::resource(kinds.at(i), 24))),
               name + QStringLiteral(" 取 24 像素时用原图、不缩放"));
        expect(icon.pixmap(QSize(30, 30)).size() == QSize(30, 30),
               name + QStringLiteral(" 取 30 像素时由大一档缩小"));
        expect(premultiplied(icon.pixmap(QSize(24, 24), QIcon::Disabled).toImage()) != normal,
               name + QStringLiteral(" 禁用态与正常态不同"));
        for (int k = 0; k < seen.size(); ++k) {
            expect(seen.at(k) != normal, name + QStringLiteral(" 与别的图标画得一样"));
        }
        seen.append(normal);
    }
}

/* 界面图标是单色线框（README「图标」）：不透明的像素都是同一种墨色（抗锯齿只改透明度），
 * 而且提交的 PNG 就是原稿画出来的（改原稿后要用 --generate-png 重画）。 */
void checkInterfaceStyle() {
    const QList<IconKind> kinds = Icons::all();
    const QList<int> sides = Icons::sides();
    for (int i = 0; i < kinds.size(); ++i) {
        const QString name = Icons::fileName(kinds.at(i));
        for (int k = 0; k < sides.size(); ++k) {
            const QImage image = loaded(Icons::resource(kinds.at(i), sides.at(k)));
            int stray = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const QRgb p = image.pixel(x, y);
                    if (qAlpha(p) > 128 && (qAbs(qRed(p) - arp::ui::kIconInk.red()) > 12 ||
                                            qAbs(qGreen(p) - arp::ui::kIconInk.green()) > 12 ||
                                            qAbs(qBlue(p) - arp::ui::kIconInk.blue()) > 12)) {
                        ++stray;
                    }
                }
            }
            expect(stray == 0, QStringLiteral("%1 的 %2 像素图片不是单色（%3 个像素是别的颜色）")
                                   .arg(name)
                                   .arg(sides.at(k))
                                   .arg(stray));
            expect(premultiplied(image) ==
                       premultiplied(arp::ui::paintInterfaceIcon(kinds.at(i), sides.at(k))),
                   QStringLiteral("%1 的 %2 像素图片与原稿不符（用 --generate-png 重画）")
                       .arg(name)
                       .arg(sides.at(k)));
        }
    }
}

/* 启动图标：各边长都有图片；四角透明（圆角底板），中心不透明，16 像素也有内容，且两两不同。 */
void checkAppIcons() {
    const QList<AppIcon> kinds = Icons::allApps();
    const QList<int> sides = Icons::appSides();
    expect(kinds.size() == int(AppIcon::Archive) + 1,
           QStringLiteral("每种启动图标都登记了文件名"));
    QList<QImage> seen32;
    for (int i = 0; i < kinds.size(); ++i) {
        const QString name = Icons::fileName(kinds.at(i));
        for (int k = 0; k < sides.size(); ++k) {
            checkImage(Icons::resource(kinds.at(i), sides.at(k)), sides.at(k), name);
        }
        const int big = sides.last();
        const QImage image = loaded(Icons::resource(kinds.at(i), big));
        expect(qAlpha(image.pixel(0, 0)) == 0 && qAlpha(image.pixel(big - 1, 0)) == 0 &&
                   qAlpha(image.pixel(0, big - 1)) == 0 &&
                   qAlpha(image.pixel(big - 1, big - 1)) == 0,
               name + QStringLiteral(" 启动图标四角透明"));
        expect(qAlpha(image.pixel(big / 2, big / 2)) == 255,
               name + QStringLiteral(" 启动图标中心不透明"));
        expect(inked(loaded(Icons::resource(kinds.at(i), 16))) > 150,
               name + QStringLiteral(" 启动图标 16 像素有内容"));
        expect(Icons::appIcon(kinds.at(i)).availableSizes().size() == sides.size(),
               name + QStringLiteral(" 启动图标登记了全部边长"));
        const QImage img32 = premultiplied(loaded(Icons::resource(kinds.at(i), 32)));
        for (int k = 0; k < seen32.size(); ++k) {
            expect(seen32.at(k) != img32, name + QStringLiteral(" 启动图标与别的程序完全一样"));
        }
        seen32.append(img32);
        if (arp::ui::isDesignedAppIcon(kinds.at(i))) {
            continue;
        }
        // 后台服务类代码绘制图标：提交的 PNG 与原稿（tests/app_icon_painter.cpp）逐像素一致（容差 <= 2）。
        for (int k = 0; k < sides.size(); ++k) {
            const QImage stored =
                loaded(Icons::resource(kinds.at(i), sides.at(k))).convertToFormat(QImage::Format_ARGB32);
            const QImage drawn =
                arp::ui::paintAppIcon(kinds.at(i), sides.at(k)).convertToFormat(QImage::Format_ARGB32);
            int worst = 0;
            for (int y = 0; y < stored.height() && y < drawn.height(); ++y) {
                for (int x = 0; x < stored.width() && x < drawn.width(); ++x) {
                    const QRgb a = stored.pixel(x, y);
                    const QRgb b = drawn.pixel(x, y);
                    worst = qMax(worst, qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))));
                    worst = qMax(worst, qMax(qAbs(qBlue(a) - qBlue(b)), qAbs(qAlpha(a) - qAlpha(b))));
                }
            }
            expect(stored.size() == drawn.size() && worst <= 2,
                   QStringLiteral("%1 的 %2 像素启动图标与原稿不符（用 --generate-app-png 重画）")
                       .arg(name)
                       .arg(sides.at(k)));
        }
    }
}

/* .ico：图标目录 + 每个边长一张 PNG（Vista 起各尺寸都可用 PNG），PNG 原样放进去。 */
bool icoBytes(AppIcon kind, QByteArray *out, QString *error) {
    const QList<int> sides = Icons::appSides();
    QList<QByteArray> images;
    for (int i = 0; i < sides.size(); ++i) {
        QFile file(Icons::resource(kind, sides.at(i)));
        if (!file.open(QIODevice::ReadOnly)) {
            *error = file.fileName() + QStringLiteral(": ") + file.errorString();
            return false;
        }
        images.append(file.readAll());
    }
    QDataStream stream(out, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << quint16(0) << quint16(1) << quint16(sides.size());
    quint32 offset = quint32(6 + 16 * sides.size());
    for (int i = 0; i < sides.size(); ++i) {
        const quint8 side = sides.at(i) >= 256 ? 0 : quint8(sides.at(i));
        stream << side << side << quint8(0) << quint8(0) << quint16(1) << quint16(32)
               << quint32(images.at(i).size()) << offset;
        offset += quint32(images.at(i).size());
    }
    for (int i = 0; i < images.size(); ++i) {
        stream.writeRawData(images.at(i).constData(), images.at(i).size());
    }
    return true;
}

bool readIco(const QString &fileName, QList<QImage> *images, QString *error) {
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return false;
    }
    const QByteArray data = file.readAll();
    QDataStream stream(data);
    stream.setByteOrder(QDataStream::LittleEndian);
    quint16 reserved = 0;
    quint16 type = 0;
    quint16 count = 0;
    stream >> reserved >> type >> count;
    if (reserved != 0 || type != 1) {
        *error = QStringLiteral("不是 .ico");
        return false;
    }
    for (int i = 0; i < count; ++i) {
        quint8 width = 0;
        quint8 height = 0;
        quint8 colors = 0;
        quint8 zero = 0;
        quint16 planes = 0;
        quint16 bits = 0;
        quint32 size = 0;
        quint32 offset = 0;
        stream >> width >> height >> colors >> zero >> planes >> bits >> size >> offset;
        QImage image;
        if (offset + size > quint32(data.size()) ||
            !image.loadFromData(data.mid(int(offset), int(size)), "PNG")) {
            *error = QStringLiteral("第 %1 张图读不出来").arg(i + 1);
            return false;
        }
        images->append(image.convertToFormat(QImage::Format_ARGB32));
    }
    return true;
}

void checkIcoFiles(const QString &dir) {
    const QList<AppIcon> kinds = Icons::allApps();
    const QList<int> sides = Icons::appSides();
    for (int i = 0; i < kinds.size(); ++i) {
        const QString file =
            QDir(dir).filePath(Icons::fileName(kinds.at(i)) + QStringLiteral(".ico"));
        QList<QImage> images;
        QString error;
        if (!readIco(file, &images, &error)) {
            expect(false, file + QStringLiteral(": ") + error +
                              QStringLiteral("（用 --export-ico 重新生成）"));
            continue;
        }
        expect(images.size() == sides.size(), file + QStringLiteral(" 的尺寸不全"));
        for (int k = 0; k < images.size() && k < sides.size(); ++k) {
            expect(
                images.at(k) == loaded(Icons::resource(kinds.at(i), sides.at(k))),
                QStringLiteral("%1 的 %2 像素与 PNG 不一致（换了 PNG 后用 --export-ico 重新生成）")
                    .arg(file)
                    .arg(sides.at(k)));
        }
    }
}

int exportIco(const QString &dir) {
    QDir().mkpath(dir);
    const QList<AppIcon> kinds = Icons::allApps();
    for (int i = 0; i < kinds.size(); ++i) {
        const QString path =
            QDir(dir).filePath(Icons::fileName(kinds.at(i)) + QStringLiteral(".ico"));
        QByteArray bytes;
        QString error;
        if (!icoBytes(kinds.at(i), &bytes, &error)) {
            errorStream() << kProgram << QStringLiteral(": ") << error << QStringLiteral("\n");
            return 1;
        }
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) < 0) {
            errorStream() << kProgram << QStringLiteral(": ") << path << QStringLiteral(": ")
                          << file.errorString() << QStringLiteral("\n");
            return 1;
        }
        outStream() << path << QStringLiteral("\n");
    }
    return 0;
}

/* 样张：界面图标分三栏，每个图标一行，依次是各边长的原图和 24 像素的禁用态；
 * 底下一排是启动图标的 16、32、48、128。 */
int exportPng(const QString &fileName) {
    const QList<IconKind> kinds = Icons::all();
    const QList<int> sides = Icons::sides();
    const int cell = 56;
    const int label = 110;
    const int columns = sides.size() + 1;
    const int blocks = 3;
    const int rows = (kinds.size() + blocks - 1) / blocks;
    const int blockWidth = label + cell * columns + 12;
    const int appTop = rows * cell + 8;
    const QList<AppIcon> apps = Icons::allApps();
    const int sheetWidth = qMax(blockWidth * blocks, apps.size() * 256 + 16);
    QImage sheet(sheetWidth, appTop + 160, QImage::Format_ARGB32);
    sheet.fill(QColor(255, 255, 255));
    QPainter painter(&sheet);
    painter.setPen(QColor(0, 0, 0));
    for (int i = 0; i < kinds.size(); ++i) {
        const QIcon icon = Icons::icon(kinds.at(i));
        const QPoint origin((i / rows) * blockWidth + label, (i % rows) * cell);
        for (int c = 0; c < columns; ++c) {
            const bool disabled = c == sides.size();
            const int side = disabled ? 24 : sides.at(c);
            const QPixmap pixmap =
                icon.pixmap(QSize(side, side), disabled ? QIcon::Disabled : QIcon::Normal);
            painter.drawPixmap(origin + QPoint(c * cell + (cell - side) / 2, (cell - side) / 2),
                               pixmap);
        }
        painter.drawText(QRect(origin.x() - label + 4, origin.y(), label - 8, cell),
                         Qt::AlignVCenter, Icons::fileName(kinds.at(i)));
    }
    const int appShown[] = {16, 32, 48, 128};
    int x = 8;
    for (int i = 0; i < apps.size(); ++i) {
        const int start = x;
        for (int k = 0; k < 4; ++k) {
            painter.drawImage(x, appTop + 128 - appShown[k],
                              QImage(Icons::resource(apps.at(i), appShown[k])));
            x += appShown[k] + 4;
        }
        painter.drawText(QRect(start, appTop + 132, x - start, 24), Qt::AlignCenter,
                         Icons::fileName(apps.at(i)));
        x += 16;
    }
    painter.end();
    if (!sheet.save(fileName, "PNG")) {
        errorStream() << kProgram << QStringLiteral(": 无法写入 ") << fileName
                      << QStringLiteral("\n");
        return 1;
    }
    outStream() << fileName << QStringLiteral("\n");
    return 0;
}

void printHelp() {
    outStream() << QStringLiteral(
        "用法：arp_ui_icon_check [--ico-dir <目录>] [--export-ico <目录>] [--export-png <文件>]\n"
        "                        [--generate-png <icons 目录>] [--generate-app-png <icons/apps 目录>]\n"
        "核对界面图标和启动图标的 PNG 图片。\n"
        "  --generate-png <目录> 按原稿（tests/icon_painter.cpp）重画全部界面图标的 PNG\n"
        "  --generate-app-png <目录> 按原稿（tests/app_icon_painter.cpp）重画全部启动图标的 PNG\n"
        "  --ico-dir <目录>     核对目录里提交的 .ico 与启动图标的 PNG 一致\n"
        "  --export-ico <目录>  从启动图标的 PNG 生成 .ico\n"
        "  --export-png <文件>  输出全部图标的样张\n"
        "  --help               显示本帮助\n"
        "  --version            显示版本\n");
}

}  // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    arp::ui::Palette::applyPaper(&app);
    const QStringList args = app.arguments();
    QString icoDir;
    for (int i = 1; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            outStream() << kProgram << QStringLiteral(" 1.0\n");
            return 0;
        }
        const bool takesValue =
            arg == QLatin1String("--ico-dir") || arg == QLatin1String("--export-ico") ||
            arg == QLatin1String("--export-png") || arg == QLatin1String("--generate-png") ||
            arg == QLatin1String("--generate-app-png");
        if (!takesValue) {
            errorStream() << kProgram << QStringLiteral(": 未知选项 ") << arg
                          << QStringLiteral("（用 --help 查看用法）\n");
            return 2;
        }
        if (i + 1 >= args.size()) {
            errorStream() << kProgram << QStringLiteral(": ") << arg
                          << QStringLiteral(" 需要一个参数\n");
            return 2;
        }
        const QString value = args.at(++i);
        if (arg == QLatin1String("--export-ico")) {
            return exportIco(value);
        }
        if (arg == QLatin1String("--export-png")) {
            return exportPng(value);
        }
        if (arg == QLatin1String("--generate-app-png")) {
            QString error;
            if (!arp::ui::generateAppIcons(value, &error)) {
                errorStream() << kProgram << QStringLiteral(": ") << error << QStringLiteral("\n");
                return 1;
            }
            outStream() << kProgram << QStringLiteral(": 已重画启动图标到 ") << value
                        << QStringLiteral("\n");
            return 0;
        }
        if (arg == QLatin1String("--generate-png")) {
            QString error;
            if (!arp::ui::generateInterfaceIcons(value, &error)) {
                errorStream() << kProgram << QStringLiteral(": ") << error << QStringLiteral("\n");
                return 1;
            }
            outStream() << kProgram << QStringLiteral(": 已重画界面图标到 ") << value
                        << QStringLiteral("\n");
            return 0;
        }
        icoDir = value;
    }
    checkInterfaceIcons();
    checkInterfaceStyle();
    checkAppIcons();
    if (!icoDir.isEmpty()) {
        checkIcoFiles(icoDir);
    }
    if (failures != 0) {
        errorStream() << kProgram << QStringLiteral(": %1 项失败\n").arg(failures);
        return 1;
    }
    outStream() << kProgram
                << QStringLiteral(
                       ": 通过（%1 个界面图标 × %2 种边长、%3 个启动图标 × %4 种边长）\n")
                       .arg(Icons::all().size())
                       .arg(Icons::sides().size())
                       .arg(Icons::allApps().size())
                       .arg(Icons::appSides().size());
    return 0;
}
