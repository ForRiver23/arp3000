# arp_wf：五防校验与操作票（设计，待用户确认）

库 `arp_wf`，命名空间 `arp::wf`。确认之前只有本设计，不写代码。表和列只来自
`db/ghlxagc-scada/source/oracle_structure.sql`，内存结构沿用 `qt/src/operate/control/wf_types.h` 已有的行结构。

## 一、方式选择（系统参数）

| 来源 | 用途 |
| --- | --- |
| `SYSINFOTABLE.ISWFEXIST` | 是否有五防。0 不经五防（遥控照旧，只记「未经五防」） |
| `SYSINFOTABLE.WFTYPE` | 五防方式：一体化 / 独立五防装置。**取值约定待现场确认**，集中在 `wf_mode.h` 一处，暂定 1 一体化、2 独立装置 |
| `SYSINFOTABLE.WFLOCK`、`WFLOCKYXID` | 五防闭锁总投退（scada 已在用），投入时五防不通过一律拒绝 |
| `RTCONTROL.WFINVALIDYK` | 该遥控不经五防（如信号复归）。取值含义待现场确认，暂定非 0 为免校验 |
| `CFGWFSYSPARAM` | `ISNEEDREHEARSEBEFOREEXE` 预演后才能执行，`ISNEEDCHECKAFTERTICKET` 执行后核对，`WFINITIALSTATE` 模拟初始状态，`ISWFFORCEDINTO` 强制进入五防 |

## 二、校验接口

```
struct OperationRequest  // 一次操作：EQUIPID、CTRLSIGNALID、OPERTYPE（分/合）、操作人、监护人、是否预演
struct CheckResult       // allowed；不通过时 RULEID、提示（CFGWFRULEWARNINGTYPE.WARNINGINFO）、来源（规则/装置/超时/断线）
class StateView          // 取遥信、遥测当前值：实时库断面，或预演时的模拟断面
class Checker            // CheckResult check(const OperationRequest&, const StateView&)，异步结果走回调
```

- **一体化五防**（`IntegratedChecker`）：取 `CFGWFRULE` 里 `VALID` 有效、对应该设备与操作的规则，用
  `RuleEvaluator` 逐条求值，任一条不满足即不通过，返回该条的 `RULEID` 与提示。
  - `RuleEvaluator` 接口：`bool evaluate(const QString& expression, const StateView&, QString* failedTerm)`。
    实现用报表分道的 `arp_calc`（Lua）。
  - **缺口**：`WFEXP` 是 NS3000 自有语法，没有样例；原语法到 Lua 的转换器等用户给样例再做。自检用直接写成
    Lua 的合成规则。
  - **待确认**：`RULETYPE` 各取值的含义（暂定分闸条件 / 合闸条件）；`WFEQUIPSN`（五防设备编号）与 `EQUIPID`
    的对应关系（暂定通过 `WFSIGMAP` 或设备表的编号列，待现场确认）。
- **独立五防装置**（`DeviceChecker`）：经串口向五防机请求「允许 / 禁止」。
  - 串口参数取 `SYSINFOTABLE.WFCOMMNO`、`WFBAUDRATE`、`WFDATABIT`、`WFSTOPBIT`、`WFPARITYBIT`。
    另有 `WFHOSTCFG`（含网口 `IP_A`、`IP_B`、`WFHOSTPORT`），两者用哪个**待现场确认**。
  - 厂家规约未知：定义 `DeviceDriver` 接口（请求、应答、超时、断线），实现模拟五防机 `SimulatedHost`
    供自检；真实规约等用户给资料。
  - 超时、断线一律按「不通过」处理，提示写明原因。

## 三、操作票

**表**：
- 票头 `WFTICKET`（`DIRID`、`NODETYPE`、`TICKETTYPE`、`NAME`、`CREATETIME`、`OPERTIME`、`OPERRESULT`）；
- 票项 `WFTICKETITEM`（`TICKETID`、`ITEMINDEX`、`OPERTERM`、`YXID`、`OPERTYPE`、`OPERRESULT`、`EXECUTETYPE`、`OPERTIME`）；
- 典型票 `WFTYPICALTICKET`、预存票 `WFPRESAVEDTICKET`、暂存票 `WFTEMPSAVEDTICKET`、执行票 `WFEXECUTETICKET`
  （`CURRENTEXEITEMNO`、`EXECUTEMODE`、`EXECUTERESULT`）、历史票 `WFHISTORYTICKET`；
- 术语 `CFGWFEQUIPOPERTERM` / `CFGWFDEFAULTOPERTERM`，链接 `CFGWFLINKDEFINE`（操作前后插入项），
  编号 `CFGWFTICKETTEMPLATEPARA`。

**缺口**：
- 典型、预存、暂存、执行、历史五张票头表的票项通过 `TICKETITEMFILEID` 指向一个文件，存放文件的表与文件格式
  导出里看不出来。**待确认**；确认前票项一律存 `WFTICKETITEM`，按 `WFTICKET.ID` 关联。
- `TICKETTYPE`、`EXECUTETYPE`（遥控项 / 人工项 / 提示项）、`OPERRESULT` 的取值**待确认**，暂定值集中一处。

**流程**（状态机：开票 → 预演 → 执行 → 完成 / 中止 → 归档）：
1. **开票**：
   - 在主接线图上点设备开票：按设备与操作取术语，按链接定义插入前后项；
   - 从典型票、预存票复制。
2. **模拟预演**：
   - 复制实时断面为模拟断面（或按 `WFINITIALSTATE` 取初始状态）；
   - 逐项用 `Checker` 对模拟断面校验，通过则把该项结果写进模拟断面再校下一项；
   - 任一项不通过，预演失败，标出项号和违反的规则。
   - `ISNEEDREHEARSEBEFOREEXE` 为 1 时，未预演通过的票不能执行。
3. **执行**：从 `CURRENTEXEITEMNO` 逐项执行。
   - 遥控项：对实时断面再校验一次，通过后经 scada 下发，命令带五防结果、操作人、监护人、票号与项号，等遥控结果；
   - 人工项：操作人确认。
   - 任一项失败（五防不通过、遥控失败或超时、人工中止）即停下，票记为中止，停在该项。
4. **回填与归档**：每项回填 `OPERRESULT`、`OPERTIME`；完成或中止后写 `WFHISTORYTICKET`，删 `WFEXECUTETICKET`。

## 四、遥控路径（需要性能分道提供）

单项遥控和票内遥控都先在界面一侧调用 `Checker`。结果随命令进 scada，scada 不再写死通过
（现在写死的位置是 `scada/src/scada_process.cpp` 408–411 行）。命令记录（`rtdb::CommandValue`）需要增加：

| 字段 | 语义 |
| --- | --- |
| `wfResult` | 0 未经五防（ISWFEXIST 为 0 或 WFINVALIDYK）、1 通过、2 不通过、3 五防不可用（超时、断线） |
| `wfRuleId` | 不通过时违反的 `CFGWFRULE.RULEID`，否则 0 |
| `operatorName`、`supervisorName` | 定长 UTF-8 文本（建议各 64 字节），写 `HTOPERATIONLOG.OPERATORNAME`、`SUPERVISORNAME` |
| `ticketId`、`ticketItem` | 票内遥控时的票号与项号，单项遥控为 0 |

scada 的规则：
- 五防闭锁投入（`WFLOCK`）时，`wfResult` 不是 1 且不是「免校验」，一律拒绝；
- 拒绝原因与规则提示写进 `HTOPERATIONLOG.OPERATIONMSG`；
- 操作人、监护人取命令里的，不再写死。

## 五、界面

只做到功能可用、版面简单，外观以后由界面分道统一：
- 操作票列表与编辑（新建、点图开票、从典型 / 预存票复制、删除）；
- 预演模式（逐项显示通过 / 不通过与违反的规则）；
- 执行页（当前项、人工确认、停止）；
- 遥控确认对话框里显示五防结果（不通过时显示规则提示）和操作人、监护人确认。

界面文字只写给运行和维护人员看（不出现表名、列名、开发说明）。

## 六、自检

1. 两种方式切换：
   - 一体化：合成 Lua 规则下允许、禁止各一例；
   - 独立装置：模拟五防机允许、禁止、超时、断线各一例。
2. 预演失败的票不能执行（`ISNEEDREHEARSEBEFOREEXE`=1）。
3. 执行中某项失败后停下，后续项不下发，票记为中止。
4. 完成与中止的票都归档到历史票。
5. 命令带五防结果、操作人、监护人进命令队列（scada 侧改动由性能分道自检）。

## 七、需要用户确认

1. `WFTYPE` 的取值，`RTCONTROL.WFINVALIDYK` 的含义。
2. `RULETYPE` 的含义，`WFEQUIPSN` 与设备的对应关系，`WFEXP` 的样例。
3. 独立五防装置用 `SYSINFOTABLE.WF*` 串口参数还是 `WFHOSTCFG`；厂家与规约资料。
4. 票项文件（`TICKETITEMFILEID`）存放在哪张表、什么格式；确认前票项存 `WFTICKETITEM` 是否可以。
5. `TICKETTYPE`、`EXECUTETYPE`、`OPERRESULT` 的取值。
