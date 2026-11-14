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

## 第三轮完成的提交（2026-11-14 下午，基线 964bd7f → 30f6206）

| 提交 | 内容 | 关键实测 |
| --- | --- | --- |
| `d1e4263` | ② 节点一侧：事件行复制（`src/event_sync.*`）、请求转发与人工状态同步（`src/state_relay.*`），ctest `standby_events`；删掉 WIP 补丁 | 19 条变位 + 1 条 SOE 到备机库 130–210 ms；单条变位滞后 p50 98–111 ms；备机确认两库都已确认 51–77 ms；杀主后升主 0.98–1.05 s；原主机恢复两库一致 0.81–0.87 s |
| `8ca2f0c` | rtdb：附着方查段本身在不在（ftok + shmget），不只看键文件；`rtdb_term` 加启动竞争场景（`--race-rounds`） | 有残留键文件时：只看键文件 100 轮 7 轮宿主建段失败；改后 800 轮 0 失败 |
| `5c57157` | hisstore：固定周期采样，写库分摊到两次采样之间（`FlushPacer`） | 10 万点跨午夜：一个周期最长 9.4 s → 1.0 s；分钟级一轮最多 9–10 个周期写完；按位核对通过 |
| `9cdb23d` | scada：实时计算进程 `arp_rtcalc`（arp_calc 接实时库，NS3000 写法转换挂接点），ctest `scada_calc` | 6 个计算量一轮 64–70 µs；1 万个 19.5 ms；10 万个 193 ms（引擎 58 MB）；前置写入到两级计算点 p50 约 50 ms（周期 100 ms） |
| `6d0aa96` | merge lane/l6-ui（30f6206，含 lane/data 的统一提交入口 ebb62c1） | 整树 116/116 通过 |
| `7b182c0` | rtdb 布局 10：遥控命令末尾加 wfResult、wfRuleId、operatorName、supervisorName、ticketId、ticketItem；`copyUtf8Field`/`utf8Field` | 整树 ctest 116/116 |
| `922cb8d` | scada：HTOPERATIONLOG 记命令里的操作人、监护人、操作票（回执、超时也记）；放行仍按五防通过 | scada_process 第 2 项 |
| `a0c448c` | standby：节点运行中每秒读库里最大版本，装入组态工具经统一入口写的版本并同步给对端 | 写主机库到两边一致 0.66–0.71 s；写备机库 0.26–1.1 s |
| `c0eaf70`（基线 5028e6a 上） | rtdb 布局 11：遥控结果加 source、ticketId、ticketItem、reason；`readControlResultSince`；scada 把每条遥控请求的结论写进结果队列给人机读，选择回执不再记「未执行」；front 的结果写入改为值初始化 | 整树 119/119 |

五防切换在分支 `lane/perf-wf-switch` 上维护（基于 `c0eaf70`，主线等客户端填好 wfResult 后再合）：
`89e7c6a` 切换（WFLOCK 投入时按 wfResult 放行，拒绝原因与规则号写 OPERATIONMSG，读 SYSINFOTABLE.WFLOCK）；
`04c970e` 拒绝时按规则号用 arp_wf 的装载与求值器再求一次规则，取 CFGWFRULEWARNINGTYPE.WARNINGINFO 写进 OPERATIONMSG。
基线前进时把这两个提交 rebase 到 lane/perf 上。

## 进行中工作的状态

- 工作区干净。lane/perf 上没有切换提交，切换在 `lane/perf-wf-switch`（见上）。
- 布局升到 11：合入时整树重编（附着程序都要一起编）。
- 整树 `ctest -j2` 119 项全过（lane/perf 的 `c0eaf70`，以及 lane/perf-wf-switch 的 `04c970e` 各跑一遍）。
- 待用户确认、确认后要改的：
  - RTCONTROL.WFINVALIDYK 两种读法：「免校验」（设计稿、arp_wf）时，运行库 `rejectReason` 里 NEEDWFCHECK 那段改成
    免校验的行不查五防，arp_model 的列注释跟着改；「五防不可用时仍允许」（arp_model 注释、运行库现有写法）时，切换提交的
    WFLOCK 规则改成只在 wfResult 为 3（不可用）时放行 WFINVALIDYK 的行，自检第 9 项与 testWfLock 的免校验用例改用 3，
    arp_wf 不能对这样的遥控给「未经五防」，信号复归之类要不经五防的遥控得另想办法（例如只对 NEEDWFCHECK 的遥控执行闭锁）。
  - 调度经 104 转发的遥控：要经五防时由前置的转发通道调五防校验、填 wfResult；不经五防时建议命令里加来源字段
    （本站人机、调度转发，升布局），scada 对调度来源不查五防；或者靠给这些遥控配 WFINVALIDYK。
- **不要用 git stash**。

## 剩余任务

- ③ 事件与状态双机同步：已完成（`d1e4263`），README「事件与状态同步」。
- 五防：命令字段与记录已完成；放行切换在最后一个提交里，等客户端填好 wfResult 后由主线合入。
  拒绝时的规则提示文字（CFGWFRULEWARNINGTYPE.WARNINGINFO）现在只记规则号：命令里没有提示文字，规则号与提示的对应关系不明。
- 实时计算：Lua 路径与挂接点完成；NS3000 写法转换规则、RTSCRIPTEXPRESSINFO 脚本的执行时机、RTCALCULATION.SIGNALTYPE/SIGNALID
  的含义等现场样例。arp_config 没有 FUNCTABLE、RTCALCULATION 的装载接口，`calc_config_source.cpp` 先直接查。
- ④ 改库：CFGMODIFYLOG 的 CONTENTBEFORE/CONTENTAFTER 格式未定，对端只同步日志、不改配置表。
- 人工置数余下：事件名标记写法待人机分道确认；HTOPERATIONLOG 的 CTRLTYPE 101–103 待现场确认；SB/BL 转发归协议分道。

## 需要其他分道提供的接口

- L3（arp_config）：FUNCTABLE、RTCALCULATION 的装载接口（arp_rtcalc 现在在 `scada/src/calc_config_source.cpp` 里直接查），
  有了以后换过去。
- 界面分道（客户端）：下发遥控时按 qt/src/rtdb/README.md 填五防结果、操作人、监护人、票号项号；填好后主线合入五防切换提交。
- 报表分道（arp_calc）：NS3000 表达式写法的转换器样例到了以后，转换器放 arp_calc（与 ExcelTranslator 并列）还是留在
  `scada/src/expression_syntax.cpp`，请定；arp_calc 本身没改。
- 协议分道（arp_wf）：拒绝提示文字要进 HTOPERATIONLOG 的话，命令里需要提示文字字段，或给出 RULEID 到 WARNINGINFO 的对应。
- L3（arp_config）：装载 ARPSET（遥设）。在那之前遥设点在 RTCONTROL 各配一行（control_type 4–6）。
- L1（协议/前置）：遥脉用 `writeYm`；设点/步调节按下行记录 CONTROLTYPE 选 ASDU；置数标识的转发（SB 位）按调度通道配置。
- L5（启动器）：`arp_rtdbmng` 在 10 万点规模要给足容量，例如 `--analog 100000 --yc-queue 65536 --ym-queue <遥脉点数>`（缺省 1024 点、256 深度只够自检）。
- 主备节点目前只在自检里以 `--node` 运行，没有产品程序；点表 ID 用 `--points` 的 1..N，站点配置接入后改为按点表。

## 已知未做的优化

- 分钟级 tick 每秒逐点读断面（10 万点约 12ms），量级不大，没有改成 readYcBatch。
- scada 事件入库每条语句一次提交、每次 tick 重写整个落地文件；告警风暴时会慢，未测。
- scada 装 10 万个遥测点时常驻约 630 MB（`arp_scada_calc_check --extra 100000` 时看到），没查。
- arp_rtcalc 每轮逐个读断面；10 万个计算量一轮 193 ms，周期 1 秒时可接受，要更快可按点成批读。

## system_flow 挂起分析（主线 2026-11-14 报，没改代码）

现象：所有步骤通过、四个进程都 stopped 之后没有总结行，进程仍附着实时库，ctest 400 秒超时杀掉后留下 nattch 0 的段。
- 总结行 `std::cout << ... << "\n"` 之后没有 flush，标准输出接管道时是全缓冲：挂在 main 返回之后（静态对象析构）也会表现为
  「没有总结行」。所以挂的位置在最后一个 expect 之后的任何地方：`delete peerA/peerB`、runFlow 的局部对象析构
  （`StatusServer`、`Launcher::~Launcher` 再调一次 `stopAll`、`QTemporaryDir`）、`QCoreApplication` 析构，或 RtdbMng 单例析构。
- rtdb 跨进程锁（锁字）有上限：持锁者死了 200 ms 后接管，活着的持锁者 3 秒不放就放弃，不会无限等。
- RtdbMng 单例析构 → `QSharedMemory::detach()` → Qt 内部锁 `QSystemSemaphore::acquire()`（semop 没有超时）。宿主正常退出时
  Qt 删掉它建的信号量，附着方 detach 时 semop 报 EIDRM，Qt 自己重建再加锁，不会挂。只有信号量值停在 0 且没人放才会无限等：
  一个进程刚 `semget(IPC_CREAT|IPC_EXCL)` 建出信号量、还没 `SETVAL` 就被杀（Qt 建和设初值是两次调用），或者活着的持锁进程卡住。
  四个子进程都已 stopped，这两种都不像。
- 建议（system_check 归工程化分道）：总结行后 `std::cout.flush()`；runFlow 收尾前显式 `rtdb.close()`；下次挂起时在 ctest 杀之前
  `gdb -p <pid> -batch -ex "thread apply all bt"` 取栈，就能定位。

## 主线合入时发现（2026-11-13）

- `standby_sync` 单独跑通过，整树 `ctest -j2` 并行跑时 6 项失败、探针 0 个（同步完全没发生），像是与同时运行的自检争用固定端口或实例名，违反 CLAUDE.md「自检隔离」。主线暂时给它加了 `RUN_SERIAL TRUE`（qt/src/standby/CMakeLists.txt）。**续做第一步之前先修这个**：所有端口用 0 或随机、实例名带进程号和随机后缀，修好后去掉 RUN_SERIAL，并在 `ctest -j4` 下验证。
