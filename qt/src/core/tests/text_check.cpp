// arp_core_text_check：UTF-8 与宽字符互转的自检。覆盖中文、超出 BMP 的生僻字、空串、非法 UTF-8。
// 返回 0 表示全部通过。支持 --help、--version。

#include <iostream>
#include <string>

#include "arp/core/cli.h"
#include "arp/core/text.h"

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

// 合法 UTF-8 转宽字符，再转回来，两个方向都要一致。
void expectRoundTrip(Tally *tally, const std::string &utf8, const std::wstring &wide,
                     const std::string &what) {
    std::wstring decoded;
    std::string encoded;
    expect(tally, arp::core::utf8ToWide(utf8, &decoded) && decoded == wide,
           what + "：UTF-8 转宽字符");
    expect(tally, arp::core::wideToUtf8(wide, &encoded) && encoded == utf8,
           what + "：宽字符转 UTF-8");
}

void expectInvalidUtf8(Tally *tally, const std::string &bytes, const std::string &what) {
    std::wstring keep = L"keep";
    const bool ok = arp::core::utf8ToWide(bytes, &keep);
    expect(tally, !ok, what + "：应返回 false");
    expect(tally, keep == L"keep", what + "：失败时输出不被修改");
}

void runChecks(Tally *tally) {
    // 中文。源文件与编译选项都是 UTF-8（MSVC 加 /utf-8），窄、宽字符串写同样的字符。
    expectRoundTrip(tally, "\xE4\xB8\xAD\xE6\x96\x87\xE6\xB5\x8B\xE8\xAF\x95", L"中文测试", "中文");

    // 混合 ASCII 与中文。
    expectRoundTrip(tally, "arp3000 产品", L"arp3000 产品", "混合文本");

    // 超出 BMP 的生僻字 U+20000。Windows 上是两个 UTF-16 代理项，Linux 上是一个 UTF-32 元素。
    expectRoundTrip(tally, "\xF0\xA0\x80\x80", L"\U00020000", "BMP 之外的生僻字 U+20000");

    // 超出 BMP 的表情 U+1F600。
    expectRoundTrip(tally, "\xF0\x9F\x98\x80", L"\U0001F600", "BMP 之外的表情 U+1F600");

    // 空串。
    expectRoundTrip(tally, std::string(), std::wstring(), "空串");

    // 非法 UTF-8：应返回 false，不抛异常，输出保持不变。
    expectInvalidUtf8(tally, "\xC3\x28", "非法 UTF-8：续字节缺失");
    expectInvalidUtf8(tally, "\xFF", "非法 UTF-8：0xFF 不能出现");
    expectInvalidUtf8(tally, "\xE4\xB8", "非法 UTF-8：截断的三字节序列");
    expectInvalidUtf8(tally, "\xED\xA0\x80", "非法 UTF-8：编码的代理项 U+D800");
    expectInvalidUtf8(tally, "\xED\xB0\x80", "非法 UTF-8：编码的低代理项 U+DC00");
    // 截断：各种长度的首字节后面缺续字节。
    expectInvalidUtf8(tally, "\xC3", "非法 UTF-8：二字节序列只有首字节");
    expectInvalidUtf8(tally, "\xF0\xA0\x80", "非法 UTF-8：四字节序列缺最后一个续字节");
    expectInvalidUtf8(tally, "abc\xE4\xB8", "非法 UTF-8：文本末尾的截断序列");
    // 过长编码：同一个码位用了更多字节。
    expectInvalidUtf8(tally, "\xC0\x80", "非法 UTF-8：过长的 NUL（C0 80）");
    expectInvalidUtf8(tally, "\xE0\x80\x80", "非法 UTF-8：过长的三字节 NUL");
    expectInvalidUtf8(tally, "\xF0\x80\x80\x80", "非法 UTF-8：过长的四字节 NUL");
    // 超过 U+10FFFF。
    expectInvalidUtf8(tally, "\xF4\x90\x80\x80", "非法 UTF-8：U+110000");
    expectInvalidUtf8(tally, "\xF5\x80\x80\x80", "非法 UTF-8：首字节 F5 不允许");
    // 非法续字节与孤立续字节。
    expectInvalidUtf8(tally, "\xE4\x28\xAD", "非法 UTF-8：三字节序列的第二个字节不是续字节");
    expectInvalidUtf8(tally, "\x80", "非法 UTF-8：孤立的续字节");
    // 合法的边界：U+7FF、U+FFFF、U+10FFFF 都要通过。
    expectRoundTrip(tally, "\xDF\xBF", L"߿", "边界 U+07FF");
    expectRoundTrip(tally, "\xEF\xBF\xBF", L"￿", "边界 U+FFFF");
    expectRoundTrip(tally, "\xF4\x8F\xBF\xBF", L"\U0010FFFF", "边界 U+10FFFF");

    // 宽字符里的孤立代理项：应返回 false。
    std::string encoded = "keep";
    expect(tally, !arp::core::wideToUtf8(L"\xD800", &encoded) && encoded == "keep",
           "孤立高代理项：应返回 false 且输出不变");
    expect(tally, !arp::core::wideToUtf8(L"\xDC00", &encoded) && encoded == "keep",
           "孤立低代理项：应返回 false 且输出不变");

    // 空指针输出参数：返回 false，不崩溃。
    expect(tally, !arp::core::utf8ToWide("abc", nullptr), "utf8ToWide 空输出指针");
    expect(tally, !arp::core::wideToUtf8(L"abc", nullptr), "wideToUtf8 空输出指针");

    // 参数表：个数对不上进程命令行时退回 argv，内容原样保留（中文参数也一样）。
    char programName[] = "arp_core_text_check";
    char chineseArg[] = "\xE4\xB8\xAD\xE6\x96\x87";
    char *fakeArgv[] = {programName, chineseArg, nullptr};
    const std::vector<std::string> args = arp::core::utf8Arguments(2, fakeArgv);
    expect(tally, args.size() == 2 && args[0] == "arp_core_text_check" && args[1] == "\xE4\xB8\xAD\xE6\x96\x87",
           "utf8Arguments 取得 UTF-8 参数");
    expect(tally, arp::core::utf8Arguments(0, nullptr).empty(), "utf8Arguments 空参数表");

    // 控制台设置只要能调用、返回布尔即可：CTest 下进程可能没有控制台，返回 false 也是合法的。
    const bool consoleOk = arp::core::setupConsoleUtf8();
    std::cout << "控制台 UTF-8 设置：" << (consoleOk ? "成功" : "未生效（无控制台）") << "\n";
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::Cli cli("arp_core_text_check", "arp_core_text_check 开发版",
                       "用法：arp_core_text_check");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    Tally tally = {0, 0};
    runChecks(&tally);
    std::cout << "arp_core_text_check: 通过 " << tally.passed << " 项，失败 " << tally.failed
              << " 项\n";
    return tally.failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
