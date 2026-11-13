# 前置通讯（front）

本模块把规约会话（`arp_protocol`）跑在真实的 TCP 上，把结果写进共享实时库，并提供产品程序 `arp_front`。
`Session` 只做编解码、超时、重发和链路状态，不碰套接字；这里负责字节收发、双网切换、会话重建，以及写实时库。

命名空间 `arp::front`，对外头文件在 `include/arp/front/`。

## 结构

| 文件 | 作用 |
| --- | --- |
| `byte_transport.h` | 字节传输抽象：打开、关闭、写字节，收字节、断开、错误文本。 |
| `tcp_client_transport.h` | TCP 客户端传输，断线后按重连间隔重连。 |
| `serial_transport.h` | 串口传输，参数从 `SerialLink` 带入。Modbus RTU 端口使用它：A 侧设备名取 `DEVICENAME`，双串口时 B 侧取 `DEVICENAMEB`。 |
| `memory_byte_transport.h` | 进程内成对的内存传输，写入的字节异步送到另一端。只供自检替代串口和网口。 |
| `session_driver.h` | 驱动基类：每侧一条传输，定时 `onTick`，按网侧写帧，双网时通知会话 `notePathUp` / `notePathDown`。 |
| `iec104_front_driver.h` | IEC 104 主站驱动：传输打开即 STARTDT，APDU 逐个发出，总召唤。 |
| `modbus_tcp_front_driver.h`、`modbus_rtu_front_driver.h` | Modbus 主站驱动，`sendRequest` 发请求，响应以 `messageReceived` 发出。 |
| `port_config.h` | 端口配置结构：`PortConfig`（CFGCOMMPORT 一行、RTUNITINFO 双网列、点绑定、本机参数）。 |
| `port_config_source.h` | 端口配置来源接口。`memory_port_config_source.h` 是内存实现，`ini_port_config_source.h` 读 `front.ini`。 |
| `port_channel.h` | 端口通道基类：A/B 两侧 TCP 传输，驱动，YX 回写入库，日志，会话重建。 |
| `iec104_port_channel.h` | IEC 104 端口：链路建立后总召唤；遥信、遥测入库，带时标的遥信变位同时进 SOE 队列。 |
| `modbus_tcp_port_channel.h` | Modbus TCP 端口：按 POLLINGINTV 逐点轮询，遥信读离散输入，遥测读保持寄存器。 |
| `modbus_rtu_port_channel.h` | Modbus RTU 端口（串口）：轮询方式与 Modbus TCP 相同，传输是串口。 |
| `iec103_front_driver.h` | IEC 60870-5-103 主站驱动：字节交给会话解帧，每帧发 frameReceived；复位链路、总召唤、一级数据召唤。 |
| `iec103_port_channel.h` | IEC 103 串口端口：先复位链路，再总召唤一次，之后每周期召唤一级数据；遥信（类型 1、2）和遥测（类型 9）按 FUN*256+INF 找点。 |
| `iec104_forward_channel.h` | 调度转发：IEC 104 子站（服务端）。监听 PARANETPORT，每个主站连接一个生产子站会话；断面变化以 COT 3 上送，总召唤回全部点，遥控写入实时库命令队列。 |
| `rtdb_sink.h` | 写实时库的出口：遥测写 RTANALOG 断面和队列，遥信写 RTDIGITAL 断面和队列，SOE 只写队列。 |
| `frame_note.h` | 报文监视的切帧和归类：IEC 104、Modbus TCP、IEC 103 按帧头和长度切帧，Modbus RTU 整段一帧；每帧给出类别（遥测、遥信、变位、SOE、命令、自检……）和一行规约助记符解析。 |
| `front_monitor.h` | 报文监视的前置一侧：各端口通道收发的报文封成 `proto_debug::DebugRecord`，经监视通道推给报文监视页。没有订阅方时什么也不做。 |
| `front_runtime.h` | 装配：附着实时库，读配置，为每个支持的端口建通道并启动；各通道的收发接到报文监视通道。 |
| `front_log.h` | 日志：一行一条，带毫秒时间，UTF-8。信息写 stdout，错误写 stderr。 |
| `src/front_main.cpp` | 产品程序 `arp_front` 的入口。 |

## 本机配置 front.ini

仓库只提交 `conf/front.ini.example`。真实的网口地址、串口设备名写在本机的 `conf/front.ini`，该文件已被 `.gitignore` 忽略。

- 段名 `CFGCOMMPORT.<PORTID>`，键名与 CFGCOMMPORT、RTUNITINFO 的列名相同（大写）。
- 本机独有的键：`DEVICENAME`（串口设备名，`PORTNAME` 只是库里的逻辑名）、`COMMONADDRESS`（IEC 104 公共地址）、`SLAVEADDRESS`（Modbus 从站地址）。
- 点的绑定：`YX.<点号>=<YXSIGNALID>`、`YC.<点号>=<YCSIGNALID>`。IEC 104 的点号是信息体地址，Modbus 的点号是通道号，IEC 103 的点号是 FUN*256+INF。

L1-3 会把端口配置换成 `arp_config` 的实现，届时 `front.ini` 只留本机独有的键。

## 对应的表和列

| 表 | 列 | 用途 |
| --- | --- | --- |
| CFGCOMMPORT | PORTID、PORTPROTOCOLID、PORTTYPE、IFOPENED、POLLINGINTV、PARANETPORT、PARANETADDR、PARANETADDRB、PARAASYNBAUD、PARAASYNDATABIT、PARAASYNSTOPBIT、PARAASYNCHECKBIT | 端口和网口、串口参数。 |
| RTUNITINFO | DOUBLENET、DOUBLEMAINORMAINSLAVE、AYXID、BYXID、ACHANNELUSINGYXID、BCHANNELUSINGYXID、PORTA、PORTB | 双网语义和 A/B 链路状态遥信。 |
| RTDIGITAL | YXSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG | 遥信断面、遥信队列、SOE 队列。 |
| RTANALOG | YCSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG | 遥测断面、遥测队列。 |

`STATUS` 为 0 表示品质有效。IEC 104 的品质取 SIQ 的 BL、SB、NT、IV 位，或 QDS 的 OV、BL、SB、NT、IV 位。

## 报文监视

`arp_front` 启动时在本地套接字 `proto_debug::monitorChannelName(实例名)`（即 `arp_monitor_<实例名>`）上监听，
客户端「调试工具 → 报文监视」按 `--instance` 给的同一实例名订阅。会话驱动每写出一帧、每收到一段字节都发
`trafficObserved`，端口通道原样转出，`FrontMonitor` 切帧、归类后推送。一条记录带：

| 字段 | 取值 |
| --- | --- |
| 端口 | CFGCOMMPORT.PORTID；另带 PORTLOGICID、NODEALIAID、PORTPROTOCOLID，A 侧的板内端口号取 PORTINSECTID，B 侧取 SLAVEPORTINSECTID |
| 端口绑定（boundNet） | 报文走的网侧：1 为 A 网，2 为 B 网，与 BOUNDNET 的取值一致 |
| A网通道、B网通道（card1Status、card2Status） | 本端口 A、B 两侧传输的通断：1 连上，0 断开，没有这一侧为未上报 |
| A/B网（bDoubleNet） | 端口装置的双网配置（DualNetBinding.bDoubleNet） |
| 端口打开（ifOpened） | CFGCOMMPORT.IFOPENED |
| 主备标志（abFlag） | 前置不知道，未上报 |

监视通道打不开只写日志，前置照常运行。订阅方读得慢、积压超过 4 MB 时这一路暂时丢记录，不拖慢规约收发。
调度转发（`iec104_forward_channel.h`）不走 `SessionDriver`，它的收发还没有接进报文监视。

## 目标清单

| 目标 | 类别 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_front_io` | 库 | | 传输、驱动、端口通道、写实时库、报文监视推送。链 `arp_protocol`、`arp_rtdb`、`arp_proto_debug`、Qt5 Core、Network、SerialPort。 |
| `arp_front` | 产品程序 | | 前置进程。`--instance` 必填，`--config` 缺省 `conf/front.ini`，`--run-for-ms` 缺省 0（一直运行），`--help`、`--version`。 |
| `arp_front_loopback_check` | 自检 | `front_loopback` | 回环自检：IEC 104 STARTDT、总召唤、遥信遥测核对；Modbus TCP 读寄存器。 |
| `arp_front_process_check` | 自检 | `front_process` | 端到端：起 `arp_rtdbmng` 和 `arp_front`，核对断面、SOE，断开工作侧后数据经另一侧到达；订阅报文监视通道，核对 104 端口两侧收发、SOE 帧、Modbus 请求和应答都推了过来。总超时 60 秒。 |
| `arp_front_monitor_check` | 自检 | `front_monitor` | 报文监视的切帧和归类：IEC 104 的 I、S、U 帧和各类 ASDU，Modbus TCP、RTU 的请求、应答和异常，IEC 103 的 E5、定长帧、变长帧。 |
| `arp_front_serial_check` | 自检 | `front_serial` | 串口自检：Modbus RTU 经内存传输对仿真 RTU 对端，核对读值，对端静默后超时重发、通道重建，再核对恢复。 |
| `arp_front_iec103_check` | 自检 | `front_iec103` | 103 串口自检：经内存传输对仿真 103 对端，核对复位、总召唤后的遥信遥测，静默后超时重发、通道重建，再核对恢复。 |
| `arp_front_forward_check` | 自检 | `front_forward` | 调度转发自检：104 主站连子站，核对 STARTDT、总召唤、变化上送（COT 3）、遥控选择和执行写入命令队列、未配置点否定确认。 |

`arp_front_io` 这个库名是因为 `arp_front` 留给前置进程。

## 已知限制

- OPERTYPE 为 oper_type::Stop（急停）时，当前按分处理，未确认。待 scada 与 L1 确认急停的下发方式后再改。
- IEC 103 串口已驱动，点号为 FUN*256+INF；本端口不做遥控下行。Modbus RTU 已驱动。
- PORTPROTOCOLID 取值 3（Modbus RTU）和 103（IEC 103）没有在仓库里核对过（仓库不含 STDPROTOCOL 行数据），待与现场库核对。
- 103 双串口切换有自检：A 侧断开后经 B 侧重新复位、总召唤，数据经 B 侧更新。
- 103 点的绑定函数 `pointBindingOf` 有自检覆盖（经通道取到遥测、遥信）；RTANALOG、RTDIGITAL 的 FUN、INF 列装入配置来源还没有自检，前置测试库里没有 103 端口。
- 调度转发的转发表（CFGDIAODU、CFGDIAODUSIG）还没有装入：转发通道目前由调用方给出 PortConfig（点、遥控、监听口），`FrontRuntime` 尚未装配它。等 L3 把两张表放进 ConfigSnapshot 进集成分支后，再按配置装配，监听口按 SLAVEPORTINSECTID 对 PARANETPORT。
- 调度转发不做遥测换算（YCPTORCT、SCALE、YCOFF、YCRANGE、YCSCOPE），转发的是断面值；换算公式待现场确认。
- 调度遥控：选择等设备结果后回 ACTCON；执行写入命令队列即回 ACTCON，设备结果到达后回 ACTTERM；结果或超时为否定时回否定 ACTTERM。结果来自端口通道的 `controlFinished` 信号（`onControlFinished`），由装配时连接。没有读 rtdb 的遥控结果队列：scada 消费该队列写 HTOPERATIONLOG，rtdb 没有不消费的读法。
- 对时命令（C_CS_NA_1）按否定确认处理，不改本机时钟。
- 双网的工作侧按先连上的一侧确定。双网切换、会话重建都在自检里验证过；重建只在所有侧断开或会话超时后发生。
- 一侧断开走另一侧，两侧都断开后，驱动丢弃会话并用新会话重连，序号复位。
- 实时库队列满时整笔拒绝，前置进程只计数，不重试。消费者（L2 的 scada）需要及时取走队列。
- `CFGCOMMPORT` 等参数结构的字段仍是 camelCase（如 `paraAsynBaud`），按规范应改成原列名大写，计划在 L1-3 切到 `arp_config` 的结构时一起做。

## 待现场确认的假定

以下取值或映射在仓库里没有行数据可核对，集中标出，现场确认后只改这些地方。

| 项目 | 现在的取值 | 位置 | 证据 |
| --- | --- | --- | --- |
| Modbus RTU 的 PORTPROTOCOLID | 3 | `kProtocolIdModbusRtu`（port_config.h） | 假定。仓库无 STDPROTOCOL 行数据，NS3000 的 oradbupdate.xml 只有建表。 |
| IEC 103 的 PORTPROTOCOLID | 103 | `kProtocolIdIec103`（port_config.h） | 假定，同上。 |
| 转发行到实时库点（c） | (UNITID, CHANNELID) 对应 RTANALOG、RTDIGITAL 的 (UNITID, SEQINNODE) | 待装入转发表时实现 | 假定，与 Modbus 点绑定用 SEQINNODE 一致。原系统字符串里没有直接证据。 |
| 调度侧信息体地址（b） | DDSEQID | 待装入转发表时实现 | 字段名 `fYCDdSq`（遥测的调度序号）和界面文字「信息序号」。HTSEQID 不用。DDFUN、DDINF 只给 103 调度用，104 不用。 |
| 信号类型 SIGTYPE（a） | 不用于分类 | — | 枚举名 SIG_TYPE_YC、YK、YM、YS、YX 在原系统字符串里，数值只在代码里，字符串扫描拿不到。分类改由 (UNITID, CHANNELID) 落在哪张断面表决定。 |
| 换算列（d） | 不换算 | — | 界面标签：遥测变比（YCPTORCT）、遥测标度（SCALE）、遥测偏移（YCOFF）、遥测量程、遥测死区；EditYCSCOPE 与 EditYCRANGEEDIT 两者的标签在字符串里的位置互换，对应关系待确认。换算公式没找到。 |
| 子站监听口（e） | CFGCOMMPORT 的 PARANETPORT，经 SLAVEPORTINSECTID 找到该行 | 待装入转发表时实现；本版由调用方给 PortConfig | 界面「挂接的从端口」「连接的从端口」「网络端口号」，字段名 `nSlavePortSeqInSect`。 |
| SOE 转发 YXSOETRANSFER | 为真的遥信经 SOE 队列（只读游标）以 M_SP_TB_1、COT 3 带时标上送；游标落后则写日志并补发断面 | `PointBinding.soeTransfer` | 界面「SOE转发标志」（CYxSOEFlagDialog）；`QueueCursor` 与 `readSoeSince`。 |

证据来自原系统 libCommCfg 的字符串扫描（只读，不执行），没有把站名、地址、二进制放进仓库。

## 设计（待用户确认）：IEC 104 单向隔离、周期召唤与对时、CP56 时基

本节是设计，确认之前不实现。下面「主站」指 `Iec104PortChannel`（前置采集，收数据、发召唤），「子站」指
`Iec104ForwardChannel`（调度转发 / 向其他系统送数，发数据、收召唤）。

### 一、国内工程惯例核实

按《电力监控系统安全防护规定》（发改委 14 号令）和国能安全〔2015〕36 号文的总体方案，生产控制大区（I/II 区）
与管理信息大区（III 区）之间装电力专用横向单向安全隔离装置：

1. **正向型**（I/II → III）：只许数据从高安全区流向低安全区；反方向只回 TCP 层应答（规范说法是「反向应答
   不超过 1 比特」），应用层报文一个字节也过不去。装置两侧各有一套地址映射，TCP 连接只能由高安全区一侧
   （发送方）发起：发送方是客户端，连到装置内侧的映射地址，装置再连到外侧的接收方服务端。
2. **反向型**（III → I/II）：标准部署只放行经签名校验的纯文本（E 语言文件），**不透传二进制的 104 报文**；
   36 号文也不允许 III 区向 I/II 区下发控制命令。少数装置有厂家自定义的文本通道，不是通用做法。

由此对主线理解的两处核实结果：

- 正向隔离的理解正确。需要补充一点：发送方必须是 TCP 客户端，接收方是服务端。现在的子站是服务端、
  主站是客户端，正向模式下两者都要反过来。
- 反向隔离「命令经反向通道进、数据经正向通道出」在通用反向装置上做不到（二进制 104 过不去）。只有现场装置
  确有可透传的通道时才能用。设计仍按这个结构给出（下面的「反向配对」模式），但请用户确认现场装置是否支持；
  若不支持，III 区只能靠正向模式的周期上送拿数据，召唤、对时命令无法从 III 区发进来。

### 二、模式与配置（每个端口一个，front.ini 本机键）

`oracle_structure.sql` 里没有对应的列：CFGCOMMPORT、PORTMODEL、CFGDIAODU、RTUNITINFO 都没有隔离方式或召唤
周期；CFGCOMMPORT.PARANETRUNMODE（网络运行方式）的取值含义导出里没有，POLLINGINTV 没有单位，都不挪用。
因此用 `[CFGCOMMPORT.<PORTID>]` 段里的本机键（与 `DEVICENAME`、`COMMONADDRESS` 同类）：

| 键 | 取值 | 缺省 | 含义 |
| --- | --- | --- | --- |
| `ISOLATION` | `NONE` / `FORWARD` / `REVERSE` | `NONE` | 无隔离 / 正向单向 / 反向配对（见下） |
| `REVERSEADDR`、`REVERSEPORT` | 地址、端口 | 无 | 反向配对的命令链路：子站在这个端口监听，主站连这个地址端口 |
| `GIPERIOD` | 秒 | 主站 0，子站正向 60 | 主站：周期总召（0 只在链路建立和子站初始化结束后召）。子站正向：周期全数据上送 |
| `CIPERIOD` | 秒 | 0 | 主站：周期电能召唤；子站正向：周期电能量上送；0 不做 |
| `CSPERIOD` | 秒 | 0 | 主站：周期对时（链路建立后先对一次）；0 不对时 |
| `QCC` | 0..255 | 5 | 主站电能召唤的限定词（5 总请求；需要冻结的装置配 0x45 等） |
| `CP56TIMEBASE` | `LOCAL` / `UTC` | `LOCAL` | CP56Time2a 按本机时间（北京时间）还是 UTC 填写和解释 |
| `ONEWAYTIMEOUT` | 秒 | 3 × `GIPERIOD`，至少 30 | 单向接收方多久收不到数据判通信中断 |

`SYSINFOTABLE.CHECKTIMEALIAFRONTER`（对时别名前置机）可能表示「由哪台前置机负责对下对时」；含义待现场确认，
确认后可以用它决定本前置是否发对时，`CSPERIOD` 只给周期。

### 三、各模式下的收发行为

**无隔离（NONE）**：现有双向行为不变。主站按 `GIPERIOD`、`CIPERIOD`、`CSPERIOD` 周期发总召（QOI 20）、
电能召唤（QCC）、对时（本机当前时间，COT 6）。子站应答总召（COT 7、20、10）、电能召唤（COT 7、37、10），
对时仍否定确认（本端不改系统时钟）。

**正向单向（FORWARD）**：

| | 子站（高安全区，发送方） | 主站（低安全区，接收方） |
| --- | --- | --- |
| TCP | 客户端，连 `PARANETADDR:PARANETPORT`（隔离装置内侧映射地址），断开后按间隔重连 | 服务端，监听 `PARANETPORT` |
| STARTDT/STOPDT/TESTFR | 不发，不等 | 不发；收到也不回 |
| I 帧序号 | N(S) 照常递增，N(R) 恒为 0 | 不检查 N(S)，跳号只计数、记日志，不断链 |
| k、t1、t2、t3 | 都不用：不等 S 帧、不因没有确认断链 | 不发 S 帧、不发 TESTFR |
| 总召数据 | 每 `GIPERIOD` 主动送一轮：C_IC 激活确认（COT 7）、全部点（COT 20，按类型分组、SQ 压缩）、激活终止（COT 10）。连接建立后立即先送一轮 | 收 COT 20 的数据写实时库；激活终止表示一轮完整 |
| 变化、SOE | 照常 COT 3 主动上送 | 照常写实时库、SOE 队列 |
| 电能量 | 每 `CIPERIOD` 送一轮：C_CI 激活确认、累计量（COT 37）、激活终止 | 收 COT 37 写累计量（待 rtdb 提供 RTPOWER 入口） |
| 召唤、对时命令 | 收不到（反方向没有应用层数据） | 不发（发了也过不去） |
| 链路监视 | 只看 TCP：写失败或断开就重连 | `ONEWAYTIMEOUT` 内没收到任何 I 帧判通信中断（链路状态遥信置断），连接不主动断 |
| 对时 | 无法经正向链路完成：站内由 GPS/北斗时钟同步装置（IRIG-B 或 SNTP/NTP）对时，SOE 时标用站内时间 | 同左，接收方所在区自行对时 |

**反向配对（REVERSE）**：一个会话两条单向链路。命令链路（经反向装置）只进命令，数据链路（经正向装置）只出数据。

| | 子站（高安全区） | 主站（低安全区） |
| --- | --- | --- |
| 数据链路 | 同正向子站：客户端连 `PARANETADDR:PARANETPORT`，只发 | 同正向主站：服务端监听 `PARANETPORT`，只收 |
| 命令链路 | 服务端监听 `REVERSEPORT`，只收，从不回帧 | 客户端连 `REVERSEADDR:REVERSEPORT`，只发 |
| 总召 | 命令链路收到 C_IC（COT 6）后，在数据链路上送一轮（COT 7、20、10）；另按 `GIPERIOD` 周期送 | 按 `GIPERIOD` 在命令链路发总召，不等确认；数据从数据链路收 |
| 电能召唤 | 收到 C_CI 后在数据链路送一轮（COT 7、37、10） | 按 `CIPERIOD` 发 C_CI，不等确认 |
| 对时 | 收到 C_CS：**不改本机时钟**（站内时钟以 GPS/北斗为准），日志记下对方时间与本机时间之差；在数据链路回激活确认（COT 7，带本机当前时间），对方据此知道已收到 | 按 `CSPERIOD` 发 C_CS，不等确认 |
| 遥控、遥设、升降等其他命令 | 一律丢弃并记日志（36 号文不许 III 区向 I/II 区下发控制），不进命令队列，也不回否定 | 不发 |
| 序号与定时器 | 两条链路都按单向规则：不检查序号、不发 S/U 帧、不用 k/t1/t2/t3 | 同左 |

### 四、CP56 时基

国内装置和调度主站普遍按北京时间填 CP56Time2a，所以 `CP56TIMEBASE` 缺省 `LOCAL`。当前代码一律按 UTC，
改缺省后自己与自己通信不受影响（两端同一时基），与第三方 UTC 设备通信要在端口上配 `UTC`。
主站、子站各端口分别配置；只影响时标的编码和解释，不影响内部存储（实时库一律存 Unix 纪元毫秒）。

### 五、需要用户确认的事项

1. 反向配对模式是否要做：现场的反向隔离装置能否透传 104 二进制报文（通用装置只放行签名的 E 文本文件）。
2. 正向模式下子站周期全数据的传送原因：用 COT 20（响应站召唤，缺省）还是 COT 1（周期）。
3. 反向模式下的对时：只记日志、不改本机时钟，并在数据链路回激活确认。是否同意。
4. `CP56TIMEBASE` 缺省 `LOCAL`（北京时间）。是否同意。
5. 主站周期缺省：总召 0（只在建链和子站初始化后召）、电能召唤 0、对时 0（不对时）。是否改成现场常用的
   总召 15 分钟、对时 1 小时之类。
6. `SYSINFOTABLE.CHECKTIMEALIAFRONTER` 的含义，是否用它决定由哪台前置机对时。
