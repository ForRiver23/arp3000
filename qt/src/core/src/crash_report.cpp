#include "arp/core/crash_report.h"

#include "arp/core/build_info.h"
#include "arp/core/text.h"

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

#include <csignal>
#include <cstdlib>
#else
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif

#include <csignal>
#if defined(__GLIBC__)
#include <execinfo.h>
#endif
#endif

namespace arp {
namespace core {
namespace {

// 安装时准备好的内容。崩溃时只读，不再分配内存：进程可能已经坏了堆。
// 对象在第一次安装时 new，永不释放，静态析构期间崩溃也还能用。
struct CrashState {
    std::string program;  // 报告文件名前缀，只含字母、数字、下划线、短横线。
    std::string reportDir;  // UTF-8，空串表示不写文件。
    std::string header;     // 版本说明（versionText），写进报告。
#if defined(_WIN32)
    std::wstring reportDirWide;
    std::wstring headerWide;  // minidump 的注释流用宽字符。
#else
    long utcOffset;  // 本地时间与 UTC 的差（秒），安装时取，报告文件名用本地时间。
#endif
};

CrashState *g_state = nullptr;

// 只让第一个崩溃的线程写报告；其他线程同时崩溃时等它写完，进程随后结束。
std::atomic_flag g_handling = ATOMIC_FLAG_INIT;

// 固定长度的文本缓冲，崩溃时拼路径和说明用，不分配内存。超长部分截掉。
class FixedText {
public:
    FixedText() : m_size(0) { m_data[0] = '\0'; }

    void append(const char *text) { append(text, std::strlen(text)); }

    void append(const char *text, std::size_t size) {
        for (std::size_t i = 0; i < size && m_size + 1 < sizeof(m_data); ++i) {
            m_data[m_size++] = text[i];
        }
        m_data[m_size] = '\0';
    }

    // 十进制，不足 width 位时前面补 0。
    void appendNumber(unsigned long long value, int width) {
        char digits[24];
        int count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0 && count < static_cast<int>(sizeof(digits)));
        for (int i = count; i < width; ++i) {
            append("0", 1);
        }
        while (count > 0) {
            append(&digits[--count], 1);
        }
    }

    void appendHex(unsigned long long value) {
        static const char kHex[] = "0123456789ABCDEF";
        char digits[20];
        int count = 0;
        do {
            digits[count++] = kHex[value & 0xF];
            value >>= 4;
        } while (value != 0 && count < static_cast<int>(sizeof(digits)));
        append("0x", 2);
        while (count > 0) {
            append(&digits[--count], 1);
        }
    }

    const char *data() const { return m_data; }
    std::size_t size() const { return m_size; }

private:
    char m_data[4096];
    std::size_t m_size;
};

// 文件名里的时间写成 20261117-102030；readable 为真时写成 2026-11-17 10:20:30，放在报告正文里。
void appendStamp(FixedText *text, int year, unsigned month, unsigned day, unsigned hour,
                 unsigned minute, unsigned second, bool readable) {
    text->appendNumber(static_cast<unsigned long long>(year), 4);
    text->append(readable ? "-" : "", readable ? 1 : 0);
    text->appendNumber(month, 2);
    text->append(readable ? "-" : "", readable ? 1 : 0);
    text->appendNumber(day, 2);
    text->append(readable ? " " : "-", 1);
    text->appendNumber(hour, 2);
    text->append(readable ? ":" : "", readable ? 1 : 0);
    text->appendNumber(minute, 2);
    text->append(readable ? ":" : "", readable ? 1 : 0);
    text->appendNumber(second, 2);
}

std::string sanitizeProgram(const std::string &program) {
    std::string result;
    for (std::string::size_type i = 0; i < program.size(); ++i) {
        const char c = program[i];
        const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') || c == '_' || c == '-';
        result += keep ? c : '_';
    }
    return result.empty() ? std::string("arp") : result;
}

#if defined(_WIN32)

// abort、无效参数、纯虚函数调用时的退出码：与 CRT 缺省的快速失败相同，父进程按崩溃处理
// （Qt 把 0x80000000 以上的退出码当作崩溃）。
const DWORD kFailFastCode = 0xC0000409;
const DWORD kInvalidParameterCode = 0xC0000417;
const DWORD kReportWaitTimeoutMs = 15000;

struct ReportJob {
    EXCEPTION_POINTERS *pointers;  // abort 等没有异常记录时为空。
    DWORD threadId;
    DWORD code;
    const char *what;  // 说明，UTF-8。
};

std::atomic<DWORD> g_crashingThreadId(0);
std::atomic<DWORD> g_reportWorkerThreadId(0);
ReportJob g_reportJob = {nullptr, 0, 0, nullptr};

void writeStderr(const FixedText &text) {
    const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        return;
    }
    DWORD written = 0;
    WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

bool writeMinidump(const CrashState &state, const ReportJob &job, const FixedText &fileName) {
    wchar_t path[4096];
    std::size_t used = 0;
    for (std::size_t i = 0; i < state.reportDirWide.size() && used + 2 < 4096; ++i) {
        path[used++] = state.reportDirWide[i];
    }
    path[used++] = L'\\';
    // 文件名只有 ASCII，逐字节放宽即可。
    for (std::size_t i = 0; i < fileName.size() && used + 1 < 4096; ++i) {
        path[used++] = static_cast<wchar_t>(fileName.data()[i]);
    }
    path[used] = L'\0';

    const HANDLE file =
        CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    MINIDUMP_EXCEPTION_INFORMATION exception;
    exception.ThreadId = job.threadId;
    exception.ExceptionPointers = job.pointers;
    exception.ClientPointers = FALSE;
    MINIDUMP_USER_STREAM comment;
    comment.Type = CommentStreamW;
    comment.BufferSize = static_cast<ULONG>((state.headerWide.size() + 1) * sizeof(wchar_t));
    comment.Buffer = const_cast<wchar_t *>(state.headerWide.c_str());
    MINIDUMP_USER_STREAM_INFORMATION streams;
    streams.UserStreamCount = 1;
    streams.UserStreamArray = &comment;
    const MINIDUMP_TYPE type =
        static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo |
                                   MiniDumpWithUnloadedModules);
    const BOOL ok =
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type,
                          job.pointers != nullptr ? &exception : nullptr, &streams, nullptr);
    CloseHandle(file);
    return ok != FALSE;
}

void writeReport(const ReportJob &job) {
    const CrashState *state = g_state;
    if (state == nullptr) {
        return;
    }
    FixedText fileName;
    bool written = false;
    if (!state->reportDir.empty()) {
        SYSTEMTIME now;
        GetLocalTime(&now);
        fileName.append(state->program.c_str());
        fileName.append("-", 1);
        appendStamp(&fileName, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
                    false);
        fileName.append("-", 1);
        fileName.appendNumber(GetCurrentProcessId(), 0);
        fileName.append(".dmp");
        written = writeMinidump(*state, job, fileName);
    }
    FixedText line;
    line.append(state->program.c_str());
    line.append(": 程序崩溃（");
    line.append(job.what);
    line.append("，代码 ");
    line.appendHex(job.code);
    line.append("）");
    if (written) {
        line.append("，转储 ");
        line.append(state->reportDir.c_str());
        line.append("\\", 1);
        line.append(fileName.data(), fileName.size());
    }
    line.append("\n", 1);
    writeStderr(line);
}

// 在另一个线程里写转储：栈溢出时出错的线程只剩很少的栈。
DWORD WINAPI reportThreadMain(LPVOID param) {
    g_reportWorkerThreadId.store(GetCurrentThreadId(), std::memory_order_release);
    writeReport(*static_cast<const ReportJob *>(param));
    return 0;
}

// 第一个进来的线程写报告；自重入与工作线程二次崩溃立即脱锁退出，其他并发崩溃线程有界等待。
void claimReport(DWORD exitCode) {
    const DWORD selfTid = GetCurrentThreadId();
    if (selfTid != 0 && selfTid == g_reportWorkerThreadId.load(std::memory_order_acquire)) {
        // 转储工作线程自身触发二次异常：立即结束工作线程，防止与等待它的崩溃线程永久互锁。
        ExitThread(1);
    }
    if (selfTid != 0 && selfTid == g_crashingThreadId.load(std::memory_order_acquire)) {
        // 同一崩溃线程自重入（例如 CreateThread 失败回退当前线程写转储时二次异常）：直接终止进程。
        TerminateProcess(GetCurrentProcess(), exitCode);
    }
    if (g_handling.test_and_set()) {
        if (selfTid != 0 && selfTid == g_reportWorkerThreadId.load(std::memory_order_acquire)) {
            ExitThread(1);
        }
        if (selfTid != 0 && selfTid == g_crashingThreadId.load(std::memory_order_acquire)) {
            TerminateProcess(GetCurrentProcess(), exitCode);
        }
        Sleep(kReportWaitTimeoutMs + 2000);
        TerminateProcess(GetCurrentProcess(), exitCode);
    }
    g_crashingThreadId.store(selfTid, std::memory_order_release);
}

void runReport(EXCEPTION_POINTERS *pointers, DWORD code, DWORD exitCode, const char *what) {
    claimReport(exitCode);
    g_reportJob.pointers = pointers;
    g_reportJob.threadId = GetCurrentThreadId();
    g_reportJob.code = code;
    g_reportJob.what = what;
    DWORD workerTid = 0;
    const HANDLE thread =
        CreateThread(nullptr, 0, reportThreadMain, &g_reportJob, CREATE_SUSPENDED, &workerTid);
    if (thread == nullptr) {
        writeReport(g_reportJob);
        return;
    }
    g_reportWorkerThreadId.store(workerTid, std::memory_order_release);
    ResumeThread(thread);
    const DWORD waitRes = WaitForSingleObject(thread, kReportWaitTimeoutMs);
    if (waitRes != WAIT_OBJECT_0 && g_state != nullptr) {
        FixedText line;
        line.append(g_state->program.c_str());
        line.append(": 程序崩溃（");
        line.append(what);
        line.append("，代码 ");
        line.appendHex(code);
        line.append("，转储超时或异常中止）\n");
        writeStderr(line);
    }
    CloseHandle(thread);
}

LONG WINAPI onUnhandledException(EXCEPTION_POINTERS *pointers) {
    const DWORD code = pointers->ExceptionRecord->ExceptionCode;
    // 自己结束进程，不再交给系统的错误报告，免得弹框等人点。退出码用异常码；
    // 不在 [0x80000000, 0xD0000000) 里的（例如未捕获的 C++ 异常 0xE06D7363），
    // Qt 不当作崩溃，改用快速失败码。
    const DWORD exitCode = code >= 0x80000000u && code < 0xD0000000u ? code : kFailFastCode;
    runReport(pointers, code, exitCode, "未处理的异常");
    TerminateProcess(GetCurrentProcess(), exitCode);
    return EXCEPTION_EXECUTE_HANDLER;
}

void onAbortSignal(int) {
    runReport(nullptr, kFailFastCode, kFailFastCode, "abort");
    TerminateProcess(GetCurrentProcess(), kFailFastCode);
}

void onInvalidParameter(const wchar_t *, const wchar_t *, const wchar_t *, unsigned int,
                        std::uintptr_t) {
    runReport(nullptr, kInvalidParameterCode, kInvalidParameterCode, "运行库收到无效参数");
    TerminateProcess(GetCurrentProcess(), kInvalidParameterCode);
}

void onPureCall() {
    runReport(nullptr, kFailFastCode, kFailFastCode, "纯虚函数调用");
    TerminateProcess(GetCurrentProcess(), kFailFastCode);
}

bool installPlatform(CrashState *state, std::string *error) {
    state->reportDirWide.clear();
    if (!state->reportDir.empty() && !utf8ToWide(state->reportDir, &state->reportDirWide)) {
        *error = "报告目录不是合法的 UTF-8";
        return false;
    }
    if (!utf8ToWide(state->header, &state->headerWide)) {
        state->headerWide.clear();
    }
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(onUnhandledException);
    // abort 缺省会弹框并走快速失败（绕过上面的过滤器），改成只发 SIGABRT，由这里写报告。
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    std::signal(SIGABRT, onAbortSignal);
    _set_invalid_parameter_handler(onInvalidParameter);
    _set_purecall_handler(onPureCall);
    // 给安装线程（通常是主线程）留出栈溢出后还能用的栈，过滤器才跑得起来。
    ULONG guarantee = 64 * 1024;
    SetThreadStackGuarantee(&guarantee);
    return true;
}

#else  // !_WIN32

const int kCrashSignals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
const int kMaxFrames = 64;

// 备用信号栈：栈溢出引起的 SIGSEGV 也能处理。只对安装线程（通常是主线程）有效。
char g_altStack[64 * 1024];

#if defined(__linux__)
std::atomic<long> g_handlingTid(0);
#else
thread_local volatile std::sig_atomic_t t_inCrashSignal = 0;
#endif

long currentCrashThreadId() {
#if defined(__linux__)
    return static_cast<long>(syscall(SYS_gettid));
#else
    return 0;
#endif
}

bool isSameCrashThread(long selfTid) {
#if defined(__linux__)
    return selfTid != 0 && g_handlingTid.load(std::memory_order_acquire) == selfTid;
#else
    (void)selfTid;
    return t_inCrashSignal != 0;
#endif
}

void markCurrentCrashThread(long selfTid) {
#if defined(__linux__)
    g_handlingTid.store(selfTid, std::memory_order_release);
#else
    (void)selfTid;
    t_inCrashSignal = 1;
#endif
}

const char *signalName(int signo) {
    switch (signo) {
        case SIGSEGV:
            return "SIGSEGV";
        case SIGBUS:
            return "SIGBUS";
        case SIGFPE:
            return "SIGFPE";
        case SIGILL:
            return "SIGILL";
        case SIGABRT:
            return "SIGABRT";
        default:
            return "?";
    }
}

void writeAll(int fd, const char *data, std::size_t size) {
    while (size > 0) {
        const ssize_t n = write(fd, data, size);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return;
        }
        data += n;
        size -= static_cast<std::size_t>(n);
    }
}

void writeText(int fd, const FixedText &text) { writeAll(fd, text.data(), text.size()); }

// 公历日期（Howard Hinnant 的 civil_from_days），只有整数运算，信号处理里可以用。
void civilFromDays(long long days, int *year, unsigned *month, unsigned *day) {
    days += 719468;
    const long long era = (days >= 0 ? days : days - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *day = doy - (153 * mp + 2) / 5 + 1;
    *month = mp < 10 ? mp + 3 : mp - 9;
    *year = static_cast<int>(static_cast<long long>(yoe) + era * 400 + (*month <= 2 ? 1 : 0));
}

void appendLocalStamp(FixedText *text, long utcOffset, bool readable) {
    const long long local = static_cast<long long>(std::time(nullptr)) + utcOffset;
    const long long days = (local >= 0 ? local : local - 86399) / 86400;
    const long long seconds = local - days * 86400;
    int year = 1970;
    unsigned month = 1;
    unsigned day = 1;
    civilFromDays(days, &year, &month, &day);
    appendStamp(text, year, month, day, static_cast<unsigned>(seconds / 3600),
                static_cast<unsigned>(seconds / 60 % 60), static_cast<unsigned>(seconds % 60),
                readable);
}

void onCrashSignal(int signo, siginfo_t *info, void *) {
    const int crashExitCode = 128 + (signo > 0 ? signo : 6);
    const long selfTid = currentCrashThreadId();
    if (isSameCrashThread(selfTid)) {
        // 写报告或回溯调用栈期间本线程发生二次崩溃重入：立即强退，绝不掉进 pause 死循环。
        _exit(crashExitCode);
    }
    if (g_handling.test_and_set()) {
        if (isSameCrashThread(selfTid)) {
            _exit(crashExitCode);
        }
        // 其他线程正在写报告：有界等待（约 5 秒），超时仍未结束则兜底强退，避免脱离守护。
        struct timespec ts;
        ts.tv_sec = 0;
        ts.tv_nsec = 50L * 1000L * 1000L;
        for (int waited = 0; waited < 100; ++waited) {
            nanosleep(&ts, nullptr);
        }
        _exit(crashExitCode);
    }
    markCurrentCrashThread(selfTid);
    const CrashState *state = g_state;
    FixedText path;
    int fd = -1;
    if (state != nullptr && !state->reportDir.empty()) {
        path.append(state->reportDir.c_str());
        path.append("/", 1);
        path.append(state->program.c_str());
        path.append("-", 1);
        appendLocalStamp(&path, state->utcOffset, false);
        path.append("-", 1);
        path.appendNumber(static_cast<unsigned long long>(getpid()), 0);
        path.append(".txt");
        fd = open(path.data(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    }

    FixedText line;
    line.append(state != nullptr ? state->program.c_str() : "arp");
    line.append(": 程序崩溃（信号 ");
    line.appendNumber(static_cast<unsigned long long>(signo), 0);
    line.append(" ");
    line.append(signalName(signo));
    // si_code 大于 0 是内核报的故障，si_addr 才是出错地址；用 kill 发来的信号那里放的是
    // 发送方的进程号。abort 是自己发给自己，不写来源。
    if (signo != SIGABRT && info != nullptr && info->si_code > 0) {
        line.append("，地址 ");
        line.appendHex(reinterpret_cast<std::uintptr_t>(info->si_addr));
    } else if (info != nullptr && info->si_code <= 0 && info->si_pid != getpid()) {
        line.append("，由进程 ");
        line.appendNumber(static_cast<unsigned long long>(info->si_pid), 0);
        line.append(" 发出");
    }
    line.append("）");
    if (fd >= 0) {
        line.append("，报告 ");
        line.append(path.data(), path.size());
    }
    line.append("\n", 1);
    writeText(STDERR_FILENO, line);

    if (fd >= 0) {
        writeText(fd, line);
        writeAll(fd, state->header.data(), state->header.size());
        FixedText when;
        when.append("时间：");
        appendLocalStamp(&when, state->utcOffset, true);
        when.append("\n调用栈：\n");
        writeText(fd, when);
    }
#if defined(__GLIBC__)
    void *frames[kMaxFrames];
    const int count = backtrace(frames, kMaxFrames);
    backtrace_symbols_fd(frames, count, STDERR_FILENO);
    if (fd >= 0) {
        backtrace_symbols_fd(frames, count, fd);
    }
#endif
    if (fd >= 0) {
        close(fd);
    }
    // 报告完整落盘后再将信号显式恢复为 SIG_DFL（安装时不挂 SA_RESETHAND，防止并发崩溃的其他线程
    // 命中内核进程级 SIG_DFL 提前杀死正在写报告的线程）；随后解除屏蔽并重发使父进程收到崩溃信号。
    struct sigaction dfl;
    std::memset(&dfl, 0, sizeof(dfl));
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(signo, &dfl, nullptr);
    sigset_t unblock;
    sigemptyset(&unblock);
    sigaddset(&unblock, signo);
    sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
    raise(signo);
    _exit(crashExitCode);
}

bool installPlatform(CrashState *state, std::string *error) {
#if !defined(__linux__)
    t_inCrashSignal = 0;
#endif
    const std::time_t now = std::time(nullptr);
    struct tm local;
    state->utcOffset = localtime_r(&now, &local) != nullptr ? local.tm_gmtoff : 0;
#if defined(__GLIBC__)
    // backtrace 第一次调用会加载 libgcc，在这里先调一次，崩溃时就不再分配内存。
    void *warm[2];
    backtrace(warm, 2);
#endif
    stack_t stack;
    std::memset(&stack, 0, sizeof(stack));
    stack.ss_sp = g_altStack;
    stack.ss_size = sizeof(g_altStack);
    stack.ss_flags = 0;
    if (sigaltstack(&stack, nullptr) != 0) {
        *error = std::string("sigaltstack 失败：") + std::strerror(errno);
        return false;
    }
    struct sigaction action;
    std::memset(&action, 0, sizeof(action));
    action.sa_sigaction = onCrashSignal;
    sigemptyset(&action.sa_mask);
    for (std::size_t i = 0; i < sizeof(kCrashSignals) / sizeof(kCrashSignals[0]); ++i) {
        sigaddset(&action.sa_mask, kCrashSignals[i]);
    }
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (std::size_t i = 0; i < sizeof(kCrashSignals) / sizeof(kCrashSignals[0]); ++i) {
        if (sigaction(kCrashSignals[i], &action, nullptr) != 0) {
            *error = std::string("sigaction 失败：") + std::strerror(errno);
            return false;
        }
    }
    return true;
}

#endif  // _WIN32

}  // namespace

bool installCrashReport(const std::string &program, const std::string &reportDir,
                        std::string *error) {
    if (g_state == nullptr) {
        g_state = new CrashState;
    }
    g_state->program = sanitizeProgram(program);
    g_state->reportDir = reportDir;
    g_state->header = versionText(g_state->program);
    std::string message;
    if (!installPlatform(g_state, &message)) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    }
    return true;
}

std::string crashReportSuffix() {
#if defined(_WIN32)
    return ".dmp";
#else
    return ".txt";
#endif
}

std::string executablePath() {
#if defined(_WIN32)
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, &buffer[0], static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
        return std::string();
    }
    buffer.resize(length);
    std::string utf8;
    return wideToUtf8(buffer, &utf8) ? utf8 : std::string();
#else
    char buffer[4096];
    const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length <= 0) {
        return std::string();
    }
    return std::string(buffer, static_cast<std::size_t>(length));
#endif
}

}  // namespace core
}  // namespace arp
