# 规约会话（protocol）

本模块是前置用的规约会话库：编码、解码、超时与重发、链路状态、双网路径选择。**不碰套接字和串口**，字节由调用方
（`qt/src/front` 的驱动和端口通道）收发；会话只看端口参数（`CommPortLink`，即 CFGCOMMPORT 一行）判断传输是否可用。
不新建规约表，端口、规约、双网都用已有的列（见下表）。命名空间 `arp::protocol`，对外头文件在 `include/arp/protocol/`。

## 结构

| 文件 | 作用 |
| --- | --- |
| `types.h` | 公共类型：`SessionError`、`LinkState`、`PointRole`、`TimeoutConfig`（应答超时、重发次数）、`SessionTick`、`ProtocolName`。 |
| `port_link.h` | `CommPortLink`：CFGCOMMPORT 一行（网口 `NetLink`、串口 `SerialLink`、CAN `CanLink`），以及「传输可用」的判断。 |
| `dual_net.h` | 双网路径：A/B 两侧的工作侧、切换、通道状态遥信回写（RTUNITINFO、RTNODEINFO 的已有列）。 |
| `session.h` | 会话基类：一条在途请求的超时、重发、重试耗尽，链路状态，双网时按工作侧发送。 |
| `iec104_session.h`、`iec104_asdu.h` | IEC 60870-5-104 主站会话与 ASDU 编解码；正向隔离的只发、只收方式。 |
| `iec104_slave_session.h` | IEC 104 子站会话（调度转发用）：总召唤、电能召唤、读、遥控遥设变成事件交上层，变化上送按类型合帧。 |
| `cp56time.h` | CP56Time2a、CP32Time2a 的编解码，时基可选 UTC 或本地。 |
| `iec103_session.h` | IEC 60870-5-103 主站会话（FT1.2 固定帧、可变帧，非平衡方式）。 |
| `modbus_rtu_session.h`、`modbus_tcp_session.h`、`modbus_types.h` | Modbus RTU、Modbus TCP 主站会话；`modbusRtuSilenceMs` 给出帧间静默。 |
| `can_session.h` | CAN 帧会话（端口上的帧映像：起始字节、标志、标识、DLC、数据）。 |
| `ber_codec.h`、`osi_tpkt.h`、`mms_pdu.h`、`iec61850_session.h`、`iec61850_table_refs.h` | IEC 61850 MMS 客户端会话（RFC 1006 TPKT / ISO 8073 COTP / Lean-T OSI / BER / MMS，双网独立关联与 8 步 RCB 使能、EntryID 续传、Direct/SBOw 控制）。 |
| `protocol.h` | 汇总头文件。 |

## 各规约实现的范围

**IEC 104 主站**（`Iec104Session`）：STARTDT/STOPDT/TESTFR，k/w 窗口，t0..t3，I/S/U 帧序号检查；总召唤、电能召唤、对时、
读命令；单点、双点、步位置、归一化、标度化、短浮点、累计量，带不带 CP56Time2a；单命令、双命令、步调节、三种设点，
选择、执行、撤销。正向隔离：发送方只发（N(R) 恒 0，不等确认），接收方只收（不检查 N(S)，`ONEWAYTIMEOUT` 内收不到帧判中断）。
双网切换方式：备用侧按 t3 发 TESTFR 监视；并行方式按切换方式运行。

**IEC 104 子站**（`Iec104SlaveSession`）：被控站角色的链路层；站召唤与电能召唤支持超大规模点数分批流式灌入（避免触及 `kMaxQueuedAsdu=8192` 截断或丢 `COT=10`）、多主站共享预打包变化扇出（`packChanges`/`sendPrepackedAsdus`），以及正向隔离单向节流；组召唤由上层决定，调度转发如实否定；读命令、遥控遥设作为事件交上层，确认、否定、激活终止按原 ASDU 镜像；公共地址、类型、传送原因不对时按规约否定。

**IEC 103 主站**（`Iec103Session`）：复位链路（之后第一个 FCV=1 的帧 FCB 为 1）、请求链路状态、一级和二级数据召唤、
总召唤、对时、一般命令；子站帧解出类型 1、2（带 CP32 的遥信、保护事件）、3、9（被测值，一帧多个全部取出，MEA 按标准：
OV 第 1 位、ER 第 2 位、值第 4..16 位）、4、8、20；ACD 在帧的控制域里交上层。重发时帧和 FCB 不变。

**Modbus RTU / TCP 主站**：功能码 1、2、3、4、5、6、15、16 与异常应答；应答按从站、功能码、长度（RTU 加 CRC，TCP 加事务号、
协议标识）对上请求，写命令的应答要回显同一地址。RTU 在重发过的交换收到应答后，等到最后一次发出后满一个应答超时再允许下一个
请求（迟到的重复应答不能记到下一个点上；以前是从收到应答后另等一整个超时）；发请求时清掉残留字节。
对上请求、内容却不对的应答（RTU：CRC 对、从站和功能码对上，读的字节数为 0 或与请求数量不符；TCP：事务号对上，PDU 不对、
单元标识或功能码不对）也结束本请求：消息带错误码交出，盖上请求的信号号、功能码、地址，不重发、不判链路超时。异常应答
（功能码 | 0x80）同样结束本请求。重发只会得到同样的坏应答，以前却一直重发到重试耗尽，整个端口判超时（用户 2026-11-23「修modebus」）。
RTU 写命令回显地址不对、TCP 事务号对不上的仍不算本请求的应答（可能是迟到的旧应答），交出一条错误消息后接着等。
应答超时与重发次数由调用方经 `setTimeoutConfig` 给；前置 Modbus 端口的缺省与配置键见 qt/src/front/README.md「Modbus 应答超时与重发」。

**CAN**：标准帧和扩展帧（宽度由 PARACANMODE 定）、远程帧；远程帧不当应答；标志字节有未定义位时不当帧头，DLC 大于 8 的丢弃，
都从下一个起始字节重新同步。前置已提供 `CanPortChannel`（`PORTTYPE=1` / 规约号 `5`）。

**IEC 61850 MMS 客户端**（`Iec61850ClientSession`）：支持 A/B 双网并行独立建链、`ARCBNO/BRCBNO` 尾号改写、8 步 RCB 使能（含完整 `OptFlds=0x7BC0`、`EntryID` 断点续传与 `BufOvfl` 补总召）、`Direct($Oper)` 与 `SBOw($SBOw->$Oper/$Cancel)` 控制（断链自动作废 SBO 选择，禁止跨网盲发 `$Oper`）及 `LastApplError` 拒绝确认。

**不做的**：IEC 101、CDT 等其他规约；会话不做套接字、串口、定时器（由前置驱动定时调 `onTick`）。

## 对应的表和列

| 表 | 列 | 用途 |
| --- | --- | --- |
| CFGCOMMPORT | PORTID、PORTLOGICID、IFOPENED、PORTUSAGE、NODEALIAID、SITEID、PORTINSECTID、SLAVEPORTINSECTID、MAINSLAVE、PORTTYPE、PORTPROTOCOLID、POLLINGINTV、IDLEINTV、PARAASYN*、PARANETPORT、PARANETADDR、PARANETADDRB、PARACANMODE、PARACANSPEED | `CommPortLink`：端口与串口、网口、CAN 参数 |
| RTUNITINFO | DOUBLENET、DOUBLEMAINORMAINSLAVE、AYXID、BYXID、ACHANNELUSINGYXID、BCHANNELUSINGYXID、PORTA、PORTB | `DualNetBinding`：双网语义和 A/B 通道状态遥信 |
| RTNODEINFO | BDOUBLENET、CARD1STATUS、CARD2STATUS、CARD1YXID、CARD2YXID | 节点网卡状态（双网） |
| PROTOCOLS、STDPROTOCOL | PROTOCOLID、PROTOCOLNAME、REALPROTOCOLID、TAGINFO | `ProtocolName`：会话的规约标识 |

## 待现场确认

规约取值的约定在前置一侧集中（`qt/src/front/README.md`「待现场确认的假定」）。本模块里只有：

- 103 一帧多个被测值时，前置把第 i 个对到 INF+i（标准里按位置排）；103 的 CP32 时标按本地时间解释（前置定日期）。
- CAN 的端口帧映像（起始字节 CA、标志、4 字节标识、DLC、数据）是本仓库定的串行格式，接真实 CAN 接口时按接口驱动换。

## 目标清单

| 目标 | 类别 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_protocol` | 库 | | 规约会话。链 Qt5 Core。 |
| `arp_protocol_sim_peer` | 测试支持库 | | 仿真对端：IEC 104 子站（用生产子站会话）、103 子站、Modbus 从站、CAN 对端。只在 `ARP_BUILD_TESTS` 下编。 |
| `arp_protocol_roundtrip_check` | 自检 | `protocol_roundtrip` | 各规约编码后由对端解码的往返，含 103 FCB 交替、CP56 边界、双网切换。 |
| `arp_protocol_sim_check` | 自检 | `protocol_sim` | 仿真对端的冒烟。 |
| `arp_protocol_iec104_vectors_check` | 自检 | `protocol_iec104_vectors` | IEC 104 手算字节：各类型 ASDU、序号、窗口、t1/t2/t3、正向隔离、子站应答。 |
| `arp_protocol_framing_check` | 自检 | `protocol_framing` | 103、Modbus RTU/TCP、CAN 收帧：缓冲上限、突发、垃圾字节后重新同步、半帧逐字节到达、MBAP 协议标识；Modbus TCP 事务号对上的坏应答（字节数 0）和异常应答结束本请求、事务号不对的旧应答不结束。 |
| `arp_protocol_link_check` | 自检 | `protocol_link` | 链路行为与取值的手算字节：103 的 MEA 位定义和多个被测值、复位后 FCB；Modbus RTU 重发后的迟到应答、重发后只等到最后一次发出后满一个超时、格式不对的应答（字节数 0、字节数不符）与异常应答结束本请求且带信号号、写回显；CAN 远程帧不当应答、假帧头。 |
| `arp_protocol_iec61850_vectors_check` | 自检 | `protocol_iec61850_vectors` | IEC 61850 BER / TPKT / COTP / OSI / MMS 报文编解码、双网关联、RCB 使能、报告解码与控制向量核对。 |

自检都不占端口、不建共享内存，可以并行跑：

```
cmake --build <构建目录> -j2 --target arp_protocol_roundtrip_check arp_protocol_sim_check \
    arp_protocol_iec104_vectors_check arp_protocol_framing_check arp_protocol_link_check
cd <构建目录> && ctest -R protocol_ --output-on-failure
```

前置一侧的端到端自检（真实 TCP、内存串口、实时库）在 `qt/src/front/README.md` 的目标清单里。
