#include "check_support.h"

#include "arp/wf/wf_config_loader.h"

#include "arp/core/text.h"
#include "arp/db/database.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QThread>

#include <cstdio>

namespace arp {
namespace wf {
namespace test {

int standardOptions(const QStringList &args, const char *program, const char *summary) {
    core::setupConsoleUtf8();
    if (args.contains(QStringLiteral("--help"))) {
        std::printf(
            "用法: %s <arp_db_sqlite 驱动> <01_schema.sql> <wf_fixture.sql>\n"
            "      %s --help | --version\n%s\n",
            program, program, summary);
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        std::printf("%s 1.0\n", program);
        return 0;
    }
    if (args.size() != 4) {
        std::fprintf(stderr, "%s: 需要三个参数：驱动、建库脚本、夹具（--help 看用法）\n", program);
        return 2;
    }
    return -1;
}

Checks::Checks(const char *program) : m_program(program), m_total(0), m_failed(0) {}

bool Checks::expect(bool condition, const QString &what) {
    ++m_total;
    if (!condition) {
        ++m_failed;
        std::fprintf(stderr, "%s: 失败：%s\n", m_program, what.toUtf8().constData());
    }
    return condition;
}

bool Checks::expectText(const QString &got, const QString &want, const QString &what) {
    return expect(got == want, QStringLiteral("%1：期望「%2」，实际「%3」").arg(what, want, got));
}

bool Checks::expectInt(qint64 got, qint64 want, const QString &what) {
    return expect(got == want, QStringLiteral("%1：期望 %2，实际 %3").arg(what).arg(want).arg(got));
}

void Checks::section(const QString &title) {
    std::printf("== %s\n", title.toUtf8().constData());
    std::fflush(stdout);
}

void Checks::fail(const QString &message) { expect(false, message); }

int Checks::finish() const {
    std::printf("%s: 通过 %d / %d 项\n", m_program, m_total - m_failed, m_total);
    return m_failed == 0 ? 0 : 1;
}

bool openFixture(const QStringList &args, const QTemporaryDir &dir, db::Database *db,
                 QString *error) {
    if (!dir.isValid()) {
        *error = QStringLiteral("临时目录建不起来");
        return false;
    }
    const QString iniPath = dir.filePath(QStringLiteral("wf.ini"));
    QFile ini(iniPath);
    if (!ini.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("写不了临时配置 %1").arg(iniPath);
        return false;
    }
    // SQLite 不用口令，不写 password_env。
    QString body;
    body += QStringLiteral("driver=sqlite\nlibrary=") + args.at(1) + QLatin1Char('\n');
    body += QStringLiteral("host=\nport=0\ndatabase=") + dir.filePath(QStringLiteral("wf.db"));
    body += QStringLiteral("\nuser=\n");
    ini.write(body.toUtf8());
    ini.close();
    if (!db->loadFromIni(iniPath, error) || !db->open(error)) {
        return false;
    }
    int statements = 0;
    if (!db->execScript(args.at(2), &statements, error)) {
        *error = QStringLiteral("建库脚本：%1").arg(*error);
        return false;
    }
    if (!db->execScript(args.at(3), &statements, error)) {
        *error = QStringLiteral("五防夹具：%1").arg(*error);
        return false;
    }
    return true;
}

bool loadTables(db::Database *db, WfTables *out, QString *error) {
    const WfConfigLoader loader;
    return loader.load(*db, out, error);
}

bool waitUntil(const std::function<bool()> &condition, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() >= timeoutMs) {
            return condition();
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(1);
    }
    return true;
}

}  // namespace test
}  // namespace wf
}  // namespace arp
