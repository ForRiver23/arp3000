#include "arp/core/build_info.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/text.h"
#include "arp/soundplay/sound_backend.h"
#include "arp/soundplay/sound_player.h"
#include "arp/soundplay/sound_server.h"

#include <QCoreApplication>
#include <QStringList>
#include <QTextStream>

#include <memory>

namespace {

void printHelp() {
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral(
        "用法：arp_soundplay [选项]\n"
        "告警声音进程：在本地套接字 arp_soundplay_<实例名> 上收 arp_client "
        "的命令（放、停、静音），\n"
        "按级别放声音。Windows 用 winmm 的 PlaySound，Linux 用 ALSA（libasound.so.2）。\n"
        "没有声卡或 ALSA 打不开时只记日志，进程照常运行。\n"
        "\n"
        "选项：\n"
        "  --instance <名字>          实例名，缺省 main（与 arp_client 的 --instance 相同）\n"
        "  --backend <auto|none|record:<文件>>\n"
        "                             放声音的后端：auto 本机声卡（缺省），none 不出声，\n"
        "                             record 把放和停的事件写到文件（自检用）\n"
        "  --gap-ms <毫秒>            两遍之间的间隔，缺省 400\n"
        "  --clip-ms <毫秒>           每遍按这个时长算（自检用，0 为声音本身的时长）\n"
        "  --help                     显示本帮助并退出\n"
        "  -v, --version              显示版本、提交号和编译时间并退出\n");
}

void printError(const QString &text) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_soundplay: ") << text << QStringLiteral("\n");
}

}  // namespace

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char **argv) {
    arp::core::setupConsoleUtf8();
    QStringList args;
    for (int i = 0; i < argc; ++i) {
        args.append(QString::fromUtf8(argv[i] != nullptr ? argv[i] : ""));
    }
    int qtArgc = argc;
    QCoreApplication app(qtArgc, argv);
    QString instance;
    QString backendName = QStringLiteral("auto");
    int gapMs = 400;
    int clipMs = 0;
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        const bool hasValue = i + 1 < args.size();
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version") || arg == QLatin1String("-v")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QString::fromStdString(arp::core::versionText("arp_soundplay"));
            return 0;
        }
        if (arg == QLatin1String("--instance") && hasValue) {
            instance = args.at(++i);
        } else if (arg == QLatin1String("--backend") && hasValue) {
            backendName = args.at(++i);
        } else if (arg == QLatin1String("--gap-ms") && hasValue) {
            gapMs = args.at(++i).toInt();
        } else if (arg == QLatin1String("--clip-ms") && hasValue) {
            clipMs = args.at(++i).toInt();
        } else {
            printError(QStringLiteral("未知选项或缺少值：%1（用 --help 查看用法）").arg(arg));
            return 2;
        }
    }

    std::unique_ptr<arp::soundplay::SoundBackend> backend;
    if (backendName == QLatin1String("auto")) {
        backend.reset(arp::soundplay::createSystemBackend());
    } else if (backendName == QLatin1String("none")) {
        backend.reset(new arp::soundplay::NullBackend);
    } else if (backendName.startsWith(QLatin1String("record:"))) {
        backend.reset(new arp::soundplay::RecordingBackend(backendName.mid(7)));
    } else {
        printError(QStringLiteral("--backend 只认 auto、none、record:<文件>"));
        return 2;
    }
    arp::soundplay::SoundPlayer player(backend.get());
    player.setGapMs(gapMs);
    player.setFixedDurationMs(clipMs);
    arp::soundplay::SoundServer server(&player);
    QString error;
    if (!server.listen(instance, &error)) {
        printError(error);
        return 1;
    }
    // 就绪行：arp_launcher 看到它就算起来了（conf/launcher.ini 的约定）。
    QTextStream out(stdout);
    out << "ARP_READY\n";
    out.flush();
    return app.exec();
}
