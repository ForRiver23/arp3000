# 协议分道交接（lane/protocol）

接手时先 `git merge lane/l6-ui`（或主线指定的基线），再读 `CLAUDE.md`、`docs/ROADMAP.md`、
`qt/src/front/README.md`（104 正向隔离、双网、周期召唤、待现场确认的假定）、`qt/src/wf/README.md`（五防设计，等用户确认）。
`qt/src/protocol/README.md` 目前不存在。

构建（Linux，`-j2`，只编需要的目标）：

```
cmake -S <工作树>/qt -B <构建目录> -DCMAKE_CXX_COMPILER=g++
cmake --build <构建目录> -j2 --target <目标...>
cd <构建目录> && QT_QPA_PLATFORM=offscreen ctest -R 'protocol|front|proto_debug|commcfg' --output-on-failure
```

## 拥有的目录

`qt/src/protocol` `qt/src/front` `qt/src/proto_debug` `qt/src/commcfg`；本轮另外允许在 `qt/src/config` 里只增不改地加调度转发表的装载，
以及在 studio 的通讯组态分区里改挂页接入点（外框、配色归界面分道）。

## 任务清单与进度（2026-11-14）

基线 `lane/l6-ui` e006751 已并入（快进）。本轮提交（都在 `lane/protocol`，各自编过、相关 ctest 通过）：

| 提交 | 内容 |
| --- | --- |
| 57ada36 | 前置遥控下行改取遥控下行队列（`popControlDown`），命令队列留给 scada（原来取错队列，与 rtdb/scada README 不符）。`front_control` 加核对。 |
| 4d2dc12 | **第 1 项完成**：调度转发接进 arp_front。config 只增装载 YCDDSCOPEMODEL；front 新增 `dispatch_forward_config`（装配）、`dispatch_convention`（取值约定一处）；FrontRuntime 建 `Iec104ForwardChannel` 并接遥控结果；短浮点/归一化/标度化与比例、品质原样转出、SBFLAG 置数标识开关、组召唤否定、子站会话端口按连接填（库里 PARANETADDR 为空时原来发不出任何帧）。自检 `front_dispatch`。 |
| d3f4433 | **第 2 项设计稿**：`qt/src/commcfg/README.md`「通讯组态树重做」，8 个待确认问题（Q1–Q8）。**等用户确认后再实现。** |
| 5c3c52d | 第 3 项·103：MEA 位定义按标准（OV 第 1 位、ER 第 2 位、值第 4..16 位，原来整个反了）；类型 3/9 一帧多个被测值全取（第 i 个对 INF+i）；复位后首个 FCV 帧 FCB=1；轮询二级、ACD 时立即召一级；DPI 不确定和 ER 置 IV、OV 置 OV；自发/操作遥信进 SOE（CP32 时标）。自检 `protocol_link`、`front_iec103_link`（严格 103 子站）。 |
| 2c9a8b3 | 第 3 项·Modbus RTU：重发过的交换收到应答后等一个应答超时再发下一个请求（迟到的重复应答原来会记到下一个点上）；写应答核对回显地址；发请求时清掉残留字节。 |
| 4498952 | 第 3 项·CAN：远程帧不当应答；标志字节有未定义位时不当帧头（原来会吞掉后面的真帧并多出假帧）。 |

## 第二轮（2026-11-14，基线 lane/l6-ui 741a564 已并入）

| 提交 | 内容 |
| --- | --- |
| 16f2e4a | 通讯中断（会话超时或重试耗尽、所有侧断开、正向接收方单向超时）时端口下全部点置 IV、值保持，一次中断一次；`RtdbSink::markInvalid`。自检 `front_link_quality`。 |
| 65d771b | **通讯组态树实现**（用户答复：Q6 写 RESINFO，其余按假定）：`CommTreeEditor`（可撤销的增删、挂接、用途、规约参数）、树与右键菜单与拖放、板卡页、端口页与规约参数页签；`arp_config` 加 `comm_mount.h`（装置挂端口规则、RESINFO 读写），前置改用同一规则，先读 RESINFO 再叠 front.ini（ini 优先）；studio 表清单加 CFGSECTION、SECTMODEL、PORTMODEL，合成数据加示例板卡。自检 `commcfg_tree`，`front_config` 加 RESINFO 优先级核对。 |
| 38848f9 | `front_dispatch` 起 arp_scada 经 writeManual 真实置数、封锁，核对调度收到 SB（按 SBFLAG）、BL、不置 IV；`front_process` 实例名加随机后缀。 |
| aa43fdc | Modbus 异常应答把该点置 IV、值保持，正常应答恢复（RTU、TCP）。 |
| 23f06dc | Modbus RTU 写命令遇轮询在等应答时排队，应答收完再静默 3.5 个字符（`modbusRtuSilenceMs`）后优先发出；轮询也等静默。 |
| 91dac67 | 103 周期总召唤，周期取端口 GIPERIOD（与 104 同一套键，缺省 15 分钟，0 不发）。 |
| cbc4311 | `qt/src/protocol/README.md`。 |

本轮结束时 `ctest -R 'protocol|front|proto_debug|commcfg|config|studio_'` 31 项全部通过。

## 剩下的

1. **五防**：等主线转来用户确认（`qt/src/wf/README.md`）。
2. 通讯组态树的取值（PORTTYPE、PORTUSAGE、校验位等，`qt/src/commcfg/studio/src/comm_conventions.h`）和调度转发的取值
   （`qt/src/front/include/arp/front/dispatch_convention.h`）都待现场确认，确认后只改这两处。
3. 已知没做：Modbus RTU 会话重建时排队的写命令不回结果（沿用原来的行为）；CAN 没有前置端口通道；
   组态工具的通讯组态撤销栈只在导航树右键里（外框「编辑 → 撤销」走的是当前页的栈）；端口页的装置表按 PORTLOGICID 过滤，
   只靠 (SECTID, MAINPORTINSECTID) 挂上的旧装置在树里有、在表里没有。

## 续做第一步

`git merge lane/l6-ui`（或主线指定的基线）后，按主线转来的用户答复做五防或现场确认后的取值修改。构建与自检：

```
cmake --build <构建目录> -j2 --target arp_front arp_front_dispatch_check arp_front_iec103_link_check arp_protocol_link_check
cd <构建目录> && QT_QPA_PLATFORM=offscreen ctest -R 'protocol|front|proto_debug|commcfg|config' --output-on-failure
```

本轮结束时上面这组 21 项全部通过；另跑过用 ConfigLoader 的 scada_run、scada_process、canvas_runtime、hisstore，也都通过。
