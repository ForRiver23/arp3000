#ifndef ARP_HISSTORE_FLUSH_PACER_H
#define ARP_HISSTORE_FLUSH_PACER_H

#include <QString>
#include <QtGlobal>

class QElapsedTimer;

namespace arp {
namespace hisstore {

class Recorder;
class SecondRecorder;

/*
 * 写库分摊到采样周期的空闲时间里。主循环每个周期先采样，再在下一次采样之前一批一批地写库，
 * 估计写不完下一批就停，留到下一个周期接着写。这样一轮写库再大（午夜 10 万点约 20 万行，
 * 一次写完要 7 到 11 秒）也不会让采样停下来；代价是这一轮的行晚几个周期才全部进库。
 *
 * - 到了写库间隔调用 startMinuteRound()、startSecondRound()。上一轮还没写完时不打断它，
 *   记下来，等它写完马上开下一轮（这期间改动、已经写过去的段在下一轮写）。
 * - writeUntil() 先写秒级（批小、间隔短），再写分钟级。每个周期至少写一批，保证写库跟得上；
 *   之后按最近几批里最长的耗时估计下一批，估计会超过时限就停。
 * - 一轮里失败的批保留待写，下一轮再写；这一轮结束时由 takeFailure() 报一次。
 */
class FlushPacer {
public:
    /* 一个记录器这一轮的情况：写完后要不要马上再开一轮，这一轮有没有失败过、最后的原因。 */
    struct Round {
        bool again;
        bool failed;
        QString error;

        Round();
    };

    FlushPacer(Recorder *minute, SecondRecorder *second);

    void startMinuteRound();
    void startSecondRound();

    /* 一批一批地写，直到估计下一批会超过 deadlineMs（clock 的时间轴）。返回写了几批。 */
    int writeUntil(const QElapsedTimer &clock, qint64 deadlineMs);

    /* 分钟级、秒级都没有在写的一轮。 */
    bool idle() const;

    /* 有一轮结束时带着失败：返回真并给出最后一次失败的原因，取后清空。 */
    bool takeFailure(QString *what);

    /* 最近几批里最长的一批耗时（毫秒），用来估计下一批。 */
    qint64 batchEstimateMs() const;

private:
    FlushPacer(const FlushPacer &) = delete;
    FlushPacer &operator=(const FlushPacer &) = delete;

    Recorder *m_minute;
    SecondRecorder *m_second;
    Round m_minuteRound;
    Round m_secondRound;
    QString m_failure;
    qint64 m_estimateMs;
};

} // namespace hisstore
} // namespace arp

#endif
