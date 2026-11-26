// arp_service：后台服务插件的统一宿主进程。
// 按 --module <模块名或路径> 加载 bin/modules/ 下的动态插件库，解析 C ABI 入口
// arp_service_run（arp/core/service_plugin_api.h），将剩余参数以 UTF-8 透传给插件。
//
// 用法：
//   arp_service --module <模块名或路径> [--name <逻辑程序名>] [--] [模块参数...]
//   arp_service --help
//   arp_service -v | --version

#include "arp/core/build_info.h"
#include "arp/core/cli.h"
#include "arp/core/crash_report.h"
#include "arp/core/product_runtime.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/text.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <dlfcn.h>
#  include <sys/stat.h>
#endif

namespace {

const char kProgramName[] = "arp_service";

void printHelp() {
    std::cout
        << "用法：arp_service --module <模块名或路径> [--name <逻辑程序名>] [--] [模块参数...]\n"
        << "后台服务插件统一宿主：从 bin/modules/ 加载后台业务插件并运行其入口。\n"
        << "\n"
        << "选项：\n"
        << "  --module <名或路径>  要加载的插件模块名（如 arp_mod_front）或动态库文件路径\n"
        << "  --name <逻辑名>      覆盖传给模块的 argv[0] 与日志/崩溃报告名前缀\n"
        << "  --help               显示本帮助并退出\n"
        << "  -v, --version        显示版本、提交号和编译时间并退出\n";
}

void printError(const std::string &message) {
    std::cerr << kProgramName << ": " << message << "\n";
}

bool fileExists(const std::string &utf8Path) {
    if (utf8Path.empty()) {
        return false;
    }
#if defined(_WIN32)
    std::wstring wide;
    if (!arp::core::utf8ToWide(utf8Path, &wide)) {
        return false;
    }
    const DWORD attrs = GetFileAttributesW(wide.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
    struct stat st;
    return stat(utf8Path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
#endif
}

std::string parentDir(const std::string &path) {
    const std::string::size_type slash = path.find_last_of("/\\");
    if (slash == std::string::npos) {
        return std::string();
    }
    return path.substr(0, slash);
}

std::string joinPath(const std::string &dir, const std::string &child) {
    if (dir.empty()) {
        return child;
    }
    const char last = dir[dir.size() - 1];
    if (last == '/' || last == '\\') {
        return dir + child;
    }
    return dir + "/" + child;
}

bool endsWith(const std::string &text, const char *suffix) {
    const std::size_t n = std::strlen(suffix);
    return text.size() >= n && text.compare(text.size() - n, n, suffix) == 0;
}

// 从模块路径或名字推导默认逻辑名：arp_mod_front.dll -> arp_front。
std::string deriveLogicalName(const std::string &moduleSpec) {
    std::string base = moduleSpec;
    const std::string::size_type slash = base.find_last_of("/\\");
    if (slash != std::string::npos) {
        base = base.substr(slash + 1);
    }
    if (endsWith(base, ".dll") || endsWith(base, ".DLL")) {
        base.erase(base.size() - 4);
    } else if (endsWith(base, ".dylib")) {
        base.erase(base.size() - 6);
    } else if (endsWith(base, ".so")) {
        base.erase(base.size() - 3);
    }
    if (base.size() > 7 && base.compare(0, 7, "libarp_") == 0) {
        base.erase(0, 3);
    }
    if (base.size() > 8 && base.compare(0, 8, "arp_mod_") == 0) {
        base = "arp_" + base.substr(8);
    }
    return base.empty() ? std::string(kProgramName) : base;
}

std::string resolveModulePath(const std::string &moduleSpec) {
    if (moduleSpec.empty()) {
        return std::string();
    }
    if (fileExists(moduleSpec)) {
        return moduleSpec;
    }
    if (moduleSpec.find('/') != std::string::npos || moduleSpec.find('\\') != std::string::npos) {
        return std::string();
    }

    const std::string exeDir = parentDir(arp::core::executablePath());
    std::vector<std::string> dirs;
    if (!exeDir.empty()) {
        dirs.push_back(joinPath(exeDir, "modules"));
        dirs.push_back(exeDir);
    }
    dirs.push_back("modules");
    dirs.push_back(".");

    std::vector<std::string> names;
#if defined(_WIN32)
    names.push_back(moduleSpec + ".dll");
    names.push_back(moduleSpec);
#elif defined(__APPLE__)
    names.push_back("lib" + moduleSpec + ".dylib");
    names.push_back(moduleSpec + ".dylib");
    names.push_back(moduleSpec);
#else
    names.push_back("lib" + moduleSpec + ".so");
    names.push_back(moduleSpec + ".so");
    names.push_back(moduleSpec);
#endif

    for (std::size_t d = 0; d < dirs.size(); ++d) {
        for (std::size_t n = 0; n < names.size(); ++n) {
            const std::string candidate = joinPath(dirs[d], names[n]);
            if (fileExists(candidate)) {
                return candidate;
            }
        }
    }
    return std::string();
}

void setProgramNameEnv(const std::string &name) {
#if defined(_WIN32)
    std::wstring wide;
    if (arp::core::utf8ToWide(name, &wide)) {
        _wputenv_s(L"ARP_PROGRAM_NAME", wide.c_str());
    }
#else
    setenv("ARP_PROGRAM_NAME", name.c_str(), 1);
#endif
}

#if defined(_WIN32)
std::string lastWinError(DWORD code) {
    wchar_t *buf = nullptr;
    const DWORD flags =
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD len = FormatMessageW(flags, nullptr, code, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    std::string text;
    if (len > 0 && buf != nullptr) {
        std::wstring wide(buf, len);
        while (!wide.empty() && (wide.back() == L'\r' || wide.back() == L'\n')) {
            wide.pop_back();
        }
        arp::core::wideToUtf8(wide, &text);
    }
    if (buf != nullptr) {
        LocalFree(buf);
    }
    if (text.empty()) {
        char num[32];
        std::snprintf(num, sizeof(num), "error %lu", static_cast<unsigned long>(code));
        text = num;
    }
    return text;
}
#endif

bool loadEntry(const std::string &path, ArpServiceRunFn *entryOut, std::string *errorOut) {
#if defined(_WIN32)
    std::wstring wide;
    if (!arp::core::utf8ToWide(path, &wide)) {
        *errorOut = "路径不是合法 UTF-8";
        return false;
    }
    HMODULE handle = LoadLibraryW(wide.c_str());
    if (handle == nullptr) {
        *errorOut = lastWinError(GetLastError());
        return false;
    }
    FARPROC raw = GetProcAddress(handle, ARP_SERVICE_ENTRY_SYMBOL);
    if (raw == nullptr) {
        const DWORD code = GetLastError();
        FreeLibrary(handle);
        *errorOut = std::string("缺少入口符号 ") + ARP_SERVICE_ENTRY_SYMBOL + "（" +
                    lastWinError(code) + "）";
        return false;
    }
    ArpServiceRunFn fn = nullptr;
    std::memcpy(&fn, &raw, sizeof(fn));
    *entryOut = fn;
    return true;
#else
    void *handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        const char *msg = dlerror();
        *errorOut = msg != nullptr ? std::string(msg) : std::string("dlopen 失败");
        return false;
    }
    dlerror();
    void *raw = dlsym(handle, ARP_SERVICE_ENTRY_SYMBOL);
    const char *symErr = dlerror();
    if (raw == nullptr || symErr != nullptr) {
        const std::string detail = symErr != nullptr ? std::string(symErr) : std::string("符号为空");
        dlclose(handle);
        *errorOut = std::string("缺少入口符号 ") + ARP_SERVICE_ENTRY_SYMBOL + "（" + detail + "）";
        return false;
    }
    ArpServiceRunFn fn = nullptr;
    std::memcpy(&fn, &raw, sizeof(fn));
    *entryOut = fn;
    return true;
#endif
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    const std::vector<std::string> args = arp::core::utf8Arguments(argc, argv);

    if (args.size() <= 1) {
        printError("需要 --module <模块名或路径>（用 --help 查看用法）");
        return arp::core::kExitUsage;
    }

    std::string moduleSpec;
    std::string logicalName;
    std::size_t idx = 1;

    // 宿主自身选项出现在模块参数之前；遇到 "--" 或首个非宿主选项后，其余原样透传给模块。
    while (idx < args.size()) {
        const std::string &arg = args[idx];
        if (moduleSpec.empty() && arg == "--help") {
            printHelp();
            return arp::core::kExitOk;
        }
        if (moduleSpec.empty() && (arg == "--version" || arg == "-v")) {
            std::cout << arp::core::versionText(kProgramName);
            return arp::core::kExitOk;
        }
        if (arg == "--") {
            ++idx;
            break;
        }
        if (arg == "--module") {
            if (idx + 1 >= args.size()) {
                printError("--module 需要参数值（用 --help 查看用法）");
                return arp::core::kExitUsage;
            }
            moduleSpec = args[idx + 1];
            idx += 2;
            continue;
        }
        if (arg.compare(0, 9, "--module=") == 0) {
            moduleSpec = arg.substr(9);
            ++idx;
            continue;
        }
        if (arg == "--name") {
            if (idx + 1 >= args.size()) {
                printError("--name 需要参数值（用 --help 查看用法）");
                return arp::core::kExitUsage;
            }
            logicalName = args[idx + 1];
            idx += 2;
            continue;
        }
        if (arg.compare(0, 7, "--name=") == 0) {
            logicalName = arg.substr(7);
            ++idx;
            continue;
        }
        if (moduleSpec.empty()) {
            printError("未知选项：" + arg + "（用 --help 查看用法）");
            return arp::core::kExitUsage;
        }
        break;
    }

    if (moduleSpec.empty()) {
        printError("需要 --module <模块名或路径>（用 --help 查看用法）");
        return arp::core::kExitUsage;
    }

    const std::string resolvedPath = resolveModulePath(moduleSpec);
    if (resolvedPath.empty()) {
        printError("找不到服务插件「" + moduleSpec + "」");
        return arp::core::kExitFailure;
    }

    if (logicalName.empty()) {
        logicalName = deriveLogicalName(resolvedPath);
    }

    // 在加载并执行插件之前按模块逻辑名初始化运行日志与崩溃报告。
    setProgramNameEnv(logicalName);
    arp::core::startProductRuntime();

    ArpServiceRunFn entry = nullptr;
    std::string loadErr;
    if (!loadEntry(resolvedPath, &entry, &loadErr)) {
        printError("无法加载插件「" + resolvedPath + "」：" + loadErr);
        return arp::core::kExitFailure;
    }

    std::vector<std::string> subArgs;
    subArgs.push_back(logicalName);
    for (std::size_t i = idx; i < args.size(); ++i) {
        subArgs.push_back(args[i]);
    }
    std::vector<char *> subArgv(subArgs.size() + 1, nullptr);
    for (std::size_t i = 0; i < subArgs.size(); ++i) {
        subArgv[i] = &subArgs[i][0];
    }

    return entry(static_cast<int>(subArgs.size()), &subArgv[0]);
}
