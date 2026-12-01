#include "image_sync.h"

#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace arp {
namespace standby {
namespace {

// 报文前缀：第一个字节固定为 'I'，第二个字节是 ImageSync 的标签。
const char kPrefix = 'I';
const char kKindDelta = 1;
const char kKindCheck = 2;
// 一帧正文的字节预算，留出 netbus 帧里进程名与字段名的余量（netbus 正文上限 60000）。
const int kFrameBudget = 56000;
// 主机扫描周期与校核周期。校核每次发一片，每片 kCheckShard 个点。
const qint64 kScanPeriodMs = 100;
const qint64 kCheckPeriodMs = 100;
// 主机每秒发一次数据存活保活：即使断面稳定无增量或空点表，只要主机前置心跳正常，备机人机就不误报中断；
// 主机前置停了则保活携带 0，备机不再续命，按时显中断。
const qint64 kKeepalivePeriodMs = 1000;
const std::size_t kCheckShard = 2000;
// 成批读断面时每批的点数：一批在一次加锁里读完，持锁几十微秒。
const std::size_t kReadChunk = 1024;
// 主机重发缓冲最多留这么多帧（10 万点每秒全变时约 35 帧每秒，够 30 秒）。
const int kHistoryFrames = 1024;
// 备机乱序缓存的上限，超过就放弃补帧，请求全量。
const int kPendingFrames = 2048;
const qint64 kAckPeriodMs = 100;
// A、B 两个平面是两条 TCP 连接，同一序列的帧可能先从慢的那条到，短时乱序是正常的；
// 缺号持续这么久才请求重发，免得把乱序当丢帧。
const qint64 kGapWaitMs = 300;
const qint64 kRequestRetryMs = 500;
const qint64 kResendQuietMs = 200;
// 发送窗口与单轮发帧限流：单轮最多发 8 帧（约 440 KB），在途未确认帧达到 48 帧即暂停增量扫描，
// 防止备机拥塞或失联时反相放开限流导致突发灌满双网缓冲并拖垮心跳。
const int kMaxFramesPerScanTick = 8;
const quint64 kMaxInFlightWindow = 48;

void putU8(QByteArray *out, quint8 value)
{
    out->append(static_cast<char>(value));
}

void putU64(QByteArray *out, quint64 value)
{
    char bytes[8];
    for (int i = 0; i < 8; ++i) {
        bytes[i] = static_cast<char>((value >> (8 * i)) & 0xffu);
    }
    out->append(bytes, 8);
}

// 无符号变长整数（每字节 7 位，高位表示后面还有）。
void putVar(QByteArray *out, quint64 value)
{
    while (value >= 0x80u) {
        out->append(static_cast<char>((value & 0x7fu) | 0x80u));
        value >>= 7;
    }
    out->append(static_cast<char>(value));
}

quint64 zigzag(qint64 value)
{
    return (static_cast<quint64>(value) << 1) ^ static_cast<quint64>(value >> 63);
}

qint64 unzigzag(quint64 value)
{
    return static_cast<qint64>(value >> 1) ^ -static_cast<qint64>(value & 1u);
}

void putDouble(QByteArray *out, double value)
{
    quint64 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    putU64(out, bits);
}

bool sameRecord(const ImageRecord &a, const ImageRecord &b)
{
    return a.id == b.id && std::memcmp(&a.value, &b.value, sizeof(double)) == 0
        && a.status == b.status && a.time == b.time && a.extra == b.extra;
}

class Reader {
public:
    explicit Reader(const QByteArray &data, int pos = 0)
        : m_data(data)
        , m_pos(pos)
        , m_ok(true)
    {
    }

    int remaining() const
    {
        return m_pos < m_data.size() ? (m_data.size() - m_pos) : 0;
    }

    quint8 u8()
    {
        if (m_pos + 1 > m_data.size()) {
            m_ok = false;
            return 0;
        }
        return static_cast<quint8>(m_data.at(m_pos++));
    }

    quint64 u64()
    {
        if (m_pos + 8 > m_data.size()) {
            m_ok = false;
            return 0;
        }
        quint64 value = 0;
        for (int i = 0; i < 8; ++i) {
            value |= static_cast<quint64>(static_cast<quint8>(m_data.at(m_pos + i))) << (8 * i);
        }
        m_pos += 8;
        return value;
    }

    quint64 var()
    {
        quint64 value = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (m_pos >= m_data.size()) {
                m_ok = false;
                return 0;
            }
            const quint8 byte = static_cast<quint8>(m_data.at(m_pos++));
            value |= static_cast<quint64>(byte & 0x7fu) << shift;
            if ((byte & 0x80u) == 0) {
                return value;
            }
        }
        m_ok = false;
        return 0;
    }

    double real()
    {
        const quint64 bits = u64();
        double value = 0.0;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    bool ok() const
    {
        return m_ok;
    }

private:
    const QByteArray &m_data;
    int m_pos;
    bool m_ok;
};

// 把记录装成帧的「段」：每段一个表号、记录数和记录。ID 与时间按与上一条的差编码。
class FrameBuilder {
public:
    FrameBuilder()
        : m_sections(0)
        , m_table(-1)
        , m_count(0)
        , m_prevId(0)
        , m_prevTime(0)
        , m_records(0)
    {
    }

    void add(int table, const ImageRecord &record)
    {
        if (table != m_table) {
            closeSection();
            m_table = table;
        }
        putVar(&m_section, zigzag(record.id - m_prevId));
        putDouble(&m_section, record.value);
        putVar(&m_section, zigzag(record.status));
        putVar(&m_section, zigzag(record.time - m_prevTime));
        putVar(&m_section, zigzag(record.extra));
        m_prevId = record.id;
        m_prevTime = record.time;
        m_count += 1;
        m_records += 1;
    }

    bool full() const
    {
        return m_body.size() + m_section.size() >= kFrameBudget;
    }

    bool empty() const
    {
        return m_records == 0;
    }

    quint64 records() const
    {
        return m_records;
    }

    // 取出「段数 + 各段」并清空，接着装下一帧。
    QByteArray take()
    {
        closeSection();
        QByteArray out;
        putU8(&out, static_cast<quint8>(m_sections));
        out.append(m_body);
        m_body.clear();
        m_sections = 0;
        m_records = 0;
        return out;
    }

private:
    void closeSection()
    {
        if (m_count > 0) {
            putU8(&m_body, static_cast<quint8>(m_table));
            putVar(&m_body, m_count);
            m_body.append(m_section);
            m_sections += 1;
        }
        m_section.clear();
        m_table = -1;
        m_count = 0;
        m_prevId = 0;
        m_prevTime = 0;
    }

    QByteArray m_body;
    QByteArray m_section;
    int m_sections;
    int m_table;
    quint64 m_count;
    qint64 m_prevId;
    qint64 m_prevTime;
    quint64 m_records;
};

// 按 ID 成批读一个断面表。found 为假的点不在本机实时库里，不同步。
void readImages(int table, const std::vector<std::int64_t> &ids, std::vector<ImageRecord> *out,
                std::vector<bool> *found)
{
    rtdb::RtdbMng &db = rtdb::RtdbMng::instance();
    out->assign(ids.size(), ImageRecord());
    if (table == ImageAnalog) {
        std::vector<rtdb::AnalogValue> values;
        db.readYcBatch(ids, &values, found);
        for (std::size_t i = 0; i < values.size(); ++i) {
            ImageRecord &r = (*out)[i];
            r.id = ids[i];
            r.value = values[i].REALVALUE;
            r.status = values[i].STATUS;
            r.time = values[i].CURRENTTIMETAG;
            r.extra = values[i].BREAKLIMIT;
        }
    } else if (table == ImageDigital) {
        std::vector<rtdb::DigitalValue> values;
        db.readYxBatch(ids, &values, found);
        for (std::size_t i = 0; i < values.size(); ++i) {
            ImageRecord &r = (*out)[i];
            r.id = ids[i];
            r.value = values[i].REALVALUE;
            r.status = values[i].STATUS;
            r.time = values[i].CURRENTTIMETAG;
            r.extra = values[i].unacked;
        }
    } else {
        std::vector<rtdb::PowerValue> values;
        db.readPowerBatch(ids, &values, found);
        for (std::size_t i = 0; i < values.size(); ++i) {
            ImageRecord &r = (*out)[i];
            r.id = ids[i];
            r.value = values[i].REALVALUE;
            r.status = values[i].STATUS;
            r.time = values[i].CURRENTTIMETAG;
            r.extra = 0;
        }
    }
}

// 返回写成的条数。
int writeImages(int table, const std::vector<ImageRecord> &records)
{
    rtdb::RtdbMng &db = rtdb::RtdbMng::instance();
    if (table == ImageAnalog) {
        std::vector<rtdb::AnalogValue> values(records.size());
        for (std::size_t i = 0; i < records.size(); ++i) {
            values[i].YCSIGNALID = records[i].id;
            values[i].REALVALUE = records[i].value;
            values[i].STATUS = records[i].status;
            values[i].CURRENTTIMETAG = records[i].time;
            values[i].BREAKLIMIT = records[i].extra;
        }
        return db.updateYcImages(values);
    } else if (table == ImageDigital) {
        std::vector<rtdb::DigitalValue> values(records.size());
        for (std::size_t i = 0; i < records.size(); ++i) {
            values[i].YXSIGNALID = records[i].id;
            values[i].REALVALUE = records[i].value;
            values[i].STATUS = records[i].status;
            values[i].CURRENTTIMETAG = records[i].time;
            values[i].unacked = records[i].extra;
        }
        return db.updateYxImages(values);
    } else {
        std::vector<rtdb::PowerValue> values(records.size());
        for (std::size_t i = 0; i < records.size(); ++i) {
            values[i].YMSIGNALID = records[i].id;
            values[i].REALVALUE = records[i].value;
            values[i].STATUS = records[i].status;
            values[i].CURRENTTIMETAG = records[i].time;
        }
        return db.writePowers(values);
    }
}

QByteArray controlMessage(char tag, quint64 epoch, quint64 seq)
{
    QByteArray out;
    out.append(kPrefix);
    out.append(tag);
    putU64(&out, epoch);
    putU64(&out, seq);
    return out;
}

}  // namespace

ImageSync::ImageSync()
    : m_master(false)
    , m_epoch(0)
    , m_nextSeq(1)
    , m_lastScanMs(-kScanPeriodMs)
    , m_lastCheckMs(-kCheckPeriodMs)
    , m_lastKeepaliveMs(-kKeepalivePeriodMs)
    , m_checkTable(0)
    , m_checkOffset(0)
    , m_scanTable(0)
    , m_scanOffset(0)
    , m_scanActive(false)
    , m_windowBaseSeq(0)
    , m_lastResendFrom(0)
    , m_lastResendMs(-kResendQuietMs)
    , m_peerEpoch(0)
    , m_expectedSeq(0)
    , m_haveExpected(false)
    , m_lastAckMs(0)
    , m_gapSinceMs(-1)
    , m_lastRequestMs(-kRequestRetryMs)
    , m_wantFull(false)
    , m_dropFrames(0)
    , m_capacityWarning(&rtdb::RtdbMng::instance())
{
}

void ImageSync::dropNextFrames(int count)
{
    m_dropFrames = count;
}

void ImageSync::setIds(ImageTable table, const std::vector<qint64> &ids)
{
    TableState &state = m_tables[table];
    state.ids = ids;
    state.shadow.assign(ids.size(), ImageRecord());
    state.known.assign(ids.size(), 0);
}

bool ImageSync::isSyncMessage(const QByteArray &payload)
{
    return payload.size() >= 2 && payload.at(0) == kPrefix;
}

const ImageSyncStats &ImageSync::stats() const
{
    return m_stats;
}

void ImageSync::becomeMaster(quint64 epoch)
{
    m_master = true;
    m_epoch = epoch;
    m_stats.epoch = epoch;
    m_nextSeq = 1;
    m_history.clear();
    m_stats.ackedSeq = 0;
    for (int t = 0; t < kImageTableCount; ++t) {
        std::fill(m_tables[t].known.begin(), m_tables[t].known.end(), 0);
    }
    m_checkTable = 0;
    m_checkOffset = 0;
    m_scanTable = 0;
    m_scanOffset = 0;
    m_scanActive = false;
    m_windowBaseSeq = 0;
    m_lastKeepaliveMs = -kKeepalivePeriodMs;
}

void ImageSync::becomeStandby()
{
    m_master = false;
    m_history.clear();
    m_peerEpoch = 0;
    m_haveExpected = false;
    m_pending.clear();
    m_gapSinceMs = -1;
    m_wantFull = false;
}

bool ImageSync::sendRaw(const QByteArray &payload, netbus::NetBus *bus, const QString &process)
{
    m_stats.framesSent += 1;
    m_stats.bytesSent += static_cast<quint64>(payload.size());
    return bus->send(process, process, netbus::kBusTcp,
                     netbus::NodeEndpoint::fieldNamePlaceholder(), payload);
}

bool ImageSync::sendFrame(char kind, const QByteArray &sections, netbus::NetBus *bus,
                          const QString &process)
{
    QByteArray payload;
    payload.reserve(sections.size() + 20);
    payload.append(kPrefix);
    payload.append(kTagData);
    putU8(&payload, static_cast<quint8>(kind));
    putU64(&payload, m_epoch);
    putU64(&payload, m_nextSeq);
    payload.append(sections);
    // 先进重发缓冲再发：这一帧发不出去（两个平面都断）时，备机发现缺号后还能补。
    m_history.insert(m_nextSeq, payload);
    while (m_history.size() > kHistoryFrames) {
        m_history.erase(m_history.begin());
    }
    m_nextSeq += 1;
    return sendRaw(payload, bus, process);
}

void ImageSync::masterTick(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    if (!m_master) {
        return;
    }
    if (m_scanActive || nowMs - m_lastScanMs >= kScanPeriodMs) {
        if (!m_scanActive) {
            m_lastScanMs = nowMs;
            m_scanTable = 0;
            m_scanOffset = 0;
            m_scanActive = true;
        }
        scan(nowMs, bus, process);
    }
    const quint64 sentSeq = m_nextSeq > 1 ? m_nextSeq - 1 : 0;
    const bool windowFull =
        sentSeq > m_windowBaseSeq && (sentSeq - m_windowBaseSeq) >= kMaxInFlightWindow;
    const qint64 checkPeriod = windowFull ? kKeepalivePeriodMs : kCheckPeriodMs;
    if (nowMs - m_lastCheckMs >= checkPeriod) {
        m_lastCheckMs = nowMs;
        sendCheckShard(bus, process);
    }
    if (nowMs - m_lastKeepaliveMs >= kKeepalivePeriodMs) {
        m_lastKeepaliveMs = nowMs;
        sendKeepalive(bus, process);
    }
}

void ImageSync::sendKeepalive(netbus::NetBus *bus, const QString &process)
{
    const std::int64_t beat = rtdb::RtdbMng::instance().dataBeatMs();
    const std::int64_t nowWall = QDateTime::currentMSecsSinceEpoch();
    const quint64 alive = (beat > 0 && nowWall - beat < rtdb::kDataSilentMs) ? 1u : 0u;
    bus->sendPriority(process, process, netbus::kBusTcp,
                      netbus::NodeEndpoint::fieldNamePlaceholder(),
                      controlMessage(kTagKeepalive, m_epoch, alive));
}

void ImageSync::scan(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    Q_UNUSED(nowMs);
    // 在途未确认帧达到窗口上限时无条件让出本轮等 ACK 或全量重同步，防止对端拥塞停 ACK 后放开洪泛。
    const quint64 sentSeq = m_nextSeq > 1 ? m_nextSeq - 1 : 0;
    if (sentSeq > m_windowBaseSeq && (sentSeq - m_windowBaseSeq) >= kMaxInFlightWindow) {
        return;
    }
    QElapsedTimer clock;
    clock.start();
    FrameBuilder builder;
    std::vector<std::int64_t> chunk;
    std::vector<ImageRecord> records;
    std::vector<bool> found;
    int framesThisTick = 0;
    bool paused = false;
    for (int t = m_scanTable; t < kImageTableCount && !paused; ++t) {
        TableState &state = m_tables[t];
        const std::size_t startFrom = (t == m_scanTable) ? m_scanOffset : 0;
        for (std::size_t from = startFrom; from < state.ids.size() && !paused; from += kReadChunk) {
            const std::size_t count = std::min(kReadChunk, state.ids.size() - from);
            chunk.assign(state.ids.begin() + static_cast<std::ptrdiff_t>(from),
                         state.ids.begin() + static_cast<std::ptrdiff_t>(from + count));
            readImages(t, chunk, &records, &found);
            for (std::size_t i = 0; i < count; ++i) {
                if (!found[i]) {
                    continue;
                }
                const std::size_t at = from + i;
                if (state.known[at] != 0 && sameRecord(state.shadow[at], records[i])) {
                    continue;
                }
                state.shadow[at] = records[i];
                state.known[at] = 1;
                builder.add(t, records[i]);
                if (builder.full()) {
                    m_stats.deltaRecords += builder.records();
                    const bool sentOk = sendFrame(kKindDelta, builder.take(), bus, process);
                    framesThisTick += 1;
                    if (!sentOk || framesThisTick >= kMaxFramesPerScanTick) {
                        m_scanTable = t;
                        m_scanOffset = at + 1;
                        paused = true;
                        break;
                    }
                }
            }
        }
        if (!paused) {
            m_scanTable = t + 1;
            m_scanOffset = 0;
        }
    }
    if (!builder.empty()) {
        m_stats.deltaRecords += builder.records();
        sendFrame(kKindDelta, builder.take(), bus, process);
    }
    if (!paused) {
        m_scanActive = false;
        m_scanTable = 0;
        m_scanOffset = 0;
    }
    const quint64 elapsedUs = static_cast<quint64>(clock.nsecsElapsed() / 1000);
    m_stats.scans += 1;
    m_stats.scanTotalUs += elapsedUs;
    m_stats.scanMaxUs = std::max(m_stats.scanMaxUs, elapsedUs);
}

void ImageSync::sendCheckShard(netbus::NetBus *bus, const QString &process)
{
    // 轮到的表没有点时换下一个表，三个表都没有点就不发。
    for (int tries = 0; tries < kImageTableCount; ++tries) {
        if (m_checkOffset < m_tables[m_checkTable].ids.size()) {
            break;
        }
        m_checkTable = (m_checkTable + 1) % kImageTableCount;
        m_checkOffset = 0;
    }
    TableState &state = m_tables[m_checkTable];
    if (m_checkOffset >= state.ids.size()) {
        return;
    }
    const std::size_t count = std::min(kCheckShard, state.ids.size() - m_checkOffset);
    // 校核帧带的是影子（已经发出去的值），不是现读的值：备机应用完此前的帧后应当与影子一致，
    // 不一致才是真的分叉（比如备机断面被本机进程改过）。现值与影子的差留给下一次扫描当增量发。
    FrameBuilder builder;
    for (std::size_t i = m_checkOffset; i < m_checkOffset + count; ++i) {
        if (state.known[i] == 0) {
            continue;
        }
        builder.add(m_checkTable, state.shadow[i]);
        if (builder.full()) {
            m_stats.checkFrames += 1;
            sendFrame(kKindCheck, builder.take(), bus, process);
        }
    }
    if (!builder.empty()) {
        m_stats.checkFrames += 1;
        sendFrame(kKindCheck, builder.take(), bus, process);
    }
    m_checkOffset += count;
}

void ImageSync::onAck(quint64 epoch, quint64 seq, qint64 nowMs)
{
    Q_UNUSED(nowMs);
    if (epoch != m_epoch) {
        return;
    }
    if (seq > m_stats.ackedSeq) {
        m_stats.ackedSeq = seq;
    }
    if (seq > m_windowBaseSeq) {
        m_windowBaseSeq = seq;
    }
    while (!m_history.isEmpty() && m_history.firstKey() <= seq) {
        m_history.erase(m_history.begin());
    }
}

void ImageSync::onRequest(quint64 epoch, quint64 fromSeq, quint64 toSeq, qint64 nowMs,
                          netbus::NetBus *bus, const QString &process)
{
    const bool resendable = epoch == m_epoch && fromSeq != 0 && !m_history.isEmpty()
        && m_history.firstKey() <= fromSeq && fromSeq < m_nextSeq;
    if (resendable) {
        if (fromSeq == m_lastResendFrom && nowMs - m_lastResendMs < kResendQuietMs) {
            return;
        }
        m_lastResendFrom = fromSeq;
        m_lastResendMs = nowMs;
        // 只补缺的那一段 [fromSeq, toSeq) 并限流单次重发帧数，防止一次重发倾倒数十 MB 阻塞双网。
        int resent = 0;
        for (QMap<quint64, QByteArray>::const_iterator it = m_history.lowerBound(fromSeq);
             it != m_history.constEnd() && (toSeq == 0 || it.key() < toSeq)
             && resent < kMaxFramesPerScanTick;
             ++it, ++resent) {
            m_stats.resentFrames += 1;
            sendRaw(it.value(), bus, process);
        }
        return;
    }
    if (epoch == m_epoch && fromSeq != 0 && fromSeq >= m_nextSeq) {
        return;
    }
    if (fromSeq == 0 && m_lastResendFrom == 0 && nowMs - m_lastResendMs < kResendQuietMs) {
        return;
    }
    m_lastResendFrom = fromSeq;
    m_lastResendMs = nowMs;
    requestFullPass(bus, process);
}

void ImageSync::requestFullPass(netbus::NetBus *bus, const QString &process)
{
    // 补不上（新备机、换了纪元或缓冲里已经没有）：告诉备机从下一帧接着收，影子作废，
    // 下一次扫描把全部点重发一遍。
    m_stats.fullPasses += 1;
    m_history.clear();
    for (int t = 0; t < kImageTableCount; ++t) {
        std::fill(m_tables[t].known.begin(), m_tables[t].known.end(), 0);
    }
    m_lastScanMs = -kScanPeriodMs;
    m_scanTable = 0;
    m_scanOffset = 0;
    m_scanActive = true;
    m_windowBaseSeq = m_nextSeq > 1 ? m_nextSeq - 1 : 0;
    sendRaw(controlMessage(kTagJump, m_epoch, m_nextSeq), bus, process);
}

bool ImageSync::handleMessage(const QByteArray &payload, bool master, qint64 nowMs,
                              netbus::NetBus *bus, const QString &process)
{
    if (!isSyncMessage(payload)) {
        return false;
    }
    const char tag = payload.at(1);
    if (tag == kTagData) {
        if (!master && !m_master) {
            if (m_dropFrames > 0) {
                m_dropFrames -= 1;
                return true;
            }
            onData(payload, bus, process);
        }
        return true;
    }
    Reader reader(payload, 2);
    const quint64 epoch = reader.u64();
    const quint64 seq = reader.u64();
    if (!reader.ok()) {
        return true;
    }
    // 请求可以多带一个结束序号（不含）。没有就是补到最后。
    const quint64 toSeq = payload.size() >= 26 ? reader.u64() : 0;
    if (tag == kTagAck && master && m_master) {
        onAck(epoch, seq, nowMs);
    } else if (tag == kTagRequest && master && m_master) {
        onRequest(epoch, seq, toSeq, nowMs, bus, process);
    } else if (tag == kTagJump && !master && !m_master) {
        onJump(epoch, seq);
    } else if (tag == kTagKeepalive && !master && !m_master) {
        onKeepalive(epoch, seq);
    }
    return true;
}

void ImageSync::onData(const QByteArray &payload, netbus::NetBus *bus, const QString &process)
{
    Q_UNUSED(bus);
    Q_UNUSED(process);
    Reader reader(payload, 2);
    reader.u8();
    const quint64 epoch = reader.u64();
    const quint64 seq = reader.u64();
    if (!reader.ok()) {
        return;
    }
    if (epoch == 0 || epoch < m_peerEpoch) {
        // 拒收旧纪元迟到帧：防止双平面滞后或主备翻转后，旧主机的迟到帧清掉 pending 并覆盖新断面。
        m_stats.duplicateFrames += 1;
        return;
    }
    if (epoch > m_peerEpoch) {
        // 新的更高纪元主机（重启或切换）：从看到的第一帧接着收，并请求一次全量把之前漏的补齐。
        m_stats.epochsSeen += 1;
        m_peerEpoch = epoch;
        m_pending.clear();
        m_haveExpected = false;
        m_wantFull = true;
        m_gapSinceMs = -1;
    }
    if (!m_haveExpected) {
        m_expectedSeq = seq;
        m_haveExpected = true;
    }
    if (seq < m_expectedSeq || m_pending.contains(seq)) {
        m_stats.duplicateFrames += 1;
        return;
    }
    if (seq > m_expectedSeq) {
        if (m_pending.size() >= kPendingFrames) {
            m_pending.clear();
            m_wantFull = true;
            return;
        }
        m_pending.insert(seq, payload);
        return;
    }
    applyFrame(payload);
    m_expectedSeq += 1;
    drainPending();
}

void ImageSync::drainPending()
{
    while (!m_pending.isEmpty() && m_pending.firstKey() == m_expectedSeq) {
        applyFrame(m_pending.first());
        m_pending.erase(m_pending.begin());
        m_expectedSeq += 1;
    }
    if (m_pending.isEmpty()) {
        m_gapSinceMs = -1;
    }
}

void ImageSync::onJump(quint64 epoch, quint64 toSeq)
{
    if (epoch == 0 || epoch < m_peerEpoch) {
        m_stats.duplicateFrames += 1;
        return;
    }
    if (epoch > m_peerEpoch) {
        m_stats.epochsSeen += 1;
        m_peerEpoch = epoch;
        m_pending.clear();
        m_haveExpected = false;
    }
    m_stats.jumps += 1;
    m_wantFull = false;
    // 跳到之前缓存着的帧仍然有效（比丢掉的那几帧新），按序应用；之后从 toSeq 接着收。
    while (!m_pending.isEmpty() && m_pending.firstKey() < toSeq) {
        applyFrame(m_pending.first());
        m_pending.erase(m_pending.begin());
    }
    if (!m_haveExpected || m_expectedSeq < toSeq) {
        m_expectedSeq = toSeq;
        m_haveExpected = true;
    }
    drainPending();
}

void ImageSync::onKeepalive(quint64 epoch, quint64 masterAlive)
{
    if (epoch == 0 || (m_peerEpoch != 0 && epoch != m_peerEpoch)) {
        return;
    }
    if (masterAlive != 0) {
        rtdb::RtdbMng::instance().beatData(QDateTime::currentMSecsSinceEpoch());
    }
}

void ImageSync::applyFrame(const QByteArray &payload)
{
    Reader reader(payload, 2);
    const quint8 kind = reader.u8();
    reader.u64();
    const quint64 seq = reader.u64();
    const int sections = reader.u8();
    // 每条记录至少占 12 字节（4 个 varint 各 >=1 字节 + 8 字节 double），按剩余字节限制预分配防畸形帧 OOM。
    const int kMinRecordBytes = 12;
    std::vector<ImageRecord> records;
    for (int s = 0; s < sections && reader.ok(); ++s) {
        const int table = reader.u8();
        const quint64 count = reader.var();
        const quint64 maxRecords = static_cast<quint64>(reader.remaining() / kMinRecordBytes);
        if (!reader.ok() || table < 0 || table >= kImageTableCount || count > maxRecords) {
            return;
        }
        records.clear();
        records.reserve(static_cast<std::size_t>(count));
        qint64 prevId = 0;
        qint64 prevTime = 0;
        for (quint64 i = 0; i < count && reader.ok(); ++i) {
            ImageRecord record;
            record.id = prevId + unzigzag(reader.var());
            record.value = reader.real();
            record.status = unzigzag(reader.var());
            record.time = prevTime + unzigzag(reader.var());
            record.extra = unzigzag(reader.var());
            prevId = record.id;
            prevTime = record.time;
            records.push_back(record);
        }
        if (!reader.ok()) {
            return;
        }
        if (kind == kKindCheck) {
            // 校核：与备机现有断面比较，不一致的点数记为校正。
            std::vector<std::int64_t> ids(records.size());
            for (std::size_t i = 0; i < records.size(); ++i) {
                ids[i] = records[i].id;
            }
            std::vector<ImageRecord> current;
            std::vector<bool> found;
            readImages(table, ids, &current, &found);
            for (std::size_t i = 0; i < records.size(); ++i) {
                if (!found[i] || !sameRecord(current[i], records[i])) {
                    m_stats.corrections += 1;
                }
            }
        }
        const int written = writeImages(table, records);
        // 增量帧表示主机断面刚有真实变化，立即续心跳；稳态无变化或空点表由主机 kTagKeepalive 按主机前置存活续心跳，
        // 校核帧不盲目续命，免得掩盖主机前置离线。
        if (kind == kKindDelta) {
            rtdb::RtdbMng::instance().beatData(QDateTime::currentMSecsSinceEpoch());
        }
        if (written < static_cast<int>(records.size())) {
            noteShortfall(table, static_cast<int>(records.size()) - written);
        }
        m_stats.recordsApplied += records.size();
    }
    m_stats.framesApplied += 1;
    m_stats.appliedSeq = seq;
}

void ImageSync::noteShortfall(int table, int rejected)
{
    // 成批接口在加锁超时时也返回 0，所以先看断面表是否真满了，不满就不是容量问题。
    const rtdb::RtdbMng &db = rtdb::RtdbMng::instance();
    const rtdb::Capacity capacity = db.capacity();
    rtdb::CapacityWarning::Target target = rtdb::CapacityWarning::Target::Power;
    bool full = db.powerCount() >= capacity.powerPoints;
    if (table == ImageAnalog) {
        target = rtdb::CapacityWarning::Target::Analog;
        full = db.analogCount() >= capacity.analogPoints;
    } else if (table == ImageDigital) {
        target = rtdb::CapacityWarning::Target::Digital;
        full = db.digitalCount() >= capacity.digitalPoints;
    }
    QString text;
    if (full && m_capacityWarning.noteBatch(target, rtdb::kNoSlot, rejected, &text)) {
        std::fprintf(stderr, "%s: %s\n", QCoreApplication::applicationName().toUtf8().constData(),
                     text.toUtf8().constData());
    }
}

void ImageSync::sendAck(netbus::NetBus *bus, const QString &process)
{
    if (!m_haveExpected || m_expectedSeq == 0) {
        return;
    }
    sendRaw(controlMessage(kTagAck, m_peerEpoch, m_expectedSeq - 1), bus, process);
}

void ImageSync::sendRequest(quint64 fromSeq, quint64 toSeq, netbus::NetBus *bus,
                            const QString &process)
{
    m_stats.gapRequests += 1;
    QByteArray message = controlMessage(kTagRequest, m_peerEpoch, fromSeq);
    putU64(&message, toSeq);
    sendRaw(message, bus, process);
}

void ImageSync::standbyTick(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    if (m_master || m_peerEpoch == 0) {
        return;
    }
    if (m_wantFull && nowMs - m_lastRequestMs >= kRequestRetryMs) {
        m_lastRequestMs = nowMs;
        sendRequest(0, 0, bus, process);
    }
    if (!m_pending.isEmpty()) {
        if (m_gapSinceMs < 0) {
            m_gapSinceMs = nowMs;
        } else if (nowMs - m_gapSinceMs >= kGapWaitMs
                   && nowMs - m_lastRequestMs >= kRequestRetryMs) {
            m_lastRequestMs = nowMs;
            sendRequest(m_expectedSeq, m_pending.firstKey(), bus, process);
        }
    }
    if (nowMs - m_lastAckMs >= kAckPeriodMs) {
        m_lastAckMs = nowMs;
        sendAck(bus, process);
    }
}

}  // namespace standby
}  // namespace arp
