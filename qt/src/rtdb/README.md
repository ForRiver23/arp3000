# arp_rtdb 实时库

## 用途

保存遥测、遥信、遥脉断面，并提供遥测、遥信、SOE、命令、遥控结果、遥控下行、确认、遥脉、人工操作九条先进先出队列。
前置进程写入四遥，SCADA 进程消费队列，人机界面与历史存储无锁读断面。

两种后端，接口相同：

- 进程内：`RtdbMng::open` 在本进程内存里建库，供单进程自检。
- 跨进程：宿主进程 `arp_rtdbmng` 调用 `createShared` 建共享段并常驻；
  其他进程调用 `attachShared` 附着。段名 `arp3000.<实例名>.rtdb`。
  实例名只允许 ASCII 字母、数字、`_`、`-`，不写死站名。

## 接口给上下游

- 宿主启动：`arp_rtdbmng --instance <名字>`，或 `--instance-auto` 自动生成唯一名字；给 `--db-config <ini>` 时按配置库的点数定容量（见下面「容量」）。
  给了 `--db-config` 时还每 `--config-poll-ms`（缺省 2000，0 不查）查一次配置库的改库版本，写进段头（见下面「配置版本与现场数据心跳」）。
  建段前先打印容量，建段后打印实例信息，再打印 `ARP_READY`（启动器的就绪约定）。就绪前先发布一次配置版本，
  所以之后启动的进程装配置时段头里已经有版本。
- 上游前置：`attachShared(实例名)` 后写四遥，队列满时整笔拒绝，断面不变。
- 下游 SCADA 与界面：`attachShared` 后读断面，取队列，取不到说明队列空。
- 成批接口：
  - 前置批量写入：`writeYcBatch`、`writeYxBatch`、`writeYmBatch`、`writeSoeBatch` 每 `RtdbMng::kBatchChunk`（256）条放一次段锁，避免大批量占用自旋窗口；遇到断面槽满（`kNoSlot`）跳过继续，遇到队列满（`kQueueFull`）或加锁超时（`kSystemError`）停下；返回写成条数，可选 `*lastStatus` 给出最后一次拒绝原因，`*processed` 给出已推进下标（停下时调用方可精确从 `values[*processed]` 续发，不重复入队）。
  - 批量出队与回写：`popYcBatch`、`popYxBatch`、`popYmBatch`、`popSoeBatch` 一次加锁按环形两段连续内存整段拷贝（锁内不分配内存）；`updateYcImages`、`updateYxImages`、`writePowers` 每 256 条放一次段锁按顺序回写断面。
  - 可选 `WriteStatus *status` 出参：`readYc` / `readYx` / `readPower`、`read*Batch`、`cursorAtEnd`、`pop*Batch`、`read*Since`、`update*Images`、`writePowers`、`write*Batch` 均支持可选状态出参，区分「正常但无数据（`kOk`）」与「未打开（`kNotOpen`）/ 加锁超时（`kSystemError`）/ 参数错误（`kBadArgument`）/ 内存不足（`kNoMemory`）」。
  - POD 零初始化工厂：8 种跨进程记录结构均提供 `static T empty()`，不破坏 `std::is_trivial`，避免未初始化栈垃圾进入共享段。
- 并发模型（布局 15）：写断面、出入队与游标读持段锁；读断面（`readYc`、`readYx`、`readPower`、`read*Batch`、`manualState`、`readManualPoints`）与读段头状态（`nodeRole`、`dataBeatMs`、`dataStale`、`configStamp`、`analogCount`、`digitalCount`、`powerCount`、`takeoverCount`）均不加段锁，靠每槽原子序号锁保证单点一致，全库扫描不再阻塞前置和 SCADA 写入；`setNodeRole` 与 `beatData` 为单字原子无锁写。注意：成批读（`read*Batch`）不再是整批同一时刻的全局快照，而是每个点各自一致；若写者崩在半路导致序号停在奇数，无锁读重读 64 次后自动退回持段锁读，触发接管并修复序号。
- 附着失败：段不存在返回 `kNoSegment`；布局版本、容量头、队列头对不上返回 `kBadLayout`。
- 宿主重启接管：同名段还有进程挂接着时，`createShared` 接管它（返回 `kOk`，`adoptedSegment()` 为真），断面和队列不动。详见下面「宿主重启与接管段」。
- 接管次数：`takeoverCount()`，持锁者死掉被接管时加一，同时在标准错误打一条告警。
- 遥脉断面（RTPOWER 的 REALVALUE、STATUS、CURRENTTIMETAG，主键 YMSIGNALID），宿主参数 `--power <n>`：
  - 前置收到累计量（IEC 104 的 M_IT_NA_1(15)、M_IT_TB_1(37) 等）时调 `writeYm(PowerValue)`：写断面并压入遥脉队列。
    与 `writeYc` 相同，队列满时整笔拒绝（`kQueueFull`），断面也不改；宿主参数 `--ym-queue <n>`（缺省等于遥脉点数上限，不低于 256）。
    `CURRENTTIMETAG` 按 Unix 纪元毫秒，`STATUS` 用与遥测相同的品质位（`arp/scada/quality.h`）。
  - scada 每轮用 `popYmBatch` 取空遥脉队列（遥脉暂无运行库规则，只取空，免得队列满后前置写不进断面）。
  - 历史存储（`HTDAYSTORE.SIGTYPE = 3`）与界面用 `readPower` / `readPowerBatch` 读断面；转发用游标
    `cursorAtEnd(kQueueYm)`、`readYmSince` 按读者位置读变化，不影响 scada 出队。
  - `writePower` 只写断面、不进队列，保留给双机同步回写断面与没有配遥脉队列的场合。
- 遥控命令（RTCONTROL，队列 `writeCommand` / `popCommand`）：`CommandValue` 多一个 `controlStep`，
  取值 0 无、1 选择、2 执行、3 撤销，由 scada 的 `records.h` 的 `control_phase` 定义。
  这个字段是进程间消息字段，不是数据库列。
- 请求编号（布局 12，`CommandValue` 与 `ControlResult` 末尾各加 `requestId`）：发起方（客户端、前置的调度转发）每写一条
  命令用 `rtdb::newRequestId()` 取一个（高 32 位进程号、低 32 位从随机起点自增，跨进程唯一，不为 0），scada 写这条请求的
  结论时带回：被拒、撤销带这条命令的编号；装置回执、超时的结论带会话的编号（选择开的会话用选择的编号，执行被接受后换成
  执行的编号）。前置写的回执和编号为 0 的命令，结论里编号为 0。
- 遥控命令里的五防与操作人字段（布局 10，`controlStep` 之后追加，进程间消息字段，不是数据库列）：

  | 字段 | 取值 |
  | --- | --- |
  | `wfResult` | `WfResult`：0 未经五防（没有五防，或该遥控免校验）、1 通过、2 不通过、3 五防不可用（五防机超时、断线） |
  | `wfRuleId` | 不通过时违反的规则 `CFGWFRULE.RULEID`，否则 0 |
  | `operatorName`、`supervisorName` | 操作人、监护人，UTF-8，各 64 字节，超过 63 字节截断（截在字符边界上），以 0 结尾 |
  | `ticketId`、`ticketItem` | 票内遥控时的操作票号与项号，单项遥控为 0 |

  客户端（界面分道）下发遥控的写法：整条先值初始化 `rtdb::CommandValue command = rtdb::CommandValue();`，
  填 `CTRLSIGNALID`、`CONTROLTYPE`、`OPERTYPE`、`SETTINGVALUE`、`controlStep`、`source`（单项遥控填本站人机，票内遥控填操作票）和 `sourceName`（本机名，见下面「遥控命令里的来源字段」）；人名用
  `rtdb::copyUtf8Field(name.toStdString(), command.operatorName, sizeof(command.operatorName))` 写（在字符边界上截断），
  读用 `rtdb::utf8Field`；选择之前调五防校验（arp_wf 的 `Checker`），
  通过填 `wfResult = WfResultPassed`，不通过填 `WfResultRejected` 和违反的 `wfRuleId`，五防机超时或断线填
  `WfResultUnavailable`，没有五防或该遥控免校验填 `WfResultUnchecked`；操作人、监护人取确认对话框里核对过的人；
  操作票执行时填票号、项号。选择、执行、撤销三条命令都带同样的五防结果与人名（scada 每一阶段都按命令里的写记录）。
  scada 怎么用这些字段见 qt/src/scada/README.md「遥控约定」。前置从下行队列取到的命令原样带着这些字段，下发时不用。
- 遥控命令里的来源字段（布局 13，`requestId` 之后追加，进程间消息字段，不是数据库列）：scada 据此按远方/就地放行，并写 HTOPERATIONLOG.ORIGSTATION。

  | 字段 | 取值 |
  | --- | --- |
  | `source` | `CommandSource`：0 没填（按本站人机处理）、1 本站人机、2 本站操作票、3 调度 |
  | `sourcePort` | 调度来的：调度通道挂接的端口 CFGCOMMPORT.PORTID；本站为 0 |
  | `sourceChannel` | 调度来的：调度通道 CFGDIAODU.DIAODUID；本站为 0 |
  | `sourceName` | 来源名称，UTF-8，同操作人的截断规则（64 字节，超过 63 字节截断，截在字符边界上）。调度来的是通道名，本站是工作站的机器名 |

  执行、撤销要与选择的来源相同，否则 scada 拒绝。远方/就地的规则见 qt/src/scada/README.md「遥控约定」。
- 遥控结果（队列 `writeControlResult` / `popControlResult` / `readControlResultSince`）：`CTRLSIGNALID`、`controlStep`、
  `resultCode`（整数，取值见 scada 的 `records.h` 的 `control_result`：0 成功、1 拒绝、2 超时、3 未选择）、`CURRENTTIMETAG`；
  布局 11 起追加 `source`（`ControlResultSource`）、`ticketId`、`ticketItem`、`reason`（结论文字，UTF-8，64 字节）。
  队列里有两种记录：前置写的装置回执（`source` 0），scada 取出后确认、写 HTOPERATIONLOG；scada 写的遥控结论（`source` 1），
  给人机和操作票用只读游标读，scada 自己取到时跳过。宿主参数 `--control-result-queue <n>`（两种记录共用，按遥控并发量给）。
- 遥控结果给人机（客户端、arp_wf 的操作票执行）：
  1. 下发前取游标 `QueueCursor cursor = rtdb.cursorAtEnd(rtdb::kQueueControlResult);`；
  2. 写命令（见上，带票号、项号），每条命令先 `command.requestId = rtdb::newRequestId();`（布局 12），记下它；
  3. 定时 `rtdb.readControlResultSince(&cursor, &results, 64, &lost)`，只看 `source == ControlResultSourceScada`、
     `requestId` 等于刚写的那条命令的记录（同一遥控同时有别的请求时，别人的结论请求编号不同，不会对错）：
     - `controlStep` 1（选择）：`resultCode` 0 是装置已确认选择，可以下发执行；非 0 是被拒或超时，`reason` 是原因；
     - `controlStep` 2（执行）：这一条就是这次遥控的结局，0 执行成功，1 被拒或装置拒绝，2 超时；
     - `controlStep` 3（撤销）：0 已撤销。
     `lost` 非 0 表示读得太慢、有结论被覆盖，按超时处理。scada 拒绝时立即给结论，下发了的等前置回执，没有回执时
     按遥控超时（SYSINFOTABLE.OPERTIMEOUT，缺省 15 秒）给超时结论。
  4. 结论由主机（单机）的 scada 写；人机连的是备机的实时库时，主备节点把请求转给主机、把主机的结论转回备机的结果队列，
     读法相同（见 qt/src/standby/README.md「事件与状态同步」）。
- 遥控下行（队列 `writeControlDown` / `popControlDown`，记录同 `CommandValue`）：
  scada 把通过状态机的阶段命令（选择、执行、撤销）写进来，前置取走下发。
  操作员请求仍经命令队列（`popCommand`）进入 scada，两条队列分开，避免 scada 消费后前置拿不到。
  宿主参数 `--control-down-queue <n>`。
- 变位确认（队列 `writeAck` / `popAck`，记录 `AckValue`）：人机写入，scada 消费。scada 清除遥信断面上的
  未确认标志，并把对应 HTCOSLOG 行的 FLAGACK、ACKPERSON 写库。`ackPerson` 是确认人的 UTF-8 字节，超过 63 字节截断。
  宿主参数 `--ack-queue <n>`。
- 人工置数与封锁（队列 `writeManual` / `popManual`，记录 `ManualCommand`）：人机写入，scada 消费并执行，
  写 HTOPERATIONLOG。记录字段（只增不改，以后加字段在末尾追加并升布局版本）：
  `action`（`ManualAction`：1 置数、2 取消置数、3 封锁、4 解除封锁）、`pointType`（`ManualPointType`：1 遥测、
  2 遥信、3 遥脉）、`pointId`（YCSIGNALID、YXSIGNALID、YMSIGNALID）、`value`（置数值；遥信是 0 到 3 的整数，
  取值与前置写 writeYx 的相同）、`CURRENTTIMETAG`（操作时刻，纪元毫秒，0 表示由 scada 取执行时刻）、
  `operatorName`（操作人 UTF-8，超过 63 字节截断）。宿主参数 `--manual-queue <n>`（缺省 64）。
- 断面槽里的人工状态（`ManualState`：0 无、1 置数、2 封锁）：scada 执行人工操作时用 `setManualYc`、`setManualYx`、
  `setManualPower` 一次加锁写断面并设状态。状态非 0 的点，前置的 `writeYc`、`writeYx`、`writeYm` 照常入队
  （scada 记下最近现场值），但不改断面，断面上不会闪回现场值；只写断面的接口（`updateYcImage`、`writePower` 等，
  scada 回写与双机同步用）不受约束。置数、封锁期间前置写遥脉必须用 `writeYm`。
- 查询人工点：`manualState(类型, ID)` 查一个点，`readManualPoints(类型, &ids, &states)` 列出一个点表里全部置数、
  封锁的点（遍历槽表）；值、品质（置数带 Substituted 0x20，封锁带 Blocked 0x10）、时标照常用 `readYc` 等读。

## 容量

段是定长的，建段时由宿主定，建好后不能扩：点数上限到了，新点写不进（`kNoSlot`）；队列满了，这一笔整笔拒绝（`kQueueFull`）。
规则在 `arp/rtdb/capacity_plan.h`（`pointLimitsFor`、`defaultPointLimits`、`setQueueDepths`）。

- 点数上限：给了 `--db-config` 时，宿主经 arp_db 连配置库（口令从 ini 指向的环境变量读），数 `RTANALOG`、`RTDIGITAL`、
  `RTPOWER` 的行数（`SELECT COUNT(*)`，不读列）。每类上限是行数的 1.5 倍向上取整，不低于 1024、1024、256。
- 缺省：没给 `--db-config`，或连不上配置库时，点数上限为 20000、40000、5000，共享段约 13 MB。连不上时标准错误打一行
  `arp_rtdbmng: cannot count points in the configuration database, using the default capacity: <原因>`，照常启动。
- 命令行显式的 `--analog`、`--digital`、`--power` 覆盖点数上限。
- 队列深度按最终的点数上限算，各不低于 256：`yc-queue` 等于遥测上限，`yx-queue`、`soe-queue`、`ack-queue` 等于遥信上限，
  `ym-queue` 等于遥脉上限；`command-queue`、`control-result-queue`、`control-down-queue` 固定 256，`manual-queue` 固定 64。
  显式的队列选项最后覆盖。
- 点数超过上限只能加大容量后重启 `arp_rtdbmng`（段随宿主建）。这要先停掉挂接该段的进程：宿主只是重启、段还有进程在用时，接管原段，容量不变（见「宿主重启与接管段」）。
- 段装不下（容量超过一个共享段的 2 GB）时建段失败，标准错误打 `arp_rtdbmng: create failed instance=… status=…: …`，退出码 1。

启动输出：建段前两行，建段后 `instance=… bytes=…`，再 `ARP_READY`。两行容量的格式如下（缺省容量的例子）：

```text
arp_rtdbmng capacity source=default reason=no-db-config
arp_rtdbmng capacity analog=20000 digital=40000 power=5000 yc-queue=20000 yx-queue=40000 soe-queue=40000 ack-queue=40000 ym-queue=5000 command-queue=256 control-result-queue=256 control-down-queue=256 manual-queue=64
```

`source` 取 `configuration`（附 `RTANALOG=n RTDIGITAL=n RTPOWER=n`）、`default`（`reason=no-db-config` 或 `reason=db-unavailable`）之一；
有显式覆盖时末尾加 ` command-line=<选项名，逗号分隔>`。

### 容量告警

`CapacityWarning`（`arp/rtdb/capacity_warning.h`）把写入被拒的原因变成运行日志里的一句话：断面没有空槽（`kNoSlot`）说
「实时库容量不够」，写出点数上限和该调的宿主选项（`--analog` 等）；队列满（`kQueueFull`）写出队列深度和选项（`--yc-queue` 等）。
第一次马上报，之后同一种（数据类、原因）每分钟最多一条，并带上这期间又被拒的次数；成批写入只报少写了几条。
目标（`CapacityWarning::Target`）有遥测、遥信、遥脉、SOE、遥控结果，以及命令（`--command-queue`）、
遥控下行（`--control-down-queue`）、变位确认（`--ack-queue`）、人工操作（`--manual-queue`）四条只有队列的；
后四类没有断面槽，只会报队列满。

使用方：前置的 `RtdbSink` 写错误日志；arp_scada 的人工置数、封锁写断面（标准错误）；arp_rtcalc 的计算结果写回（标准错误）；
主备节点的断面同步只在断面表真的满了时报（标准错误）。

`RtdbMng::capacity()` 返回段里的 `Capacity`（点数上限、各队列深度），附着方从容量头读；未打开时全为 0。

## 只读游标

遥测、遥信、SOE 三条队列可以由读者用只读游标读取，与 scada 的出队互不影响。

- 读者各自保存一个 `QueueCursor`。`next` 是下一条要读的累计序号，默认构造为 0，即最老的位置。
  `cursorAtEnd(kind)` 返回当前末尾，之后入队的才读得到。
- `readSoeSince`、`readYcSince`、`readYxSince` 按「游标、输出、最多条数、&lost」读取：
  不动队列的 head 与 count，`popSoe` 等出队语义不变。
- 段头的 `pushed` 是累计入队数。第 p 条记录存在第 `p % capacity` 槽，最老仍有效的序号是 `pushed - capacity`。
  读者落后到已被覆盖时，把跳过的条数写进 `*lost`，再从最老的有效一条读起。`*lost` 每次调用先清零，只反映本次。
- 游标超过当前入队数（例如段被重建）时钳到末尾。读取在段锁内完成，加锁超时返回 0 条，游标不动。
- `cursorAtEnd` 支持全部九条队列（遥测、遥信、SOE、遥脉、确认、命令、人工操作、遥控结果、遥控下行），非法种类返回 0 且 `*status = kBadArgument`。遥脉用 `readYmSince`，
  确认用 `readAckSince`，命令用 `readCommandSince`，人工操作用 `readManualSince`（主备节点读本机人机的确认、
  遥控请求与人工命令转给主机用），遥控结果用 `readControlResultSince`（人机读 scada 的遥控结论，见上），遥控下行用 `readControlDownSince`。
- `read*Since` 队列没有新记录时不分配内存；有新记录时按实际可读条数在锁外预留后两段整块拷贝，锁内不分配。

## 配置版本与现场数据心跳

段头里有两组给进程间用的字段（布局 14，不是数据库列）：

- 配置版本：`configGeneration` 是宿主每发现一次配置库版本变化加一的计数，0 表示宿主还没读到；`configVersion` 是配置库的改库版本（`CFGMODIFYINDEXLOG` 最大的 `INDEXID`，没有记录时为 0）。
  - 宿主调 `publishConfigVersion(version)`：与段里记的不同，或还没发布过时写入并把 generation 加一，相同时不动；generation 绕回 0 时跳到 1。
  - 各进程每轮读 `configStamp()`（`ConfigStamp`，字段 `generation`、`version`），generation 变了才去库里查改了哪些表，见 `arp/operate/config_watch.h` 和 docs/data/online-modify.md 第 8 节。
  - 宿主 `arp_rtdbmng` 的 `--config-poll-ms <毫秒>`（缺省 2000，0 不查，需要 `--db-config`）：每个周期读一次 `CFGMODIFYINDEXLOG` 的版本，变了才写段头，并在标准输出打一行
    `arp_rtdbmng config version=N generation=G`。读不到（库连不上、查询失败）时在标准错误打一行 `arp_rtdbmng: cannot read the configuration version, will retry: 原因`，之后每周期照常再试，直到读到，标准输出打一行 `arp_rtdbmng: configuration version readable again`；期间不影响实时库。
  - 宿主重启时接管原段（有进程挂接着），段头里的版本与代数不动，就绪前发布的同一版本不加代数。段是新建的（所有进程都重启过）时，版本与代数从头来（就绪前重新发布）。已经在运行的进程只看到段头变了，照常比对。
- 现场数据心跳：`dataBeatMs`，纪元毫秒。送现场数据的进程至少每秒调一次 `beatData(nowMs)`：前置（`FrontRuntime`，每秒一次，停止时先停心跳）、备机断面同步（`ImageSync`，每次应用帧时写）。
  - `dataBeatMs()` 读出最近一次，0 表示没有谁写过（只开人机、没有前置的节点）。
  - `dataStale(nowMs)`：心跳写过、又停了超过 `kDataSilentMs`（10000 毫秒）为真；从没写过为假。`nowMs` 用墙上时间，心跳也是墙上时间。
  - 使用方：人机 `RtdbLiveDataSource::connected()`（心跳停了按断开，断面上停住的值不当现场值显示）；历史存储的分钟级、秒级记录器（停了的样本按无效存，见 qt/src/hisstore/README.md）。

## 节点角色

段头的 `nodeRole`（`NodeRole`：0 未定、1 主、2 备，取值与 RTNODEINFO.MAINSLAVESTATUS 相同）由主备节点按判定结果
`setNodeRole` 写入，scada 每轮 `nodeRole()` 读：0 是没有主备节点的单机，照常工作；2 时 scada 只取空队列，不产生事件、
不执行遥控（事件、断面由主机同步过来）；从 2 变成 1 时 scada 用断面重置运行库的值并从库里重新装序号。

## 对应的表和列

| 表 | 用途 | 内存字段 |
| --- | --- | --- |
| RTANALOG | 遥测断面，主键 YCSIGNALID | YCSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG |
| RTDIGITAL | 遥信断面和 SOE，主键 YXSIGNALID | YXSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG |
| RTPOWER | 遥脉断面，主键 YMSIGNALID；宿主启动时只数行数定容量 | YMSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG |
| RTCONTROL | 命令队列 | CTRLSIGNALID、CONTROLTYPE、OPERTYPE、SETTINGVALUE |

CURRENTTIMETAG 原列是 DATE，这里按 Unix 纪元毫秒存放。

## 共享段布局（版本 15）

固定布局，进程内块和共享段用同一份布局。定义在内部头 `src/rtdb_shm_layout.h`。
版本历史：1 是 QSystemSemaphore 锁；2 加锁字与接管记录；3 加遥脉断面、遥控结果队列和命令的控制阶段；
4 遥测断面加越限状态 BREAKLIMIT，遥信断面加未确认标志 unacked，加确认队列和遥控下行队列；
5 队列头加累计入队数 `pushed`，供只读游标使用；6 断面槽表的实际槽数改为点数上限的两倍；
7 加遥脉队列，头从 128 字节变为 136 字节；8 加人工操作队列，头变为 144 字节，三张槽表的 reserved 改为人工状态；9 头的 reserved 改为节点角色 `nodeRole`；
10 遥控命令（命令队列与遥控下行队列）末尾加五防结果、违反的规则、操作人、监护人、票号、项号，每条从 40 字节变为 200 字节；
11 遥控结果末尾加来源、票号、项号、结论文字，每条从 32 字节变为 120 字节；
12 遥控命令与遥控结果末尾各加请求编号 `requestId`，命令 208 字节、结果 128 字节。
13 遥控命令（命令队列与遥控下行队列）末尾加来源 `source`、来源端口 `sourcePort`、调度通道 `sourceChannel`、来源名称 `sourceName`，每条从 208 字节变为 296 字节。
14 头末尾加配置版本 `configGeneration`、`configVersion` 与现场数据心跳 `dataBeatMs`，头从 144 字节变为 168 字节。
15 头按 64 字节缓存行分三段（256 字节），状态字段改为无锁原子整型并给配置版本加序号锁 `configSeq`；三张断面槽加无符号序号锁 `seq` 与原子载荷（遥测/遥信 56 字节、遥脉 48 字节），实现无锁并发读断面；槽表槽数改为不小于点数两倍的 2 的幂（位与定位）；各区起点按 64 字节对齐。
版本不符的段一律返回 `kBadLayout`。

1. 头 256 字节（分 4 个 64 字节缓存行）：
   - 0～1 行（128 字节）：建段后只读的魔数、版本、头长、总长、容量头与各区偏移；
   - 第 2 行（64 字节）：独占缓存行的锁字 `lockOwner`（持锁进程号，0 为空闲）与心跳计数 `lockBeat`，消除与只读偏移和状态计数的伪共享；
   - 第 3 行（64 字节）：无锁原子状态字段——已占用槽数（`analogCount`、`digitalCount`、`powerCount`）、接管次数 `takeoverCount`、最近被接管进程号 `lastTakeoverPid`、节点角色 `nodeRole`、配置版本序号锁 `configSeq`、配置代数 `configGeneration`、配置版本 `configVersion`、现场数据心跳 `dataBeatMs`。
2. 遥测槽表、遥信槽表（每槽 56 字节，含原子 `occupied`/`seq`/`manual` 与原子载荷，遥测含 BREAKLIMIT，遥信含 unacked），遥脉槽表（每槽 48 字节）。
   槽表按主键散列、开放寻址，实际槽数取不小于点数上限两倍的最小 2 的幂（例如 10 万点取 262144 槽，遥测/遥信各约 14.7 MB，较原 9.6 MB 多占约 53%；点数刚跨 2 的幂时槽数最多为点数 4 倍），换取位与定位与低冲突探测链。点数上限不变：已占用槽数到了上限，新点照旧返回 `kNoSlot`。
3. 遥测、遥信、SOE、命令、遥控结果、遥控下行、确认、遥脉、人工操作九条队列，每条起点按 64 字节对齐，含 24 字节队列头（含 `pushed`）加记录数组。

附着时在锁内读头：用容量头重算布局，与头里的偏移和总长逐项比对；队列头的容量、计数、
读写指针都要在范围内。版本 1 的段（没有锁字）一律拒绝。

## 锁与接管

- 加锁：CAS 把锁字从 0 改成自己的进程号；每次加锁、解锁心跳计数加一。
- 抢不到锁时先让出处理器重试 50 微秒（临界区一般只有几百纳秒），仍拿不到再进入下面每次睡 200 微秒的等待。
  直接去睡时，前置、scada、历史存储同时读写，各接口的 p99.9 都在 270 微秒左右；先重试后降到几十微秒以内。
- 写进锁字的进程号在建段、附着时取一次，不在每次加锁时调系统调用。
- 等待：拿不到锁时，心跳不动超过 200 毫秒，且持锁进程已经不存在，才接管。
  进程是否存在用系统调用查（Windows 的进程句柄，POSIX 的 `kill(pid, 0)`）；
  查不清楚的按活着处理，宁可多等也不误接管。
- 接管：段内的断面槽数按实际重算；队列头的 `tail` 必须等于 `head + count` 取模，
  对不上的队列清空，并记接管次数和最近的进程号。清空只丢那一条没写完的记录。
  持锁者崩在改断面槽或配置版本的半路时，槽的 `seq`、段头的 `configSeq` 停在奇数，接管时加一改回偶数
  （值以写到的为准）。
- 放弃：持锁者活着却超过 3 秒不放，写入返回 `kSystemError`，不接管活着的持锁者。
- 不加段锁的读（读断面、段头状态，见上面「并发模型」）不受持锁者影响。只有写者崩在改槽半路、
  序号一直是奇数时，无锁读重读 64 次后改为持段锁读，由这次加锁接管并修复序号。
- 仍要段锁的读：出队（`pop*`、`pop*Batch`）、游标读（`read*Since`、`cursorAtEnd`）和队列深度
  （`ycCount` 等）。持锁者长时间不放时它们超时返回 0 条或 0；带 `WriteStatus *status` 出参的
  接口这时给出 `kSystemError`，和「队列确实空」区分开。

## 段的生命周期与残留段（Linux）

- Windows：命名映射随最后一个句柄关闭由系统回收。宿主被强制结束、又没有别的进程附着时，段立即消失。
- Linux（Qt 5 缺省的 System V 段）：段不随进程退出回收，宿主被强制结束后段还在，只是挂接数为 0。
  为了与 Windows 行为一致：
  - `attachShared` 附着上之后看段的挂接数（`shmctl IPC_STAT` 的 `shm_nattch`）：除本进程外无人挂接，
    且段头已写好或建段进程已不在，就按残留处理，分离并返回 `kNoSegment`。分离后挂接数为 0，Qt 随即删除段。
  - `createShared` 遇到同名段时同样判断，是残留就回收后再建；有进程挂接的段则接管（见「宿主重启与接管段」），接管不了才返回 `kAlreadyOpen`。
  - 建段进程还活着而段头没写好，是宿主正在建段，不算残留。
- 残留段里 Qt 自己的锁（System V 信号量）由下一次同名 `createShared` 接管，宿主正常退出时一并删除。
- `attachShared` 在宿主建好段之前不调 Qt 的 `attach()`，直接返回 `kNoSegment`：附着方每次 `attach()` 都会在 Qt 内部锁
  （System V 信号量）不存在时建一个并「拥有」它，下一次又删掉它，宿主建段恰好拿到这个信号量时加锁失败、退出。
  判断用键文件推出段的键查段本身在不在，不只看键文件：崩溃残留的键文件（段已被清掉，或重启后临时目录还在）
  不能让附着方照旧轮询。`rtdb_term` 场景 3 实测（3 个子进程不停附着，宿主同时启动，一半轮次先放残留键文件）：
  不做判断 200 轮宿主失败 11 轮；只看键文件 200 轮失败 7 轮，都在有残留键文件的轮次；查段本身 800 轮 0 失败。
- 自检收尾都让宿主正常退出（Linux 发 SIGTERM），不留段和信号量。

## 宿主重启与接管段

宿主 `arp_rtdbmng` 重启时，前置、scada 等进程可能还挂接着旧段。这时 `createShared` 不再失败，而是接管原段：

- 断面、队列和各进程的挂接都保留，现场数据不断、不跳。容量以原段为准，命令行给的 `--analog` 等不生效。
- `adoptedSegment()` 为真。`arp_rtdbmng` 在 `ARP_READY` 之前的标准输出打一行 `arp_rtdbmng adopted the existing segment still in use, capacity <容量>`。建段前打印的容量只是请求值，以这一行为准。
- 段的布局版本与本版本不符（只换了一部分程序）时返回 `kBadLayout`，标准错误打 `arp_rtdbmng: create failed ...: a segment of another layout version is still in use by running processes: stop all arp processes before starting this version`。要先停掉全部 arp 进程，再启动这个版本。
- 没有进程挂接的残留段（宿主被强制结束后留下的）照旧回收，重建一个空段。
- 以前宿主接管不了就直接退出，启动器重试满 `restart_limit` 次后把它标记为 failed，并停掉依赖它的进程（前置、scada、历史存储等）。现在宿主重启不再走这条路。

自检：`arp_rtdb_capacity_check` 的接管场景模拟宿主被强制结束：另一个进程仍挂接着并写了一个值，新宿主接管原段，值还在，写入照常。

## 目标清单

| 目标 | 类别 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| arp_rtdb | 库 | | 进程内与跨进程两种后端，容量规则（`capacity_plan.h`）与容量告警（`capacity_warning.h`） |
| arp_rtdbmng | 产品程序 | rtdb_daemon（冒烟） | 按实例名建段并常驻（同名段仍有进程挂接时接管，见「宿主重启与接管段」），给 `--db-config` 时按配置库定容量，并每 `--config-poll-ms` 发布配置版本；信号、终止或 `--run-for-ms` 到时释放 |
| arp_rtdb_inproc_check | 自检 | rtdb_inproc | 进程内后端，并包含附着入口检查；布局 15 的新接口：八种记录的 `empty()`、成批写（`kNoSlot` 跳过、`kQueueFull` 停下与 `processed` 续传）、`popSoeBatch`、遥控下行游标、`WriteStatus` 出参、队列绕回的两段拷贝、超过 256 条的分片回写 |
| arp_rtdb_ipc_check | 自检 | rtdb_ipc | 父进程启动自身的 `--child` 子进程，逐项核对，总超时 30 秒；撕裂读检测：子进程反复改同一点，父进程无锁 `readYc`，读到的四个字段始终属于同一笔写入 |
| arp_rtdb_lock_check | 自检 | rtdb_lock | 故障注入：慢持锁者不接管，崩溃持锁者接管并修复，活着的持锁者超时放弃；持锁者崩在改槽和配置版本半路（`seq`、`configSeq` 停在奇数）时 `readYc`、`configStamp` 有限时间内返回并修回偶数 |
| arp_rtdb_term_check | 自检 | rtdb_term | 宿主正常终止（Windows 为 CTRL_BREAK，其他为 SIGTERM）与强制结束后段释放，同名可再建；宿主启动时附着方正在轮询（含崩溃残留键文件），宿主每次建段成功（`--race-rounds` 改轮数，缺省 16） |
| arp_rtdb_cursor_check | 自检 | rtdb_cursor | 只读游标：两个读者各自读全，落后一圈时报告丢失 8 条，出队照常 FIFO |
| arp_rtdb_capacity_check | 自检 | rtdb_capacity | 容量规则（点数的 1.5 倍、下限、封顶，队列随点数）、容量告警的限频与文字；宿主按 SQLite 配置库的点数定容量、命令行覆盖、连不上库退回缺省、段装不下时退出码 1；配置版本（发布、代数加一、同版本不动）与现场数据心跳（写、读、停超过 `kDataSilentMs` 判停、从没写过不算）。宿主被强制结束后重启接管原段，段内的值保留、写入照常；本自检共 106 项。依赖 `arp_rtdbmng`、`arp_db_sqlite` 和 `db/ghlxagc-scada/sqlite/01_schema.sql` |
| arp_rtdb_perf_check | 性能基准 | rtdb_perf（短模式） | 进程内单线程各接口耗时分位数；前置、scada、历史存储三个进程同时读写共享段的吞吐与时延。完整规模 `--points 100000` |

自检名字每次运行都是进程号加随机后缀，同一台机器上多个 worktree 同时跑 ctest 不会撞名。

## 已知限制

- 日常在 Windows 上验证；Linux（g++、Qt 5.15）上本模块自检也全部跑过，含 `kill(pid, 0)` 分支。
- Linux 上段的键由 Qt 5 的键文件推出（`ftok(nativeKey, 'Q')`），残留判定依赖这一点；推出的段大小与本进程映射的
  不一致时按查不清处理，不回收。Qt 以 `QT_POSIX_IPC` 构建（POSIX 共享内存）时没有挂接数，残留段不会自动回收。
- 进程号被系统复用给另一个活着的进程时，接管会被拒绝，需要人工处理。这种情况极少。
- 宿主退出后，已附着的进程仍保留旧映射，直到它们自己分离。
