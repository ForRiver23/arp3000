// UTF-8 与宽字符串互转，以及 Windows 控制台的 UTF-8 设置。
//
// 这是系统边界上唯一允许的编码转换入口（见 CLAUDE.md「字符编码」）。程序内部文本一律是 UTF-8；
// 只有在调用 Windows 宽字符 API、或与 C ABI 之外的系统交换宽字符时才经过这里。
// 不抛异常：非法输入返回 false，输出参数保持不变。

#ifndef ARP_CORE_TEXT_H
#define ARP_CORE_TEXT_H

#include <string>

namespace arp {
namespace core {

// 把 UTF-8 字节串转成宽字符串。Windows 上 wchar_t 是 UTF-16（超出 BMP 的字符变成代理对），
// Linux 上 wchar_t 是 UTF-32。输入不是合法 UTF-8 时返回 false。
bool utf8ToWide(const std::string &utf8, std::wstring *wide);

// 把宽字符串转成 UTF-8。出现孤立代理项、超过 U+10FFFF 的码位时返回 false。
// 各平台对这两类输入的行为由这里统一，不依赖标准库实现。
bool wideToUtf8(const std::wstring &wide, std::string *utf8);

// 把控制台的输入、输出代码页设为 UTF-8，之后 printf、cout 写出的 UTF-8 字节能正确显示。
// 只在 Windows 上生效；其他平台什么也不做并返回 true。
// Windows 上返回 false 表示 SetConsoleOutputCP 或 SetConsoleCP 失败（例如进程没有控制台）。
bool setupConsoleUtf8();

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_TEXT_H
