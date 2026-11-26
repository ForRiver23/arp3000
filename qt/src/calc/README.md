# arp_calc 计算引擎

报表公式与计算量共用的一套计算引擎，内核是 Lua 5.4（`qt/third_party/lua`，目标 `arp_lua`，源码未改）。
公共函数库只写一份（Lua，`src/library_source.cpp`），报表的 Excel 写法先翻译成 Lua 再交给同一个引擎执行。

## 目标

| 目标 | 类别 | 说明 |
|------|------|------|
| `arp_calc` | 库 | 命名空间 `arp::calc`。只依赖 Qt Core 与 `arp_lua`，不依赖实时库、配置库 |
| `arp_calc_engine_check` | 自检 | ctest `calc_engine` |

## 对外接口（`include/arp/calc/`）

- `Value`：数、缺数（Missing）、错误（Error，带原因）、空白（Blank，只在区域里）、文字（Text，仅在 `Engine::setAllowTextResult(true)` 时返回，供报表公式使用）。
- `Engine`：沙箱。`compileLua`（表达式或语句块）、`compileExcel`（Excel 写法）、`execute`、`release`、`defineFunction`、`setPointSource`、`setAllowTextResult`、`memoryInUse`。一次编译，多次执行。不是线程安全的，一个线程一个引擎。
- `ExcelTranslator`：Excel 97 写法 → Lua，带回单元格与区域引用表，执行时由调用方按引用表传值。
- `PointSource`：取点接口（宿主实现），`readPoint(类型, 号) → 值、品质、是否可用`。品质位由宿主解释（例如 scada 用 `arp::scada::quality::blocksValue` 判断是否可用），本库不依赖实时库。
- `CalculationProgram`：计算量接口，见下文。

## 沙箱

| 项 | 规则 |
|----|------|
| 打开的库 | base、math、string、table。不开 io、os、package（没有 require）、debug、coroutine、utf8 |
| base 去掉的 | dofile、loadfile、print、collectgarbage、rawset、pcall、xpcall。pcall 会吞掉步数上限的错误，让死循环逃出上限，所以不给；脚本里的错误用缺数和 `ISERROR` 处理 |
| load | 换成只收文本的版本（模式 `t`），拒绝字节码；载入的代码也在沙箱里 |
| string 去掉的 | dump（产生字节码）；find、match、gmatch、gsub（模式匹配在 C 里回溯，步数上限管不到，构造的模式能让它长时间运行） |
| 只读 | math、string、table 和库表对脚本只读，字符串的元表对脚本隐藏；每个编译出的脚本有自己的全局表，写全局变量不影响别的脚本 |
| 步数上限 | 每 1000 条指令计一次，超过 `Limits::maxSteps`（缺省 100 万）停下并报错 |
| 内存上限 | 自定义分配器，超过 `Limits::maxMemoryBytes`（缺省 16 MB）时分配失败，报错后收回垃圾，引擎仍可用 |

## 函数库

- Excel 97 函数（约 66 个，报表公式与计算量共用）：
  - 统计与条件汇总：`SUM AVERAGE MAX MIN COUNT COUNTA COUNTBLANK PRODUCT MEDIAN STDEV VAR SUBTOTAL COUNTIF SUMIF SUMPRODUCT`（另有 `AVG` 同 `AVERAGE`）
  - 逻辑与信息：`IF AND OR NOT TRUE FALSE ISERROR ISNUMBER ISBLANK ISTEXT ERROR.TYPE`（另有 `ISMISSING`、`ERROR("原因")`）
  - 舍入与数学：`ROUND ROUNDUP ROUNDDOWN INT TRUNC CEILING FLOOR EVEN ODD ABS SIGN SQRT POWER MOD PI`
  - 指数、对数、三角与组合：`EXP LN LOG LOG10 SIN COS TAN ASIN ACOS ATAN ATAN2 RADIANS DEGREES FACT COMBIN`
  - 查找与引用：`VLOOKUP INDEX MATCH ROWS COLUMNS`
  - 文本（UTF-8 字符级，无模式匹配回溯）：`TEXT LEN LEFT RIGHT MID CONCATENATE TRIM`
- 运算函数（Excel 运算符翻译成它们，Lua 脚本也能用）：`ADD SUB MUL DIV POW NEG CONCAT EQ NE LT LE GT GE`；支持双引号文字字面量、`&` 拼接、`%` 百分号后缀与 `TRUE`/`FALSE` 常量。
- 语义与报表一致：
  - 任一参与运算的值缺数，结果缺数；错误优先于缺数；除数为零、`SQRT` 负数、`MOD` 除数为零是错误。
  - 统计函数跳过区域（和普通数组表）里的空白与文字；单个参数里的空白按缺数。`COUNT` 只数数。
  - 比较按量级取 1e-12 的相对容差，结果 1 或 0。
  - `ROUND` 按 Excel：半数远离零，先按 15 位有效数字规整（2.675 保留两位得 2.68），与报表显示的舍入一致。
  - `MOD` 结果与除数同号，不截成整数。
- Lua 写法里缺数参与 `+ - * / % ^ ..` 照样传播；用 `<`、`>` 直接比较缺数会报错（Lua 只认真假），请用 `GT`、`LT` 等函数。
- 错误对象只带代码，原因的文字在 C++ 一侧（`Engine::errorMessage`，可翻译）。

## 取点

`yc(号)`、`yx(号)`、`ym(号)`、`calc(号)`：遥测、遥信、遥脉、计算量。返回两个值：值和品质（`local v, q = yc(101)`）。找不到点时值是 `MISSING`、品质是 nil；宿主判为不可用时值是 `MISSING`、品质照给。

## Excel 写法

`ExcelTranslator` 把 `=SUM(A1:B3)*2` 翻成：

```lua
local C, R = ...
return __SCALAR(MUL(SUM(R[1]), 2.0))
```

单元格引用写成 `C[i]`、区域写成 `R[j]`，同一个单元格只传一次；运算符一律翻成函数调用；数字一律写成浮点，避免 Lua 整数运算回绕。不支持的 `IFERROR`、`SUMIFS`、`COUNTIFS`、`AVERAGEIFS` 和未知函数翻成返回错误的调用，所以 `ISERROR(FOO(1))` 仍是 1。语法错误（`=1+`）不编译，错误原因就是这个公式的值。

## 计算量

`CalculationProgram` 按 Lua 写法装入配置库三张表的行（由宿主读库后交给它）：

| 表 | 列 | 用法 |
|----|----|------|
| `FUNCTABLE` | `NAME`、`EXPRESSION`（BLOB，按 UTF-8 文本） | 公共函数：`EXPRESSION` 是 Lua 函数定义 `function(a, b) ... end`，以 `NAME` 为名，之后各计算量都能调用；不能与内置函数重名 |
| `RTCALCULATION` | `CALCID`、`EXPRESSION`（BLOB，按 UTF-8 文本） | 计算量：Lua 表达式（`yc(101) + yc(102)`）或语句块（用 `return` 给出结果） |
| `RTSCRIPTEXPRESSINFO` | `SCRIPTID`、`SCRIPTEXP` | 脚本：Lua 语句块 |

- 不读写 `MIDCODE`、`SCRIPTMIDCODE`、`EXPSHARE`、`SHAREMIDCODEUNIT`、`EXPSPLIT`、`SPLITMIDCODE`、`SHAREMIDCODEHMI`（原系统的中间码，格式未知），不新造列。
- **缺口**：NS3000 原有的表达式写法与 Lua 不同，现场库里的 `EXPRESSION` 不能直接按 Lua 求值。转换器要等用户给出现场样例后再写，现在只接受 Lua 写法。`FUNCTABLE.VARTYPE`、`DATATYPE`、`EXPLAIN` 和 `RTCALCULATION` 其余列的含义也待样例确认。
- 接进实时计算进程（scada 一侧）归性能分道：宿主建一个 `Engine`，实现 `PointSource` 接实时库（`calc(号)` 返回已算出的计算量），用 `CalculationProgram` 装入三张表，按周期调 `evaluateCalculation`，把结果写回计算量的断面；缺数与错误写成品质无效。

## 自检

`arp_calc_engine_check`（ctest `calc_engine`）：

- 沙箱逃逸都被拒：`os.execute`、`io.open`、`require`、`package`、`debug`、`load(string.dump(...))`、`load` 字节码、编译字节码、`dofile`、`loadfile`、`collectgarbage`、`print`、`pcall`、`rawset`、取字符串元表、`find`、`gsub`、`coroutine`；改内置表报错；一个脚本改全局 `SUM` 不影响别的脚本。
- 死循环（循环和无限尾调用）被步数上限停下；深递归报错不崩；内存超限（一次分配 64 MB、逐步长到超限）报错不崩，之后引擎照常可用、内存收回。
- 函数库逐项核对，取点的值、品质、缺数传播、比较报错、无结果、非有限数。
- Excel 翻译：区域里的空白、缺数、传进去的错误，引用去重，语法错，`IFERROR` 的提示。
- 函数表、计算量（表达式与语句块）、脚本、写错的计算量不登记、没登记的编号报错。
- 打印 10 万次求值的耗时（本机：Lua 表达式每次约 0.7 微秒，带区域的 Excel 公式每次约 6.5 微秒）。
