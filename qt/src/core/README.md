# 公共库 arp_core（core）

命名空间 `arp::core`，对外头文件在 `include/arp/core/`。只依赖 C++11 标准库，不依赖 Qt，所有模块都可以链它。

用途：

- 系统边界上的编码转换。程序内部文本一律 UTF-8；只有调用 Windows 宽字符 API 或与其他系统交换宽字符时才经过 `text.h`（见 `qt/BUILD.md` 的「编码与规范」）。
- 命令行约定。产品程序和自检程序都用 `cli.h` 处理 `--help`、`--version`、长选项与用法错误。

## 结构

| 文件 | 作用 |
| --- | --- |
| `include/arp/core/text.h` | `utf8ToWide`、`wideToUtf8`：UTF-8 与宽字符互转，非法输入返回 `false`，不抛异常；`setupConsoleUtf8`：Windows 控制台设为 UTF-8。 |
| `include/arp/core/cli.h` | `arp::core::Cli`：GNU 约定的命令行解析；返回码常量 `kExitOk`、`kExitFailure`、`kExitUsage`。 |
| `src/text.cpp` | 用 `std::wstring_convert` 实现。Windows 用 `codecvt_utf8_utf16<wchar_t>`，其他平台用 `codecvt_utf8<wchar_t>`。宽字符的合法性（代理项、码位上界）在两个平台上用同一套规则检查。 |
| `src/cli.cpp` | 解析实现。`--name value` 与 `--name=value` 都支持；带值选项取下一个参数，即使它以 `--` 开头。 |
| `tests/text_check.cpp` | 自检 `arp_core_text_check`。 |
| `tests/cli_check.cpp` | 自检 `arp_core_cli_check`。 |

## 目标

| 目标 | 类型 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_core` | 静态库 | — | 上面的两个头文件对应的实现 |
| `arp_core_text_check` | 自检 | `core_text` | 中文、BMP 之外的字符、空串、非法 UTF-8、孤立代理项 |
| `arp_core_cli_check` | 自检 | `core_cli` | `--help`、`--version`、两种长选项写法、`--`、用法错误、短横线选项 |

自检在 `ARP_BUILD_TESTS`（缺省 ON）时编入。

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
