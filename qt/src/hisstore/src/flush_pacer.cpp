#include "arp/hisstore/flush_pacer.h"

#include "arp/hisstore/recorder.h"
#include "arp/hisstore/second_recorder.h"

#include <QElapsedTimer>

namespace arp {
namespace hisstore {

namespace {

/*
 * 写一批（Recorder 与 SecondRecorder 的分摊接口相同）。这一轮写完时，失败过就把原因加上 label
 * 记进 failure，要求过补开就马上开下一轮。
 */
template <typename R>
void writeBatchOf(R *recorder, FlushPacer::Round *round, const QString &label, QString *failure) {
    QString error;
    if (!recorder->flushNext(&error)) {
        round->failed = true;
        round->error = error;
    }
    if (recorder->flushPending()) {
        return;
    }
    if (round->failed) {
        *failure = QStringLiteral("%1: %2").arg(label, round->error);
        round->failed = false;
    }
    if (round->again) {
        round->again = false;
        recorder->startFlush();
    }
}

} // namespace

FlushPacer::Round::Round()
    : again(false)
    , failed(false)
{
}

FlushPacer::FlushPacer(Recorder *minute, SecondRecorder *second)
    : m_minute(minute)
    , m_second(second)
    , m_estimateMs(0)
{
}

void FlushPacer::startMinuteRound() {
    if (m_minute->flushPending()) {
        m_minuteRound.again = true;
        return;
    }
    m_minute->startFlush();
}

void FlushPacer::startSecondRound() {
    if (m_second->flushPending()) {
        m_secondRound.again = true;
        return;
    }
    m_second->startFlush();
}

bool FlushPacer::idle() const {
    return !m_minute->flushPending() && !m_second->flushPending();
}

qint64 FlushPacer::batchEstimateMs() const {
    return m_estimateMs;
}

int FlushPacer::writeUntil(const QElapsedTimer &clock, qint64 deadlineMs) {
    int batches = 0;
    while (!idle()) {
        const qint64 startMs = clock.elapsed();
        if (batches > 0 && startMs + m_estimateMs > deadlineMs) {
            break;
        }
        /* 秒级优先：批小、间隔短。 */
        if (m_second->flushPending()) {
            writeBatchOf(m_second, &m_secondRound, QStringLiteral("秒级"), &m_failure);
        } else {
            writeBatchOf(m_minute, &m_minuteRound, QStringLiteral("分钟级"), &m_failure);
        }
        const qint64 costMs = clock.elapsed() - startMs;
        /* 估计取最近几批里最长的：每批衰减四分之一，遇到更长的就换成它。 */
        m_estimateMs = qMax(costMs, m_estimateMs - m_estimateMs / 4);
        ++batches;
    }
    return batches;
}

bool FlushPacer::takeFailure(QString *what) {
    if (m_failure.isEmpty()) {
        return false;
    }
    if (what != nullptr) {
        *what = m_failure;
    }
    m_failure.clear();
    return true;
}

} // namespace hisstore
} // namespace arp
