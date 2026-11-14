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

## 本轮完成的提交（2026-11-14，Opus 5.5 接手后）

| 提交 | 内容 | 关键实测 |
| --- | --- | --- |
| `b8ac226` | 0：standby_pair / standby_sync 自检隔离（端口段 20000–32000 在临时端口范围外、节点绑不上以退出码 3 退出并重试、每次运行唯一的 netbus 进程名 `--bus-name`），去掉 RUN_SERIAL；standby_sync 去掉 20 秒空等 | standby_sync 26.8→7.8 秒；ctest -j4 三轮全过，外加 6 个并行的 standby 自检也全过 |
| `f30fd95` | ④：dbmodify 改库日志经节点 netbus 追平（版本报告、约 200 KB 一段、48000 字节分块、版本高者发给低者、`resolveNodeRoles` 判角色、备机用 `versionChannelsEqual` 核对），`--db-config` 时落库（一段一个 arp_db 事务，重启装回） | 4 批（含 120 条×1000 字）追平+核对+写库 300–400 ms；原主机重启装回 4 个版本再追平 1 个约 500 ms；写一段 120 条：事务 4 ms，旧驱动逐条 200 ms |
| `fa26b92` | hisstore 成批写用 arp_db 事务（四种库），先 UPDATE 再按受影响行数 INSERT，清理行数取 DELETE 受影响行数 | SQLite 10 万点：整轮 33.0 秒前后相同；午夜写库 8.4→7.4 秒 |
| `0f7c5b5` | hisstore：driver 为 mysql 时标识符用反引号（MAXVALUE 是 MySQL 保留字） | SQLite 回归通过，MySQL 读代码核对 |
| `671d7b8` | rtdb 布局 8：人工操作队列 `writeManual/popManual`、断面槽人工状态（前置写入照常入队不改断面）、`setManualYc/Yx/Power`、`manualState`、`readManualPoints` | |
| `ad4662a` | standby 节点：RTNODEINFO 写回与改库落库共用一条 arp_db 连接（驱动给同一进程里每个 Database 同一个 SQLite 连接名，后开的顶掉先开的，已报主线） | standby_pair 核对两节点写库失败数为 0 |
| `a764d9c` | 人工置数与封锁运行侧：`ManualOverrides`（scada 运行库）、scada 执行与 HTOPERATIONLOG、`--local-config [manual] alarm/keep/file`、本机 JSON 记录 | scada_process 第 7 项端到端 |
| `1b6f7f4` | rtdb 布局 9：段头节点角色 `setNodeRole/nodeRole`；确认、命令队列只读游标 `readAckSince/readCommandSince` | |
| `d9792e4` | ② scada 一侧：跟随段头角色（备机只取空队列、照常处理确认；备升主按断面重置运行库、补人工点记录、重装序号）；确认改为按点确认全部未确认 COS 行 | scada_process 第 8 项 |
| `857af56` | ② 节点产品化：`--attach` 附着 arp_rtdbmng 的段；判定结果写段头角色（主 1，其余 2，退出写 0）；节点命令改走命令队列游标（controlStep 100） | standby_pair、standby_sync 通过 |
| `149cf11` | rtdb：人工操作队列只读游标 `readManualSince` | |
| `610454e` | 合入 lane/data（arp_db 连接名修复）后：scada_process 的断库核对改用持锁连接；去掉验证连接重开；置数告警前缀改为「【置数】」 | 模块自检 3 轮全过，scada_process 单独 3 轮全过 |

命令接口（人工置数、封锁）已发主线，写在 qt/src/rtdb/README.md 与 qt/src/scada/README.md「人工置数与封锁」。

## 进行中工作的状态

- 工作区干净，最后能编过、自检通过的提交是 `610454e`（上表），`ctest -j4 -R '^(rtdb|standby|scada|hisstore|netbus|dbsync|dbmodify)'` 20 项全过。
- **② 节点一侧的未提交成果在 `docs/handoff/perf-event-sync-wip.patch`**（额度暂停时按主线要求不进 CMake、不提交代码）。
  内容：`src/event_sync.*`（事件行复制 + 确认对账）、`src/state_relay.*`（备机人机请求转给主机、主机人工状态表同步到备机）、
  节点接线与状态文件 `events`、`relay` 对象、`tests/events_check.cpp` 与 ctest `standby_events`。
  在 610454e 上 `git apply docs/handoff/perf-event-sync-wip.patch` 即可，打补丁后单独跑 `standby_events` 6 次全过，
  整组 `ctest -j4` 跑完 1 轮 21 项全过（第 2、3 轮被暂停打断，没跑完）。实测：19 条变位 + 1 条 SOE 复制到备机库 150–220 ms；
  单条变位到备机库滞后 p50 约 100–110 ms、最大约 140–195 ms（报告周期 100 ms）；备机上确认 70–100 ms 后两库都已确认；
  备机上置数转给主机执行、人工状态回到备机断面 160–380 ms；杀主机后备机升主约 0.9–1.0 秒，未确认告警保留、新变位序号接着编；
  原主机重启后约 0.5–0.9 秒两库一致。续做：再跑 3 轮整组 ctest，补 standby README 的「事件与状态同步」一节，按补丁里的内容提交。
- **不要用 git stash**：所有工作树共用一个 stash，别的分道会弹走或丢掉（本轮发生过一次，已从悬空提交找回）。
- 布局升到 9：合入时整树重编。

## 剩余任务（按顺序）

### 1、2 已完成（④ 改库同步接入节点、人工置数与封锁运行侧），见上表与各模块 README。

- ④ 余下：组态工具（canvas、draw、dbmaint）直接写 CFGMODIFYINDEXLOG + DBMODIFYVERSION、不带明细，这样的库节点装不进（只在内存同步）；
  主线已安排数据配置分道统一在线修改提交入口。CFGMODIFYLOG 内容应用到备机配置表要等 CONTENTBEFORE/CONTENTAFTER 格式。
- 人工置数余下：事件名标记「[置数]」写法待人机分道确认；HTOPERATIONLOG 的 CTRLTYPE 101–103 待现场确认；SB/BL 转发归协议分道。

### 3. ② 事件与状态双机同步（含置数/封锁状态）

- 用户要求：COS/SOE/越限告警事件、告警确认（任一机确认两边都确认）、闪烁/未确认状态、遥控命令与结果在双机间同步；备机升主后未确认告警不丢、不重复弹。自检两个节点子进程本机回环，资源名唯一，给实测数字。
- 已有：未确认标志 `unacked` 在断面里，① 已同步。
- 设计：主机节点按 LOCALID 增量读本机库的 HTCOSLOG/HTSOELOG/HTBREAKLIMITLOG/HTOPERATIONLOG 与 HTLOCALID，经 ① 同一套序号/确认/重发通道发给备机，备机按主键（LOCALID, REMOTEID）补插到本机库（共用一个库时是空操作）；确认走 rtdb 确认队列的只读游标（rtdb 要加 `readAckSince`，`cursorAtEnd(kQueueAck)`）：备机上的确认转发给主机 writeAck，主机 scada 写 FLAGACK 并清断面标志，再经 ① 和事件流回到备机；scada 在 m_unacked 没有该点时按「该点最新一条未确认 COS」写 FLAGACK（升主后也能确认）。scada 要知道本机角色：rtdb 段头放节点角色（节点写，scada 读；0 未定=单机照常工作，2 备=只取空队列不产生事件，1 主=工作），备→主时重新从库装 HTLOCALID 序号，避免 LOCALID 冲突。置数/封锁列表与保持标志一起同步。
- 需要其他分道：人机（client）的告警窗按 LOCALID 增量读库，升主后游标不变即可不重复弹；如人机直接连备机的实时库，确认队列会被转发。
- 已完成：rtdb 段头角色与只读游标（1b6f7f4）；scada 角色跟随、升主重置与重装序号、按点确认（d9792e4）。
- 节点一侧：1（产品化）已提交 857af56；2–5 的实现在 perf-event-sync-wip.patch（见上），原设计如下备查。
  1. 节点产品化：`--attach` 附着 arp_rtdbmng 建的段（现在节点自己建段，只适合自检）；判定结果写段头 `setNodeRole`；
     节点自己的自检命令改走命令队列只读游标（`readCommandSince`，用一个专用 controlStep 区分），免得 scada 取走。
  2. 转发：备机节点用游标读本机确认队列、命令队列（人工命令要先给 rtdb 加 `readManualSince`），经 netbus 发给主机节点，
     主机节点写进本机队列；收到的确认记下，免得再转回去。
  3. 事件复制：与改库同步同样的拉取方式（新写 src/event_sync.*）：两边按表报告本机库里最大 LOCALID
     （HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG、HTOPERATIONLOG，REMOTEID = 0），角色判清时 LOCALID 大的一方把行发给小的一方，
     对方按主键插入（共用一个库时已有就跳过），一段一个事务；确认对账：备机发本机未确认 COS 行的 LOCALID（最多 1000 个），
     主机回其中已确认的行与 ACKPERSON，备机更新。
  4. 置数/封锁状态：ImageSync 帧里带断面槽的人工状态（rtdb 读断面时要能读到状态，或每秒 `readManualPoints` 比较后发变化），
     备机用 `setManual*` 设状态；升主时 scada 已会按断面上的人工状态补记录（d9792e4）。
  5. 自检 `arp_standby_events_check`：每个节点起 arp_rtdbmng、arp_scada、节点（各自的 SQLite 库），前置写变位，量事件复制滞后、
     备机确认转到主机再对账回来的时间、杀主机后备机升主（未确认告警不丢、不重复、序号接着编）。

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
