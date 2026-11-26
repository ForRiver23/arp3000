#include "arp/core/product_runtime.h"

#include "arp/core/crash_report.h"
#include "arp/core/rotating_file.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QtGlobal>

#include <algorithm>
#include <cstdlib>
#include <string>

namespace arp {
namespace core {
namespace {

// 运行日志的状态。第一次安装时 new，永不释放：静态析构期间还可能有消息进来。
struct RunLogState {
    QMutex mutex;
    RotatingFile file;
    QString path;
    qint64 maxBytes;
    int files;
    bool opened;
    bool failed;  // 打不开就不再重试，免得每条消息都去碰文件系统。
    QByteArray pidText;
    QtMessageHandler previous;

    RunLogState() : maxBytes(0), files(1), opened(false), failed(false), previous(nullptr) {}
};

RunLogState *g_runLog = nullptr;

// 写日志时 Qt 自己若再发消息（例如文件出错），不再进日志，避免递归。
thread_local bool t_writingRunLog = false;

const char *levelName(QtMsgType type) {
    switch (type) {
        case QtDebugMsg:
            return "debug";
        case QtInfoMsg:
            return "info";
        case QtWarningMsg:
            return "warning";
        case QtCriticalMsg:
            return "critical";
        case QtFatalMsg:
            return "fatal";
    }
    return "?";
}

void onMessage(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    RunLogState *state = g_runLog;
    if (state != nullptr && !t_writingRunLog) {
        t_writingRunLog = true;
        QByteArray line = QDateTime::currentDateTime()
                              .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzz"))
                              .toLatin1();
        line += ' ';
        line += levelName(type);
        line += ' ';
        line += state->pidText;
        line += ' ';
        line += message.toUtf8();
        line += '\n';
        {
            QMutexLocker lock(&state->mutex);
            if (!state->opened && !state->failed) {
                state->opened =
                    state->file.open(state->path, state->maxBytes, state->files, nullptr);
                state->failed = !state->opened;
            }
            if (state->opened) {
                state->file.write(line);
            }
        }
        t_writingRunLog = false;
    }
    if (state != nullptr && state->previous != nullptr) {
        state->previous(type, context, message);
    }
    // 致命消息：自己调 abort，由崩溃处理写报告。Qt 5 在 Windows 上对 qFatal 直接快速失败
    // （__fastfail），绕过所有处理，不留报告。
    if (type == QtFatalMsg) {
        std::abort();
    }
}

// <程序>-<年月日>-<时分秒>-<进程号><扩展名>，与 crash_report.cpp 的命名一致。
QRegularExpression reportPattern(const QString &program) {
    return QRegularExpression(
        QStringLiteral("^%1-\\d{8}-\\d{6}-\\d+%2$")
            .arg(QRegularExpression::escape(program),
                 QRegularExpression::escape(QString::fromUtf8(crashReportSuffix().c_str()))));
}

// program 的报告，新的在前。
QFileInfoList reportsOf(const QString &dir, const QString &program) {
    const QRegularExpression pattern = reportPattern(program);
    QFileInfoList reports;
    const QFileInfoList entries = QDir(dir).entryInfoList(QDir::Files);
    for (int i = 0; i < entries.size(); ++i) {
        if (pattern.match(entries.at(i).fileName()).hasMatch()) {
            reports.append(entries.at(i));
        }
    }
    std::sort(reports.begin(), reports.end(), [](const QFileInfo &a, const QFileInfo &b) {
        if (a.lastModified() != b.lastModified()) {
            return a.lastModified() > b.lastModified();
        }
        return a.fileName() > b.fileName();
    });
    return reports;
}

}  // namespace

QString reportNameFor(const QString &executablePath) {
    const QString base = QFileInfo(executablePath).completeBaseName();
    QString name;
    for (int i = 0; i < base.size(); ++i) {
        const QChar c = base.at(i);
        const bool keep = (c >= QLatin1Char('a') && c <= QLatin1Char('z')) ||
                          (c >= QLatin1Char('A') && c <= QLatin1Char('Z')) ||
                          (c >= QLatin1Char('0') && c <= QLatin1Char('9')) ||
                          c == QLatin1Char('_') || c == QLatin1Char('-');
        name += keep ? c : QLatin1Char('_');
    }
    return name.isEmpty() ? QStringLiteral("arp") : name;
}

QString productName() {
    const QString fromEnv = qEnvironmentVariable("ARP_PROGRAM_NAME").trimmed();
    if (!fromEnv.isEmpty()) {
        return reportNameFor(fromEnv);
    }
    return reportNameFor(QString::fromUtf8(executablePath().c_str()));
}

QString productLogDir() {
    const QString fromEnv = qEnvironmentVariable("ARP_LOG_DIR").trimmed();
    if (!fromEnv.isEmpty()) {
        return QDir::cleanPath(QDir().absoluteFilePath(fromEnv));
    }
    const QString exe = QString::fromUtf8(executablePath().c_str());
    if (exe.isEmpty()) {
        return QString();
    }
    QDir root = QFileInfo(exe).absoluteDir();
    if (root.cdUp() && QFileInfo(root.filePath(QStringLiteral("conf"))).isDir()) {
        return QDir::cleanPath(root.filePath(QStringLiteral("conf/logs")));
    }
    return QString();
}

QString crashReportDir(const QString &logDir) {
    return logDir.isEmpty() ? QString() : QDir(logDir).filePath(QStringLiteral("dumps"));
}

void installRunLog(const QString &dir, const QString &program, qint64 maxBytes, int files) {
    if (g_runLog == nullptr) {
        g_runLog = new RunLogState;
        g_runLog->pidText = QByteArray::number(QCoreApplication::applicationPid());
        g_runLog->previous = qInstallMessageHandler(onMessage);
    }
    QMutexLocker lock(&g_runLog->mutex);
    g_runLog->file.close();
    g_runLog->path =
        dir.isEmpty() ? QString() : QDir(dir).filePath(program + QStringLiteral(".run.log"));
    g_runLog->maxBytes = maxBytes;
    g_runLog->files = files;
    g_runLog->opened = false;
    g_runLog->failed = dir.isEmpty() || !QDir().mkpath(dir);
}

int pruneCrashReports(const QString &dir, const QString &program, int keep) {
    const QFileInfoList reports = reportsOf(dir, program);
    int removed = 0;
    for (int i = std::max(keep, 0); i < reports.size(); ++i) {
        if (QFile::remove(reports.at(i).absoluteFilePath())) {
            ++removed;
        }
    }
    return removed;
}

QString latestCrashReport(const QString &dir, const QString &program, const QDateTime &since) {
    const QFileInfoList reports = reportsOf(dir, program);
    if (reports.isEmpty() || reports.first().lastModified() < since) {
        return QString();
    }
    return reports.first().fileName();
}

void startProductRuntime() {
    const QString program = productName();
    const QString logDir = productLogDir();
    QString reportDir = crashReportDir(logDir);
    if (!reportDir.isEmpty()) {
        if (QDir().mkpath(reportDir)) {
            pruneCrashReports(reportDir, program, kCrashReportsKept);
        } else {
            qWarning("%s: 无法创建崩溃报告目录 %s，崩溃时只写 stderr", qUtf8Printable(program),
                     qUtf8Printable(reportDir));
            reportDir.clear();
        }
    }
    std::string error;
    if (!installCrashReport(program.toUtf8().constData(),
                            QDir::toNativeSeparators(reportDir).toUtf8().constData(), &error)) {
        qWarning("%s: 崩溃报告没有装上：%s", qUtf8Printable(program), error.c_str());
    }
    // 没有日志目录时也接管：不写文件，但致命消息要走上面的崩溃处理。
    installRunLog(logDir, program, kRunLogMaxBytes, kRunLogFiles);
}

}  // namespace core
}  // namespace arp
