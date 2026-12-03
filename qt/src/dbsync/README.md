# 主备配置库同步判定（dbsync）

本模块实现配置侧主备库同步的版本通道抽象、通道一致性校验与主备角色/追平决策引擎（`SyncEngine`），供 `arp_standby_pair` 在主备切换与配置库同步时判定主从角色及是否需要同步追平。命名空间 `arp::dbsync`。

## 目录

- `include/arp/dbsync/`：对外头文件（`records.h`、`version_channel.h`、`memory_channel.h`、`sync_engine.h`、`cxx11.h`）。
- `src/`：实现与自检入口（`channel_validate.cpp`、`memory_channel.cpp`、`sync_engine.cpp`、`memory_once.cpp`）。

## 对应的表

- `DBMODIFYVERSION`（配置库改库版本通道）
- `CFGMODIFYINDEXLOG`（改库索引版本核对）
- `RTNODEINFO`（`HOSTSLAVEPROP`、`MAINSLAVESTATUS` 用于主备角色判定）

主备列取值枚举共用 `qt/src/standby/include/arp/standby/column_values.h`。

## 目标清单

| 目标 | 类别 | 说明 |
| --- | --- | --- |
| `arp_dbsync` | 静态库 | 配置库主备版本通道与同步决策引擎（依赖 `Qt5::Core`） |
| `arp_dbsync_memory_check` | 自检 | ctest `dbsync_memory`：验证内存版本通道校验、角色判定与追平决策 |
