# 节点间双网通信总线（netbus）

本模块实现节点间通信总线 `NetBus`，支持管理通道队列与真实 TCP/UDP 双平面（A/B 网）传输、帧编解码、接收去重窗口、链路保活及单网故障自动切换与恢复，供 `arp_standby_pair` 进行主备节点实时断面、事件、挂牌与在线改库同步。命名空间 `arp::netbus`。

## 目录

- `include/arp/netbus/`：对外头文件（`net_bus.h`）。
- `src/`：总线、双网管理、帧编解码、去重窗口与 TCP/UDP 传输实现。
- `tests/`：自检程序（`dual_net_check.cpp`、`tcp_check.cpp`）。
- `smoke/`：独立冒烟测试源码。

## 对应的表

无直接数据库表依赖（节点的 A/B 网地址与端口由调用方从 `RTNODEINFO` 读取后传入）。

## 目标清单

| 目标 | 类别 | 说明 |
| --- | --- | --- |
| `arp_netbus` | 静态库 | 节点间 A/B 双网通信总线库（依赖 `Qt5::Core`、`Qt5::Network`） |
| `arp_netbus_dual_net_check` | 自检 | ctest `netbus_dual_net`：双网故障切换、报文不丢、去重与人工恢复校验 |
| `arp_netbus_tcp_check` | 自检 | ctest `netbus_tcp`：真实回环 TCP/UDP 套接字双网收发与断线切网校验 |
