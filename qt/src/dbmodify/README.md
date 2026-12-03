# 在线改库内存日志（dbmodify）

本模块实现主备配置同步使用的在线改库内存日志引擎 `DbModifyServer`：按递增的 `UPDATEDBVERSION` 登记改库索引与明细，支持备机按版本号增量拉取（`syncAfter`）、连续版本号应用（`applySync`）以及双主版本分叉后的全量快照原子重建（`resetToSnapshot`）。本模块不直接连接数据库，供 `arp_standby_pair` 与 `arp_operate_modify` 自检使用。命名空间 `arp::dbmodify`。

## 目录

- `include/arp/dbmodify/`：对外头文件（`dbmodifyserver.h`、`rows.h`）。
- `src/`：实现与自检入口（`dbmodifyserver.cpp`、`sync_check.cpp`）。

## 对应的表

- `DBMODIFYVERSION`（主备版本状态）
- `CFGMODIFYINDEXLOG`（改库索引日志，`INDEXID`）
- `CFGMODIFYLOG`（改库明细日志，`INDEXID`）
- `RTMODIFYONLINE`（在线修改明细通知）

主备列取值枚举共用 `qt/src/standby/include/arp/standby/column_values.h`。

## 目标清单

| 目标 | 类别 | 说明 |
| --- | --- | --- |
| `arp_dbmodify` | 静态库 | 在线改库内存日志与增量同步实现（依赖 `Qt5::Core`） |
| `arp_dbmodify_sync_check` | 自检 | ctest `dbmodify_sync`：验证版本递增提交、增量同步、重入幂等与快照重建 |
