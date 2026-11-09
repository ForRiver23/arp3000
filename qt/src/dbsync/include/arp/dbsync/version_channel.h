#ifndef ARP_DBSYNC_VERSION_CHANNEL_H
#define ARP_DBSYNC_VERSION_CHANNEL_H

#include "records.h"

#include <QString>

namespace arp {
namespace dbsync {

// dbmodifyserver 已有的版本通道。本模块不实现改库服务，也不实现总线。
// read 只返回 DBMODIFYVERSION 与 CFGMODIFYINDEXLOG。
// replaceWith 只整体覆盖备侧这两张表的通道内容，用来追平，不新建队列。
class IDbModifyVersionChannel {
public:
    virtual ~IDbModifyVersionChannel() {}

    virtual VersionChannelSnapshot read() const = 0;
    virtual bool replaceWith(const VersionChannelSnapshot& primary, QString* error) = 0;

    IDbModifyVersionChannel(const IDbModifyVersionChannel&) = delete;
    IDbModifyVersionChannel& operator=(const IDbModifyVersionChannel&) = delete;

protected:
    IDbModifyVersionChannel() {}
};

// 空字符串表示可通过。超长或缺少 MODIFYTIME 时返回原因，不改数据。
QString validateVersionChannel(const VersionChannelSnapshot& snapshot);

} // namespace dbsync
} // namespace arp

#endif
