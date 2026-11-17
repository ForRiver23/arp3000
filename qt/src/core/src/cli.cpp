#include "arp/core/cli.h"

#include "arp/core/text.h"
#include "arp/core/build_info.h"
#include "arp/core/version.h"

#include <cstddef>
#include <iostream>
#include <ostream>
#include <string>

namespace arp {
namespace core {
namespace {

const char kHelpName[] = "help";
const char kVersionName[] = "version";

}  // namespace

Cli::Cli(const std::string &program, const std::string &usage)
    : m_program(program), m_usage(usage), m_out(&std::cout), m_err(&std::cerr) {}

void Cli::addOption(const std::string &name, bool takesValue, const std::string &help) {
    if (name == kHelpName || name == kVersionName) {
        return;  // 这两个由库自己处理。
    }
    CliOption option;
    option.name = name;
    option.takesValue = takesValue;
    option.help = help;
    m_options.push_back(option);
}

const CliOption *Cli::findOption(const std::string &name) const {
    for (std::size_t i = 0; i < m_options.size(); ++i) {
        if (m_options[i].name == name) {
            return &m_options[i];
        }
    }
    return nullptr;
}

void Cli::writeUsageError(const std::string &message) const {
    // GNU 约定：「程序名: 内容」，然后给出查看用法的提示。
    *m_err << m_program << ": " << message << "\n";
    *m_err << "用 '" << m_program << " --help' 查看用法。\n";
}

CliAction Cli::parse(int argc, char *argv[], int *exitCode) {
    return parse(utf8Arguments(argc, argv), exitCode);
}

CliAction Cli::parse(const std::vector<std::string> &args, int *exitCode) {
    m_values.clear();
    m_positional.clear();

    bool endOfOptions = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string &arg = args[i];

        if (endOfOptions || arg.empty() || arg[0] != '-' || arg == "-") {
            m_positional.push_back(arg);
            continue;
        }
        if (arg == "--") {
            endOfOptions = true;
            continue;
        }
        if (arg == "-v") {
            // 唯一的短选项：-v 同 --version（用户 2026-11-17 要求全部程序都认 -v）。
            *m_out << versionText(m_program);
            *exitCode = kExitOk;
            return CliAction::Exit;
        }
        if (arg.compare(0, 2, "--") != 0) {
            // 单个短横线：除 -v 外本库只有长选项，按未知选项报错。
            writeUsageError("无法识别的选项 '" + arg + "'");
            *exitCode = kExitUsage;
            return CliAction::Exit;
        }

        std::string name = arg.substr(2);
        std::string inlineValue;
        bool hasInline = false;
        const std::size_t equal = name.find('=');
        if (equal != std::string::npos) {
            inlineValue = name.substr(equal + 1);
            name = name.substr(0, equal);
            hasInline = true;
        }

        if (name == kHelpName) {
            if (hasInline) {
                writeUsageError("选项 '--help' 不带值");
                *exitCode = kExitUsage;
                return CliAction::Exit;
            }
            printHelp(*m_out);
            *exitCode = kExitOk;
            return CliAction::Exit;
        }
        if (name == kVersionName) {
            if (hasInline) {
                writeUsageError("选项 '--version' 不带值");
                *exitCode = kExitUsage;
                return CliAction::Exit;
            }
            // 「程序名 版本 (提交号)」，登记过编译时间时下一行是「编译时间：……」。
            *m_out << versionText(m_program);
            *exitCode = kExitOk;
            return CliAction::Exit;
        }

        const CliOption *option = findOption(name);
        if (option == nullptr) {
            writeUsageError("无法识别的选项 '--" + name + "'");
            *exitCode = kExitUsage;
            return CliAction::Exit;
        }
        if (!option->takesValue) {
            if (hasInline) {
                writeUsageError("选项 '--" + name + "' 不带值");
                *exitCode = kExitUsage;
                return CliAction::Exit;
            }
            m_values[name] = std::string();
            continue;
        }

        if (hasInline) {
            m_values[name] = inlineValue;
        } else if (i + 1 < args.size()) {
            // 与 GNU getopt 一致：带值选项总是取下一个参数，即使它以 -- 开头。
            ++i;
            m_values[name] = args[i];
        } else {
            writeUsageError("选项 '--" + name + "' 需要一个值");
            *exitCode = kExitUsage;
            return CliAction::Exit;
        }
    }
    return CliAction::Run;
}

bool Cli::has(const std::string &name) const { return m_values.find(name) != m_values.end(); }

std::string Cli::value(const std::string &name) const {
    const std::map<std::string, std::string>::const_iterator it = m_values.find(name);
    return it == m_values.end() ? std::string() : it->second;
}

const std::vector<std::string> &Cli::positional() const { return m_positional; }

void Cli::printHelp(std::ostream &out) const {
    out << m_usage << "\n";
    out << "选项：\n";

    // 左列：--name 或 --name <ARG>，用 ASCII 占位，保证对齐。
    std::vector<std::string> labels;
    labels.push_back("--help");
    labels.push_back("-v, --version");
    std::size_t width = labels[1].size();
    for (std::size_t i = 0; i < m_options.size(); ++i) {
        std::string label = "--" + m_options[i].name;
        if (m_options[i].takesValue) {
            label += " <ARG>";
        }
        if (label.size() > width) {
            width = label.size();
        }
        labels.push_back(label);
    }

    const std::string builtinHelp[] = {"显示本帮助并退出", "显示版本、提交号和编译时间并退出"};
    for (std::size_t i = 0; i < 2; ++i) {
        out << "  " << labels[i] << std::string(width - labels[i].size() + 2, ' ') << builtinHelp[i]
            << "\n";
    }
    for (std::size_t i = 0; i < m_options.size(); ++i) {
        const std::string &label = labels[i + 2];
        out << "  " << label << std::string(width - label.size() + 2, ' ') << m_options[i].help
            << "\n";
    }
}

void Cli::setStreams(std::ostream *out, std::ostream *err) {
    if (out != nullptr) {
        m_out = out;
    }
    if (err != nullptr) {
        m_err = err;
    }
}

}  // namespace core
}  // namespace arp
