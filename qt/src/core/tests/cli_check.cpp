// arp_core_cli_check：命令行解析的自检。覆盖 --help、--version、长选项两种写法、--、用法错误。
// 返回 0 表示全部通过。支持 --help、--version。

#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "arp/core/cli.h"
#include "arp/core/build_info.h"
#include "arp/core/version.h"

namespace {

struct Tally {
    int passed;
    int failed;
};

void expect(Tally *tally, bool ok, const std::string &what) {
    if (ok) {
        ++tally->passed;
    } else {
        ++tally->failed;
        std::cerr << "FAIL: " << what << "\n";
    }
}

bool contains(const std::string &text, const std::string &piece) {
    return text.find(piece) != std::string::npos;
}

// 用一组参数模拟命令行。argv[0] 固定是程序名。字符串先全部存好，再取指针，避免迁移后指针失效。
struct Invocation {
    arp::core::CliAction action;
    int exitCode;
    std::string out;
    std::string err;
};

Invocation invoke(const std::vector<std::string> &args, std::vector<std::string> *keep,
                  arp::core::Cli *cli) {
    std::ostringstream out;
    std::ostringstream err;
    cli->setStreams(&out, &err);

    keep->clear();
    keep->push_back("arp_core_cli_check");
    for (std::size_t i = 0; i < args.size(); ++i) {
        keep->push_back(args[i]);
    }
    // 直接用 UTF-8 参数表解析，不经过进程命令行，自检的结果与被测进程怎么启动无关。
    Invocation result;
    result.exitCode = -1;
    result.action = cli->parse(*keep, &result.exitCode);
    result.out = out.str();
    result.err = err.str();
    return result;
}

const char kProgram[] = "arp_core_cli_check";
const char kUsage[] = "用法：arp_core_cli_check [选项]";

// Cli 不可复制，所以由调用方原地构造，再用这个函数声明选项。
void addStandardOptions(arp::core::Cli *cli) {
    cli->addOption("config", true, "配置文件");
    cli->addOption("check", false, "运行检查");
}

void runChecks(Tally *tally) {
    std::vector<std::string> keep;

    {
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        const Invocation r = invoke(std::vector<std::string>(1, "--help"), &keep, &cli);
        expect(tally, r.action == arp::core::CliAction::Exit && r.exitCode == 0,
               "--help 应退出并返回 0");
        expect(tally, contains(r.out, "用法：arp_core_cli_check"), "--help 输出到 stdout");
        expect(tally, contains(r.out, "--config <ARG>"), "--help 列出带值选项");
        expect(tally, r.err.empty(), "--help 不写 stderr");
    }
    {
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        const Invocation r = invoke(std::vector<std::string>(1, "--version"), &keep, &cli);
        expect(tally, r.action == arp::core::CliAction::Exit && r.exitCode == 0,
               "--version 应退出并返回 0");
        // 「程序名 版本」开头；有提交号时后面是「 (提交号)」。
        const std::string expected =
            std::string("arp_core_cli_check ") + arp::core::versionString();
        expect(tally,
               r.out.compare(0, expected.size(), expected) == 0 && r.out.size() > expected.size() &&
                   r.out[expected.size()] == (arp::core::buildCommit().empty() ? '\n' : ' '),
               "--version 输出「程序名 版本」，有提交号时带「 (提交号)」");
    }
    {
        // -v 同 --version；自检没有链 arp_build_stamp，没有编译时间那一行。
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        const Invocation shortForm = invoke(std::vector<std::string>(1, "-v"), &keep, &cli);
        const Invocation longForm = invoke(std::vector<std::string>(1, "--version"), &keep, &cli);
        expect(tally,
               shortForm.action == arp::core::CliAction::Exit && shortForm.exitCode == 0
                   && shortForm.out == longForm.out && shortForm.err.empty(),
               "-v 与 --version 输出相同、返回 0");
        arp::core::setBuildTime("2026-11-17 10:20:30");
        const Invocation stamped = invoke(std::vector<std::string>(1, "-v"), &keep, &cli);
        expect(tally, contains(stamped.out, "编译时间：2026-11-17 10:20:30\n"),
               "登记了编译时间时 -v 输出编译时间");
        arp::core::setBuildTime("");
        const Invocation help = invoke(std::vector<std::string>(1, "--help"), &keep, &cli);
        expect(tally, contains(help.out, "-v, --version"), "--help 列出 -v");
    }
    {
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        std::vector<std::string> args;
        args.push_back("--config");
        args.push_back("a.ini");
        args.push_back("--check");
        const Invocation r = invoke(args, &keep, &cli);
        expect(tally, r.action == arp::core::CliAction::Run, "长选项两种写法都应继续运行");
        expect(tally, cli.value("config") == "a.ini", "--config value 取到值");
        expect(tally, cli.has("check"), "无值选项出现过");
        expect(tally, !cli.has("missing"), "没出现的选项 has 为假");
    }
    {
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        const Invocation r = invoke(std::vector<std::string>(1, "--config=b.ini"), &keep, &cli);
        expect(tally, r.action == arp::core::CliAction::Run, "--name=value 应继续运行");
        expect(tally, cli.value("config") == "b.ini", "--config=value 取到值");
    }
    {
        // GNU 约定：带值选项取下一个参数，即使它以 -- 开头。
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        std::vector<std::string> args;
        args.push_back("--config");
        args.push_back("--check");
        const Invocation r = invoke(args, &keep, &cli);
        expect(tally, r.action == arp::core::CliAction::Run, "--config 后面跟 --check 仍是值");
        expect(tally, cli.value("config") == "--check", "值就是 --check 字符串");
        expect(tally, !cli.has("check"), "值不被当成选项");
    }
    {
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        const Invocation r = invoke(std::vector<std::string>(1, "--bogus"), &keep, &cli);
        expect(tally, r.action == arp::core::CliAction::Exit && r.exitCode == arp::core::kExitUsage,
               "未知选项返回用法错误码 2");
        expect(tally, contains(r.err, "arp_core_cli_check: 无法识别的选项 '--bogus'"),
               "未知选项的错误格式是「程序名: 内容」");
        expect(tally, contains(r.err, "--help"), "用法错误后提示 --help");
        expect(tally, r.out.empty(), "用法错误不写 stdout");
    }
    {
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        const Invocation r = invoke(std::vector<std::string>(1, "--config"), &keep, &cli);
        expect(tally, r.exitCode == arp::core::kExitUsage && contains(r.err, "需要一个值"),
               "缺值报用法错误");
    }
    {
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        const Invocation r = invoke(std::vector<std::string>(1, "--check=1"), &keep, &cli);
        expect(tally, r.exitCode == arp::core::kExitUsage && contains(r.err, "不带值"),
               "无值选项带了值报用法错误");
    }
    {
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        const Invocation r = invoke(std::vector<std::string>(1, "-x"), &keep, &cli);
        expect(tally, r.exitCode == arp::core::kExitUsage && contains(r.err, "'-x'"),
               "单个短横线按未知选项报错");
    }
    {
        // "--" 之后全部是非选项，即使以 -- 开头。
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        std::vector<std::string> args;
        args.push_back("--");
        args.push_back("--check");
        args.push_back("x");
        const Invocation r = invoke(args, &keep, &cli);
        expect(tally, r.action == arp::core::CliAction::Run, "-- 之后仍然是运行");
        expect(tally, !cli.has("check"), "-- 之后的 --check 不是选项");
        expect(tally,
               cli.positional().size() == 2 && cli.positional()[0] == "--check" &&
                   cli.positional()[1] == "x",
               "-- 之后的参数按顺序进入 positional");
    }
    {
        // 非选项参数与选项混排。
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        std::vector<std::string> args;
        args.push_back("x");
        args.push_back("--check");
        args.push_back("y");
        const Invocation r = invoke(args, &keep, &cli);
        expect(tally, r.action == arp::core::CliAction::Run && cli.has("check"),
               "选项与非选项混排");
        expect(tally,
               cli.positional().size() == 2 && cli.positional()[0] == "x" &&
                   cli.positional()[1] == "y",
               "非选项参数保持顺序");
    }
    {
        // 单独的 "-" 是非选项（常用来表示标准输入）。
        arp::core::Cli cli(kProgram, kUsage);
        addStandardOptions(&cli);
        const Invocation r = invoke(std::vector<std::string>(1, "-"), &keep, &cli);
        expect(tally,
               r.action == arp::core::CliAction::Run && cli.positional().size() == 1 &&
                   cli.positional()[0] == "-",
               "单独的 - 是非选项");
    }
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::Cli cli(kProgram, kUsage);
    addStandardOptions(&cli);
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    Tally tally = {0, 0};
    runChecks(&tally);
    std::cout << "arp_core_cli_check: 通过 " << tally.passed << " 项，失败 " << tally.failed
              << " 项\n";
    return tally.failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
