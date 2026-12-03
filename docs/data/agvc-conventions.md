# AGVC / EMS 底座与业务约定（B0 规格冻结）

> 本文档冻结 `arp3000` 短期定向补齐「电力 SCADA + AGVC（AGC/AVC/一次调频）+ 场站/储能 EMS」所需的跨模块编码、表列用法、实时库 Layout 18 契约、合并禁区与参数键约定。所有涉及 `oracle_structure.sql` 既有列但原库无示例行的取值均标注「本程序约定，待现场确认」，并集中定义在对应模块的约定头文件中。

---

## 一、数据库既有表列取值约定（严守零新表、零新列、零外键）

### 1.1 调度转发与遥设 `ARPSET`

| 位置 | 取值约定 | 说明 |
| --- | --- | --- |
| `CFGDIAODUSIG.SIGTYPE` | `1` 遥测、`2` 遥信、`3` 遥脉、`4` 遥控、**`5` 遥设（`ARPSET`）** | 定义于 `arp/front/dispatch_convention.h`（`kDispatchSigTypeSetpoint = 5`，待现场确认）。按 `(UNITID, CHANNELID)` 匹配 `ARPSET (UNITID, SEQINNODE)`；同时兼容 `SIGTYPE = 4` 指向虚装置（`CFGUNITMODEL.VIRTUALFLAG = 1`）的控制行。 |
| `HTOPERATIONLOG.CTRLTYPE` | `0..7` 遥控（`RTCONTROL.CONTROLTYPE`）<br>`101..103` 人工置数/封锁（`100 + ManualPointType`）<br>**`200..207` 遥设（`200 + control_type`）** | 定义于 `arp/scada/records.h`（`arpset_log::CtrlTypeBase = 200`，待现场确认）。`arp_history` 按此范围识别 `ARPSET` 操作记录。 |
| `RTANALOG.LINKYSID` | 关联 `ARPSET.YSSIGNALID` | 提供遥设点对应的返校遥测与工程量反算系数（`SCALE`/`SCOPE`/`TIMESPARA`/`ADDPARA`/`PTORCT`）。 |
| `RTUNITINFO.PARALLELCONTROLNUM` / `PARALLELSETNUM` | 装置级并行遥控/遥调上限（缺省 `1`） | 前置端口调度器消费该列，受规约物理线并发上限封顶。 |

### 1.2 AGVC / EMS 策略落盘与动作日志（AGVC 关系配置表豁免零新表，绝不挪用 `POLICYFILEINFO`）

> 注：`POLICYFILEINFO` 归属图元决策策略（`db/ghlxagc-scada/README.md`），本体系严禁挪用；`FILECONF.FILETYPE = 7` 已被画布图元模板占用。
> 经用户明确豁免，新增 3 张 AGVC 关系配置表（零外键、四方言对齐）作为运行时主配置源，支持逐参数/逐机组在线改库并经 `OnlineModifyLog` → `configStamp` 无扰热重载、无需重启：
> - `CFGAGVCPARAM`（PK `AGVCADJUSTOBJID`）：对象级并网点测点、硬闭锁信号、AGC/AVC/一次调频参数；
> - `CFGAGVCVIRTUAL`（PK `AGVCADJUSTOBJID`）：虚装置下行命令与返送 YC/YX 映射；
> - `CFGAGVCUNIT`（PK `ID`）：可控设备（逆变器/风机/PCS/SVG）清单、测点与物理限值。
> 既有 `FILECONF(FILETYPE=21)` 作为加密离线导入导出（`.arpctl`）镜像与未迁移库兼容回退保留。

| 表与列 | 取值约定 | 说明 |
| --- | --- | --- |
| `AGVCADJUSTOBJ.AGVCADJUSTOBJTYPE` | `1` 新能源场站 AGC/AVC、`2` 储能/微网 EMS、`3` 风光储混合 | 一行对应一个并网点或储能控制对象（待现场确认）。 |
| `AGVCADJUSTOBJ.FILECFGINFOID` → `FILECONF` | `FILETYPE = 21` | 加密防篡改紧凑二进制策略包（`.arpctl`，魔数 `ARPCTL2\0`，复用 `arp::core::SealedBlob`：zlib + HKDF-SHA256 + ChaCha20 + Encrypt-then-MAC HMAC-SHA256，无明文 JSON/INI），发布走统一事务 `OnlineModifyLog`。 |
| `AGVCADJUSTOBJ.FILERUNSTATEID` → `FILECONF` | `FILETYPE = 22` | 主机加密二进制运行态快照（`ARPRST2\0`），仅用于全站冷启动恢复；定时直接 `UPDATE`，**不写改库版本**。 |
| `AGVCADJUSTOBJ.FILERUNDATAID` → `FILECONF` | `FILETYPE = 23` | 当日运行累计数据快照。 |
| `HTAGVCFILE.HTAGVCFILETYPE` | `1` 策略包发布历史快照、`2` 日 KPI 归档、`3` 状态归档 | 供版本回溯与「两个细则」日报归档。 |
| `HTVQCLOG.RECTYPE` | `1` 目标受理、`2` 调节、`3` 离散动作、`4` 闭锁/解锁、`5` 投退/模式、`6` 配置、`7` 异常 | 序号取 `HTLOCALID.VQCID`（只按列 `UPDATE VQCID`，不覆写其余列）。客户端告警窗已按 VQC 类展示该表。 |
| `HTVQCLOG.ACTTACTIC` | `1` AGC、`2` AVC、`3` 一次调频、`4` 防逆流、`5` 需量、`6` 削峰填谷、`7` SOC 均衡、`8` 计划 | 标注触发动作的策略域。 |
| `CFGUNITMODEL.VIRTUALFLAG` | `1` 虚装置（如模板 `后台AGVC`） | 指向虚装置的遥控/遥设经 `arp_scada` 路由至 `kQueueVirtualDown` 交控制进程裁决与回执。 |
| `SYSINFOTABLE.PEAK` / `VALLEY` | 峰谷时段缺省来源 | 与 `AGVCON`/`VQCON`/`VQCDEBUG`/`FREQUENCEID` 一并由控制进程读取。 |

---

## 二、实时库 Layout 18 跨进程契约

| 字段 / 区域 | 约定与尺寸 | 说明 |
| --- | --- | --- |
| `shm::kVersion` | `18u` | 升级时全部 `arp_*` 进程须同版本重启重建共享段。 |
| `ShmHeader` | `320` 字节（5 个 64B 缓存行） | 复用第 1 行 `reservedMeta[4]` 存邮箱与虚装置队列的容量/偏移；新增第 4 行存 `autoSetpointCount`、`autoSetpointSeq`（邮箱写门铃）、`signGeneration`（挂牌变更门铃）、`controlBeatMs`（控制引擎心跳）。 |
| `AnalogSlot` | `72` 字节 | 末尾增加 `rawFieldValue`（IEEE-754 位模式）与 `rawFieldMonoMs`（单调时钟毫秒）；仅前置现场写入更新，`ScadaProcess::updateYcImages` 不覆写，消除 `SENSITY` 死区回滚对闭环采样的污染。 |
| `CommandValue` / `ControlResult` | 末尾各加 `std::int64_t targetKind` | `0 = SetpointTargetControl (RTCONTROL)`、`1 = SetpointTargetArpSet (ARPSET)`，彻底消除两表主键撞号。 |
| `CommandSource` | 新增 `CommandSourceAuto = 4` | AGVC/EMS 自动离散动作（电容器/OLTC/启停）来源：不受站级远方/就地约束，但完整经过五防、挂牌与 `HTOPERATIONLOG` 审计。 |
| `kQueueVirtualDown` | 第 10 条 FIFO 队列（索引 `9`，缺省深 `256`） | `arp_scada` 将归属 `VIRTUALFLAG=1` 虚装置的命令写进此队列，由 `arp_mod_agvc` 消费并回写 `ControlResult(source=Front)`。 |
| `AutoSetpointSlot` | `128` 字节（2 个独立 64B 缓存行） | 开放寻址 2 的幂槽表（缺省按设点数 1.5 倍、下限 256，可设为 0 关闭）。Cache Line 0 为请求半区（控制进程写，`reqSeqLock` 序号锁），Cache Line 1 为响应半区（前置写，`ackSeqLock` 序号锁），零伪共享；接管修复同时修补奇数序号锁。 |

---

## 三、自动遥调合并禁区与 RMW 安全规则（双侧硬校验）

`RtdbMng::writeAutoSetpoints` 与前置 `ControlScheduler` 两侧共同执行以下硬规则：

| 控制种类 | 允许车道 | 是否允许合并 | 说明 |
| --- | --- | --- | --- |
| 单点遥控 `SinglePoint(0)`、双点遥控 `DoublePoint(1)`、Modbus 线圈 `ModbusCoil(2)` | 仅车道 M（P0） | **永不合并** | 离散开关动作、SBO |
| 步调节 `RegulatingStep(7)`（`C_RC` 分接头） | 仅车道 M（P0） | **永不合并** | 增量命令，合并会丢档或重复步进 |
| Modbus 位控 `YKB` | 仅车道 M（P0） | **永不合并** | RMW + 位脉冲 |
| 旧式写寄存器 `ModbusRegister(3)` | 仅车道 M（P0） | **永不合并** | 语义不确定（可能是命令字） |
| 设点 `4/5/6`、Modbus `YT`（绝对值）、`ARPSET` | 车道 A（P1/P2）或 M | 车道 A 内按 `(targetKind, targetId)` 原地覆写合并；车道 M 不合并 | 绝对量幂等设定值 |
| Modbus 位域绝对遥调 `YTB` | 车道 A（P1/P2）或 M | 车道 A 内按同目标合并 | 仍受 `(slave, [addr, addr+count))` RMW 寄存器区间锁串行保护 |

---

## 四、前置端口与装置扩展参数键（`RESINFO` / `front.ini`，不新造列）

| 作用域 | 键名 | 缺省值 | 含义 |
| --- | --- | --- | --- |
| 端口 | `CTRLBURST` | `4` | 连续下发控制事务上限，达上限后若轮询到期强制让渡一次轮询 |
| 端口 | `POLLGUARDMS` | `1000` | 轮询最大被延迟时长（毫秒），超限强制让渡一次轮询 |
| 端口 | `MANUALHOLDMS` | `60000` | 车道 M 人工操作某目标后，车道 A 对同目标进入人工保持保护窗（毫秒），期间回 `AutoHeldByManual` |
| 端口 | `CTRLQUEUE` | `64` | 端口内车道 M（人工/调度/离散）FIFO 队列上限，超限才拒单 |
| 装置 | `SETPOINTTYPE` | `float` | `ARPSET` 经 IEC 104 下发时的默认设点类型（`float` / `scaled` / `normalized`） |
| 装置 | `SETPOINTSBO` | `0` | 设为 `1` 时，对要求先选择再执行的遥调装置由前置内部自动补全选择+执行 |
