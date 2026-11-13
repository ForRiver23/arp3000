# arp_report

Qt 5 Widgets report editor and runner. Persistence uses existing `REPORTMODEL`, `REPORTINFO`, `REPORTINFOU`, `REPORTFILEINFO`, `REPORTFILEINFOU`, `CELLINFO`, `CELLINFOU`, `RPTTIMECELL`, `RPTTIMECELLU`, `WEBREPORT` only (no `para_*` tables). Database I/O is injected through `operate/db`; password is read only from environment variable `ARP_DB_PASSWORD`.

## 目录

- `include/arp/report/`：对外头文件，别的模块用 `#include "arp/report/xxx.h"`。
- `src/`：实现。`demo/`：演示程序 `arp_report_demo`，只在 `ARP_BUILD_DEMOS` 下编。

## 构建

从 `qt/` 顶层配置，目标 `arp_report`（库）、`arp_report_demo`（演示，需 `-DARP_BUILD_DEMOS=ON`）。

## Modes

| Mode | Purpose |
|------|---------|
| Edit | Daily / monthly / yearly design, time axis horizontal or vertical, signal area mapping, formula text |
| Run | Load history, evaluate formulas, show `*` for missing data, export and print |

## Mapping table (code constants → schema)

| Logical field | Table.column | Constant / note |
|---------------|--------------|-----------------|
| Report period | `REPORTINFOU.REPORTTYPE` | `kReportTypeDaily=1`, `kReportTypeMonthly=2`, `kReportTypeYearly=3` |
| Time axis horizontal | `REPORTINFOU.ROWQUERY=1` | `kTimeAxisHorizontal` |
| Time axis vertical | `REPORTINFOU.COLQUERY=1` | `kTimeAxisVertical` |
| Text cell | `CELLINFOU.CELLTYPE` | `kCellTypeText=0` |
| Formula cell | `CELLINFOU.CELLTYPE` + `COMMENT1` | `kCellTypeFormula=1`, text starts with `=` |
| Signal cell | `CELLINFOU.CELLTYPE`, `SIGNALID`, `SIGTYPE`, `VALUETYPE`, `LINKID` | `kCellTypeSignal=2` |
| Time label cell | `CELLINFOU.CELLTYPE` | `kCellTypeTimeLabel=3` |
| Analog history | `HTDAYSTORE.SIGTYPE=1`, `HTDAYSTORE.SIGID` | `kSigTypeAnalog` |
| Energy (kWh) history | `HTDAYSTORE.SIGTYPE=3` | `kSigTypePower` (view `POWERLINKVIEW`) |
| History stat column | `HTDAYSTORE_DATA.*` | `VALUETYPE` → `MAXVALUE`/`MINVALUE`/`AVGVALUE`/`SUMVALUE`/`CURVEVALUE` |
| Time offsets | `RPTTIMECELLU.OFFSETTIME` | paired with `CELLROW`/`CELLCOL` |
| Missing display | run-time only | `*` (`kMissingDisplay`) |

## 公式

Excel 97 风格的子集，写在单元格里以 `=` 开头，存 `CELLINFOU.COMMENT1`（`CELLTYPE=1`）。

- 运算符，优先级从高到低：负号、`^`、`* /`、`+ -`、比较 `= <> < > <= >=`（结果 1 或 0）。
- 引用：`A1`、`$A$1`；区域 `A1:B3` 只能作函数参数。
- 函数：`SUM` `AVERAGE` `MAX` `MIN` `COUNT` `IF` `AND` `OR` `NOT` `ISERROR` `ROUND` `ABS` `SQRT` `POWER` `MOD`。
- 取值：
  - 信号单元格取运行结果的原值（不经小数位舍入）；没有历史数据是缺数。
  - 文本、数值单元格的内容能解析成数字就是数字。
  - 直接引用空单元格或非数字文字得到缺数。区域里的空单元格和文字被统计函数跳过，与 Excel 一致。
- 缺数与错误：任一参与运算的值缺数，结果缺数；语法错、除数为零、循环引用是错误。两者运行时都显示 `*`，属性栏写出原因。`ISERROR` 对两者都为真，`IF(ISERROR(B2), 0, B2)` 可把缺数换成 0。
- `ROUND` 与显示的小数位都按 Excel 舍入：半数远离零，先按 15 位有效数字规整（2.675 保留两位得 2.68）。`MOD` 结果与除数同号，不截成整数。
- 每个公式单元格只算一次；循环引用（`A1=B1`、`B1=A1`）和超过 256 层的引用链得到错误，不会无限递归。

不支持（Excel 2007 以后）：

| 函数 | 替代写法 |
|------|----------|
| `IFERROR` | `IF(ISERROR(表达式), 替代值, 表达式)` |
| `SUMIFS` | 多段 `SUM`/`IF` 组合 |
| `COUNTIFS` | `COUNT` 加 `IF` 条件 |
| `AVERAGEIFS` | 辅助列再 `AVERAGE` |

## 自检

| 目标 | ctest 名 | 内容 |
|------|----------|------|
| `arp_report_formula_check` | `report_formula` | 公式引擎与整表求值：优先级与比较、文本数字、区域、缺数与错误、舍入、引用写法、循环引用与长引用链 |

## Library constraints

- Target: `arp_report`
- Links: `arp_ui`, `Qt5::Core`, `Qt5::Widgets`
- Strings: 用户可见文案的 `tr()` 源串为中文，公式函数名仍为英文
- 外观：零 QSS，用 `arp_ui` 的纸面调色板、`CommandButton` 角色、`StatusColors`、`TextRoles` 和 `Icons`
