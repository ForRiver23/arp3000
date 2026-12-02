# 公共库 arp_core（core）

命名空间 `arp::core`，对外头文件在 `include/arp/core/`。`arp_core` 只依赖 C++11 标准库和系统接口，不依赖 Qt，所有模块都可以链它。另有 `arp_core_runtime`，依赖 Qt5::Core，只给产品程序和 `arp_launcher` 用（运行日志、按大小轮换的文件、日志目录规则）。

用途：

- 系统边界上的编码转换。程序内部文本一律 UTF-8；只有调用 Windows 宽字符 API 或与其他系统交换宽字符时才经过 `text.h`（见 `qt/BUILD.md` 的「编码与规范」）。
- 命令行约定。产品程序和自检程序都用 `cli.h` 处理 `--help`、`--version`、长选项与用法错误。
- 崩溃报告与运行日志。产品程序崩溃时留下报告，运行日志按大小轮换（见下文「崩溃报告与运行日志」）。

## 结构

| 文件 | 作用 |
| --- | --- |
| `include/arp/core/text.h` | `utf8ToWide`、`wideToUtf8`：UTF-8 与宽字符互转，非法输入返回 `false`，不抛异常；`setupConsoleUtf8`：Windows 控制台设为 UTF-8。 |
| `include/arp/core/cli.h` | `arp::core::Cli`：GNU 约定的命令行解析；返回码常量 `kExitOk`、`kExitFailure`、`kExitUsage`。 |
| `include/arp/core/build_info.h`、`src/build_info.cpp` | 版本说明 `versionText`：程序名、版本、提交号、编译时间；编译时间由 `qt/cmake/build_stamp.cmake` 生成的源文件登记。 |
| `include/arp/core/crash_report.h`、`src/crash_report.cpp` | `installCrashReport`：装上崩溃处理，Windows 写 minidump，Linux 写文本（信号、出错地址或发送方进程、版本、时间、调用栈）。 |
| `include/arp/core/stop_signal.h`、`src/stop_signal.cpp` | `installStopHandler`：守护进程的退出请求（SIGINT、SIGTERM，Windows 上另接控制台的 Ctrl+C、Ctrl+Break、关闭、注销、关机），收到时调回调置停止标志。arp_rtdbmng、arp_scada、arp_rtcalc、arp_hisstore 共用，原先各个 main 各写一份。 |
| `include/arp/core/binary_codec.h`、`src/binary_codec.cpp` | `BinaryWriter` / `BinaryReader`：大端紧凑二进制编解码与严格长度/边界检查（`arp_core_runtime`）。 |
| `include/arp/core/sealed_blob.h`、`src/sealed_blob.cpp` | `sealBlob` / `unsealBlob`：zlib 压缩 + HKDF-SHA256 + RFC 8439 ChaCha20 + Encrypt-then-MAC HMAC-SHA256 不可读防篡改二进制封装与防降级校验（`arp_core_runtime`）。 |
| `include/arp/core/rotating_file.h`、`src/rotating_file.cpp` | `RotatingFile`：按大小轮换的追加写文件。 |
| `include/arp/core/product_runtime.h`、`src/product_runtime.cpp` | 依赖 Qt5::Core。日志目录规则、运行日志（接管 Qt 消息输出）、崩溃报告目录与清理，`startProductRuntime()`。 |
| `src/text.cpp` | 用 `std::wstring_convert` 实现。Windows 用 `codecvt_utf8_utf16<wchar_t>`，其他平台用 `codecvt_utf8<wchar_t>`。宽字符的合法性（代理项、码位上界）在两个平台上用同一套规则检查。 |
| `src/cli.cpp` | 解析实现。`--name value` 与 `--name=value` 都支持；带值选项取下一个参数，即使它以 `--` 开头。 |
| `tests/text_check.cpp` | 自检 `arp_core_text_check`。 |
| `tests/cli_check.cpp` | 自检 `arp_core_cli_check`。 |
| `tests/runtime_check.cpp` | 自检 `arp_core_runtime_check`：轮换、运行日志、四种崩溃、报告清理、日志目录规则。 |

## 目标

| 目标 | 类型 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_core` | 静态库 | — | `text.h`、`cli.h`、`build_info.h`、`crash_report.h`、`stop_signal.h` 的实现，不依赖 Qt |
| `arp_core_text_check` | 自检 | `core_text` | 中文、BMP 之外的字符、空串、非法 UTF-8、孤立代理项 |
| `arp_core_cli_check` | 自检 | `core_cli` | `--help`、`--version`、两种长选项写法、`--`、用法错误、短横线选项 |
| `arp_core_runtime` | 静态库 | — | `rotating_file.h`、`product_runtime.h` 的实现，依赖 Qt5::Core |
| `arp_core_runtime_check` | 自检 | `core_runtime` | 轮换、运行日志、四种崩溃（访问违例、abort、未捕获的异常、qFatal，各自检查报告）、清理、目录规则 |
| `arp_core_sealed_blob_check` | 自检 | `core_sealed_blob` | RFC 8439 ChaCha20 测试向量、HKDF+Encrypt-then-MAC 防篡改/防降级与大端二进制编解码边界检查 |

自检在 `ARP_BUILD_TESTS`（缺省 ON）时编入。

## 崩溃报告与运行日志

产品程序链接 `arp_build_stamp`（`qt/cmake/products.cmake`），它在静态初始化时登记编译时间并调 `startProductRuntime()`，所以各产品程序的 `main` 不用改。自检和演示程序不链它。

- **日志目录**：环境变量 `ARP_LOG_DIR` 优先（`arp_launcher` 给子进程设成自己的日志目录）；否则可执行文件上一级有 `conf/` 时用 `conf/logs`；都没有（在构建树里运行）时不写文件，运行日志只走原来的输出，崩溃说明只写 stderr。
- **运行日志**：`<日志目录>/<程序>.run.log`，每行「时间 级别 进程号 内容」，级别是 debug、info、warning、critical、fatal。单份 5 MB，共 5 份（含正在写的一份）。
- **崩溃报告**：`<日志目录>/dumps/<程序>-<年月日>-<时分秒>-<进程号>`，Windows 是 `.dmp`，其他平台是 `.txt`。覆盖访问违例、除零、非法指令、abort（含 qFatal、未捕获的异常）。写完仍按崩溃退出；stderr 写一行「<程序>: 程序崩溃（…）」。
- **份数**：每个程序只留最近 5 份报告，启动时清理；别的程序的报告不动。
- **程序名**：可执行文件名去掉扩展名，字母、数字、下划线、短横线以外的字符换成 `_`。报告文件名和 `arp_launcher` 找报告用的是同一个名字。
- **轮换**（`RotatingFile`）：写之前发现超过上限，`<文件>` 依次改名为 `<文件>.1` … `<文件>.4`，最老的删掉，再新开 `<文件>`。运行日志和 `arp_launcher` 记录子进程输出的 `<进程名>.log` 都用它。

## 命令行约定

- `--help`、`--version` 输出到 stdout，返回 0。
- 用法错误（未知选项、缺值、无值选项带了值）输出到 stderr，格式为「程序名: 内容」，再提示用 `--help` 查看用法，返回 2。
- 运行失败返回 1。
- 只处理长选项。单独的 `-` 是非选项；其他单个短横线按未知选项报错。
- `--` 之后的参数全部是非选项。

## 用法

```cpp
arp::core::setupConsoleUtf8();                       // 只在 Windows 控制台有效
arp::core::Cli cli("arp_xxx", "arp_xxx 开发版", "用法：arp_xxx [选项]");
cli.addOption("config", true, "配置文件");
int exitCode = arp::core::kExitOk;
if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
    return exitCode;
}
std::string path = cli.value("config");
```

- `Cli` 不可复制，要原地构造。
- 在 Windows 上 `main` 的 argv 是本地代码页编码。需要 UTF-8 参数的 Qt 程序用 `QCoreApplication::arguments()`。
