#include "arp/wf/key_transfer.h"

#include "arp/wf/sign_store.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"
#include "arp/db/transaction.h"
#include "arp/front/byte_transport.h"
#include "arp/operate/config_watch.h"

#include <QDataStream>
#include <QHash>
#include <QIODevice>
#include <QSet>
#include <QVector>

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
      m_pending(PendingOp::None),
      m_expectedTicketId(0) {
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
    if (frame.isEmpty() || m_transport->write(frame) != frame.size()) {
        if (error != nullptr) {
            *error = frame.isEmpty() ? tr("操作票数据包超过电脑钥匙单帧上限")
                                     : tr("向电脑钥匙发送操作票失败");
        }
        return false;
    }
    m_expectedTicketId = 0;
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
    if (frame.isEmpty() || m_transport->write(frame) != frame.size()) {
        if (error != nullptr) {
            *error = tr("向电脑钥匙发送清票命令失败");
        }
        return false;
    }
    m_expectedTicketId = 0;
    m_pending = PendingOp::ClearTickets;
    m_timer.start(m_timeoutMs);
    return true;
}

bool KeyTransferClient::requestReturn(qint64 ticketId, QString *error) {
    if (ticketId <= 0) {
        if (error != nullptr) {
            *error = tr("电脑钥匙回传请求的操作票标识无效");
        }
        return false;
    }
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
    if (frame.isEmpty() || m_transport->write(frame) != frame.size()) {
        if (error != nullptr) {
            *error = tr("向电脑钥匙发送回传请求失败");
        }
        return false;
    }
    m_expectedTicketId = ticketId;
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
                m_expectedTicketId = 0;
                emit ticketSent(ok, msg);
            } else if (m_pending == PendingOp::ClearTickets &&
                       forCmd == KeyFrameType::ClearTickets) {
                m_timer.stop();
                m_pending = PendingOp::None;
                m_expectedTicketId = 0;
                emit ticketsCleared(ok, msg);
            } else if (m_pending == PendingOp::RequestReturn &&
                       forCmd == KeyFrameType::RequestReturn && !ok) {
                m_timer.stop();
                m_pending = PendingOp::None;
                m_expectedTicketId = 0;
                emit returnReceived(false, KeyReturnReport(), msg);
            }
        } else if (type == KeyFrameType::ReturnData && m_pending == PendingOp::RequestReturn) {
            KeyReturnReport rep;
            if (KeyTransferCodec::decodeReturnReport(f.payload, &rep)) {
                if (m_expectedTicketId > 0 && rep.ticketId != m_expectedTicketId) {
                    continue;
                }
                m_timer.stop();
                m_pending = PendingOp::None;
                m_expectedTicketId = 0;
                emit returnReceived(true, rep, tr("电脑钥匙回传成功"));
            }
        }
    }
}

void KeyTransferClient::onTimeout() {
    const PendingOp op = m_pending;
    m_pending = PendingOp::None;
    m_expectedTicketId = 0;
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
    m_expectedTicketId = 0;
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

    // 1. 全量预检与按 itemIndex 去重（拦截不存在项号及同项号前后成功/失败冲突，绝不半途污染挂牌表）。
    QHash<qint64, int> posByItemIndex;
    for (int k = 0; k < ticket.items.size(); ++k) {
        posByItemIndex.insert(ticket.items.at(k).ITEMINDEX, k);
    }

    QHash<qint64, bool> seenStepOutcome;
    QVector<KeyReturnStep> dedupSteps;
    dedupSteps.reserve(report.steps.size());
    for (int i = 0; i < report.steps.size(); ++i) {
        const KeyReturnStep &step = report.steps.at(i);
        if (!posByItemIndex.contains(step.itemIndex)) {
            if (error != nullptr) {
                *error = tr("电脑钥匙回传了不存在的票项序号 %1").arg(step.itemIndex);
            }
            return false;
        }
        const auto seenIt = seenStepOutcome.constFind(step.itemIndex);
        if (seenIt != seenStepOutcome.constEnd()) {
            if (seenIt.value() != step.succeeded) {
                if (error != nullptr) {
                    *error = tr("电脑钥匙回传票项序号 %1 存在冲突结果").arg(step.itemIndex);
                }
                return false;
            }
            continue;
        }
        seenStepOutcome.insert(step.itemIndex, step.succeeded);
        dedupSteps.append(step);
    }

    QSet<qint64> knownSignModels;
    if (signStore != nullptr) {
        QList<arp::CFGSIGNMODEL> models;
        if (!signStore->listModels(&models, error)) {
            return false;
        }
        for (int i = 0; i < models.size(); ++i) {
            knownSignModels.insert(models.at(i).SIGNID);
        }
    }

    struct PendingSignAction {
        bool place = false;
        qint64 itemIndex = 0;
        qint64 equipId = 0;
        qint64 modelId = 0;
    };
    QVector<PendingSignAction> signActions;

    bool anyFailed = false;
    qint64 lastIndex = exec.CURRENTEXEITEMNO;
    QList<arp::WFTICKETITEM> updatedItems;
    const QString opPerson = exec.OPERATOR.trimmed();
    const QString supPerson = exec.SUPERVISOR.trimmed();

    for (int i = 0; i < dedupSteps.size(); ++i) {
        const KeyReturnStep &step = dedupSteps.at(i);
        const int matchedPos = posByItemIndex.value(step.itemIndex);
        arp::WFTICKETITEM &matched = ticket.items[matchedPos];
        // 跳过此前在系统内已完成的票项，避免重复挂/摘牌或覆写已完成时间戳。
        if (matched.OPERRESULT == kItemResultDone) {
            if (!step.succeeded) {
                if (error != nullptr) {
                    *error = tr("电脑钥匙回传第 %1 项失败，但该项此前已执行完成").arg(step.itemIndex);
                }
                return false;
            }
            if (step.itemIndex > lastIndex) {
                lastIndex = step.itemIndex;
            }
            continue;
        }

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
            if (equipId <= 0 || (config != nullptr && config->findEquip(equipId) == nullptr)) {
                if (error != nullptr) {
                    *error = tr("电脑钥匙回传第 %1 项挂/摘牌找不到目标设备").arg(step.itemIndex);
                }
                return false;
            }
            if (opPerson.isEmpty()) {
                if (error != nullptr) {
                    *error = tr("执行票缺少操作人，无法对第 %1 项执行挂/摘牌").arg(step.itemIndex);
                }
                return false;
            }
            if (matched.EXECUTETYPE == kExecuteTypePlaceSign) {
                if (!knownSignModels.contains(matched.OPERTYPE)) {
                    if (error != nullptr) {
                        *error = tr("电脑钥匙回传第 %1 项挂牌找不到标志牌模板 %2")
                                     .arg(step.itemIndex)
                                     .arg(matched.OPERTYPE);
                    }
                    return false;
                }
            } else {
                if (matched.OPERTYPE > 0 && !knownSignModels.contains(matched.OPERTYPE)) {
                    if (error != nullptr) {
                        *error = tr("电脑钥匙回传第 %1 项摘牌找不到标志牌模板 %2")
                                     .arg(step.itemIndex)
                                     .arg(matched.OPERTYPE);
                    }
                    return false;
                }
                // 预检代摘牌权责，防止中途因无监护人或自监护失败。
                QList<arp::HISSIGNDATA> activeOnEquip;
                if (!signStore->listActiveSignsForEquip(equipId, &activeOnEquip, error)) {
                    return false;
                }
                for (int sIdx = 0; sIdx < activeOnEquip.size(); ++sIdx) {
                    const arp::HISSIGNDATA &as = activeOnEquip.at(sIdx);
                    if (matched.OPERTYPE > 0 && as.MODELID != matched.OPERTYPE) {
                        continue;
                    }
                    const QString creator = as.CREATEPERSON.trimmed();
                    if (!creator.isEmpty() && creator != opPerson) {
                        if (supPerson.isEmpty()) {
                            if (error != nullptr) {
                                *error = tr("原挂牌人为「%1」，非本人摘牌须填写监护人/值长确认")
                                             .arg(creator);
                            }
                            return false;
                        }
                        if (supPerson == opPerson) {
                            if (error != nullptr) {
                                *error = tr("代摘牌确认的监护人不能与摘牌人相同");
                            }
                            return false;
                        }
                    }
                }
            }

            PendingSignAction act;
            act.place = (matched.EXECUTETYPE == kExecuteTypePlaceSign);
            act.itemIndex = step.itemIndex;
            act.equipId = equipId;
            act.modelId = matched.OPERTYPE;
            signActions.append(act);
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

    // 2. 在归档事务边界内统一提交票项、历史票归档与挂/摘牌，任一失败整体回滚。
    const bool ok = store->reconcileAndFinishExecution(
        report.ticketId, updatedItems, lastIndex, finalState, endTime,
        [store, signStore, &signActions, &exec](QString *txErr) -> bool {
            if (signStore == nullptr || signActions.isEmpty()) {
                return true;
            }
            const bool separateDb =
                signStore->database() != nullptr && signStore->database() != store->database() &&
                signStore->database()->supportsTransactions() &&
                !signStore->database()->inTransaction();
            db::Transaction extraTx(separateDb ? signStore->database() : nullptr);
            if (separateDb && !extraTx.begin(txErr)) {
                return false;
            }
            for (int i = 0; i < signActions.size(); ++i) {
                const PendingSignAction &act = signActions.at(i);
                if (act.place) {
                    PlaceSignRequest req;
                    req.MODELID = act.modelId;
                    req.EQUIPID = act.equipId;
                    req.CREATEPERSON = exec.OPERATOR;
                    if (!signStore->placeSign(req, nullptr, txErr)) {
                        return false;
                    }
                } else {
                    int removed = 0;
                    int remaining = 0;
                    if (!signStore->removeSignsForEquip(act.equipId, act.modelId, exec.OPERATOR,
                                                        exec.SUPERVISOR, &removed, &remaining,
                                                        txErr)) {
                        return false;
                    }
                }
            }
            if (separateDb && !extraTx.commit(txErr)) {
                return false;
            }
            return true;
        },
        error);
    if (!ok) {
        return false;
    }

    if (signStore != nullptr && !signActions.isEmpty() && signStore->database() != nullptr) {
        qint64 ver = 0;
        QString verErr;
        operate::readConfigVersion(signStore->database(), &ver, &verErr);
        signStore->notifySignsCommitted(ver);
    }
    return true;
}

}  // namespace wf
}  // namespace arp
