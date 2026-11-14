#ifndef ARP_REALTIME_LIVE_REFRESH_H
#define ARP_REALTIME_LIVE_REFRESH_H

namespace arp {

class MemoryStore;

namespace realtime {

class LiveDataSource;

// 按点表批量读一次断面（遥测、遥信、遥脉各一次），把实时值、品质、时标、越限和遥信的变位未确认
// 写回存储；值变了时上次值、差值随之更新。有变化的行发 rowUpdated。断面里没有的点保持原样。
// 返回有变化的行数；数据源未连接时不读，返回 0。
int refreshLiveValues(const LiveDataSource &source, MemoryStore *store);

} // namespace realtime
} // namespace arp

#endif // ARP_REALTIME_LIVE_REFRESH_H
