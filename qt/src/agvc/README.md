# arp_agvc

场站 AGVC（AGC 有功自动控制 / AVC 无功电压连续两层协调 / 一次调频双模）独立后台服务插件模块，沿袭 NS3000-S 模块化按需启用架构（缺省不自启，由 `SYSINFOTABLE.AGVCON` 与 `AGVCADJUSTOBJ` 控制）。

## 对应既有数据库表（零新表、零新列）

- `SYSINFOTABLE`：`AGVCON` 总开关（`0` 时低功耗空转，零下行命令）。
- `AGVCADJUSTOBJ`：调节对象台账、投退与调试演练标志（`AGCISON` / `AVCISON` / `AGVCISDEBUG`）、`FILECFGINFOID` / `FILERUNSTATEID`。
- `FILECONF`：
  - `FILETYPE = 21`：加密防篡改二进制策略包（`.arpctl`，魔数 `ARPCTL2\0`，基于 `arp::core::SealedBlob`）；
  - `FILETYPE = 22`：冷启动运行态快照（`ARPRST2\0`，定时直写，不递增 `CFGMODIFYINDEXLOG`）。
- `HTAGVCFILE`：`HTAGVCFILETYPE = 1` 策略包发布历史快照归档。
- `HTVQCLOG` + `HTLOCALID.VQCID`：边沿控制日志与审计（仅按列递增 `HTLOCALID.VQCID`，不覆写其他序号列）。
- `CFGSIGNMODEL` / `HISSIGNDATA` / `CFGEQUIP` / `CFGBAY`：实时挂牌闭锁集（随 `RtdbMng::signGeneration()` 门铃单拍重装）。

## 目标清单

- `arp_agvc_core`（静态库）：纯内存闭环控制算法引擎（`AgvcEngine`）、加密二进制策略包编解码与静态校验器（`AgvcPackageCodec` / `PackageValidator`）、一阶惯性仿真模型（`PlantSimulator`）。
- `arp_agvc_io`（静态库）：数据库持久化（`AgvcStore`）与实时库闭环运行时协调器（`AgvcRuntime`）。
- `arp_mod_agvc`（服务插件，安装至 `bin/modules/`）：通过 `arp_service --module arp_mod_agvc -- ...` 运行，同时提供 `--validate-package` / `--import-package` / `--export-package` 离线工具模式。
- 自检目标：
  - `arp_agvc_package_check`（ctest: `agvc_package`）
  - `arp_agvc_engine_check`（ctest: `agvc_engine`）
  - `arp_agvc_loop_check`（ctest: `agvc_loop`）
