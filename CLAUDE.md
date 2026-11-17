# arp3000 工作规则

arp3000 是 NS3000-S V2.01beta 厂站 SCADA 的 Qt 5 / C++11 重写。现在按**产品**做，不再做演示：真实数据路径、真实通讯、产品可执行文件。分道和里程碑见 [docs/ROADMAP.md](docs/ROADMAP.md)。

## 硬约束

- **表和列只来自** `db/ghlxagc-scada/source/oracle_structure.sql`。不新建表，不新造列，不建外键。内存结构的字段名与原列一致。导出缺口（如 `ALARMSCHEME`）只记录，不编列。
- **C++11**：不用 `std::make_unique`、`std::optional`、`std::variant`、`std::string_view`、结构化绑定、泛型 lambda。`unique_ptr` 用 `reset(new T)`。Linux g++ 上是严格 C++11；MSVC 最低只有 C++14，版本守卫在 MSVC 上只拒绝 C++17+，但写法仍守 C++11。
- **Qt 5 Widgets**，不用 Qt 6。可用模块：Core、Gui、Widgets、Sql、Network、SerialPort、Test、PrintSupport（报表与告警打印，用户 2026-11-13 放开）。
- **界面文字**：中文写在 `tr()` / `QCoreApplication::translate` 里做源串，不写死在无法抽取的包装里。不给文字控件设固定宽度。
- **界面只写给运行和维护人员看的话**（用户要求）：标签、提示、说明、状态栏、对话框里不出现表名和列名（`SYSINFOTABLE`、`HTDAYSTORE.SIGTYPE` 之类）、「见 README」、「推断」「待现场确认」「待接入」、开发阶段、实现方式（「不新建任务表」「版本通道」）这类开发说明。这些写进代码注释、模块 README 或 docs。界面上用业务名称（「系统参数」「历史登记」）。命令行程序的帮助与错误输出、自检输出不受此限。导入工具（列映射页、校验结论）面向配置人员，可以写库的列名（用户 2026-11-17 同意）。
- **口令**只从环境变量 `ARP_DB_PASSWORD` 读。仓库、ini、命令行示例、界面默认值里都不出现口令、主机地址、节点 IP、现场站名。
- **不写本机路径**进仓库。本机路径只通过环境变量给（见下）。
- 跨平台：Windows MSVC 与 Linux g++ 都要能编。GCC 专用警告参数用 `"$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>"` 这样的生成器表达式；不要用 `gmtime_r`、`__attribute__` 这类单平台接口而不加分支。

## 编码原则与参考规范

三大原则：**可读性、一致性、可维护性**。规则冲突时的优先级：与所在模块现有写法一致 > 本文件 > 外部规范。

- **基线是 Google C++ Style Guide**：头文件自包含、守卫、include 顺序、能前置声明就不 include；单参数构造函数写 `explicit`，覆盖写 `override`，禁止拷贝写 `= delete`；用 `nullptr`，不用宏常量；整数宽度要对得上数据库列时用 `qint64`/`<cstdint>`；不让异常跨过模块边界；函数过长（约 40 行以上）先考虑拆分。
- **有意偏离 Google 的地方**（因为整套代码基于 Qt，与 Qt API 保持一致）：函数和方法用 `camelCase`，成员变量用 `m_camelCase`，缩进 4 空格，行宽 100，允许 Qt 容器、`QString`、信号槽。
- **命令行程序遵循 GNU Coding Standards 的约定**：产品程序和自检程序都支持 `--help`（输出到 stdout，返回 0）和 `--version`；长选项写成 `--xxx-yyy`；错误信息写到 stderr，格式为 `程序名: 内容`，有文件位置时为 `程序名: 文件:行: 内容`；成功返回 0，失败返回非 0。
- **格式化**：仓库根的 `.clang-format`（基于 Google，按上面的偏离调整）。只格式化自己改动的行（`git clang-format`），不整文件重排别人的代码。

## 字符编码

- 源码、脚本、SQL、文档、`.ts`：**UTF-8 无 BOM、LF 换行**（`.bat` 用 CRLF）。目前仓库的文本文件全部满足，保持住。
- 程序内部文本一律 UTF-8：Qt 代码用 `QString`，与字节互转只用 `QString::fromUtf8` / `toUtf8`；非 Qt 代码（C ABI、纯 C++ 库）用 `std::string` 装 UTF-8。
- 跨平台转换**只在系统边界做，并且只走一个公共工具**：`arp_core` 的 `arp/core/text.h`。它用 C++11 标准库 `<codecvt>`/`<locale>` 的 `std::wstring_convert` 做 UTF-8 与宽字符互转（Windows 上 `wchar_t` 是 UTF-16，用 `codecvt_utf8_utf16<wchar_t>`；Linux 上是 UTF-32，用 `codecvt_utf8<wchar_t>`），并负责把 Windows 控制台输出设成 UTF-8。
- 其他地方不要用 `fromLocal8Bit` / `toLocal8Bit`、`QTextCodec::setCodecForLocale`、`MultiByteToWideChar`。命令行参数在 Qt 程序里用 `QCoreApplication::arguments()`。
- Qt 5 的 `QTextStream` 缺省按本地编码（中文 Windows 上是 GBK），读写文本文件和控制台输出时必须 `setCodec("UTF-8")`。
- 数据库连接字符集用 UTF-8（MySQL `utf8mb4`；Oracle、达梦按驱动设 UTF-8 客户端字符集）；C ABI 上的文本是 UTF-8（`arp_db_api.h` 已规定）。

## 代码结构与命名规范

验收按这一节逐条检查。新写和改动的代码必须符合；旧代码里不符合的，等本分道的「规范化整理」任务统一改，不要在功能任务里顺手大面积改名。

**目录**（每个模块）：
- `CMakeLists.txt`、`README.md`（模块用途、对应的表、目标清单）。
- `include/arp/<模块>/`：对外头文件，别的模块只 `#include "arp/<模块>/xxx.h"`。
- `src/`：实现和内部头文件。`tests/`：自检程序。`demo/`：演示程序（只在 `ARP_BUILD_DEMOS` 下编）。
- 文件名全小写下划线（`snake_case.h/.cpp`），一个主要类一对文件，文件名是类名的 snake_case（`WiringScene` → `wiring_scene.h`）。

**命名**：
- 命名空间 `arp::<模块>`，模块名与目录名一致（`arp::front`、`arp::rtdb`、`arp::ui`）。不放全局命名空间，不另起 `draw_style`、`run_palette` 之类顶层命名空间。
- 类型（类、结构、枚举、typedef）`PascalCase`；函数、方法、局部变量、参数 `camelCase`。
- **不重复 arp 前缀**：命名空间 `arp::` 和目录 `arp/<模块>/` 已经表明归属，C++ 类型名和文件名不再加 `Arp` / `arp_`（`arp::db::Database`，不写 `arp::db::ArpDb`；`include/arp/db/database.h`，不写 `arp_db.h`）。只在没有命名空间的层面保留前缀：CMake 目标 `arp_*`（目标名全局平铺，也是可执行文件名）、宏和头文件守卫 `ARP_*`、C ABI 的类型和函数（`ArpDbApi`、`arp_db_*`）。表名本身带 ARP 的（`ARPSET`）按表名走。
- 成员变量 `m_camelCase`；结构体里的公开数据字段不加前缀。
- **对应数据库列的字段保持原列名大写**（`YXSIGNALID`、`CURRENTTIMETAG`），不改写成 camelCase。
- 常量 `kPascalCase`（`static const` / `constexpr`）。枚举优先 `enum class Xxx { Aaa, Bbb }`；要按整数存进数据库列的用普通 `enum`，值带类型名前缀（`RoleMaster`）。
- 宏 `ARP_<模块>_<名字>`，尽量不用宏。
- 头文件守卫 `ARP_<模块>_<文件名>_H`，不用 `#pragma once`。
- Qt 信号、槽 `camelCase`；槽不加 `on` 前缀以外的花样，界面事件槽用 `onXxx`。

**CMake 目标**：
- 库 `arp_<模块>`；产品程序 `arp_<名字>`（`arp_client`、`arp_front`、`arp_rtdbmng`、`arp_launcher`）。模块里有与模块同名的产品程序时，库名加后缀说明它是什么：缺省 `arp_<模块>_core`，确有更贴切的名字可以用（如 `arp_front_io`）。
- 自检程序 `arp_<模块>_<内容>_check`，ctest 名 `<模块>_<内容>`；演示程序 `arp_<模块>_demo`。所有目标都以 `arp_` 开头。

**Python 脚本**（`db/**/tools/`、`qt/tools/`）：按 PEP 8，函数和变量用 `snake_case`；文件读写显式 `encoding='utf-8'`；支持 `--help`、`--version`。

**代码组织**：
- `#include` 顺序：本文件对应头文件、本项目头文件、Qt、标准库，组间空一行。
- 头文件里不写 `using namespace`；能前置声明的不 include。
- 注释和 `tr()` 源串用中文；注释讲清「为什么」，对应哪张表哪一列。
- 不留死代码、注释掉的代码、调试输出。
- **连库只走 arp_db**（`arp::db::Database`），不直接用 QtSql。SQL 写标准写法：标识符用双引号，字符串用单引号（MySQL 的驱动把会话设成 ANSI_QUOTES）。各库写法不同的地方（日期参数、读日期列、分页、IN 上限）只用 `arp/db/sql_dialect.h` 的 `SqlDialect`（`db.dialect()`），模块里不再按 `driver()` 的名字自己分支（用户 2026-11-17 要求：以后扩展不同数据库走统一接口）。

## 构建与验证（Windows 本机）

先在 shell 里设两个变量（值只在本机给，不提交）：

```bat
set ARP_QT_DIR=<Qt 5 msvc2019_64 前缀>
set ARP_VCVARS=<vcvars64.bat 完整路径>
```

整树配置并构建（缺省构建目录 `qt\build-msvc`，已被 gitignore）：

```bat
qt\tools\build-msvc.bat
qt\tools\build-msvc.bat qt\build-msvc arp_front_io arp_front_loopback_check
```

运行程序（自动把 Qt bin 放进 PATH；无界面自检先 `set QT_QPA_PLATFORM=offscreen`）：

```bat
qt\tools\run-msvc.bat qt\build-msvc\src\front\arp_front_loopback_check.exe
```

总是从 `qt/` 顶层配置构建，不要单独 `cmake -S src/xxx`（单独配置拿不到全树的 `/utf-8` 等设置）。

提交前用本机 g++ 跑一下自己模块的语法检查：`python qt/tools/gcc-check.py <模块>`（需要 `ARP_GCC`，见 `qt/BUILD.md`）。MSVC 查不出 `-Wreorder` 这类问题，CI 的 Linux 作业会因此失败。平台条件编译（`#if defined(_WIN32)`、`Q_OS_WIN` 等）的两侧都要自己读一遍：gcc-check 只看得到 Windows 一侧，Linux 分支的未用变量、未用函数之类只能靠读代码和 CI 的 Linux 作业发现。

## 分道协作

- **不要起子代理。** 每条分道的全部任务都由该分道的常驻代理自己完成，不委派给新的代理（用户要求，避免缓存和费用浪费）。
- **例外一：界面分道 L6。** 用户允许主线另开一路 Opus 子代理协助界面开发，分支 `lane/l6-ui`。它同样常驻、复用，它自己也不再起子代理。
- **例外二：注释与文档同步用 Haiku 5.5 子代理**（用户 2026-11-17）。主线改完代码后，把要同步的文件和改动事实写清楚交给它；它只改注释和文档，不改代码、不提交，主线审过再提交。
- **界面与显示由 Opus 设计和实现**：配色、版面、图元画法、观感验收归 Opus，规范见 `docs/ui/sld-style.md`、`docs/ui/studio-frame.md`；分道不改这些，只做非视觉部分。
- 每条分道只改自己拥有的目录（见 ROADMAP）。需要别的分道的接口时，先在自己目录里定义最小接口或适配层，并在报告里写明需要对方提供什么，不要直接改对方目录。
- `qt/CMakeLists.txt` 归工程化分道。其他分道只允许**追加**自己新目录的 `if(EXISTS ...) add_subdirectory(...) endif()` 块。
- 基线分支是 `lane/l6-ui`（用户指定），`main` 与它保持一致；每个任务开始前先 `git merge lane/l6-ui`，拿到已验收的别人的工作。`product/integration` 已删（2026-11-17）。
- **改公共接口（别的模块在用的头文件、函数签名、库名）时**，要么在同一个提交里把全部调用方一起改掉，要么保留旧接口至少一个版本并标注过时；报告里写明影响了哪些模块。其他分道的分支可能是在你改之前开的，单改一边会让集成分支编译失败。
- 在自己的分支上提交，提交说明一句话讲清改了什么。分道不 push，不改 `main` 和 `lane/l6-ui`；合入基线、推送由主线做。
- **不要用 `git stash`**：所有工作树共用一个 stash，别的分道 pop/drop 会拿错条目。半成品用临时 WIP 提交或 `git diff > 文件` 保存。
- 新功能要带可自动运行的自检（独立可执行文件或 `--check`，返回 0 表示通过），并在报告里贴出实际运行输出。没跑过的不要说通过。

## 自检注册

顶层有 `ARP_BUILD_TESTS`（缺省 ON）并已 `enable_testing()`。各分道在自己模块的 `CMakeLists.txt` 里：自检目标用 `if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)` 包起来，并 `add_test(NAME <模块>_<名字> COMMAND <目标> [参数])`。有界面的自检用 `--check` 且必须自己退出，不能停在事件循环里。无界面自检缺省用 `offscreen` 平台；Windows 上 `offscreen` 没有字库，需要量测文字或截图的自检在 `WIN32` 下用 `windows` 平台（ctest 的 `ENVIRONMENT` 里设）。

**自检隔离**：多个 worktree 会在同一台机器上同时跑 ctest。自检用到的机器级资源——共享内存段和信号量的实例名、TCP/UDP 端口、本地套接字名、临时文件和目录——每次运行都必须唯一（实例名带进程号和随机后缀，端口用 0 让系统分配或随机选取后重试，文件用 `QTemporaryDir`），不允许写死。自检结束时释放这些资源，异常退出也不能影响下一次运行。
