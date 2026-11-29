# arp_wf：五防校验与操作票（先用模拟五防装置和合成规则做框架）

**用户决定（2026-11-14）**：五防资料暂时拿不到，先用模拟五防装置和合成规则把框架做出来；一体化五防和
独立五防装置两种方式都支持；校验加操作票全套。安全兜底暂不改：`scada/src/scada_process.cpp` 里写死的
「五防通过、操作人和监护人已核对」等五防整体做完再由性能分道一并换成命令里带的真实结果（第六节）。

**用户答复（2026-11-14）**：`SYSINFOTABLE.WFLOCK`（五防闭锁）是总开关；`RTCONTROL.WFINVALIDYK` 非 0 是
「闭锁投入时五防不可用仍允许该遥控」，不是免校验；调度经 IEC 104 转发下来的遥控也要经五防（前置的调度转发
通道在写命令前经 `Gate` 校验，见 `qt/src/front/README.md`「调度遥控与五防」）。客户端、前置、scada 三处按第一节的
同一套规则判。

库 `arp_wf`，命名空间 `arp::wf`。表和列只来自 `db/ghlxagc-scada/source/oracle_structure.sql`，不新建表、
不新造列。行结构沿用已有的：五防表用 `qt/src/operate/control/wf_types.h`，`SYSINFOTABLE` 用
`arp_operate_hmi` 的 `sysinfo_types.h`，`CFGEQUIP`、`RTDIGITAL`、`RTCONTROL` 用 `arp_model`。
所有暂定取值集中在 `include/arp/wf/wf_convention.h` 一处（第八节），现场确认后只改那里。
本库不做界面；控制对话框、操作票界面归界面分道，要用的接口见第五节。

## 目标

| 目标 | 类别 | ctest | 说明 |
| --- | --- | --- | --- |
| `arp_wf` | 库 | | 链 `arp_operate_control`、`arp_config`、`arp_db`、`arp_rtdb`、`arp_scada_run`（品质位、OPERTYPE 取值）、`arp_front_transport`（串口、TCP），私有链 `arp_calc` |
| `arp_wf_test_support` | 自检公共部分 | | 临时 SQLite 库、核对计数、等事件循环 |
| `arp_wf_integrated_check` | 自检 | `wf_integrated` | 一体化五防与五防入口 |
| `arp_wf_device_check` | 自检 | `wf_device` | 独立五防装置（模拟五防机）与链路参数 |
| `arp_wf_ticket_check` | 自检 | `wf_ticket` | 操作票（含挂/摘牌票项、审核、票号滚动、票面排版） |
| `arp_wf_sign_check` | 自检 | `wf_sign` | 挂牌硬闭锁、监护摘牌权限、间隔五防闭锁 |
| `arp_wf_topology_check` | 自检 | `wf_topology` | 一次电气拓扑防误（带电/接地岛、临时地线牌、双母线倒母线）、组合校验器、NS3000 原生规则翻译 |
| `arp_wf_protocol_key_check` | 自检 | `wf_protocol_key` | 独立五防主机 CRC-16 标准规约、WFSIGMAP 对位、A/B 双网口自动切换、电脑钥匙传票/清票/回传归档 |

为了不让五防链上整个前置，前置的字节传输拆成了 `arp_front_transport`（`arp_front_io` 公开链接它，原用法不变）。

## 对外头文件（`include/arp/wf/`）

| 头文件 | 内容 |
| --- | --- |
| `wf_convention.h` | 是否允许下发的统一规则（`controlSkipsWf`、`permitOf`）与全部暂定取值：WFTYPE、wfResult、OPERTYPE、RULETYPE、规则结果、链路来源、TICKETTYPE、OPERRESULT、EXECUTETYPE、EXECUTERESULT、EXECUTEMODE、CREATETICKETMODE、超时 |
| `wf_config.h`、`wf_config_loader.h` | `WfTables`（各表的行）、`WfConfig`（索引与查找、规则的取法）、`WfConfigLoader`（从库装） |
| `operation.h` | `OperationRequest`、`CheckResult`、`CheckSource` |
| `state_view.h`、`rtdb_state_view.h` | `StateView`；`SimulatedStateView`（预演的模拟断面、执行时叠加人工项）；`RtdbStateView`（实时库断面） |
| `checker.h`、`gate.h` | `Checker`（结果走回调）、`completeRequest`；`Gate`（五防入口）、`decidePermit`（是否允许下发） |
| `rule_translator.h`、`ns3000_rule_translator.h`、`rule_evaluator.h`、`integrated_checker.h` | 规则写法转换挂接点、NS3000 经典布尔公式翻译器、Lua 求值（`arp_calc`）、一体化校验器 |
| `topology_graph.h`、`topology_checker.h` | 一次电气接线图带电/接地岛分析、拓扑防误校验器（防误五项、临时地线牌联动、双母线等电位倒母线、品质故障安全）与组合校验器 `CompositeChecker` |
| `sign_store.h` | 安全挂牌库（`CFGSIGNMODEL` / `HISSIGNDATA` / `SIGNDATA`），含原子事务、监护摘牌权限、改库版本广播 |
| `device_driver.h`、`device_checker.h`、`device_link.h` | 五防装置驱动接口、独立装置校验器、链路参数（含 `RedundantDeviceTransport` A/B 双网口切换与 `KeyLink`） |
| `wf_host_protocol.h`、`key_transfer.h` | 独立五防主机 CRC-16 标准规约（`WFSIGMAP` 全遥信/COS 对位、解锁问询、心跳）与电脑钥匙传票/清票/回传归档（`CFGWFEQUIPLOCK` / `STDWFLOCKTYPE` / `CFGWFKEYCOMMPARAM`） |
| `simulated_device_driver.h`、`simulated_host.h` | 模拟五防机的驱动与模拟五防机（模拟专用） |
| `control_sink.h` | `ControlOrder`（命令要带的字段）、`ControlSink`（遥控出口，调用方实现） |
| `ticket.h`、`ticket_builder.h`、`ticket_store.h`、`ticket_runner.h`、`ticket_formatter.h` | 票、开票（含挂/摘牌项）、票的库存取（含月/年重置编号与审核流）、预演与执行、票面分页 HTML/文本打印排版 |

## 一、方式选择与是否允许下发

| 来源 | 用法 |
| --- | --- |
| `SYSINFOTABLE.ISWFEXIST` | 0：站里没有五防，都不查，wfResult 0（未经五防），允许下发 |
| `RTCONTROL.NEEDWFCHECK` | 0：该遥控不查，wfResult 0，允许下发 |
| `SYSINFOTABLE.WFTYPE` | 暂定 1 一体化、2 独立装置；其他值的结论是五防不可用 |
| `SYSINFOTABLE.WFLOCK` | 五防闭锁，总开关：投入时按结论定是否允许下发，退出时一律允许下发 |
| `RTCONTROL.WFINVALIDYK` | 非 0：闭锁投入时五防不可用仍允许该遥控（按设置允许）；平时照样校验 |
| `CFGWFSYSPARAM` | `ISNEEDREHEARSEBEFOREEXE` 非 0 时未预演通过的票不能执行（没有这一行也要求预演）；`WFINITIALSTATE` 0 模拟断面取实时断面 |

**统一规则**（用户 2026-11-14 定；客户端、前置的调度遥控、scada 三处一致，代码在 `wf_convention.h` 的
`controlSkipsWf`、`permitOf`，`Gate` 与 `decidePermit` 按它做）：

1. 要校验的遥控 = `ISWFEXIST` 非 0 且 `NEEDWFCHECK` 非 0（票里的人工项没有遥控，只看 `ISWFEXIST`）。
   其余不查，wfResult 0，允许下发。
2. 要校验的照常校验，得出 wfResult：1 通过、2 不通过、3 五防不可用（五防机超时、断线、没连上，方式设置有误，
   独立装置方式下没有接入五防装置）。
3. 是否允许下发：

   | WFLOCK | wfResult 1 | wfResult 2 | wfResult 3，WFINVALIDYK 非 0 | wfResult 3，WFINVALIDYK 为 0 |
   | --- | --- | --- | --- | --- |
   | 投入（非 0） | 允许 | 不允许 | 按设置允许 | 不允许 |
   | 退出（0） | 允许 | 仍允许 | 仍允许 | 仍允许 |

4. 允许下发的遥控照实带 wfResult（闭锁退出时下发的不通过遥控带 2 和违反的规则号）。

`Gate` 是入口：先按配置补齐请求（只给遥控号也行），按第 1 条决定查不查，要查的交给与 WFTYPE 对应的校验器，
再按第 3 条定是否允许下发（`decidePermit`，自己拿到校验结论的调用方也可以直接调它）。结果的
`allowed` 是是否允许下发，`permit` 是缘由，`message` 是给运行人员的完整提示：

| permit | message |
| --- | --- |
| `NotChecked` | 本站不经五防 / 该操作不经五防 |
| `Passed` | 五防校验通过（或装置的「五防装置允许该操作」） |
| `BySetting` | 五防不可用（原因），按设置允许遥控 |
| `LockReleased` | 五防不通过（原因），五防闭锁已退出，仍允许下发；不可用时「五防不可用（原因），……」 |
| `Refused` | 五防不通过：原因；不可用时「五防不可用：原因」 |

原因（规则提示、装置的原因）另在 `cause`，维护信息在 `detail`。

## 二、校验

- `OperationRequest`：`EQUIPID`、`YXID`（状态遥信）、`CTRLSIGNALID`、`OPERTYPE`、操作人、监护人、是否预演、票号、项号。
- `CheckResult`：`allowed`（经入口后是是否允许下发）、`wfResult`、`permit`、来源（规则 / 装置 / 超时 / 断线 /
  配置有误 / 未经五防）、`RULEID`、`WARNINGTYPEID`、`WARNINGCODE`、给运行人员的 `message`、原因 `cause`、
  给维护人员的 `detail`。各校验器直接给的是校验结论（`allowed` 即通过，`message` 即原因）。
- `Checker::check(request, view, callback)`：一体化同步回调；独立装置在应答、超时、断线时回调。

**一体化**（`IntegratedChecker`）：规则取 `RTCONTROL.TRIPRULEID / CLOSERULEID` 指向的 `CFGWFRULE.RULEID`，
加上 `CFGWFRULE.WFEQUIPSN` 等于设备 `CFGEQUIP.WFEQUIPSN`、`RULETYPE` 对应本操作的有效规则（`VALID` 非 0），
按 RULEID 逐条求值，第一条不满足即不通过。设备没有规则时允许。

**规则写法**：`WFEXP` 先按 Lua 写，经 `RuleTranslator` 交给 `arp_calc` 的沙箱求值（`LuaRuleEvaluator`，
编译按表达式缓存）。取点 `yx(遥信号)`、`yc(遥测号)`，比较用 `EQ`、`NE`、`GT` 等，另有两个五防函数：

```
NEED(条件, 提示编码)   条件满足得 1；不满足得 -提示编码；条件缺数时缺数传下去
ALL(a, b, ...)        第一个不是「满足」的项就是结果；都满足得 1
例：ALL(NEED(EQ(yx(1001), 0), 11), NEED(EQ(yx(1004), 0), 12))
```

结果：大于 0 满足；0 不满足（缺省提示「不满足五防规则（规则 n）」）；负数 -c 不满足，提示取
`CFGWFRULEWARNINGTYPE.WARNINGCODE = c` 的 `WARNINGINFO`；缺数（点不在断面、品质无效、非当前、封锁）
状态不明，不通过；算不出（写错、超步数）规则有误，不通过。
**NS3000 原写法到 Lua 的转换器**等用户样例：另写一个 `RuleTranslator` 实现交给 `LuaRuleEvaluator`，别处不用改。

## 三、独立五防装置

- `DeviceDriver`：一种五防机规约一个实现（`start`、`stop`、`isConnected`、`send`，信号 `connected`、
  `disconnected`、`answered`）。厂家规约资料未到，现在只有模拟五防机的驱动。
- `DeviceChecker`：一问一答，请求排队；应答时间（暂定 5 秒，可设）内没应答判超时；等应答时断开，在等的和
  排队的都按断线；没连上立即按断线。三种都是不通过、wfResult 3。禁止的原因编码按
  `CFGWFRULEWARNINGTYPE.WARNINGCODE` 找提示，找不到用装置的文字，都没有用「五防装置禁止该操作」。
- 链路（`device_link.h`）：`SYSINFOTABLE` 的 `WFCOMMNO`、`WFBAUDRATE`、`WFDATABIT`、`WFSTOPBIT`、
  `WFPARITYBIT`（串口），或 `WFHOSTCFG`（`COMMTYPE` 串口取 `COMNO` / `COMNAME` 等，网口取 `IP_A`、`IP_B`、
  `WFHOSTPORT`）。两条都实现，用哪条由 `kDeviceLinkSource` 定（暂定 SYSINFOTABLE 串口）。
  `createDeviceTransport` 建 `arp_front_transport` 的串口或 TCP 客户端。

**模拟五防机**（`SimulatedHost` + `SimulatedDeviceDriver`）：**报文格式是模拟专用，不是任何厂家的五防规约**，
不能拿去接现场五防机。一行一帧，ASCII，LF 结尾，字段以空格分隔：

```
请求  ARPWFSIM/1 REQ <序号> <EQUIPID> <YXID> <CTRLSIGNALID> <OPERTYPE> <R|E> <WFEQUIPSN>
应答  ARPWFSIM/1 ANS <序号> <ALLOW|DENY> <原因编码> <提示文字>
```

R 预演、E 执行；WFEQUIPSN 与提示文字是 UTF-8 百分号编码，空串写 `-`。模拟五防机的行为可按设备设定：
允许、禁止（带编码与文字）、不应答、断开链路。

## 四、操作票

**表**（票项文件 `TICKETITEMFILEID` 的格式与存放表未知，确认前票项一律存 `WFTICKETITEM`）：

| 表 | 用法 |
| --- | --- |
| `WFTICKET` | 票头。`TICKETTYPE` 区分操作票、典型票、预存票、暂存票；`OPERRESULT` 是票的状态 |
| `WFTICKETITEM` | 票项，按 `TICKETID` 关联票头，`ITEMINDEX` 从 1 起；`OPERRESULT`、`OPERTIME` 逐项回填 |
| `WFEXECUTETICKET` | 执行票，ID 与票头相同；人员、`STARTTIME`、`TICKETNO`、`CURRENTEXEITEMNO`、`EXECUTEMODE`、`EXECUTERESULT` |
| `WFHISTORYTICKET` | 历史票，完成或中止时写入，同时删执行票 |
| `CFGWFDEFAULTOPERTERM` / `CFGWFEQUIPOPERTERM` | 术语（设备专用优先），`{EQUIPNAME}` 换设备名 |
| `CFGWFLINKDEFINE` | 操作项前、后插入的人工项（`;` 或 `；` 分隔） |
| `CFGWFTICKETTEMPLATEPARA` | 票号：`TICKETNO` 加 1 写回，显示为前缀加补零号 |

典型票、预存票、暂存票的独立表（`WFTYPICALTICKET` 等）待票项文件格式确认后再接；现在它们都是 `WFTICKET` 的行。

**状态机**：开票（已开票）→ 预演（预演通过）→ 执行（执行中）→ 完成 / 中止，完成、中止时在一个事务里归档到
历史票。改票项回到已开票，要重新预演；完成、中止的票不能再预演、执行、修改。

- **开票**（`TicketBuilder::appendOperation`）：设备的一次分、合展开成「前插项、操作项、后插项」；
  操作项的状态遥信取 `CFGEQUIP.STATEYXID`，该遥信有遥控（`RTDIGITAL.LINKCTRLID`，没有时取该设备的遥控）
  是遥控项，否则是人工项。另可加人工项、提示项、检查项（`appendItem`）。从典型票、预存票复制用
  `TicketStore::copyTicket`。
- **预演**（`TicketRunner::rehearse`）：复制实时断面为模拟断面（第一次读到时取一次，之后不跟），逐项经
  `Gate` 校验，允许下发的项把目标位置写进模拟断面再校下一项；提示项跳过，检查项核对位置。任一项不允许即
  预演失败，标出项号和违反的规则。预演与执行都按「是否允许下发」走：五防闭锁退出时违反规则的项也会通过，
  逐项结果的提示照实写明。
- **执行**（`TicketRunner::execute`）：从第一项未执行的起（中断后接着 `CURRENTEXEITEMNO` 执行，已执行的项不重发）。
  - 遥控项：在实时断面（叠加已确认的人工项）上再校验一次，通过后经 `ControlSink` 下发，等
    `controlFinished` 交回遥控结果，成功后等状态遥信到位（暂定 15 秒；该设备没有位置上送时按遥控结果记位置）；
  - 人工项：有状态遥信时先校验，再等操作人确认，确认后按目标位置记入执行断面；提示项等确认；检查项核对位置。
  - 任一项失败（五防不通过、下发失败、遥控失败、等结果超时、位置不到位、检查不符、操作人中止）即停下：
    该项记失败，后续项不下发，票中止并归档。
  - 逐项方式下每一项开始前发 `itemReady`，等 `proceed`；连续方式自动往下走，人工项、提示项仍等确认。

## 五、给界面分道的接口

装配（客户端启动时一次）：

```cpp
arp::wf::WfTables tables;
arp::wf::WfConfigLoader().load(db, &tables, &error);
arp::wf::WfConfig config(tables);
arp::wf::LuaRuleEvaluator evaluator;
arp::wf::IntegratedChecker integrated(&config, &evaluator);         // WFTYPE 一体化
// 独立装置：deviceLinkOf(config, &link, &error); createDeviceTransport(link, parent);
//           厂家规约驱动（资料未到）; arp::wf::DeviceChecker device(&config, driver);
arp::wf::Gate gate(&config, &integrated);                           // 按 WFTYPE 交对应的校验器
arp::wf::RtdbStateView live(&arp::rtdb::RtdbMng::instance());
```

- **遥控确认对话框**：填 `OperationRequest`（`CTRLSIGNALID`、`OPERTYPE`、操作人、监护人），
  `gate.check(request, live, 回调)`。回调里直接显示 `message`（已含结论与是否放行，见第一节的表），
  按 `permit` 定颜色；`allowed` 为假不让下发；为真时用 `controlOrderOf(request, result)` 得到命令字段去下发
  （wfResult 照实，闭锁退出时可能是 2 或 3）。`detail` 只在详情里给维护人员看。
- **操作票列表与编辑**：`TicketStore::list(TICKETTYPE)`、`load`、`create`（`TicketBuilder::appendOperation`
  点图开票、`appendItem` 加人工 / 提示 / 检查项、`renumberItems`）、`copyTicket`（典型票、预存票复制）、
  `replaceItems`、`remove`；未结束的执行票 `listExecutions`；历史票 `listHistory`、`loadHistory`。
- **预演页**：`TicketRunner::rehearse`；信号 `rehearsalItemChecked`（逐项结果）、`rehearsalFinished`
  （通过与否、失败的项号、原因）。
- **执行页**：`setLiveView(&live)`、`setControlSink(出口)`、`execute(ticketId, who)`（`who` 填 `OPERATOR`、
  `SUPERVISOR`、`WATCH`、`EXECUTEMODE`、`CREATETICKETMODE`、厂站与间隔）；信号 `itemReady`（逐项方式，
  按钮调 `proceed`）、`itemStarted`、`itemAwaitingConfirmation`（按钮调 `confirmItem`）、`itemFinished`、
  `executionFinished`；「停止」调 `abort(原因)`。
- **遥控出口**（界面实现 `ControlSink::sendControl`）：按现有遥控流程（选择、执行）把 `ControlOrder` 写进命令队列，
  拿到 scada 的遥控结果后调 `TicketRunner::controlFinished(ticketId, itemIndex, 成功与否, 原因)`。
  现在界面读不到遥控结果（结果队列由 scada 消费），要等性能分道给读法（第六节第 3 条）。
- 预演、执行的信号都在下一轮事件循环发出，`rehearse`、`execute` 返回后再连信号也来得及。

## 六、给性能分道（scada、实时库）

1. **命令记录**（`rtdb::CommandValue`，已在 rtdb 布局 10 加上）的字段，取值见 `wf_convention.h` 与 `control_sink.h`：

   | 字段 | 语义 |
   | --- | --- |
   | `wfResult` | 0 未经五防（ISWFEXIST 为 0、NEEDWFCHECK 为 0）、1 通过、2 不通过、3 五防不可用（超时、断线、没连上、方式有误）。闭锁退出时 2、3 也会下发，闭锁投入时 3 且 WFINVALIDYK 非 0 也会下发 |
   | `wfRuleId` | 不通过时违反的 `CFGWFRULE.RULEID`，否则 0 |
   | `operatorName`、`supervisorName` | 定长 UTF-8（建议各 64 字节），写 `HTOPERATIONLOG.OPERATORNAME`、`SUPERVISORNAME` |
   | `ticketId`、`ticketItem` | 票内遥控时 `WFTICKET.ID` 与 `WFTICKETITEM.ITEMINDEX`，单项遥控、调度遥控为 0 |

   调度遥控的 `operatorName` 是「调度：<调度通道挂接端口的 CFGCOMMPORT.PORTNAME>」，`supervisorName` 为空。

2. **scada 的规则**（替换 `scada_process.cpp` 的 `handleCommand` 里写死的 `wfAvailable`、`wfCheckPassed`、
   `operatorChecked`、`supervisorChecked`）：
   - 按第一节的统一规则：`ISWFEXIST` 或 `NEEDWFCHECK` 为 0 不查；要查的，`WFLOCK` 投入时 wfResult 1 放行、
     3 且 `WFINVALIDYK` 非 0 放行、其余拒绝（要查却带 0 的也拒绝），`WFLOCK` 退出时一律放行；
   - 拒绝原因与规则号写进 `HTOPERATIONLOG.OPERATIONMSG`，票内遥控带上票号、项号；
   - 操作人、监护人取命令里的，不再写死。
   - 现有 `rejectReason` 对 `WFINVALIDYK` 的读法与用户确认的一致（五防不可用时仍允许）。
3. **遥控结论给人机**：已在 rtdb 布局 11 做了（结果队列的只读游标 `readControlResultSince`，scada 写的结论
   `source = ControlResultSourceScada`）。界面、操作票和前置的调度转发都按它拿 scada 的拒绝。结论没有请求编号，
   只能按 `CTRLSIGNALID`、阶段（和票号、项号）对上请求；同一遥控同时有人机和调度两路请求时可能对错，
   要彻底分开需要命令与结论带请求编号。

## 七、模拟与真实的差别

| 项 | 现在（模拟） | 真实接入时要做的 |
| --- | --- | --- |
| 规则写法 | `WFEXP` 按 Lua 写，自检规则是合成的 | 拿到 NS3000 原写法样例后写转换器（`RuleTranslator`），校验器不变 |
| 提示编码 | 规则用 `NEED(条件, 编码)` 给编码，按 `WARNINGCODE` 找提示 | 原系统规则与提示的对应方式待确认 |
| 独立五防装置 | 模拟五防机，报文 `ARPWFSIM/1`（模拟专用） | 按厂家规约写一个 `DeviceDriver`；A、B 双地址切换、对时、钥匙回传等按规约补 |
| 链路参数 | 暂取 `SYSINFOTABLE` 串口参数 | 确认用 `SYSINFOTABLE` 还是 `WFHOSTCFG` 后改 `kDeviceLinkSource` |
| 票项存放 | 一律 `WFTICKETITEM` | 确认票项文件格式后接 `TICKETITEMFILEID` 与典型 / 预存 / 暂存票表 |
| 遥控下发 | 自检里是假出口 | 界面实现 `ControlSink`，scada 按命令里的五防结果判（第六节） |
| 实时断面 | 自检用模拟断面和进程内实时库 | 产品用 `RtdbStateView` 附着共享实时库 |

## 八、暂定取值（都在 `wf_convention.h`，待现场确认）

| 项 | 暂定 | 证据 |
| --- | --- | --- |
| `WFTYPE` | 1 一体化、2 独立装置，其他不通过 | 无 |
| 不经五防 | `NEEDWFCHECK` 为 0 | arp_model 注释与 scada 用法 |
| `WFINVALIDYK` | 非 0：闭锁投入时五防不可用仍允许 | 用户 2026-11-14 确认（已定） |
| `WFLOCK` | 非 0 投入（按结论定是否下发），0 退出（一律下发） | 用户 2026-11-14 确认（已定） |
| `OPERTYPE` | 0 分、1 合 | 与 scada `oper_type` 一致 |
| `RULETYPE` | 与 OPERTYPE 同值（0 分闸条件、1 合闸条件） | 推断 |
| 规则取法 | `TRIPRULEID / CLOSERULEID` 加 `WFEQUIPSN` 匹配 | `CFGEQUIP.WFEQUIPSN`、`RTCONTROL.CLOSERULEID` 列存在 |
| `VALID` | 非 0 有效 | 推断 |
| 无规则的设备 | 允许 | 无 |
| 链路来源 | `SYSINFOTABLE` 串口 | 无 |
| `WFHOSTCFG.COMMTYPE` | 0 串口、1 网口 | 无 |
| 校验位 | 0 无、1 奇、2 偶（同 `PARAASYNCHECKBIT`） | 推断 |
| 串口名 | Windows `COMn`，其他 `ttyS(n-1)`，`COMNAME` 优先 | 无 |
| 装置应答时间 | 5 秒 | 无 |
| `NODETYPE` | 0 目录、1 票 | 推断 |
| `TICKETTYPE` | 1 操作票、2 典型票、3 预存票、4 暂存票 | 无 |
| `WFTICKET.OPERRESULT` | 0 已开票、1 预演通过、2 执行中、3 已完成、4 已中止 | 无 |
| `EXECUTETYPE` | 1 遥控项、2 人工项、3 提示项、4 检查项 | 无 |
| `WFTICKETITEM.OPERRESULT` | 0 未执行、1 已执行、2 失败 | 无 |
| `EXECUTERESULT` | 0 执行中、1 已完成、2 已中止 | 无 |
| `EXECUTEMODE` | 0 逐项、1 连续 | 无 |
| `CREATETICKETMODE` | 1 点图、2 典型票、3 预存票、4 手工 | 无 |
| 术语占位 | `{EQUIPNAME}` | 无 |
| 插入项 | 文字，`;` 或 `；` 分隔，人工项 | 无 |
| 编号 | `TICKETNO` 是上次用过的号，加 1 写回；`TICKETNOGROWMODE` 只按递增 | 无 |
| 执行票、历史票 ID | 与 `WFTICKET.ID` 同值，`TICKETITEMFILEID` 不填 | 无 |
| `WFINITIALSTATE` | 0 取实时断面，其他值同 0 | 无 |
| 遥控结果兜底、位置到位 | 30 秒、15 秒 | 无 |
| 列宽 | `OPERTERM`、`NAME` 按 50 字节截断 | 导出的 VARCHAR2(50) |

## 九、自检

都在临时目录（`QTemporaryDir`，每次唯一、结束删除）建 SQLite 库，执行建库脚本和合成夹具
`tests/wf_fixture.sql`（一个测试间隔：断路器、两把隔离刀闸、接地刀闸、无规则设备、手动刀闸、规则有误的设备）。

- `wf_integrated`：装载；一体化允许、禁止（两个条件各一例，带 RULEID 与提示）、经 CLOSERULEID 指过来的规则、
  状态不明（点不存在、品质无效）、规则写错、缺省提示、无规则设备；进程内实时库断面上的允许与禁止；
  入口的不经五防、NEEDWFCHECK 为 0、方式不认识、没有校验器、没接入五防装置、只给遥控号；
  WFINVALIDYK 为 1 的遥控平时照样校验、五防不可用时按设置允许（结果仍是 3）、为 0 的不通过；
  是否允许下发的统一规则：闭锁投入、退出与 WFINVALIDYK、五防结果的 12 种组合，各种提示；闭锁退出时照实校验、
  一律允许下发，命令照实带不通过和规则号；
  转换挂接点；命令字段。
- `wf_device`：模拟五防机经本机 TCP（监听端口 0，由系统分配）没连上、允许、禁止（三种提示来源）、不应答超时、
  断线（在等的与排队的都不通过、断开后立即不通过、恢复后重连）、一问一答、预演标志、编号含中文；
  经内存传输（代替串口）允许、禁止；入口在独立装置方式下（闭锁投入）超时、没连上时 WFINVALIDYK 为 0 不允许、为 1 按设置允许，五防机禁止时不允许，
  闭锁退出时没连上、禁止都仍允许，
  不经五防的遥控不问五防机；链路参数。
- `wf_ticket`：开票（术语、链接、截断、复制、删除、票号）；送电票预演、连续执行（4 个遥控、4 个人工项）、
  完成与归档；预演失败不能执行、改票项要重新预演；执行中失败停下：遥控失败、执行时五防不通过、
  位置不到位、下发失败、等结果超时、操作人中止，各自核对后续不下发、各项结果、票中止与归档；
  不要求预演时已开票的票可执行、逐项方式；执行中断后接着执行；闭锁退出时违反规则的票照样预演、执行，
  命令照实带不通过和规则号。

## 十、仍待用户提供或确认

1. `WFTYPE` 的取值。（`WFINVALIDYK`、`WFLOCK` 已答复。）
2. `CFGWFRULE.WFEXP` 的原写法样例；`RULETYPE`、`VALID` 的含义；规则与 `CFGWFRULEWARNINGTYPE` 的对应方式；
   `RTCONTROL.CLOSERULEID / TRIPRULEID` 是否就是五防规则号；`CFGWFRULE.SITEID` 是否要参与匹配。
3. 独立五防装置：用 `SYSINFOTABLE.WF*` 串口参数还是 `WFHOSTCFG`；厂家、型号与通讯规约资料；`WFHOSTCFG.COMMTYPE`、
   `PROTOCOLTYPE` 的取值。
4. 票项文件（`TICKETITEMFILEID`）存在哪张表、什么格式；典型、预存、暂存票与 `WFTICKET` 的关系。
5. `TICKETTYPE`、`NODETYPE`、`EXECUTETYPE`、`OPERRESULT`、`EXECUTERESULT`、`EXECUTEMODE`、`CREATETICKETMODE`、
   `TICKETNOGROWMODE`、`WFINITIALSTATE` 的取值；术语里设备名的写法；链接定义插入项的格式。
