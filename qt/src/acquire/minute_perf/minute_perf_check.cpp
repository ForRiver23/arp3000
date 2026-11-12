/* 分钟级数据性能：从 Modbus TCP 模拟器读测点，写入一天的 HTDAYSTORE_DATA。
 * 曲线字节与画面 chart_data_service 的 QDataStream（Qt_5_0，大端）一致，点数不超过 10000。
 * 模拟器进程是 minute_sim_server，寄存器值由 libmodbus 从站给出。
 */

#include "arp/protocol/modbus_tcp_session.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QVariant>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

namespace {

const int kSlave = 1;
const int kChunk = 125;
const int kPeriod = 1440;
const int kStorePeriodSec = 60;
const char kDay[] = "2026-01-01";
const char kYmd[] = "2026-01-01 00:00:00";

struct Options {
    int points;
    int minutes;
    int modbusPort;
    int controlPort;
    QString databasePath;

    Options()
        : points(100000)
        , minutes(kPeriod)
        , modbusPort(15020)
        , controlPort(15021)
        , databasePath(QDir::tempPath() + QString::fromLatin1("/arp-minute-perf.sqlite"))
    {
    }
};

struct PointStat {
    double minValue;
    double maxValue;
    double sum;
    int minMinute;
    int maxMinute;

    PointStat()
        : minValue(0.0)
        , maxValue(0.0)
        , sum(0.0)
        , minMinute(0)
        , maxMinute(0)
    {
    }
};

struct Socket {
    int fd;

    Socket()
        : fd(-1)
    {
    }

    ~Socket()
    {
        if (fd >= 0) {
            ::close(fd);
        }
    }

private:
    Socket(const Socket&);
    Socket& operator=(const Socket&);
};

int pointValue(int point, int minute)
{
    const int angle = (minute + (point % kPeriod)) % kPeriod;
    const int tri = angle < 720 ? angle : kPeriod - angle;
    const int base = (point % 500) * 10;
    return base + tri;
}

void fail(const char* text)
{
    std::fprintf(stderr, "失败：%s\n", text);
}

bool parseInt(const QString& text, int minValue, int maxValue, int* out)
{
    bool ok = false;
    const int value = text.toInt(&ok);
    if (!ok || value < minValue || value > maxValue) {
        return false;
    }
    *out = value;
    return true;
}

bool parseOptions(const QStringList& args, Options* out)
{
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            std::printf("用法：arp_minute_perf_check [--points 测点数] [--minutes 分钟数]\n"
                        "      [--modbus-port 端口] [--control-port 端口] [--db 路径]\n"
                        "默认 100000 个测点、1440 分钟。测点数须为偶数，每一半不超过 65535。\n");
            return false;
        }
        if (i + 1 >= args.size()) {
            fail("参数缺少取值");
            return false;
        }
        const QString value = args.at(++i);
        if (arg == QLatin1String("--points")) {
            if (!parseInt(value, 2, 131070, &out->points) || (out->points % 2) != 0
                || out->points / 2 > 65535) {
                fail("测点数无效");
                return false;
            }
        } else if (arg == QLatin1String("--minutes")) {
            if (!parseInt(value, 1, kPeriod, &out->minutes)) {
                fail("分钟数须在 1 到 1440");
                return false;
            }
        } else if (arg == QLatin1String("--modbus-port")) {
            if (!parseInt(value, 1, 65535, &out->modbusPort)) {
                fail("采集口无效");
                return false;
            }
        } else if (arg == QLatin1String("--control-port")) {
            if (!parseInt(value, 1, 65535, &out->controlPort)) {
                fail("控制口无效");
                return false;
            }
        } else if (arg == QLatin1String("--db")) {
            if (value.isEmpty()) {
                fail("数据库路径为空");
                return false;
            }
            out->databasePath = value;
        } else {
            fail("未知参数");
            return false;
        }
    }
    if (out->modbusPort == out->controlPort) {
        fail("两个端口不能相同");
        return false;
    }
    return true;
}

bool setTimeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = 10;
    tv.tv_usec = 0;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0) {
        return false;
    }
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) != 0) {
        return false;
    }
    const int nodelay = 1;
    return setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay)) == 0;
}

bool connectLoopback(Socket* socket, int port)
{
    const int fd = ::socket(PF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    if (fd < 0) {
        return false;
    }
    if (!setTimeout(fd)) {
        ::close(fd);
        return false;
    }
    struct sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return false;
    }
    socket->fd = fd;
    return true;
}

bool writeAll(int fd, const char* data, int size)
{
    int sent = 0;
    while (sent < size) {
        const ssize_t n = ::write(fd, data + sent, static_cast<size_t>(size - sent));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        sent += static_cast<int>(n);
    }
    return true;
}

bool readExact(int fd, char* data, int size)
{
    int got = 0;
    while (got < size) {
        const ssize_t n = ::read(fd, data + got, static_cast<size_t>(size - got));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        got += static_cast<int>(n);
    }
    return true;
}

bool readLine(int fd, QByteArray* line)
{
    line->clear();
    for (;;) {
        char ch = 0;
        if (!readExact(fd, &ch, 1)) {
            return false;
        }
        if (ch == '\n') {
            return true;
        }
        line->append(ch);
        if (line->size() > 64) {
            return false;
        }
    }
}

bool setMinute(const Socket& control, int minute)
{
    char request[32];
    const int length = std::snprintf(request, sizeof(request), "minute %d\n", minute);
    if (length < 0 || !writeAll(control.fd, request, length)) {
        fail("发送分钟切换失败");
        return false;
    }
    QByteArray reply;
    if (!readLine(control.fd, &reply)) {
        fail("读取分钟切换应答失败");
        return false;
    }
    const QByteArray expect = QByteArray("ok ") + QByteArray::number(minute);
    if (reply != expect) {
        std::fprintf(stderr, "失败：分钟切换应答 %s\n", reply.constData());
        return false;
    }
    return true;
}

bool readFrame(const Socket& link, QByteArray* frame)
{
    char head[6];
    if (!readExact(link.fd, head, 6)) {
        return false;
    }
    const int length = (static_cast<unsigned char>(head[4]) << 8) | static_cast<unsigned char>(head[5]);
    if (length < 2 || length > 260) {
        return false;
    }
    frame->resize(6 + length);
    std::memcpy(frame->data(), head, 6);
    return readExact(link.fd, frame->data() + 6, length);
}

bool readRegisters(Socket* link, quint16* transaction, int function, int address, int count,
    quint16* dest)
{
    int offset = 0;
    while (offset < count) {
        int quantity = count - offset;
        if (quantity > kChunk) {
            quantity = kChunk;
        }
        arp::protocol::ModbusRequest request;
        request.slaveAddress = static_cast<quint8>(kSlave);
        request.function = function;
        request.channel = static_cast<quint16>(address + offset);
        request.quantity = static_cast<quint16>(quantity);
        QByteArray requestFrame;
        if (arp::protocol::ModbusTcpSession::encodeRequest(request, *transaction, &requestFrame)
            != arp::protocol::SessionOk) {
            fail("编码 Modbus 请求失败");
            return false;
        }
        *transaction = static_cast<quint16>(*transaction == 65535 ? 1 : *transaction + 1);
        if (!writeAll(link->fd, requestFrame.constData(), requestFrame.size())) {
            fail("发送 Modbus 请求失败");
            return false;
        }
        QByteArray responseFrame;
        if (!readFrame(*link, &responseFrame)) {
            fail("读取 Modbus 应答失败");
            return false;
        }
        arp::protocol::ModbusMessage message;
        if (arp::protocol::ModbusTcpSession::decodeFrame(responseFrame, true, quantity, &message)
                != arp::protocol::SessionOk
            || message.exception || message.registers.size() != quantity) {
            fail("Modbus 应答无效");
            return false;
        }
        for (int i = 0; i < quantity; ++i) {
            dest[offset + i] = message.registers.at(i);
        }
        offset += quantity;
    }
    return true;
}

void appendBe32(QByteArray* out, quint32 value)
{
    char bytes[4];
    bytes[0] = static_cast<char>((value >> 24) & 0xffu);
    bytes[1] = static_cast<char>((value >> 16) & 0xffu);
    bytes[2] = static_cast<char>((value >> 8) & 0xffu);
    bytes[3] = static_cast<char>(value & 0xffu);
    out->append(bytes, 4);
}

void appendBeDouble(QByteArray* out, double value)
{
    quint64 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    char bytes[8];
    for (int i = 0; i < 8; ++i) {
        bytes[i] = static_cast<char>((bits >> (56 - 8 * i)) & 0xffu);
    }
    out->append(bytes, 8);
}

bool readBeDouble(const QByteArray& blob, int count, int index, double* out)
{
    if (index < 0 || index >= count || blob.size() != 4 + count * 8) {
        return false;
    }
    const unsigned char* raw = reinterpret_cast<const unsigned char*>(blob.constData());
    const quint32 stored = (quint32(raw[0]) << 24) | (quint32(raw[1]) << 16) | (quint32(raw[2]) << 8)
        | quint32(raw[3]);
    if (stored != static_cast<quint32>(count)) {
        return false;
    }
    const unsigned char* src = raw + 4 + index * 8;
    quint64 bits = 0;
    for (int i = 0; i < 8; ++i) {
        bits = (bits << 8) | src[i];
    }
    std::memcpy(out, &bits, sizeof(*out));
    return true;
}

QString minuteStamp(int minute)
{
    const int hour = minute / 60;
    const int min = minute % 60;
    return QString::fromLatin1("%1 %2:%3:00")
        .arg(QLatin1String(kDay))
        .arg(hour, 2, 10, QLatin1Char('0'))
        .arg(min, 2, 10, QLatin1Char('0'));
}

bool execSql(QSqlDatabase* db, const char* sql)
{
    QSqlQuery query(*db);
    if (!query.exec(QString::fromLatin1(sql))) {
        std::fprintf(stderr, "失败：%s\n%s\n", sql, query.lastError().text().toUtf8().constData());
        return false;
    }
    return true;
}

void encodeSeries(const std::vector<quint16>& samples, int points, int minutes, int point, int step,
    QByteArray* blob)
{
    blob->resize(0);
    appendBe32(blob, static_cast<quint32>(minutes / step));
    for (int minute = 0; minute < minutes; minute += step) {
        const size_t index = static_cast<size_t>(minute) * static_cast<size_t>(points)
            + static_cast<size_t>(point);
        appendBeDouble(blob, static_cast<double>(samples[index]));
    }
}

bool curveMatches(const QByteArray& blob, int point, int minutes)
{
    QDataStream stream(blob);
    stream.setVersion(QDataStream::Qt_5_0);
    stream.setByteOrder(QDataStream::BigEndian);
    qint32 count = 0;
    stream >> count;
    if (count != minutes) {
        return false;
    }
    for (int minute = 0; minute < minutes; ++minute) {
        double value = 0.0;
        stream >> value;
        if (stream.status() != QDataStream::Ok) {
            return false;
        }
        if (value != static_cast<double>(pointValue(point, minute))) {
            return false;
        }
    }
    return true;
}

int percentile(std::vector<int> values, int percent)
{
    if (values.empty()) {
        return 0;
    }
    std::sort(values.begin(), values.end());
    int index = static_cast<int>(values.size()) * percent / 100;
    if (index >= static_cast<int>(values.size())) {
        index = static_cast<int>(values.size()) - 1;
    }
    return values[static_cast<size_t>(index)];
}

bool runCheck(const Options& options)
{
    const int half = options.points / 2;
    const size_t sampleCount = static_cast<size_t>(options.points) * static_cast<size_t>(options.minutes);
    std::vector<quint16> samples;
    std::vector<PointStat> stats;
    std::vector<int> scanMs;
    try {
        samples.resize(sampleCount);
        stats.resize(static_cast<size_t>(options.points));
        scanMs.reserve(static_cast<size_t>(options.minutes));
    } catch (const std::bad_alloc&) {
        fail("样本内存不足");
        return false;
    }

    Socket link;
    Socket control;
    if (!connectLoopback(&link, options.modbusPort)) {
        fail("连接采集口失败");
        return false;
    }
    if (!connectLoopback(&control, options.controlPort)) {
        fail("连接控制口失败");
        return false;
    }

    quint16 transaction = 1;
    double valueSum = 0.0;
    qint64 mismatched = 0;
    QElapsedTimer acquireTimer;
    acquireTimer.start();
    for (int minute = 0; minute < options.minutes; ++minute) {
        QElapsedTimer scanTimer;
        scanTimer.start();
        if (!setMinute(control, minute)) {
            return false;
        }
        quint16* holding = &samples[static_cast<size_t>(minute) * static_cast<size_t>(options.points)];
        if (!readRegisters(&link, &transaction, arp::protocol::ModbusReadHoldingRegisters, 0, half, holding)) {
            return false;
        }
        if (!readRegisters(&link, &transaction, arp::protocol::ModbusReadInputRegisters, 0, half,
                holding + half)) {
            return false;
        }
        scanMs.push_back(static_cast<int>(scanTimer.elapsed()));
        for (int point = 0; point < options.points; ++point) {
            const int actual = holding[point];
            const int expect = pointValue(point, minute);
            if (actual != expect) {
                std::fprintf(stderr, "失败：测点 %d 分钟 %d 期望 %d 实际 %d\n", point, minute, expect, actual);
                ++mismatched;
                return false;
            }
            const double value = static_cast<double>(actual);
            valueSum += value;
            PointStat* stat = &stats[static_cast<size_t>(point)];
            if (minute == 0) {
                stat->minValue = value;
                stat->maxValue = value;
                stat->sum = value;
                stat->minMinute = 0;
                stat->maxMinute = 0;
            } else {
                stat->sum += value;
                if (value < stat->minValue) {
                    stat->minValue = value;
                    stat->minMinute = minute;
                }
                if (value > stat->maxValue) {
                    stat->maxValue = value;
                    stat->maxMinute = minute;
                }
            }
        }
        if ((minute + 1) % 60 == 0 || minute + 1 == options.minutes) {
            std::fprintf(stderr, "采集 %d/%d 分钟，最近一分钟 %d ms\n", minute + 1, options.minutes,
                scanMs.back());
        }
    }
    const qint64 acquireMs = acquireTimer.elapsed();
    if (mismatched != 0) {
        return false;
    }

    QFile::remove(options.databasePath);
    QFile::remove(options.databasePath + QString::fromLatin1("-wal"));
    QFile::remove(options.databasePath + QString::fromLatin1("-shm"));
    QSqlDatabase database = QSqlDatabase::addDatabase(QString::fromLatin1("QSQLITE"));
    database.setDatabaseName(options.databasePath);
    if (!database.open()) {
        std::fprintf(stderr, "失败：打开数据库 %s\n", database.lastError().text().toUtf8().constData());
        return false;
    }
    if (!execSql(&database, "PRAGMA journal_mode=WAL") || !execSql(&database, "PRAGMA synchronous=FULL")
        || !execSql(&database, "PRAGMA temp_store=MEMORY") || !execSql(&database, "PRAGMA cache_size=-32768")) {
        return false;
    }
    if (!execSql(&database,
            "CREATE TABLE HTDAYSTORE ("
            "ID INTEGER NOT NULL PRIMARY KEY,"
            "SIGTYPE INTEGER,"
            "SIGID INTEGER,"
            "SIGNAME TEXT,"
            "STOREMODE INTEGER,"
            "STOREPERIOD INTEGER,"
            "SITENAME TEXT,"
            "BAYNAME TEXT,"
            "EQUIPNAME TEXT)")) {
        return false;
    }
    if (!execSql(&database,
            "CREATE TABLE HTDAYSTORE_DATA ("
            "ID INTEGER DEFAULT 0,"
            "LINKID INTEGER NOT NULL,"
            "YMD TEXT NOT NULL,"
            "MAXVALUE REAL,"
            "MINVALUE REAL,"
            "MAXTIME TEXT,"
            "MINTIME TEXT,"
            "AVGVALUE REAL,"
            "SUMVALUE REAL,"
            "PEAKVALUE REAL,"
            "VALLEYVALUE REAL,"
            "CLOCKVALUE BLOB,"
            "CLOCKMETER BLOB,"
            "CURVEVALUE BLOB,"
            "PRIMARY KEY (LINKID, YMD))")) {
        return false;
    }

    if (!database.transaction()) {
        fail("开始事务失败");
        return false;
    }
    QSqlQuery catalog(database);
    QSqlQuery curve(database);
    if (!catalog.prepare(QString::fromLatin1(
            "INSERT INTO HTDAYSTORE (ID, SIGTYPE, SIGID, SIGNAME, STOREMODE, STOREPERIOD, SITENAME, BAYNAME, EQUIPNAME) "
            "VALUES (?, 1, ?, ?, 1, ?, '', '', '')"))
        || !curve.prepare(QString::fromLatin1(
            "INSERT INTO HTDAYSTORE_DATA (ID, LINKID, YMD, MAXVALUE, MINVALUE, MAXTIME, MINTIME, AVGVALUE, "
            "SUMVALUE, PEAKVALUE, VALLEYVALUE, CLOCKVALUE, CLOCKMETER, CURVEVALUE) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"))) {
        fail("准备插入语句失败");
        return false;
    }

    QByteArray curveBlob;
    QByteArray clockBlob;
    curveBlob.reserve(4 + options.minutes * 8);
    const int clockCount = options.minutes / 60;
    if (clockCount > 0) {
        clockBlob.reserve(4 + clockCount * 8);
    }
    const QString ymd = QString::fromLatin1(kYmd);
    QElapsedTimer insertTimer;
    insertTimer.start();
    for (int point = 0; point < options.points; ++point) {
        const int id = point + 1;
        const PointStat& stat = stats[static_cast<size_t>(point)];
        const double average = stat.sum / static_cast<double>(options.minutes);
        catalog.bindValue(0, id);
        catalog.bindValue(1, id);
        catalog.bindValue(2, QString::fromLatin1("YC%1").arg(id));
        catalog.bindValue(3, kStorePeriodSec);
        if (!catalog.exec()) {
            std::fprintf(stderr, "失败：登记测点 %d %s\n", id, catalog.lastError().text().toUtf8().constData());
            return false;
        }
        encodeSeries(samples, options.points, options.minutes, point, 1, &curveBlob);
        if (clockCount > 0) {
            encodeSeries(samples, options.points, clockCount * 60, point, 60, &clockBlob);
        }
        curve.bindValue(0, id);
        curve.bindValue(1, id);
        curve.bindValue(2, ymd);
        curve.bindValue(3, stat.maxValue);
        curve.bindValue(4, stat.minValue);
        curve.bindValue(5, minuteStamp(stat.maxMinute));
        curve.bindValue(6, minuteStamp(stat.minMinute));
        curve.bindValue(7, average);
        curve.bindValue(8, stat.sum);
        curve.bindValue(9, stat.maxValue);
        curve.bindValue(10, stat.minValue);
        if (clockCount > 0) {
            curve.bindValue(11, clockBlob);
        } else {
            curve.bindValue(11, QVariant(QVariant::ByteArray));
        }
        curve.bindValue(12, QVariant(QVariant::ByteArray));
        curve.bindValue(13, curveBlob);
        if (!curve.exec()) {
            std::fprintf(stderr, "失败：写入曲线 %d %s\n", id, curve.lastError().text().toUtf8().constData());
            return false;
        }
        if ((point + 1) % 20000 == 0 || point + 1 == options.points) {
            std::fprintf(stderr, "入库 %d/%d\n", point + 1, options.points);
        }
    }
    if (!database.commit()) {
        std::fprintf(stderr, "失败：提交 %s\n", database.lastError().text().toUtf8().constData());
        return false;
    }
    const qint64 insertMs = insertTimer.elapsed();

    const int probePoint = options.points / 2;
    QElapsedTimer queryTimer;
    queryTimer.start();
    QSqlQuery probe(database);
    probe.prepare(QString::fromLatin1(
        "SELECT CURVEVALUE, CLOCKVALUE FROM HTDAYSTORE_DATA WHERE LINKID = ? AND YMD = ?"));
    probe.bindValue(0, probePoint + 1);
    probe.bindValue(1, ymd);
    if (!probe.exec() || !probe.next()) {
        fail("单点曲线查询没有结果");
        return false;
    }
    const QByteArray probed = probe.value(0).toByteArray();
    const qint64 curveQueryUs = queryTimer.nsecsElapsed() / 1000;
    if (!curveMatches(probed, probePoint, options.minutes)) {
        fail("单点曲线与模拟器不一致");
        return false;
    }
    if (clockCount > 0) {
        const int clockIndex = clockCount / 2;
        double clockValue = 0.0;
        if (!readBeDouble(probe.value(1).toByteArray(), clockCount, clockIndex, &clockValue)
            || clockValue != static_cast<double>(pointValue(probePoint, clockIndex * 60))) {
            fail("整点值与模拟器不一致");
            return false;
        }
    }

    queryTimer.restart();
    QSqlQuery joined(database);
    joined.prepare(QString::fromLatin1(
        "SELECT HTDAYSTORE_DATA.CURVEVALUE FROM HTDAYSTORE_DATA "
        "INNER JOIN HTDAYSTORE ON HTDAYSTORE_DATA.LINKID = HTDAYSTORE.ID "
        "WHERE HTDAYSTORE.SIGID = ? AND HTDAYSTORE.SIGTYPE = 1 AND HTDAYSTORE_DATA.YMD = ?"));
    joined.bindValue(0, 1);
    joined.bindValue(1, ymd);
    if (!joined.exec() || !joined.next()) {
        fail("按信号连接查询没有结果");
        return false;
    }
    const QByteArray joinedBlob = joined.value(0).toByteArray();
    const qint64 joinQueryUs = queryTimer.nsecsElapsed() / 1000;
    if (!curveMatches(joinedBlob, 0, options.minutes)) {
        fail("连接查询的曲线与模拟器不一致");
        return false;
    }

    queryTimer.restart();
    QSqlQuery statQuery(database);
    statQuery.prepare(QString::fromLatin1(
        "SELECT MAXVALUE, MINVALUE, AVGVALUE, SUMVALUE FROM HTDAYSTORE_DATA WHERE LINKID = ? AND YMD = ?"));
    statQuery.bindValue(0, probePoint + 1);
    statQuery.bindValue(1, ymd);
    if (!statQuery.exec() || !statQuery.next()) {
        fail("统计列查询没有结果");
        return false;
    }
    const qint64 statQueryUs = queryTimer.nsecsElapsed() / 1000;
    const PointStat& probeStat = stats[static_cast<size_t>(probePoint)];
    if (statQuery.value(0).toDouble() != probeStat.maxValue || statQuery.value(1).toDouble() != probeStat.minValue
        || statQuery.value(3).toDouble() != probeStat.sum
        || statQuery.value(2).toDouble() != probeStat.sum / static_cast<double>(options.minutes)) {
        fail("统计列与采集值不一致");
        return false;
    }

    queryTimer.restart();
    QSqlQuery total(database);
    if (!total.exec(QString::fromLatin1("SELECT COUNT(*), SUM(SUMVALUE) FROM HTDAYSTORE_DATA")) || !total.next()) {
        fail("整库合计失败");
        return false;
    }
    const qint64 totalQueryMs = queryTimer.elapsed();
    if (total.value(0).toLongLong() != options.points || total.value(1).toDouble() != valueSum) {
        fail("整库合计与采集值不一致");
        return false;
    }

    const int sliceMinute = options.minutes / 2;
    double sliceSum = 0.0;
    double sliceExpect = 0.0;
    queryTimer.restart();
    QSqlQuery slice(database);
    if (!slice.exec(QString::fromLatin1("SELECT LINKID, CURVEVALUE FROM HTDAYSTORE_DATA ORDER BY LINKID"))) {
        fail("分钟断面查询失败");
        return false;
    }
    int sliceRows = 0;
    while (slice.next()) {
        const int linkId = slice.value(0).toInt();
        double value = 0.0;
        if (!readBeDouble(slice.value(1).toByteArray(), options.minutes, sliceMinute, &value)) {
            fail("分钟断面曲线损坏");
            return false;
        }
        sliceSum += value;
        sliceExpect += static_cast<double>(pointValue(linkId - 1, sliceMinute));
        ++sliceRows;
    }
    const qint64 sliceQueryMs = queryTimer.elapsed();
    if (sliceRows != options.points || sliceSum != sliceExpect) {
        fail("分钟断面与模拟器不一致");
        return false;
    }

    database.close();
    const qint64 dbBytes = QFileInfo(options.databasePath).size();
    const double acquireSec = acquireMs > 0 ? static_cast<double>(acquireMs) / 1000.0 : 0.0;
    const double sampleRate = acquireSec > 0.0 ? static_cast<double>(sampleCount) / acquireSec : 0.0;
    qint64 scanSum = 0;
    for (size_t i = 0; i < scanMs.size(); ++i) {
        scanSum += scanMs[i];
    }
    const int scanAvg = scanMs.empty() ? 0 : static_cast<int>(scanSum / static_cast<qint64>(scanMs.size()));
    const int scanP50 = percentile(scanMs, 50);
    const int scanP95 = percentile(scanMs, 95);
    const int scanMax = percentile(scanMs, 100);
    const double insertSec = insertMs > 0 ? static_cast<double>(insertMs) / 1000.0 : 0.0;
    const double rowRate = insertSec > 0.0 ? static_cast<double>(options.points) / insertSec : 0.0;
    const bool withinMinute = scanMax < 60000;

    std::printf("分钟级数据性能\n");
    std::printf("测点=%d\n", options.points);
    std::printf("分钟数=%d\n", options.minutes);
    std::printf("样本=%lld\n", static_cast<long long>(sampleCount));
    std::printf("存储周期秒=%d\n", kStorePeriodSec);
    std::printf("采集毫秒=%lld\n", static_cast<long long>(acquireMs));
    std::printf("单分钟扫描平均毫秒=%d\n", scanAvg);
    std::printf("单分钟扫描p50毫秒=%d\n", scanP50);
    std::printf("单分钟扫描p95毫秒=%d\n", scanP95);
    std::printf("单分钟扫描最大毫秒=%d\n", scanMax);
    std::printf("采集吞吐样本每秒=%.1f\n", sampleRate);
    std::printf("入库毫秒=%lld\n", static_cast<long long>(insertMs));
    std::printf("入库吞吐行每秒=%.1f\n", rowRate);
    std::printf("库字节=%lld\n", static_cast<long long>(dbBytes));
    std::printf("单点曲线查询微秒=%lld\n", static_cast<long long>(curveQueryUs));
    std::printf("按信号连接查询微秒=%lld\n", static_cast<long long>(joinQueryUs));
    std::printf("统计列查询微秒=%lld\n", static_cast<long long>(statQueryUs));
    std::printf("整库合计毫秒=%lld\n", static_cast<long long>(totalQueryMs));
    std::printf("分钟断面毫秒=%lld\n", static_cast<long long>(sliceQueryMs));
    std::printf("断面分钟=%d\n", sliceMinute);
    std::printf("单分钟扫描小于60秒=%s\n", withinMinute ? "是" : "否");
    std::printf("核对样本=%lld\n", static_cast<long long>(sampleCount));
    std::printf("库路径=%s\n", options.databasePath.toUtf8().constData());
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    Options options;
    if (app.arguments().size() == 2 && app.arguments().at(1) == QLatin1String("--help")) {
        parseOptions(app.arguments(), &options);
        return 0;
    }
    if (!parseOptions(app.arguments(), &options)) {
        return 2;
    }
    if (!runCheck(options)) {
        return 1;
    }
    return 0;
}
