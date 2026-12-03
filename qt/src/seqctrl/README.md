# arp_seqctrl

对应 NS3000-S `seqctrlserver` 的独立顺控与 IEC 61850 保护定值区切换后台服务插件模块。

## 用途

- **一键顺控（顺序控制票）**：复用既有 `SEQDEVSTATUSGROUP`、`SEQDEVSTATUS`、`SEQCTRLTICKET`、`SEQCTRLTICKETITEM`、`RTSCRIPTEXPRESSINFO`，基于 `arp_calc`（Lua 5.4 沙箱）识别设备态、校验执行前条件与双确认条件、每拍守护异常中止公式（`ERROREXPID`）；所有遥控/遥设步骤均经过 `arp_wf`（一体化五防 + 间隔闭锁 + 挂牌硬闭锁）与 `arp_scada` 真实通道执行，并落盘 `HTOPERATIONLOG` 与 `HTVQCLOG`。
- **模拟预演**：在 `wf::SimulatedStateView` 与 `SimulatedPointSource` 上逐项模拟前置条件、五防与目标设备态，不改变现场。
- **IEC 61850 保护定值区切换**：结合 `SGCBTABLE61850`、`ARPSET`/`RTCONTROL`（指向 `$SP$SGCB$ActSG`）与 `arp_protocol::Iec61850ClientSession`（Select 阶段读 `$NumOfSG` 验区号，Execute 阶段写 `$ActSG` 并自动读回返校），成功后记录 `HTRLYSETTINGLOG`（单列递增 `HTLOCALID.RELAYSETTINGID`）。
- **虚装置触发与 AGVC 共存**：消费归属 `SEQCTRLTICKET.LINKSEQYKID`、`SEQDEVSTATUSGROUP.LINKVIRTUALSEQYSID` / `LINKYSID` 的 `kQueueVirtualDown` 命令，经 `RtdbMng::popVirtualDownForTargets` 按目标键隔离出队，与 `arp_mod_agvc` 互不抢占。
- **双机主备安全**：`--redundant` 模式下非有效主机租约拒绝启动/切换，在途降备自动中止顺控并撤销已选择目标。

## 对应既有数据库表（零新表、零新列、零外键）

- 读配置：`SEQDEVSTATUSGROUP`、`SEQDEVSTATUS`、`SEQCTRLTICKET`、`SEQCTRLTICKETITEM`、`RTSCRIPTEXPRESSINFO`、`SGCBTABLE61850`、`RTCONTROL`、`ARPSET`、`RTDIGITAL`、`RTUNITINFO`、`CFGUNITMODEL`、`CFGBAY`、`CFGSITE` 以及 `arp_wf` 全部五防与挂牌表。
- 写审计：`HTRLYSETTINGLOG`（推进 `HTLOCALID.RELAYSETTINGID`）、`HTVQCLOG`（推进 `HTLOCALID.VQCID`）；单步遥控/定值区操作日志由 `arp_scada` 写入 `HTOPERATIONLOG`。

## 构建目标

- `arp_seqctrl_core`：纯内存数据结构、条件求值器与状态机静态库。
- `arp_seqctrl_io`：配置库加载/静态校验/历史落盘（`SeqStore`）与运行时协调器（`SeqRuntime`）静态库。
- `arp_mod_seqctrl`：按需启用的后台服务插件（`bin/modules/arp_mod_seqctrl`，`launcher.ini.example` 中 `autostart=false`、`optional=true`）。
- 自检目标：`arp_seqctrl_engine_check`（`seqctrl_engine`）、`arp_seqctrl_store_check`（`seqctrl_store`）、`arp_seqctrl_e2e_check`（`seqctrl_e2e`）。
