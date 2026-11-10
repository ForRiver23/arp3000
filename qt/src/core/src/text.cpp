#include "arp/core/text.h"

#include <codecvt>
#include <locale>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace arp {
namespace core {
namespace {

#if defined(_WIN32)
// Windows 上 wchar_t 是 16 位，宽字符串是 UTF-16。
typedef std::codecvt_utf8_utf16<wchar_t> WideCodec;
#else
// Linux 上 wchar_t 是 32 位，宽字符串的每个元素就是一个码位。
typedef std::codecvt_utf8<wchar_t> WideCodec;
#endif

// 按 RFC 3629 检查 UTF-8 字节序列：不接受截断的序列、过长编码、代理区码位、超过 U+10FFFF 的码位、
// 非法续字节。两个平台用这同一套规则，不依赖标准库怎么处理这些输入（libstdc++ 对截断序列不抛异常）。
bool isValidUtf8(const std::string &bytes) {
    const std::string::size_type size = bytes.size();
    std::string::size_type i = 0;
    while (i < size) {
        const unsigned char lead = static_cast<unsigned char>(bytes[i]);
        if (lead < 0x80) {
            ++i;
            continue;
        }
        std::string::size_type trailing = 0;
        unsigned int code = 0;
        unsigned int minimum = 0;
        if (lead >= 0xC2 && lead <= 0xDF) {
            trailing = 1;
            code = lead & 0x1Fu;
            minimum = 0x80u;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            trailing = 2;
            code = lead & 0x0Fu;
            minimum = 0x800u;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            trailing = 3;
            code = lead & 0x07u;
            minimum = 0x10000u;
        } else {
            return false;  // 续字节开头（0x80 到 0xC1），或者 0xF5 到 0xFF。
        }
        if (i + trailing >= size) {
            return false;  // 序列被截断。
        }
        for (std::string::size_type k = 1; k <= trailing; ++k) {
            const unsigned char byte = static_cast<unsigned char>(bytes[i + k]);
            if ((byte & 0xC0u) != 0x80u) {
                return false;  // 续字节不对。
            }
            code = (code << 6) | (byte & 0x3Fu);
        }
        if (code < minimum) {
            return false;  // 过长编码。
        }
        if (code >= 0xD800u && code <= 0xDFFFu) {
            return false;  // 编码进来的代理项。
        }
        if (code > 0x10FFFFu) {
            return false;
        }
        i += trailing + 1;
    }
    return true;
}

// 宽字符串是否是合法的 Unicode：没有孤立代理项，没有超出 U+10FFFF 的码位。
// 在两个平台上用同一套规则判断，不依赖标准库对非法码位的处理。
bool isValidWide(const std::wstring &wide) {
#if defined(_WIN32)
    for (std::wstring::size_type i = 0; i < wide.size(); ++i) {
        const unsigned int unit = static_cast<unsigned int>(wide[i]) & 0xFFFFu;
        if (unit >= 0xDC00u && unit <= 0xDFFFu) {
            return false;  // 低代理项没有跟在高代理项后面。
        }
        if (unit >= 0xD800u && unit <= 0xDBFFu) {
            if (i + 1 >= wide.size()) {
                return false;
            }
            const unsigned int next = static_cast<unsigned int>(wide[i + 1]) & 0xFFFFu;
            if (next < 0xDC00u || next > 0xDFFFu) {
                return false;
            }
            ++i;  // 代理对作为一个字符，跳过低代理项。
        }
    }
    return true;
#else
    for (std::wstring::size_type i = 0; i < wide.size(); ++i) {
        // 负数转成 unsigned 后会变得很大，正好被下面的上界挡住。
        const unsigned int code = static_cast<unsigned int>(wide[i]);
        if (code > 0x10FFFFu) {
            return false;
        }
        if (code >= 0xD800u && code <= 0xDFFFu) {
            return false;
        }
    }
    return true;
#endif
}

}  // namespace

bool utf8ToWide(const std::string &utf8, std::wstring *wide) {
    if (wide == nullptr) {
        return false;
    }
    if (!isValidUtf8(utf8)) {
        // 先校验再转换：标准库的转换器对部分非法输入的行为因实现而异。
        return false;
    }
    std::wstring converted;
    try {
        // 每次调用新建转换器：wstring_convert 带有内部状态，不在调用之间共享。
        std::wstring_convert<WideCodec, wchar_t> converter;
        converted = converter.from_bytes(utf8);
    } catch (const std::range_error &) {
        // 标准库在遇到非法 UTF-8 时抛 range_error，这里转成返回值，不让异常跨出接口。
        return false;
    }
    if (!isValidWide(converted)) {
        // 例如 UTF-8 里编码的代理项（ED A0 80）：字节上合法，但不是 Unicode 标量值。
        return false;
    }
    wide->swap(converted);
    return true;
}

bool wideToUtf8(const std::wstring &wide, std::string *utf8) {
    if (utf8 == nullptr) {
        return false;
    }
    if (!isValidWide(wide)) {
        return false;
    }
    std::string converted;
    try {
        std::wstring_convert<WideCodec, wchar_t> converter;
        converted = converter.to_bytes(wide);
    } catch (const std::range_error &) {
        return false;
    }
    utf8->swap(converted);
    return true;
}

std::vector<std::string> utf8Arguments(int argc, char *argv[]) {
    std::vector<std::string> result;
    if (argc <= 0) {
        return result;
    }
#if defined(_WIN32)
    int wideCount = 0;
    LPWSTR *wideArgs = CommandLineToArgvW(GetCommandLineW(), &wideCount);
    if (wideArgs != nullptr) {
        bool ok = wideCount == argc;
        for (int i = 0; ok && i < wideCount; ++i) {
            std::string converted;
            ok = wideToUtf8(std::wstring(wideArgs[i] != nullptr ? wideArgs[i] : L""), &converted);
            if (ok) {
                result.push_back(converted);
            }
        }
        LocalFree(wideArgs);
        if (ok) {
            return result;
        }
        result.clear();
    }
#endif
    for (int i = 0; i < argc; ++i) {
        result.push_back(argv[i] != nullptr ? std::string(argv[i]) : std::string());
    }
    return result;
}

bool setupConsoleUtf8() {
#if defined(_WIN32)
    const BOOL outputOk = SetConsoleOutputCP(CP_UTF8);
    const BOOL inputOk = SetConsoleCP(CP_UTF8);
    return outputOk != FALSE && inputOk != FALSE;
#else
    return true;
#endif
}

}  // namespace core
}  // namespace arp
