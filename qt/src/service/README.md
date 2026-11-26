# arp_service：后台服务插件统一宿主

`arp_service` 负责按命令行 `--module <模块名或路径>` 加载 `bin/modules/` 下的后台服务插件
（`arp_mod_rtdbmng`、`arp_mod_front`、`arp_mod_scada`、`arp_mod_rtcalc`、`arp_mod_hisstore`、
`arp_mod_standby`、`arp_mod_soundplay`），并调用 C ABI 入口 `arp_service_run`
（见 `arp/core/service_plugin_api.h`）。

## 设计要点

- 宿主自身不创建 `QCoreApplication`，避免与插件内部的事件循环发生冲突。
- 宿主在加载插件前将 `ARP_PROGRAM_NAME` 设为模块逻辑名并刷新 `arp::core::startProductRuntime()`，
  让每个插件仍按各自名字写入 `<模块>.run.log` 和 `dumps/<模块>-*`。
- `arp_launcher` 为每个配置了 `module=` 的后台服务单独拉起一个 `arp_service` 子进程，
  部署目录保持极少可执行文件，同时保留完整的多进程故障隔离。

## 目标

- 产品程序：`arp_service`
- 自检：`arp_service_host_check`（ctest `service_host`）
