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

## 剩下的

1. **第 2 项实现**：等主线转来用户对 `qt/src/commcfg/README.md` Q1–Q8 的答复。需要界面分道在 NavigatorTree 给拖放入口（没有就在 commcfg 里自己处理 QTreeWidget 的 drop）。
   实现时一并：转发表拖入时写 SIGTYPE（1 遥测 2 遥信 3 遥脉 4 遥控）、遥控的 CHANNELID 取 CLOSESEQINNODE；去掉通讯口页提示里的列名
   （`comm_section.cpp` 的 `createPortPage` setNote 现在写着 PORTPROTOCOLID、PARAASYN*，违反「界面只写给运行和维护人员看的话」）；
   装置挂端口的规则统一（前置认 PORTLOGICID、组态工具认 NODEALIAID+MAINPORTINSECTID，见 Q3）。
2. **第 4 项五防**：等主线转来用户确认（`qt/src/wf/README.md`）。
3. 审查中发现、本轮没改的（需要跨分道商定）：
   - 各端口通道在链路超时/重建后不把点置无效，断面里的旧值一直是有效品质（103、Modbus、104 都是）；界面是否按时标判过期要和界面、scada 分道对齐。
   - Modbus RTU/TCP 读到异常应答时只写日志，点的品质不变。
   - Modbus RTU 遥控写命令不保证帧间 3.5 字符静默（由遥控下行轮询触发，可能紧跟在一个应答后面）。
   - 103 只在链路建立后总召唤一次，没有周期总召唤。
   - `qt/src/protocol/README.md` 仍不存在（CLAUDE.md 要求每个模块有 README）。

## 续做第一步

`git merge lane/l6-ui`（或主线指定的基线）后，按主线转来的用户答复做第 2 项或第 4 项。构建与自检：

```
cmake --build <构建目录> -j2 --target arp_front arp_front_dispatch_check arp_front_iec103_link_check arp_protocol_link_check
cd <构建目录> && QT_QPA_PLATFORM=offscreen ctest -R 'protocol|front|proto_debug|commcfg|config' --output-on-failure
```

本轮结束时上面这组 21 项全部通过；另跑过用 ConfigLoader 的 scada_run、scada_process、canvas_runtime、hisstore，也都通过。
