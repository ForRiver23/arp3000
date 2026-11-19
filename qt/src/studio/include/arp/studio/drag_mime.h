#ifndef ARP_STUDIO_DRAG_MIME_H
#define ARP_STUDIO_DRAG_MIME_H

#include <QByteArray>
#include <QString>

namespace arp {
namespace studio {

/*
 * 导航树拖到文档页的数据，数据都是 UTF-8 文本：
 *   信号：「表名:主键」，例如 RTANALOG:12、RTDIGITAL:3（表名是四遥点表的原表名）；
 *   设备：CFGEQUIP.EQUIPID；
 *   图元：SYMBOLFILEINFO.GRAID（与 arp::symbols::SymbolKind 同值），可带「|名称」和
 *         「|电压等级」（千伏，图元库里选的，0 为不着色）。
 */
const char kSignalMimeType[] = "application/x-arp-signal";
const char kEquipMimeType[] = "application/x-arp-equip";
const char kSymbolMimeType[] = "application/x-arp-symbol";
// 模板图元（组态导航「模板」页签）：数据是模板的 GRAID（十进制文本）。
const char kTemplateMimeType[] = "application/x-arp-template";

inline QByteArray signalMimeData(const QString &table, const QString &key) {
    return (table + QLatin1Char(':') + key).toUtf8();
}

/* 拆出表名和主键；格式不对返回 false。 */
inline bool parseSignalMimeData(const QByteArray &data, QString *table, QString *key) {
    const QString text = QString::fromUtf8(data);
    const int colon = text.indexOf(QLatin1Char(':'));
    if (colon <= 0 || colon + 1 >= text.size()) {
        return false;
    }
    *table = text.left(colon);
    *key = text.mid(colon + 1);
    return true;
}

}  // namespace studio
}  // namespace arp

#endif
