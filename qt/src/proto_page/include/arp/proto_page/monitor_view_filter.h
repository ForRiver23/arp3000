#ifndef ARP_PROTO_PAGE_MONITOR_VIEW_FILTER_H
#define ARP_PROTO_PAGE_MONITOR_VIEW_FILTER_H

#include "arp/proto_page/aligned_record.h"

#include <QSet>

namespace arp {
namespace proto_page {

// 与 proto_debug 的 kMatchAny 一样，负数表示不限。
const int kViewFilterAny = -1;
// 只在界面上用：只看没有上报该项（值小于 0）的记录。
const int kViewFilterNotReported = -2;

/*
 * 报文表的显示过滤。只影响显示，不影响接收和保存全部（docs/ui/protocol-monitor.md 第 4 节，
 * 第 8 节第 2 条的缺省：全部接收、只在界面过滤）。
 *   - 方向、模块、类别（按位多选）、只看解析失败；
 *   - 网（CFGCOMMPORT.BOUNDNET，1 为 A 网、2 为 B 网）和双网通道各项（RTNODEINFO.CARD1STATUS、
 *     CARD2STATUS、BDOUBLENET、ABFLAG，CFGCOMMPORT.IFOPENED），取原值；
 *   - 左边端口树选中的端口（CFGCOMMPORT.PORTID）和模块：都空时不限，否则记录的端口在选中的端口里、
 *     或记录的模块在选中的模块里才显示。
 */
struct MonitorViewFilter {
    int direction;
    int module;
    quint32 categories;
    bool onlyErrors;
    qint64 boundNet;
    qint64 card1Status;
    qint64 card2Status;
    qint64 doubleNet;
    qint64 abFlag;
    qint64 ifOpened;
    QSet<qint64> portIds;
    QSet<int> treeModules;

    MonitorViewFilter();
    void clear();

    static quint32 allCategories();
    bool accept(const MonitorRecord &record) const;
};

MonitorRecordList filterRecords(const MonitorRecordList &source, const MonitorViewFilter &filter);

}  // namespace proto_page
}  // namespace arp

#endif
