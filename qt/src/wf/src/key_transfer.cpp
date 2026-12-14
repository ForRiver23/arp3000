#include "arp/wf/key_transfer.h"

#include "arp/wf/sign_store.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/front/byte_transport.h"

#include <QDataStream>
#include <QIODevice>

namespace arp {
namespace wf {

namespace {

const int kDefaultKeyTimeoutMs = 5000;

QByteArray wrapKeyFrame(KeyFrameType type, const QByteArray &payload) {
    return StandardWfCodec::wrapFrame(static_cast<WfFrameType>(static_cast<quint8>(type)), payload);
}

QString dtToText(const QDateTime &dt) {
    return dt.isValid() ? dt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QString();
}

QDateTime textToDt(const QString &text) {
    return text.isEmpty() ? QDateTime()
                          : QDateTime::fromString(text, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

}  // namespace

KeyTicketPayload buildKeyTicketPayload(const Ticket &ticket, const arp::WFEXECUTETICKET &exec,
                                       const WfConfig &config) {
    KeyTicketPayload out;
    out.ticketId = ticket.head.ID;
    out.ticketNo = exec.TICKETNO;
    out.ticketName = ticket.head.NAME;
    out.operatorName = exec.OPERATOR;
    out.supervisorName = exec.SUPERVISOR;
    for (int i = 0; i < ticket.items.size(); ++i) {
        const arp::WFTICKETITEM &item = ticket.items.at(i);
        KeyTicketStep step;
        step.itemIndex = item.ITEMINDEX;
        step.operType = item.OPERTYPE;
        step.executeType = item.EXECUTETYPE;
        step.operTerm = item.OPERTERM;
        if (item.YXID > 0) {
            step.equipId = config.equipOfDigital(item.YXID);
        } else if (item.YXID < 0) {
            step.equipId = -item.YXID;
        }
        if (step.equipId > 0) {
            const arp::CFGWFEQUIPLOCK *lock = config.findEquipLock(step.equipId, item.OPERTYPE);
            if (lock != nullptr) {
                step.lockCode = lock->LOCKCODE;
                step.lockTypeId = lock->WFLOCKTYPEID;
                step.rfidCode = lock->RFIDCODE;
                step.repeatControlTimes = lock->REPEATOPERCONTROLTIMES;
                const arp::STDWFLOCKTYPE *lt = config.findLockType(lock->WFLOCKTYPEID);
                if (lt != nullptr) {
                    step.lockTypeShort = lt->SHORTOFLOCKTYPE.trimmed().isEmpty()
                                             ? lt->WFLOCKTYPENAME.trimmed()
                                             : lt->SHORTOFLOCKTYPE.trimmed();
                }
            }
        }
        out.steps.append(step);
    }
    return out;
}

QByteArray KeyTransferCodec::encodeSendTicket(const KeyTicketPayload &p) {
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << p.ticketId << p.ticketNo << p.ticketName.toUtf8() << p.operatorName.toUtf8()
        << p.supervisorName.toUtf8() << static_cast<quint32>(p.steps.size());
    for (int i = 0; i < p.steps.size(); ++i) {
        const KeyTicketStep &s = p.steps.at(i);
        out << s.itemIndex << s.equipId << s.operType << s.executeType << s.operTerm.toUtf8()
            << s.lockCode << s.lockTypeId << s.lockTypeShort.toUtf8() << s.rfidCode.toUtf8()
            << s.repeatControlTimes;
    }
    return wrapKeyFrame(KeyFrameType::SendTicket, data);
}

bool KeyTransferCodec::decodeSendTicket(const QByteArray &payload, KeyTicketPayload *out) {
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_5_6);
    KeyTicketPayload p;
    QByteArray nameBytes;
    QByteArray opBytes;
    QByteArray supBytes;
    quint32 count = 0;
    in >> p.ticketId >> p.ticketNo >> nameBytes >> opBytes >> supBytes >> count;
    if (in.status() != QDataStream::Ok || count > 5000u) {
        return false;
    }
    p.ticketName = QString::fromUtf8(nameBytes);
    p.operatorName = QString::fromUtf8(opBytes);
    p.supervisorName = QString::fromUtf8(supBytes);
    for (quint32 i = 0; i < count; ++i) {
        KeyTicketStep s;
        QByteArray termBytes;
        QByteArray shortBytes;
        QByteArray rfidBytes;
        in >> s.itemIndex >> s.equipId >> s.operType >> s.executeType >> termBytes >> s.lockCode >>
            s.lockTypeId >> shortBytes >> rfidBytes >> s.repeatControlTimes;
        if (in.status() != QDataStream::Ok) {
            return false;
        }
        s.operTerm = QString::fromUtf8(termBytes);
        s.lockTypeShort = QString::fromUtf8(shortBytes);
        s.rfidCode = QString::fromUtf8(rfidBytes);
        p.steps.append(s);
    }
    if (!in.atEnd()) {
        return false;
    }
    *out = p;
    return true;
}

QByteArray KeyTransferCodec::encodeClearTickets() {
    return wrapKeyFrame(KeyFrameType::ClearTickets, QByteArray());
}

QByteArray KeyTransferCodec::encodeRequestReturn(qint64 ticketId) {
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << ticketId;
    return wrapKeyFrame(KeyFrameType::RequestReturn, data);
}

bool KeyTransferCodec::decodeRequestReturn(const QByteArray &payload, qint64 *ticketId) {
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_5_6);
    qint64 id = 0;
    in >> id;
    if (in.status() != QDataStream::Ok || !in.atEnd()) {
        return false;
    }
    *ticketId = id;
    return true;
}

QByteArray KeyTransferCodec::encodeCommandAck(KeyFrameType forCmd, bool ok,
                                              const QString &message) {
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << static_cast<quint8>(forCmd) << static_cast<quint8>(ok ? 1 : 0) << message.toUtf8();
    return wrapKeyFrame(KeyFrameType::CommandAck, data);
}

bool KeyTransferCodec::decodeCommandAck(const QByteArray &payload, KeyFrameType *forCmd, bool *ok,
                                        QString *message) {
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_5_6);
    quint8 cmd = 0;
    quint8 flag = 0;
    QByteArray msgBytes;
    in >> cmd >> flag >> msgBytes;
    if (in.status() != QDataStream::Ok || !in.atEnd()) {
        return false;
    }
    *forCmd = static_cast<KeyFrameType>(cmd);
    *ok = flag != 0u;
    *message = QString::fromUtf8(msgBytes);
    return true;
}

QByteArray KeyTransferCodec::encodeReturnReport(const KeyReturnReport &report) {
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << report.ticketId << report.ticketNo << static_cast<quint8>(report.completed ? 1 : 0)
        << dtToText(report.endTime).toUtf8() << static_cast<quint32>(report.steps.size());
    for (int i = 0; i < report.steps.size(); ++i) {
        const KeyReturnStep &s = report.steps.at(i);
        out << s.itemIndex << static_cast<quint8>(s.succeeded ? 1 : 0)
            << dtToText(s.operTime).toUtf8() << s.note.toUtf8();
    }
    return wrapKeyFrame(KeyFrameType::ReturnData, data);
}

bool KeyTransferCodec::decodeReturnReport(const QByteArray &payload, KeyReturnReport *out) {
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_5_6);
    KeyReturnReport rep;
    quint8 doneFlag = 0;
    QByteArray endBytes;
    quint32 count = 0;
    in >> rep.ticketId >> rep.ticketNo >> doneFlag >> endBytes >> count;
    if (in.status() != QDataStream::Ok || count > 5000u) {
        return false;
    }
    rep.completed = doneFlag != 0u;
    rep.endTime = textToDt(QString::fromUtf8(endBytes));
    for (quint32 i = 0; i < count; ++i) {
        KeyReturnStep s;
        quint8 okFlag = 0;
        QByteArray timeBytes;
        QByteArray noteBytes;
        in >> s.itemIndex >> okFlag >> timeBytes >> noteBytes;
        if (in.status() != QDataStream::Ok) {
            return false;
        }
        s.succeeded = okFlag != 0u;
        s.operTime = textToDt(QString::fromUtf8(timeBytes));
        s.note = QString::fromUtf8(noteBytes);
        rep.steps.append(s);
    }
    if (!in.atEnd()) {
        return false;
    }
    *out = rep;
    return true;
}

KeyTransferClient::KeyTransferClient(front::ByteTransport *transport, QObject *parent)
    : QObject(parent),
      m_transport(transport),
      m_timeoutMs(kDefaultKeyTimeoutMs),
      m_pending(PendingOp::None) {
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &KeyTransferClient::onTimeout);
    if (m_transport != nullptr) {
        connect(m_transport, &front::ByteTransport::bytesReceived, this,
                &KeyTransferClient::onBytes);
        connect(m_transport, &front::ByteTransport::disconnected, this,
                &KeyTransferClient::onDisconnected);
    }
}

KeyTransferClient::~KeyTransferClient() { m_timer.stop(); }

void KeyTransferClient::setTimeoutMs(int ms) {
    m_timeoutMs = ms > 0 ? ms : kDefaultKeyTimeoutMs;
}

bool KeyTransferClient::sendTicket(const KeyTicketPayload &payload, QString *error) {
    if (m_pending != PendingOp::None) {
        if (error != nullptr) {
            *error = tr("电脑钥匙正在处理上一条命令");
        }
        return false;
    }
    if (m_transport == nullptr || !m_transport->isOpen()) {
        if (error != nullptr) {
            *error = tr("电脑钥匙通道未连接");
        }
        return false;
    }
    const QByteArray frame = KeyTransferCodec::encodeSendTicket(payload);
    if (m_transport->write(frame) != frame.size()) {
        if (error != nullptr) {
            *error = tr("向电脑钥匙发送操作票失败");
        }
        return false;
    }
    m_pending = PendingOp::SendTicket;
    m_timer.start(m_timeoutMs);
    return true;
}

bool KeyTransferClient::clearAllTickets(QString *error) {
    if (m_pending != PendingOp::None) {
        if (error != nullptr) {
            *error = tr("电脑钥匙正在处理上一条命令");
        }
        return false;
    }
    if (m_transport == nullptr || !m_transport->isOpen()) {
        if (error != nullptr) {
            *error = tr("电脑钥匙通道未连接");
        }
        return false;
    }
    const QByteArray frame = KeyTransferCodec::encodeClearTickets();
    if (m_transport->write(frame) != frame.size()) {
        if (error != nullptr) {
            *error = tr("向电脑钥匙发送清票命令失败");
        }
        return false;
    }
    m_pending = PendingOp::ClearTickets;
    m_timer.start(m_timeoutMs);
    return true;
}

bool KeyTransferClient::requestReturn(qint64 ticketId, QString *error) {
    if (m_pending != PendingOp::None) {
        if (error != nullptr) {
            *error = tr("电脑钥匙正在处理上一条命令");
        }
        return false;
    }
    if (m_transport == nullptr || !m_transport->isOpen()) {
        if (error != nullptr) {
            *error = tr("电脑钥匙通道未连接");
        }
        return false;
    }
    const QByteArray frame = KeyTransferCodec::encodeRequestReturn(ticketId);
    if (m_transport->write(frame) != frame.size()) {
        if (error != nullptr) {
            *error = tr("向电脑钥匙发送回传请求失败");
        }
        return false;
    }
    m_pending = PendingOp::RequestReturn;
    m_timer.start(m_timeoutMs);
    return true;
}

void KeyTransferClient::onBytes(const QByteArray &bytes) {
    const QList<WfRawFrame> frames = m_stream.feed(bytes);
    for (int i = 0; i < frames.size(); ++i) {
        const WfRawFrame &f = frames.at(i);
        const KeyFrameType type = static_cast<KeyFrameType>(static_cast<quint8>(f.type));
        if (type == KeyFrameType::CommandAck) {
            KeyFrameType forCmd = KeyFrameType::SendTicket;
            bool ok = false;
            QString msg;
            if (!KeyTransferCodec::decodeCommandAck(f.payload, &forCmd, &ok, &msg)) {
                continue;
            }
            if (m_pending == PendingOp::SendTicket && forCmd == KeyFrameType::SendTicket) {
                m_timer.stop();
                m_pending = PendingOp::None;
                emit ticketSent(ok, msg);
            } else if (m_pending == PendingOp::ClearTickets &&
                       forCmd == KeyFrameType::ClearTickets) {
                m_timer.stop();
                m_pending = PendingOp::None;
                emit ticketsCleared(ok, msg);
            } else if (m_pending == PendingOp::RequestReturn &&
                       forCmd == KeyFrameType::RequestReturn && !ok) {
                m_timer.stop();
                m_pending = PendingOp::None;
                emit returnReceived(false, KeyReturnReport(), msg);
            }
        } else if (type == KeyFrameType::ReturnData && m_pending == PendingOp::RequestReturn) {
            KeyReturnReport rep;
            if (KeyTransferCodec::decodeReturnReport(f.payload, &rep)) {
                m_timer.stop();
                m_pending = PendingOp::None;
                emit returnReceived(true, rep, tr("电脑钥匙回传成功"));
            }
        }
    }
}

void KeyTransferClient::onTimeout() {
    const PendingOp op = m_pending;
    m_pending = PendingOp::None;
    const QString msg = tr("等待电脑钥匙应答超时");
    if (op == PendingOp::SendTicket) {
        emit ticketSent(false, msg);
    } else if (op == PendingOp::ClearTickets) {
        emit ticketsCleared(false, msg);
    } else if (op == PendingOp::RequestReturn) {
        emit returnReceived(false, KeyReturnReport(), msg);
    }
}

void KeyTransferClient::onDisconnected() {
    m_timer.stop();
    m_stream.clear();
    const PendingOp op = m_pending;
    m_pending = PendingOp::None;
    const QString msg = tr("电脑钥匙连接中断");
    if (op == PendingOp::SendTicket) {
        emit ticketSent(false, msg);
    } else if (op == PendingOp::ClearTickets) {
        emit ticketsCleared(false, msg);
    } else if (op == PendingOp::RequestReturn) {
        emit returnReceived(false, KeyReturnReport(), msg);
    }
}

bool KeyTransferClient::reconcileReturn(TicketStore *store, const KeyReturnReport &report,
                                        QString *error, SignStore *signStore,
                                        const WfConfig *config) {
    if (store == nullptr) {
        if (error != nullptr) {
            *error = tr("操作票存储未初始化");
        }
        return false;
    }
    Ticket ticket;
    if (!store->load(report.ticketId, &ticket, error)) {
        return false;
    }
    if (ticket.state() != TicketState::Executing) {
        if (error != nullptr) {
            *error = tr("操作票（ID=%1）当前不在执行中，拒绝钥匙回传覆写").arg(report.ticketId);
        }
        return false;
    }
    arp::WFEXECUTETICKET exec;
    bool foundExec = false;
    if (!store->loadExecution(report.ticketId, &exec, &foundExec, error)) {
        return false;
    }
    if (!foundExec) {
        if (error != nullptr) {
            *error = tr("找不到电脑钥匙回传对应的执行票（ID=%1）").arg(report.ticketId);
        }
        return false;
    }
    if (report.ticketNo > 0 && exec.TICKETNO > 0 && report.ticketNo != exec.TICKETNO) {
        if (error != nullptr) {
            *error = tr("电脑钥匙回传票号（%1）与当前执行票号（%2）不一致")
                         .arg(report.ticketNo)
                         .arg(exec.TICKETNO);
        }
        return false;
    }

    bool anyFailed = false;
    qint64 lastIndex = exec.CURRENTEXEITEMNO;
    QList<arp::WFTICKETITEM> updatedItems;
    for (int i = 0; i < report.steps.size(); ++i) {
        const KeyReturnStep &step = report.steps.at(i);
        int matchedPos = -1;
        for (int k = 0; k < ticket.items.size(); ++k) {
            if (ticket.items.at(k).ITEMINDEX == step.itemIndex) {
                matchedPos = k;
                break;
            }
        }
        if (matchedPos < 0) {
            if (error != nullptr) {
                *error = tr("电脑钥匙回传了不存在的票项序号 %1").arg(step.itemIndex);
            }
            return false;
        }
        arp::WFTICKETITEM &matched = ticket.items[matchedPos];
        matched.OPERRESULT = step.succeeded ? kItemResultDone : kItemResultFailed;
        matched.OPERTIME = step.operTime.isValid() ? step.operTime : QDateTime::currentDateTime();
        if (!step.succeeded) {
            anyFailed = true;
        } else if (signStore != nullptr &&
                   (matched.EXECUTETYPE == kExecuteTypePlaceSign ||
                    matched.EXECUTETYPE == kExecuteTypeRemoveSign)) {
            qint64 equipId = 0;
            if (matched.YXID < 0) {
                equipId = -matched.YXID;
            } else if (matched.YXID > 0 && config != nullptr) {
                equipId = config->equipOfDigital(matched.YXID);
            }
            if (equipId <= 0) {
                if (error != nullptr) {
                    *error = tr("电脑钥匙回传第 %1 项挂/摘牌找不到目标设备").arg(step.itemIndex);
                }
                return false;
            }
            if (matched.EXECUTETYPE == kExecuteTypePlaceSign) {
                PlaceSignRequest req;
                req.MODELID = matched.OPERTYPE;
                req.EQUIPID = equipId;
                req.CREATEPERSON = exec.OPERATOR;
                if (!signStore->placeSign(req, nullptr, error)) {
                    return false;
                }
            } else {
                int removed = 0;
                int remaining = 0;
                if (!signStore->removeSignsForEquip(equipId, matched.OPERTYPE, exec.OPERATOR,
                                                    exec.SUPERVISOR, &removed, &remaining, error)) {
                    return false;
                }
            }
        }
        lastIndex = step.itemIndex;
        updatedItems.append(matched);
    }

    bool allItemsDone = !ticket.items.isEmpty();
    for (int k = 0; k < ticket.items.size(); ++k) {
        if (ticket.items.at(k).OPERRESULT != kItemResultDone) {
            allItemsDone = false;
            break;
        }
    }
    const TicketState finalState =
        (report.completed && !anyFailed && allItemsDone) ? TicketState::Completed
                                                         : TicketState::Aborted;
    const QDateTime endTime =
        report.endTime.isValid() ? report.endTime : QDateTime::currentDateTime();
    return store->reconcileAndFinishExecution(report.ticketId, updatedItems, lastIndex, finalState,
                                              endTime, error);
}

}  // namespace wf
}  // namespace arp
