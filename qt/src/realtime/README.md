# 实时数据监视与对点（realtime）

本模块提供运行监视与前置监视共用的实时数据页 `RealtimePage`（六张运行监视表：遥测、遥信、遥脉、遥控、计算量、越限记录，以及调试期可开启的第七页「对点」；正常运行态仅保留封锁/解除封锁与「只看封锁点」，调试对点开启 `setManualSetEnabled(true)` 后开放「按装置 / 按调度转发通道 / 全站汇总」全四遥对点、多选批量标记/取消已对、遥测遥信快捷置数翻转、遥控遥调试发令与「只看置数/封锁点」）、人工置数/封锁命令通道 `ManualPort`、调试控制通道 `DebugControlPort` 与人机数据源抽象 `LiveDataSource`（支持共享内存实时库批量刷新、无库配置包目录与内存样例模式），供 `arp_client`、`arp_canvas`、`arp_fep_view`、`arp_trend` 共用。命名空间 `arp` / `arp::realtime`。

## 目录

- `include/arp/realtime/`：对外头文件（`export.h`、`realtime.h`、`realtime_page.h`、`live_data_source.h`、`manual_port.h`、`memory_manual_port.h`、`debug_control_port.h`、`point_catalog_data.h`、`column_spec.h`、`memory_store.h`、`realtime_table_model.h`、`point_check_model.h`、`realtime_self_check.h`）。
- `src/`：表格模型、实时刷新器、配置库点表目录与界面实现。
- `tests/`：界面自检、实时库数据源与窗口真库自检。
- `demo/`：独立演示程序（仅 `ARP_BUILD_DEMOS` 下编）。

## 对应的表

- 点表与对点目录（只读，经 `arp_config` 装入）：`CFGSITE`、`CFGBAY`、`CFGEQUIP`、`RTUNITINFO`、`RTANALOG`、`RTDIGITAL`、`RTCONTROL`、`RTPOWER`、`ARPSET`、`RTCALCULATION`、`CFGHOST`、`CFGDIAODU`、`CFGDIAODUSIG`
- 越限记录（只读，经 `arp_db` 增量读取）：`HTBREAKLIMITLOG`

## 目标清单

| 目标 | 类别 | 说明 |
| --- | --- | --- |
| `arp_realtime` | 共享库 | 实时数据窗口、模型与数据源库（纳入 `ARP_SHARED_LIB_TARGETS`） |
| `arp_realtime_demo` | 演示 | 独立演示窗口（支持 `--check`、`--screenshot-dir`，仅 `ARP_BUILD_DEMOS` 下编） |
| `arp_realtime_check` | 自检 | ctest `realtime_check`：表格列规范、筛选、对点与界面自检 |
| `arp_realtime_live_check` | 自检 | ctest `realtime_live`：内存数据源与 `arp_mod_rtdbmng` 实时库附着读写自检 |
| `arp_realtime_window_live_check` | 自检 | ctest `realtime_window_live`：临时 SQLite 配置库 + `arp_mod_rtdbmng` 窗口端到端刷新校验 |
