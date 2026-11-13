# perf 分道交接（lane/perf）

分支 `lane/perf`，基线 `lane/l6-ui` 的 `0393489`，已 merge `d29bdfb`（`ce77ca2`）。拥有目录：`qt/src/rtdb`、`qt/src/scada`、
`qt/src/hisstore`、`qt/src/netbus`、`qt/src/standby`；主线另派了 `qt/src/dbsync`、`qt/src/dbmodify` 的取值统一与接入。
构建：`cmake -S qt -B <构建目录> -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Release`，`cmake --build <构建目录> -j2 --target <目标>`，
自检 `QT_QPA_PLATFORM=offscreen ctest -j1 -R '^(rtdb|standby|scada|hisstore|netbus|dbsync|dbmodify)'`。
实测数字都在 4 核机器上，同时有别的分道在编，数字偏保守。

## 已完成的提交

| 提交 | 内容 | 关键实测 |
| --- | --- | --- |
| `50a1734` | rtdb：Linux 上无人挂接的 SysV 段视为残留，attach 返回 kNoSegment，create 回收残留 | （上一位） |
| `781ffdb` | standby/scada/hisstore 自检收尾正常退出，不留段和信号量 | （上一位） |
| `c446487` | `arp_rtdb_perf_check` 基准（ctest `rtdb_perf`）：进程内各接口分位数 + 前置/scada/历史存储三进程共享段 | 10 万点基线：readYc p999 103us，读一遍断面 222ms，端到端 p99 56.8ms |
| `fea5b1b` | `arp_scada_perf_check` 基准（ctest `scada_perf`）：运行库装载/判断 + 宿主、arp_scada 端到端探针 | 基线：装载 89.5s，applyAnalog 497/s，scada 启动 114s，50 万条里 44.8 万被拒 |
| `da13546` | `arp_hisstore_perf_check` 基准（ctest `hisstore_perf`）：外部时钟逐秒推进，写完按位核对查询；Clock::external | 基线 10 万点 10 分钟：整轮 1046s（比实时慢 1.74 倍） |
| `05254c2` | scada 运行库定时改有序索引，apply/装载/poll 不再遍历全部点 | 装载 89.5s→80ms；applyAnalog p50 1.94ms→59ns；scada 启动 114s→3.5s；被拒 447784→0；CPU 95%→10% |
| `663d094` | rtdb 断面槽表实际槽数=点数上限×2（布局 6） | readYc p999 103us→620ns；读一遍断面 222→83ms |
| `0f07c47` | rtdb 跨进程锁先 yield 重试 50us 再睡；进程号只取一次 | 三进程 p999 约 275us→10–27us；读一遍断面 83→32ms |
| `5fd2e0b` | rtdb 成批接口 popYcBatch/popYxBatch/updateYcImages/updateYxImages；arp_scada 每批 256 条 | scada 每轮实时库耗时 p50 1.11ms→0.17ms；CPU 10%→4% |
| `6c9bf42` | scada：QTimer 触发的结算事件原来被丢弃，现在留到下一次 poll 返回（正确性） | scada_run 改前 FAIL，改后通过 |
| `9366b91` | hisstore 分钟级日记录只在首次采样或时段值刚定时待写 | 写库行数 100 万→30 万 |
| `279df79` | hisstore 写库成批（HistoryBackend::writeSegments），sqlite 上一批一个事务 | 整轮 1046s→53s；午夜那次写库 278s→11s；秒级每次 1.28s→85ms；准确性按位核对通过 |
| `55a395c` | rtdb 遥脉队列 writeYm/popYm/popYmBatch/readYmSince（布局 7，`--ym-queue`），scada 取空 | 协议分道接口 1 |
| `6f97fc6` | scada control_type 4–7：104 设点 C_SE_NA/NB/NC 与步调节 C_RC_NA 的约定 | 协议分道接口 2 |
| `ce77ca2` | merge `d29bdfb`（lane/l6-ui） | 合并后 17/17 通过 |
| `01823a8` | 双机 ①：断面同步改「变化量增量 + 分片周期全量校核」，序号/确认/缺号重发/纪元；rtdb writePowers；`arp_standby_sync_check` | 30 万点、每秒 10 万变化：滞后 p50 145ms、p90 193ms；每平面约 1.1MB/s；扫描平均 12ms；丢 5 帧按段补齐；两边整表一致 |
| `d14207c` | ④（取值统一）：`qt/src/standby/include/arp/standby/column_values.h` 唯一定义，dbsync、dbmodify、standby 改为别名 | MAINSLAVESTATUS 1 主 2 备 0 未定；MODIFYRESULT 1 成功 0 未成功；**待现场确认** |
| `432688c` | ③：判定结果写回 RTNODEINFO（MAINSLAVESTATUS、NODESTATUS、CARD1/2STATUS，本机与对端两行，按 NODENAME） | standby_pair 核对两个库：选主 1/2、杀主后 0/0 1/1、恢复 1/2 |

## 进行中工作的状态

- 工作区干净，最后提交 `432688c`（见本文件所在提交之前）。上面全部提交都编过、相关自检通过。
- 人工置数与封锁：只做了设计（见下），没有写代码。

## 剩余任务（按顺序）

### 1. ④ 改库同步接入节点（取值统一已完成）

- 用户要求：dbmodify 增量 + dbsync 版本通道接入主备节点；两处取值矛盾已统一到 `column_values.h`（README 记「待现场确认」，用户之后可能给现场库数据，确认后只改这一处）。
- 续做第一步：在 `StandbyPairNode` 里放一个 `dbmodify::DbModifyServer`；备机每秒发「MV 本机版本」，主机回 `syncAfter(版本)` 的序列化快照（新写 `src/modify_sync.h/.cpp`，QDataStream 编 VersionSyncSnapshot 各行），备机 `applySync`；追平后用 dbsync 的 `versionChannelsEqual`（把 DbModifyServer 的 DBMODIFYVERSION、CFGMODIFYINDEXLOG 转成 VersionChannelSnapshot）核对，角色用 `resolveNodeRoles`（读 ③ 写回的 MAINSLAVESTATUS）。自检：主机经命令（PairCommand 7）提交几批，备机版本追平、通道相等；报追平时间。
- 需要其他分道：在线改库的提交入口（组态工具）目前没有接到节点；arp_db 没有事务接口（见末尾）。

### 2. 人工置数与封锁的运行侧（调试与对点用）

- 用户要求：遥测、遥信（含双点）、遥脉手工置数，断面写入并置品质 Substituted（0x20），置数期间现场值不覆盖但记下最近现场值，取消后立即恢复最近现场值与品质；封锁冻结当前值、不接收更新、品质置 Blocked（0x10），解除后恢复。人机经实时库命令通道下发（置数/取消/封锁/解封、点类型、点号、值、操作人），scada 执行并写 HTOPERATIONLOG（OPERATORNAME 谁、STARTTIME 何时、OPERATIONMSG 记旧值、OPERVALUE 新值）。命令字段只增不改并写明约定。提供查询接口列出全部置数/封锁点。
- 已确认的三项可配置（库里无列，用本机 ini，缺省值写进 README）：① 置数是否产生变位/SOE/越限告警（缺省不产生；产生时告警带置数标记，候选：EVENTNAME/YXNAME 前缀，需与人机分道确认）；② 转发调度时是否带置数标识——前置侧按调度通道配置，协议分道做，本分道只保证品质位原样进断面和转发游标；③ 实时库重启、主备切换后是否保持（缺省保持到手工取消：持久化到本机文件，并在 ② 里双机同步）。
- 设计（未实现）：
  - rtdb 布局 8：新「人工操作队列」，记录 `ManualCommand{action(1 置数 2 取消 3 封锁 4 解封), pointType(1 遥测 2 遥信 3 遥脉), pointId, value, CURRENTTIMETAG, char operatorName[64]}`，接口 `writeManual/popManual/manualCount`；断面槽的 `reserved` 改作「保持」标志，`setHold(表, ID, bool)`：保持时前置的 writeYc/writeYx/writeYm 照常入队但不改断面（不闪回现场值），updateYcImage 等只写断面的接口不受影响（双机同步要能写）。
  - scada：`arp_scada_run` 新类 `ManualOverrides`（`include/arp/scada/manual_overrides.h`）：命令执行、记最近现场值、取消恢复、列表、JSON 持久化；`ScadaProcess` 加 `pumpManual`，泵遥测/遥信/遥脉时被置数或封锁的点只记现场值、不进运行库；告警开关打开时把置数值当样本喂运行库并给事件打标记。`arp_scada --local-config <ini>`：`[manual] alarm=false keep=true file=<缺省数据库配置旁 arp_scada_manual.json>`。
  - 自检：置数后现场值不覆盖、取消恢复；封锁冻结；告警开关两种；保持开关两种（停 scada 再起模拟重启）；HTOPERATIONLOG 行。
- 续做第一步：rtdb 加人工操作队列和保持标志（布局 8，selftest 覆盖），再写 `ManualOverrides` 的单元自检。

### 3. ② 事件与状态双机同步（含置数/封锁状态）

- 用户要求：COS/SOE/越限告警事件、告警确认（任一机确认两边都确认）、闪烁/未确认状态、遥控命令与结果在双机间同步；备机升主后未确认告警不丢、不重复弹。自检两个节点子进程本机回环，资源名唯一，给实测数字。
- 已有：未确认标志 `unacked` 在断面里，① 已同步。
- 设计：主机节点按 LOCALID 增量读本机库的 HTCOSLOG/HTSOELOG/HTBREAKLIMITLOG/HTOPERATIONLOG 与 HTLOCALID，经 ① 同一套序号/确认/重发通道发给备机，备机按主键（LOCALID, REMOTEID）补插到本机库（共用一个库时是空操作）；确认走 rtdb 确认队列的只读游标（rtdb 要加 `readAckSince`，`cursorAtEnd(kQueueAck)`）：备机上的确认转发给主机 writeAck，主机 scada 写 FLAGACK 并清断面标志，再经 ① 和事件流回到备机；scada 在 m_unacked 没有该点时按「该点最新一条未确认 COS」写 FLAGACK（升主后也能确认）。scada 要知道本机角色：rtdb 段头放节点角色（节点写，scada 读；0 未定=单机照常工作，2 备=只取空队列不产生事件，1 主=工作），备→主时重新从库装 HTLOCALID 序号，避免 LOCALID 冲突。置数/封锁列表与保持标志一起同步。
- 需要其他分道：人机（client）的告警窗按 LOCALID 增量读库，升主后游标不变即可不重复弹；如人机直接连备机的实时库，确认队列会被转发。
- 续做第一步：rtdb 段头角色字段与 `readAckSince`；scada 的角色跟随与重装序号。

### 4. 五防需要的命令字段

- wfResult、wfRuleId、operatorName、supervisorName、ticketId、ticketItem，**等五防设计确认**后再加（只增不改，按 ManualCommand 的做法另开记录或在命令记录末尾追加并升布局版本）。

### 5. 实时计算进程接 arp_calc

- 见 `qt/src/calc/README.md`。未开始。

## 需要其他分道提供的接口

- L3（arp_db / operate）：ABI 加事务（begin/commit/rollback）。现在 hisstore 只有 sqlite 用 BEGIN/COMMIT 批量提交；oracle/dameng/mysql 仍逐条自动提交，网络库上每分钟 10 万行会很慢。ABI 能返回受影响行数时，hisstore 可去掉 SELECT COUNT。
- L3（arp_config）：装载 ARPSET（遥设）。在那之前遥设点在 RTCONTROL 各配一行（control_type 4–6）。
- L1（协议/前置）：遥脉用 `writeYm`；设点/步调节按下行记录 CONTROLTYPE 选 ASDU；置数标识的转发（SB 位）按调度通道配置。
- L5（启动器）：`arp_rtdbmng` 在 10 万点规模要给足容量，例如 `--analog 100000 --yc-queue 65536 --ym-queue <遥脉点数>`（缺省 1024 点、256 深度只够自检）。
- 主备节点目前只在自检里以 `--node` 运行，没有产品程序；点表 ID 用 `--points` 的 1..N，站点配置接入后改为按点表。

## 已知未做的优化

- hisstore 午夜那次写库仍要约 11 秒（20 万行），主循环期间不采样；可改为写库线程或把一次写库分摊到多个周期。
- 分钟级 tick 每秒逐点读断面（10 万点约 12ms），量级不大，没有改成 readYcBatch。
- scada 事件入库每条语句一次提交、每次 tick 重写整个落地文件；告警风暴时会慢，未测。

## 主线合入时发现（2026-11-13）

- `standby_sync` 单独跑通过，整树 `ctest -j2` 并行跑时 6 项失败、探针 0 个（同步完全没发生），像是与同时运行的自检争用固定端口或实例名，违反 CLAUDE.md「自检隔离」。主线暂时给它加了 `RUN_SERIAL TRUE`（qt/src/standby/CMakeLists.txt）。**续做第一步之前先修这个**：所有端口用 0 或随机、实例名带进程号和随机后缀，修好后去掉 RUN_SERIAL，并在 `ctest -j4` 下验证。
