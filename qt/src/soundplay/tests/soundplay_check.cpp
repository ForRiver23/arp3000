/*
 * arp_soundplay_check：告警声音的自检，不碰真声卡。
 *   1. 命令一行一条，编码、解码往返；认不出的行不执行。
 *   2. WAV：内置提示音能当 WAV 读回，时长对；不是 WAV 的拒绝。
 *   3. 放音次数（假后端，进程内）：事故一直响到 stop，预告 3 遍，静音时不响，stop 后不再响。
 *   4. 进程：起 arp_soundplay --backend record:<文件>，经本地套接字发命令，按文件里的事件核对。
 * 用法：arp_soundplay_check <arp_soundplay 可执行文件>
 */
#include "arp/core/service_launch.h"
#include "arp/soundplay/sound_backend.h"
#include "arp/soundplay/sound_channel.h"
#include "arp/soundplay/sound_clip.h"
#include "arp/soundplay/sound_command.h"
#include "arp/soundplay/sound_player.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTextStream>

#include <functional>

using namespace arp::soundplay;

namespace {

int g_failures = 0;
int g_passes = 0;

void expect(bool condition, const QString &what) {
    if (condition) {
        ++g_passes;
        return;
    }
    ++g_failures;
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_soundplay_check: 失败：") << what << QStringLiteral("\n");
}

bool waitUntil(const std::function<bool()> &done, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return done();
}

void checkCommands() {
    const SoundCommand commands[] = {
        SoundCommand::play(SoundLevel::Accident, 0, QString()),
        SoundCommand::play(SoundLevel::Forecast, 3, QStringLiteral("声音 文件.wav")),
        SoundCommand::stop(),
        SoundCommand::mute(true),
        SoundCommand::mute(false),
        SoundCommand::volume(0),
        SoundCommand::volume(65),
        SoundCommand::volume(100),
        SoundCommand::ping()};
    bool same = true;
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        const QByteArray line = commands[i].encode();
        const SoundCommand back = SoundCommand::decode(line.trimmed());
        same = same && line.endsWith('\n') && back.kind == commands[i].kind &&
               back.level == commands[i].level && back.repeat == commands[i].repeat &&
               back.file == commands[i].file && back.muted == commands[i].muted &&
               back.volumePercent == commands[i].volumePercent;
    }
    expect(same, QStringLiteral("命令编码、解码往返（含音量与带空格文件名）"));
    expect(SoundCommand::decode("play loud 3").kind == SoundCommand::Invalid &&
               SoundCommand::decode("play accident -1").kind == SoundCommand::Invalid &&
               SoundCommand::decode("volume 120").kind == SoundCommand::Invalid &&
               SoundCommand::decode("volume -5").kind == SoundCommand::Invalid &&
               SoundCommand::decode("rm -rf").kind == SoundCommand::Invalid,
           QStringLiteral("认不出的行不执行"));
    expect(soundSocketName(QString()) == QStringLiteral("arp_soundplay_main"),
           QStringLiteral("缺省实例名 main"));
}

void checkClips() {
    const SoundClip accident = SoundClip::tone(SoundLevel::Accident);
    SoundClip back;
    QString error;
    expect(accident.isValid() && SoundClip::parseWav(accident.wav, &back, &error) &&
               back.pcm == accident.pcm && back.sampleRate == 16000 && back.channels == 1 &&
               back.bitsPerSample == 16,
           QStringLiteral("内置提示音能当 WAV 读回：") + error);
    expect(
        accident.durationMs() == 1000 && SoundClip::tone(SoundLevel::Forecast).durationMs() == 500,
        QStringLiteral("事故提示音 1 秒、预告 0.5 秒"));
    expect(!SoundClip::parseWav(QByteArray("RIFF0000JUNK"), &back, &error),
           QStringLiteral("不是 WAV 的拒绝"));
    const SoundClip half = accident.scaled(50);
    const SoundClip silent = accident.scaled(0);
    expect(half.isValid() && half.pcm.size() == accident.pcm.size() && half.pcm != accident.pcm &&
               silent.isValid() && silent.pcm == QByteArray(accident.pcm.size(), 0),
           QStringLiteral("按音量缩放 PCM 采样（50% 衰减、0% 静音）"));
}

/* 进程内：假后端记事件，每遍按 20 ms 算、间隔 10 ms。 */
void checkPlayer() {
    RecordingBackend backend;
    SoundPlayer player(&backend);
    QStringList logs;
    player.setLogger([&logs](const QString &text) { logs << text; });
    player.setGapMs(10);
    player.setFixedDurationMs(20);

    player.execute(SoundCommand::play(SoundLevel::Forecast, 3, QString()));
    waitUntil([&player]() { return !player.isPlaying(); }, 3000);
    expect(backend.startCount() == 3 && !player.isPlaying(),
           QStringLiteral("预告响 3 遍后自己停：%1 遍").arg(backend.startCount()));

    player.execute(SoundCommand::play(SoundLevel::Accident, 0, QString()));
    waitUntil([&backend]() { return backend.startCount() >= 3 + 6; }, 3000);
    expect(
        player.isPlaying() && player.level() == SoundLevel::Accident && backend.startCount() >= 9,
        QStringLiteral("事故一直响（已响 %1 遍）").arg(backend.startCount() - 3));
    player.execute(SoundCommand::stop());
    const int stopped = backend.startCount();
    waitUntil([]() { return false; }, 150);
    expect(!player.isPlaying() && backend.startCount() == stopped &&
               backend.events().last() == QStringLiteral("stop"),
           QStringLiteral("stop 后停下，不再响"));

    player.execute(SoundCommand::mute(true));
    player.execute(SoundCommand::play(SoundLevel::Accident, 0, QString()));
    waitUntil([]() { return false; }, 100);
    expect(!player.isPlaying() && backend.startCount() == stopped, QStringLiteral("静音时不响"));
    player.execute(SoundCommand::volume(45));
    expect(player.volume() == 45 && backend.volume() == 45,
           QStringLiteral("音量命令实时同步到播放器与后端"));
    player.execute(SoundCommand::mute(false));
    player.execute(
        SoundCommand::play(SoundLevel::Forecast, 1, QStringLiteral("/不存在/的文件.wav")));
    expect(backend.startCount() == stopped + 1 && !logs.isEmpty(),
           QStringLiteral("声音文件读不了时记日志并改放内置提示音"));
    waitUntil([&player]() { return !player.isPlaying(); }, 1000);
}

/* 起进程：record 后端写事件到文件；告知不发命令，所以 0 遍。 */
void checkProcess(const QString &program) {
    QTemporaryDir dir;
    const QString events = dir.filePath(QStringLiteral("events.txt"));
    const QString instance = QStringLiteral("check_%1_%2")
                                 .arg(QCoreApplication::applicationPid())
                                 .arg(QRandomGenerator::global()->bounded(1000000));
    QProcess process;
    process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QString launchProg;
    QStringList launchArgs;
    arp::core::resolveServiceLaunch(program,
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--backend")
                                                  << QStringLiteral("record:") + events
                                                  << QStringLiteral("--clip-ms")
                                                  << QStringLiteral("20")
                                                  << QStringLiteral("--gap-ms")
                                                  << QStringLiteral("10"),
                                    &launchProg, &launchArgs);
    process.start(launchProg, launchArgs);
    bool ready = false;
    if (process.waitForStarted(5000)) {
        waitUntil(
            [&process, &ready]() {
                while (!ready && process.canReadLine()) {
                    ready = process.readLine().contains("ARP_READY");
                }
                return ready;
            },
            5000);
    }
    expect(ready, QStringLiteral("arp_soundplay 起来并打印就绪行"));
    if (!ready) {
        process.kill();
        process.waitForFinished(2000);
        return;
    }
    SoundChannel channel;
    channel.setInstance(instance);
    auto lines = [&events]() {
        QFile file(events);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return QStringList();
        }
        QStringList all;
        const QList<QByteArray> raw = file.readAll().split('\n');
        for (int i = 0; i < raw.size(); ++i) {
            if (!raw.at(i).isEmpty()) {
                all << QString::fromUtf8(raw.at(i));
            }
        }
        return all;
    };
    auto starts = [&lines]() {
        int count = 0;
        const QStringList all = lines();
        for (int i = 0; i < all.size(); ++i) {
            count += all.at(i).startsWith(QLatin1String("start ")) ? 1 : 0;
        }
        return count;
    };
    channel.send(SoundCommand::play(SoundLevel::Forecast, 3, QString()));
    expect(waitUntil([&channel]() { return channel.isConnected(); }, 3000),
           QStringLiteral("客户端连上 arp_soundplay"));
    waitUntil([&starts]() { return starts() >= 3; }, 3000);
    waitUntil([]() { return false; }, 150);
    expect(starts() == 3, QStringLiteral("进程收到预告：响 3 遍（%1）").arg(starts()));
    channel.send(SoundCommand::play(SoundLevel::Accident, 0, QString()));
    waitUntil([&starts]() { return starts() >= 3 + 5; }, 3000);
    channel.send(SoundCommand::stop());
    waitUntil([&lines]() { return lines().value(lines().size() - 1) == QStringLiteral("stop"); },
              3000);
    const int afterStop = starts();
    waitUntil([]() { return false; }, 150);
    expect(afterStop >= 8 && starts() == afterStop && lines().last() == QStringLiteral("stop"),
           QStringLiteral("进程收到事故：一直响到确认后的 stop（%1 遍），之后不再响")
               .arg(afterStop - 3));
    process.terminate();
    if (!process.waitForFinished(3000)) {
        process.kill();
        process.waitForFinished(3000);
    }
}

}  // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--help"))) {
        QTextStream out(stdout);
        out.setCodec("UTF-8");
        out << QStringLiteral(
            "用法：arp_soundplay_check <arp_soundplay 可执行文件>\n告警声音自检，不碰真声卡。\n");
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        QTextStream out(stdout);
        out << "arp_soundplay_check 1\n";
        return 0;
    }
    checkCommands();
    checkClips();
    checkPlayer();
    if (args.size() > 1) {
        checkProcess(args.at(1));
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_soundplay_check: %1 项通过，%2 项失败\n")
               .arg(g_passes)
               .arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}
