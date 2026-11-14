#ifndef ARP_CONFIG_COMM_MOUNT_H
#define ARP_CONFIG_COMM_MOUNT_H

#include <QtCore/QHash>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {
namespace config {

/*
 * 装置挂在哪个端口：前置和组态工具共用的一条规则（用户确认的通讯组态 Q3）。
 * 挂接时 RTUNITINFO 的 PORTLOGICID、SECTID、MAINPORTINSECTID 一起写（= 端口的 PORTLOGICID、SECTID、
 * PORTINSECTID），NODEALIAID 照端口；读时先认 PORTLOGICID，对不上再按 (NODEALIAID, SECTID,
 * MAINPORTINSECTID) 找。值为空（库里 NULL）的列不参与比较，用 has* 标出。
 */
struct UnitMount {
    bool hasPortLogicId = false;
    qint64 PORTLOGICID = 0;
    bool hasSectId = false;
    qint64 NODEALIAID = 0;
    qint64 SECTID = 0;
    bool hasMainPortInSectId = false;
    qint64 MAINPORTINSECTID = 0;
};

struct PortMount {
    qint64 PORTLOGICID = 0;
    qint64 NODEALIAID = 0;
    qint64 SECTID = 0;
    qint64 PORTINSECTID = 0;
};

/* 装置所挂端口在 ports 里的下标，找不到返回 -1。 */
int portIndexOfUnit(const UnitMount &unit, const QVector<PortMount> &ports);

/*
 * 端口的保留信息列 CFGCOMMPORT.RESINFO 里的规约参数（用户确认的通讯组态 Q6）：「键=值」用分号隔开，
 * 键是大写字母、数字、下划线。不是「键=值」的内容和不认识的键原样保留，只改要改的那一项。
 * 前置先读这里，再用本机 front.ini 的同名键覆盖。
 */
const int kResInfoMaxBytes = 480;

/* 读出全部「键=值」。同一个键出现多次时取第一个。 */
QHash<QString, QString> resInfoValues(const QString &text);
/* 改一项：有这个键就原地替换，没有就加在最后；value 为空时删掉这一项。其余内容一字不动。 */
QString setResInfoValue(const QString &text, const QString &key, const QString &value);
/* 按字节（UTF-8）是否超过列宽。 */
bool resInfoFits(const QString &text);

} // namespace config
} // namespace arp

#endif
