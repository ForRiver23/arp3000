#include "arp/fep/hub_control.h"

#include "arp/fep/wire_protocol.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QtEndian>
#include <QtNetwork/QLocalSocket>

namespace arp {
namespace fep {

QString hubControlName(const QString& instanceName)
{
    return QStringLiteral("arp3000.%1.fep_hub").arg(instanceName);
}

QByteArray encodeLocalPacket(const QJsonObject& obj)
{
    const QByteArray body = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    QByteArray out(4 + body.size(), '\0');
    qToBigEndian(static_cast<quint32>(body.size()), reinterpret_cast<uchar*>(out.data()));
    if (!body.isEmpty()) {
        std::memcpy(out.data() + 4, body.constData(), static_cast<std::size_t>(body.size()));
    }
    return out;
}

bool extractLocalPackets(QByteArray* rxBuffer, QVector<QJsonObject>* outPackets, QString* error)
{
    if (rxBuffer == nullptr || outPackets == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("本地控制解包参数为空");
        }
        return false;
    }
    while (rxBuffer->size() >= 4) {
        const quint32 len =
            qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(rxBuffer->constData()));
        if (len > kMaxWirePayloadBytes) {
            if (error != nullptr) {
                *error = QStringLiteral("本地控制报文超长：%1 字节").arg(len);
            }
            return false;
        }
        if (rxBuffer->size() < static_cast<int>(4u + len)) {
            break;
        }
        const QByteArray body = rxBuffer->mid(4, static_cast<int>(len));
        rxBuffer->remove(0, static_cast<int>(4u + len));
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(body, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            if (error != nullptr) {
                *error = QStringLiteral("本地控制 JSON 无效：%1").arg(parseError.errorString());
            }
            return false;
        }
        outPackets->append(doc.object());
    }
    return true;
}

QJsonObject statusToJson(const HubStatusSnapshot& snapshot)
{
    QJsonObject root;
    root.insert(QStringLiteral("ok"), true);
    root.insert(QStringLiteral("serverNodeName"), snapshot.serverNodeName);
    root.insert(QStringLiteral("serverRole"), snapshot.serverRole);
    root.insert(QStringLiteral("roleEpoch"), static_cast<double>(snapshot.roleEpoch));
    root.insert(QStringLiteral("listenPortA"), static_cast<int>(snapshot.listenPortA));
    root.insert(QStringLiteral("listenPortB"), static_cast<int>(snapshot.listenPortB));

    QJsonArray peers;
    for (int i = 0; i < snapshot.peers.size(); ++i) {
        const FepPeerStatus& p = snapshot.peers.at(i);
        QJsonObject o;
        o.insert(QStringLiteral("nodeAliaId"), static_cast<double>(p.nodeAliaId));
        o.insert(QStringLiteral("nodeName"), p.nodeName);
        o.insert(QStringLiteral("planeAUp"), p.planeAUp);
        o.insert(QStringLiteral("planeBUp"), p.planeBUp);
        o.insert(QStringLiteral("peerAddressA"), p.peerAddressA);
        o.insert(QStringLiteral("peerAddressB"), p.peerAddressB);
        o.insert(QStringLiteral("bundleId"), p.bundleId);
        o.insert(QStringLiteral("bundleSha256"), p.bundleSha256);
        o.insert(QStringLiteral("dbConfigVersion"), static_cast<double>(p.dbConfigVersion));
        o.insert(QStringLiteral("publishedAtUtc"), p.publishedAtUtc);
        o.insert(QStringLiteral("publisher"), p.publisher);
        o.insert(QStringLiteral("note"), p.note);
        o.insert(QStringLiteral("portCount"), p.portCount);
        o.insert(QStringLiteral("forwardCount"), p.forwardCount);
        o.insert(QStringLiteral("ownedAnalogCount"), p.ownedAnalogCount);
        o.insert(QStringLiteral("ownedDigitalCount"), p.ownedDigitalCount);
        o.insert(QStringLiteral("ownedPowerCount"), p.ownedPowerCount);
        o.insert(QStringLiteral("ownedTargetCount"), p.ownedTargetCount);
        o.insert(QStringLiteral("lastRxUtcMs"), static_cast<double>(p.lastRxUtcMs));
        o.insert(QStringLiteral("rxFrames"), static_cast<double>(p.rxFrames));
        o.insert(QStringLiteral("txFrames"), static_cast<double>(p.txFrames));
        o.insert(QStringLiteral("dedupDrops"), static_cast<double>(p.dedupDrops));
        peers.append(o);
    }
    root.insert(QStringLiteral("peers"), peers);
    return root;
}

bool statusFromJson(const QJsonObject& obj, HubStatusSnapshot* out)
{
    if (out == nullptr || !obj.value(QStringLiteral("ok")).toBool(false)) {
        return false;
    }
    HubStatusSnapshot s;
    s.serverNodeName = obj.value(QStringLiteral("serverNodeName")).toString();
    s.serverRole = obj.value(QStringLiteral("serverRole")).toInt(rtdb::NodeRoleUnknown);
    s.roleEpoch = static_cast<quint32>(obj.value(QStringLiteral("roleEpoch")).toDouble(0.0));
    s.listenPortA = static_cast<quint16>(obj.value(QStringLiteral("listenPortA")).toInt(0));
    s.listenPortB = static_cast<quint16>(obj.value(QStringLiteral("listenPortB")).toInt(0));

    const QJsonArray arr = obj.value(QStringLiteral("peers")).toArray();
    for (int i = 0; i < arr.size(); ++i) {
        const QJsonObject o = arr.at(i).toObject();
        FepPeerStatus p;
        p.nodeAliaId = static_cast<qint64>(o.value(QStringLiteral("nodeAliaId")).toDouble(0.0));
        p.nodeName = o.value(QStringLiteral("nodeName")).toString();
        p.planeAUp = o.value(QStringLiteral("planeAUp")).toBool(false);
        p.planeBUp = o.value(QStringLiteral("planeBUp")).toBool(false);
        p.peerAddressA = o.value(QStringLiteral("peerAddressA")).toString();
        p.peerAddressB = o.value(QStringLiteral("peerAddressB")).toString();
        p.bundleId = o.value(QStringLiteral("bundleId")).toString();
        p.bundleSha256 = o.value(QStringLiteral("bundleSha256")).toString();
        p.dbConfigVersion =
            static_cast<qint64>(o.value(QStringLiteral("dbConfigVersion")).toDouble(0.0));
        p.publishedAtUtc = o.value(QStringLiteral("publishedAtUtc")).toString();
        p.publisher = o.value(QStringLiteral("publisher")).toString();
        p.note = o.value(QStringLiteral("note")).toString();
        p.portCount = o.value(QStringLiteral("portCount")).toInt(0);
        p.forwardCount = o.value(QStringLiteral("forwardCount")).toInt(0);
        p.ownedAnalogCount = o.value(QStringLiteral("ownedAnalogCount")).toInt(0);
        p.ownedDigitalCount = o.value(QStringLiteral("ownedDigitalCount")).toInt(0);
        p.ownedPowerCount = o.value(QStringLiteral("ownedPowerCount")).toInt(0);
        p.ownedTargetCount = o.value(QStringLiteral("ownedTargetCount")).toInt(0);
        p.lastRxUtcMs = static_cast<qint64>(o.value(QStringLiteral("lastRxUtcMs")).toDouble(0.0));
        p.rxFrames = static_cast<quint64>(o.value(QStringLiteral("rxFrames")).toDouble(0.0));
        p.txFrames = static_cast<quint64>(o.value(QStringLiteral("txFrames")).toDouble(0.0));
        p.dedupDrops = static_cast<quint64>(o.value(QStringLiteral("dedupDrops")).toDouble(0.0));
        s.peers.append(p);
    }
    *out = s;
    return true;
}

QJsonObject deployResultToJson(const HubDeployResult& result)
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), result.ok);
    o.insert(QStringLiteral("error"), result.error);
    o.insert(QStringLiteral("nodeAliaId"), static_cast<double>(result.nodeAliaId));
    o.insert(QStringLiteral("bundleId"), result.bundleId);
    o.insert(QStringLiteral("bundleSha256"), result.bundleSha256);
    o.insert(QStringLiteral("dbConfigVersion"), static_cast<double>(result.dbConfigVersion));
    o.insert(QStringLiteral("publishedAtUtc"), result.publishedAtUtc);
    return o;
}

bool deployResultFromJson(const QJsonObject& obj, HubDeployResult* out)
{
    if (out == nullptr || !obj.contains(QStringLiteral("ok"))) {
        return false;
    }
    HubDeployResult r;
    r.ok = obj.value(QStringLiteral("ok")).toBool(false);
    r.error = obj.value(QStringLiteral("error")).toString();
    r.nodeAliaId = static_cast<qint64>(obj.value(QStringLiteral("nodeAliaId")).toDouble(0.0));
    r.bundleId = obj.value(QStringLiteral("bundleId")).toString();
    r.bundleSha256 = obj.value(QStringLiteral("bundleSha256")).toString();
    r.dbConfigVersion =
        static_cast<qint64>(obj.value(QStringLiteral("dbConfigVersion")).toDouble(0.0));
    r.publishedAtUtc = obj.value(QStringLiteral("publishedAtUtc")).toString();
    *out = r;
    return true;
}

HubControlClient::HubControlClient(const QString& controlName) : m_controlName(controlName) {}

QString HubControlClient::controlName() const
{
    return m_controlName;
}

bool HubControlClient::roundTrip(const QJsonObject& request, QJsonObject* response, QString* error,
                                 int timeoutMs) const
{
    if (response == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("响应输出参数为空");
        }
        return false;
    }
    if (m_controlName.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("汇聚管理通道名为空");
        }
        return false;
    }

    QLocalSocket socket;
    QElapsedTimer elapsed;
    elapsed.start();
    socket.connectToServer(m_controlName);
    if (!socket.waitForConnected(timeoutMs > 0 ? timeoutMs : 5000)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法连接汇聚管理通道 %1：%2")
                         .arg(m_controlName, socket.errorString());
        }
        return false;
    }

    const QByteArray packet = encodeLocalPacket(request);
    if (socket.write(packet) != packet.size()) {
        if (error != nullptr) {
            *error = QStringLiteral("写入管理请求失败：%1").arg(socket.errorString());
        }
        return false;
    }
    while (socket.bytesToWrite() > 0) {
        const int remain = timeoutMs - static_cast<int>(elapsed.elapsed());
        if (remain <= 0 || !socket.waitForBytesWritten(remain)) {
            if (error != nullptr) {
                *error = QStringLiteral("发送管理请求超时：%1").arg(socket.errorString());
            }
            return false;
        }
    }

    QByteArray rxBuf;
    QVector<QJsonObject> packets;
    while (packets.isEmpty()) {
        const int remain = timeoutMs - static_cast<int>(elapsed.elapsed());
        if (remain <= 0) {
            if (error != nullptr) {
                *error = QStringLiteral("等待汇聚服务回执超时（%1 ms）").arg(timeoutMs);
            }
            return false;
        }
        if (socket.bytesAvailable() == 0 && !socket.waitForReadyRead(remain)) {
            if (error != nullptr) {
                *error = QStringLiteral("读取汇聚服务回执失败：%1").arg(socket.errorString());
            }
            return false;
        }
        rxBuf.append(socket.readAll());
        QString parseErr;
        if (!extractLocalPackets(&rxBuf, &packets, &parseErr)) {
            if (error != nullptr) {
                *error = parseErr;
            }
            return false;
        }
    }

    *response = packets.first();
    socket.disconnectFromServer();
    return true;
}

bool HubControlClient::requestStatus(HubStatusSnapshot* out, QString* error, int timeoutMs) const
{
    if (out == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("状态输出参数为空");
        }
        return false;
    }
    QJsonObject req;
    req.insert(QStringLiteral("op"), QStringLiteral("status"));
    QJsonObject resp;
    if (!roundTrip(req, &resp, error, timeoutMs)) {
        return false;
    }
    if (!statusFromJson(resp, out)) {
        if (error != nullptr) {
            *error = resp.value(QStringLiteral("error"))
                         .toString(QStringLiteral("汇聚服务返回的状态格式无效"));
        }
        return false;
    }
    return true;
}

bool HubControlClient::pushBundle(qint64 nodeAliaId, const QByteArray& rawBundleBytes,
                                  HubDeployResult* out, QString* error, int timeoutMs) const
{
    QJsonObject req;
    req.insert(QStringLiteral("op"), QStringLiteral("push"));
    req.insert(QStringLiteral("nodeAliaId"), static_cast<double>(nodeAliaId));
    req.insert(QStringLiteral("bundleBase64"), QString::fromLatin1(rawBundleBytes.toBase64()));
    QJsonObject resp;
    if (!roundTrip(req, &resp, error, timeoutMs)) {
        return false;
    }
    HubDeployResult res;
    if (!deployResultFromJson(resp, &res)) {
        if (error != nullptr) {
            *error = QStringLiteral("汇聚服务返回的下发回执无效");
        }
        return false;
    }
    if (out != nullptr) {
        *out = res;
    }
    if (!res.ok) {
        if (error != nullptr) {
            *error = res.error.isEmpty() ? QStringLiteral("前置配置包下发失败") : res.error;
        }
        return false;
    }
    return true;
}

bool HubControlClient::rollbackBundle(qint64 nodeAliaId, HubDeployResult* out, QString* error,
                                      int timeoutMs) const
{
    QJsonObject req;
    req.insert(QStringLiteral("op"), QStringLiteral("rollback"));
    req.insert(QStringLiteral("nodeAliaId"), static_cast<double>(nodeAliaId));
    QJsonObject resp;
    if (!roundTrip(req, &resp, error, timeoutMs)) {
        return false;
    }
    HubDeployResult res;
    if (!deployResultFromJson(resp, &res)) {
        if (error != nullptr) {
            *error = QStringLiteral("汇聚服务返回的回滚回执无效");
        }
        return false;
    }
    if (out != nullptr) {
        *out = res;
    }
    if (!res.ok) {
        if (error != nullptr) {
            *error = res.error.isEmpty() ? QStringLiteral("前置配置包回滚失败") : res.error;
        }
        return false;
    }
    return true;
}

}  // namespace fep
}  // namespace arp
