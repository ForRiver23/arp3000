# proto_debug：报文监视的记录、通道与逐字段解析

前置进程把收发的报文封成记录（`DebugRecord`），经本机的监视通道（本地套接字）推给报文监视页
（`qt/src/proto_page`，界面分道）。本模块只管记录、过滤语义、通道和按规约逐字段解析，不做界面，
不读写实时库和配置库。

## 目标

| 目标 | 类型 | 说明 |
| --- | --- | --- |
| `arp_proto_debug` | 库 | 链 Qt5 Core、Network |
| `arp_proto_debug_monitor_check` | 自检 | ctest `proto_debug_monitor`：名称、封存、过滤、缓冲、列、线格式、通道、端口状态 |
| `arp_proto_debug_fields_check` | 自检 | ctest `proto_debug_fields`：逐字段解析的各项与解析失败的位置 |

## 对应的表

记录只带编号和原值：端口 `CFGCOMMPORT.PORTID`、`PORTLOGICID`、`PORTINSECTID`，节点 `RTNODEINFO.NODEID`、
`NODEALIAID`，板卡 `CFGSECTION.SECTID`，规约编号 `CFGCOMMPORT.PORTPROTOCOLID`；双网通道六项照原值
（`RTNODEINFO.BDOUBLENET`、`ABFLAG`、`CARD1STATUS`、`CARD2STATUS`，`CFGCOMMPORT.BOUNDNET`、`IFOPENED`）。

## 端口状态（`PortStatus`）

报文监视页的端口树要各端口的通断和断开起始时间（docs/ui/protocol-monitor.md 第 6 节第 2 条）。
做法是两个方案里的第一个：**监视通道上另发端口状态**，不从实时库取。

- 线格式：每条仍是 4 字节大端长度加内容，内容的第一个字节区分种类：1 是报文记录（`encodeRecord`），
  2 是端口状态（`encodePortStatus`：端口号 `CFGCOMMPORT.PORTID`、通断、断开起始、累计收帧数、
  累计发帧数、记下的时刻）。不认识的内容整条丢弃，所以只认报文记录的旧订阅方照样能用。
- 发布方（`MonitorPublisher::publishPortStatus`）按端口记最新的一份，没有订阅方时也记；订阅方连上时
  **先发全部端口的状态**（相当于端口清单），之后某个端口的状态变了再发这个端口的。端口状态不受
  4 MB 积压上限限制（报文会丢，状态不丢）。
- 订阅方（`MonitorSubscriber`）收到后按端口记下，发 `portStatusReceived`（一次读到的那几条），也可用
  `portStatus(portId)`、`portStatuses()` 随时查。与发布方断开（前置退出）时各端口的通断改为不知道、
  断开起始清空，也发 `portStatusReceived`；收发计数留着。
- 通断：`kPortLinkUp` 通，`kPortLinkDown` 断（带 `downSince`），`kPortLinkUnknown` 不知道。
  通断的判定和断开起始怎么记由前置决定，见 `qt/src/front/README.md`「报文监视」。
- 累计收发：`receivedTotal`、`sentTotal` 是发布方（前置）启动以来这个端口收到、发出的帧数，一帧对一条
  报文记录，没有订阅方时也数；-1 表示发布方没给。前置每秒推一次变了的计数，所以比报文最多晚一秒。
- 报文监视页的 `PortInfo.link`、`downSince`、`receivedTotal`、`sentTotal` 直接取这里的通断、断开起始和
  累计收发（`kPortLinkUnknown` 对 `PortLink::Unknown`）。

## 逐字段解析（`frame_fields.h`）

报文监视页的解析树要逐字段的解析（docs/ui/protocol-monitor.md 第 6 节第 1 条）：

```cpp
FrameFields parseRecordFields(const DebugRecord& record);  // 按 endpoint.protocolId 选规约
FrameFields parseFrameFields(FrameProtocol protocol, const QByteArray& frame, bool fromMaster);
```

- 每项 `FrameField` 带层级（从 0 起）、在原文里的字节偏移、字节数、名称、取值。规约助记符照标准写
  （I 格式、M_ME_NC_1、FC 等），名称和取值说明是给运行维护人员看的中文（可翻译）。
- 解析失败：`ok` 为假，`errorOffset` 是出错的字节，`error` 是原因；`fields` 里是失败之前解出的项，
  最后一项「解析失败」落在出错的字节上（到原文末尾）。
- 规约编号（`PORTPROTOCOLID`）的取值只写在这里：104 IEC 104、502 Modbus TCP 已确认；3 Modbus RTU、
  103 IEC 103、5 CAN 是假定的，待现场确认（前置的 `port_config.h` 引用这里的值）。
- 前置是主站：记录的方向是「发」时按主站发出的帧解析（Modbus 是请求，否则是应答）。
- 报文监视页在 `proto_page` 的 `basicFields`（`record_field_parser.cpp`）里调 `parseRecordFields`：
  一行助记之后挂一个规约节点（「IEC 104」等），下面是各字段；规约不认识的记录（其他模块的）不加。

覆盖情况：

| 规约 | 逐字段 | 不细分（整段作一项） |
| --- | --- | --- |
| IEC 104 | APCI（启动字符、APDU 长度、控制域：I 格式收发序号、S 格式接收序号、U 格式功能）；ASDU 头（类型标识、可变结构限定词、传送原因含 P/N 与试验位、源发地址、公共地址）；信息体（地址，SQ=1 时只有首个带地址）与信息元素：单点、双点、步位置、位串、归一化、标度化、短浮点、累计量、品质 QDS、CP24/CP56/CP16 时标、继电保护事件、成组单点、单命令、双命令、步调节、设定值、初始化原因、召唤限定词、计数量召唤限定词、测试图像、复位进程、测试计数器。类型标识 1–21、30–40、45–51、58–64、70、100–107 | 其余类型标识按解析失败给出（类型不认识） |
| IEC 103 | FT1.2：单字符 E5、定长帧、变长帧（帧头、控制域的 PRM/FCB/FCV/ACD/DFC/功能码、链路地址、校验和、结束字符）；ASDU 头（类型标识、可变结构限定词、传送原因、公共地址、功能类型、信息序号）；类型 1、2（双点、相对时间、故障序号、四字节时标、附加信息）、3、9（被测值，含 OV、ER）、4、5（标识）、6（七字节时标）、7、8（扫描序号）、20（一般命令） | 通用分类数据等其余类型的信息元素 |
| Modbus TCP | MBAP 头（事务标识、协议标识、长度、单元标识）；PDU：功能码 1、2、3、4、5、6、15、16 的请求和应答，异常应答（异常码） | 其余功能码的数据 |
| Modbus RTU | 从站地址、PDU（同上）、CRC（核对，不对时解析失败） | 同上 |
| CAN | 帧头（起始字节 CAH、标志 IDE/RTR、帧标识 11/29 位、DLC 0..8）、数据段（校验越界与截断） | 无 |
| CDT | 前置没有 CDT 端口通道，监视通道里没有它的报文，没有做 | |
