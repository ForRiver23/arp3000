// 命令行小工具，遵循 GNU Coding Standards 的约定（CLAUDE.md「编码原则与参考规范」）：
//   --help、-v、--version 输出到 stdout 并返回 0（-v 是唯一的短选项，用户 2026-11-17 要求）；
//   长选项写成 --name；带值的写成 --name value 或 --name=value；
//   用法错误写到 stderr，格式为「程序名: 内容」，并提示用 --help 查看用法，返回 2；
//   返回码：0 成功，1 运行失败，2 用法错误。
// 只处理长选项。单个短横线的参数（除了单独的 "-"）按未知选项报错。
// 在 Windows 上 main 的 argv 是本地代码页编码；需要 UTF-8 参数时，Qt 程序用
// QCoreApplication::arguments()，其他程序用 wmain 配合 text.h 转换。

#ifndef ARP_CORE_CLI_H
#define ARP_CORE_CLI_H

#include "arp/core/export.h"

#include <iosfwd>
#include <map>
#include <string>
#include <vector>

namespace arp {
namespace core {

// 返回码约定。
const int kExitOk = 0;       // 成功
const int kExitFailure = 1;  // 运行失败
const int kExitUsage = 2;    // 用法错误

// 一个长选项的声明。name 不带前面的 "--"。
struct CliOption {
    std::string name;
    bool takesValue;  // 为 true 时需要 --name value 或 --name=value。
    std::string help;
};

// parse 的结果。Run 表示解析通过，可以继续运行；Exit 表示解析阶段已经输出完毕
// （--help、--version、用法错误），调用方应以 exitCode 返回。
enum class CliAction { Run, Exit };

class ARP_CORE_EXPORT Cli {
public:
    // program 是程序名：出现在错误信息「程序名: 内容」里，也是 --version 输出的开头。
    // usage 是 --help 开头的用法行，例如「用法：arp_xxx [选项]」。
    // -v、--version 输出 arp/core/build_info.h 的 versionText：「程序名 版本 (提交号)」，
    // 登记过编译时间的程序下一行是「编译时间：……」。
    Cli(const std::string &program, const std::string &usage);

    // 声明一个长选项。名字 help、version 由库占用，声明它们会被忽略。
    void addOption(const std::string &name, bool takesValue, const std::string &help);

    // 解析 argv[1..argc-1]。返回 Run 时 *exitCode 不动；返回 Exit 时 *exitCode 是要返回的值。
    // 每次调用都会清掉上一次的解析结果。
    // 参数先经 utf8Arguments 转成 UTF-8（Windows 上取宽字符命令行），再交给下面的重载解析。
    CliAction parse(int argc, char *argv[], int *exitCode);

    // 直接解析一组 UTF-8 参数。args[0] 是程序名，不参与解析；自检用它构造确定的参数表。
    CliAction parse(const std::vector<std::string> &args, int *exitCode);

    // 选项是否出现过（无值选项与带值选项都算）。
    bool has(const std::string &name) const;

    // 带值选项的值。没有出现或是无值选项时返回空串。
    std::string value(const std::string &name) const;

    // 非选项参数，按出现顺序。"--" 之后的全部参数都算非选项。
    const std::vector<std::string> &positional() const;

    // 把帮助文本写到 out，格式为用法行、选项表。
    void printHelp(std::ostream &out) const;

    // 换掉输出流，便于自检把输出收进字符串。传 nullptr 的参数保持原样。
    void setStreams(std::ostream *out, std::ostream *err);

private:
    Cli(const Cli &) = delete;
    Cli &operator=(const Cli &) = delete;

    const CliOption *findOption(const std::string &name) const;
    void writeUsageError(const std::string &message) const;

    std::string m_program;
    std::string m_usage;
    std::vector<CliOption> m_options;
    std::map<std::string, std::string> m_values;
    std::vector<std::string> m_positional;
    std::ostream *m_out;
    std::ostream *m_err;
};

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_CLI_H
