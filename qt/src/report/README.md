# arp_report 报表

报表的设计（编辑）与运行：日报、月报、年报，单元格可以是文字、数值、公式、信号（取历史）和时间。
设计存进配置库，运行时读历史库算出数值，可导出。数据库只经 `arp::db::Database`（`qt/src/operate/db`）读写，
全部用绑定参数；口令只从环境变量 `ARP_DB_PASSWORD` 读（由 ini 的 `password_env` 指定）。

## 目录

- `include/arp/report/`：对外头文件，别的模块用 `#include "arp/report/xxx.h"`。
- `src/`：实现（`db_values.h` 是内部工具）。`tests/`：自检。`demo/`：演示程序，只在 `ARP_BUILD_DEMOS` 下编。

外观：零 QSS，跟随 `arp_ui` 的共享调色板、`CommandButton` 角色、`StatusColors`、`TextRoles` 和 `Icons`，不自定颜色。

## 目标

| 目标 | 类别 | 说明 |
|------|------|------|
| `arp_report` | 库 | 文档、公式、存取、运行、导出、报表页 `ReportPage`。链 `arp_ui`、`arp_db`、`arp_operate_hmi` |
| `arp_report_demo` | 演示 | `arp_report_demo [--db-config <ini>]`，独立窗口打开报表页 |
| `arp_report_formula_check` | 自检 | ctest `report_formula` |
| `arp_report_store_check` | 自检 | ctest `report_store` |

## 对应的表

| 表 | 用法 |
|----|------|
| `REPORTINFOU` | 报表定义，读写。本模块写 `REPORTID`、`REPORTNAME`、`REPORTTYPE`、`ROWDATA`、`COLDATA`、`ROWQUERY`、`COLQUERY`；其余列（`SITEID`、`BASEDATE`、`OFFSETTIME`、`ROWCAPTION`、`COLCAPTION`、`ISQUERYSHOW`、`ISAUTOPRINT`、`PRINTTIME`、`PRINTCOPIES`、`REFRESHSEQCOL`）读出时的原值原样写回，空值仍为空 |
| `CELLINFOU` | 单元格，读写。本模块不解释的 `CELLVALUE`、`BAYID`、`EQUIPID`、`UP`、`LOW`、`ADDID` 原样写回 |
| `RPTTIMECELLU` | 时间单元格，读写 |
| `REPORTINFO`、`CELLINFO`、`RPTTIMECELL` | 旧表，只读：U 表里没有的报表从这里读入，保存时以原编号写进 U 表；删除报表时一起删 |
| `REPORTINFO1`、`REPORTMODEL` | 用途没有查证，不读不写 |

编号：三张 U 表都没有主键约束。新报表的 `REPORTID` 取 `REPORTINFOU`、`REPORTINFO` 的最大值加一；新单元格的 `CELLID`、新时间单元格的 `TIMECELLID` 取各自表的最大值加一，全表唯一。读入时同一编号有两行的，保存时第二行换新号。

保存：先校验，`REPORTNAME` 为空或超过 480 字节（`VARCHAR2(480)`）、`COMMENT1` 超过 50 个字符（`NVARCHAR2(50)`）、`SIGNALNAME`/`BAYNAME`/`EQUIPNAME` 超过 80 个字符时一行都不写。`arp_db` 没有事务接口，保存不是原子的，所以按行比对：已有的行 UPDATE、新行 INSERT、去掉的行 DELETE，中途失败时每一行要么是旧内容要么是新内容。空的文本单元格不写。

## 单元格

| 类别 | `CELLTYPE` | 存放 |
|------|-----------|------|
| 文本 | 0 | `COMMENT1` |
| 公式 | 1 | `COMMENT1`，以 `=` 开头 |
| 信号 | 2 | `LINKID`（`HTDAYSTORE.ID`）、`SIGNALID`、`SIGTYPE`、`VALUETYPE`、`SIGNALNAME`、`BAYNAME`、`EQUIPNAME`、`XIAOSHUWEI`（小数位，空时取库默认 1，0 表示整数） |
| 时间 | 3 | 存 `RPTTIMECELLU`（`CELLROW`、`CELLCOL`、`OFFSETTIME`），不写 `CELLINFOU`；读入时 `CELLINFOU` 里 `CELLTYPE=3` 的行也认作时间单元格，保存后转到 `RPTTIMECELLU` |
| 数值 | 4 | `COMMENT1` |

报表周期 `REPORTTYPE`：1 日报、2 月报、3 年报。时间轴：`ROWQUERY=1` 横向，`COLQUERY=1` 纵向。运行时缺数显示 `*`。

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
| `arp_report_store_check` | `report_store` | 临时 SQLite 库上的存取：新建、读回、按行同步、`RPTTIMECELLU`、不解释的列原样保留（含 NULL）、超长拒绝且库不变、另存为、清单、旧表读入、坏行处理、删除。参数：`<arp_db_sqlite> <01_schema.sql>` |
