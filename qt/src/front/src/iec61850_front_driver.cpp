#include "arp/front/iec61850_front_driver.h"

namespace arp {
namespace front {

Iec61850FrontDriver::Iec61850FrontDriver(protocol::Iec61850ClientSession* session,
                                         ByteTransport* transportA, ByteTransport* transportB,
                                         QObject* parent)
    : SessionDriver(session, transportA, transportB, parent)
{
}

protocol::Iec61850ClientSession* Iec61850FrontDriver::iec61850() const
{
    return static_cast<protocol::Iec61850ClientSession*>(session());
}

bool Iec61850FrontDriver::requestControl(qint64 ctrlSignalId, const QString& mmsVarName,
                                         int controlStep, bool ctlBoolVal, int ctlValMode,
                                         double numericVal, quint8 checkBits)
{
    const bool ok = iec61850()->requestControl(ctrlSignalId, mmsVarName, controlStep, ctlBoolVal,
                                               ctlValMode, numericVal, checkBits, nowMs());
    if (ok) {
        flushQueued();
        drainEvents();
    }
    return ok;
}

protocol::SessionError Iec61850FrontDriver::feedSession(const QByteArray& bytes, qint64 nowMs,
                                                        int netSide)
{
    return iec61850()->feed(bytes, nowMs, netSide);
}

void Iec61850FrontDriver::takeQueued(QVector<QByteArray>* frames, QVector<int>* sides)
{
    if (frames != nullptr && sides != nullptr) {
        iec61850()->takeOutgoing(frames, sides);
    }
    drainEvents();
}

void Iec61850FrontDriver::afterFeed()
{
    drainEvents();
}

void Iec61850FrontDriver::onOpened()
{
    // 单网模式不走 notePathUp，由 onOpened 发起 A 网 COTP CR；双网已由 notePathUp 分别触发。
    if (!dualEnabled()) {
        iec61850()->startAssociation(protocol::NetSideA, nowMs());
        flushQueued();
    }
}

void Iec61850FrontDriver::drainEvents()
{
    protocol::Iec61850ClientSession* s = iec61850();
    if (s == nullptr) {
        return;
    }
    QVector<protocol::Iec61850EntryIdUpdate> eids;
    protocol::Iec61850EntryIdUpdate eid;
    while (s->takeEntryIdUpdate(&eid)) {
        eids.append(eid);
    }
    QVector<protocol::Iec61850ReportEvent> reports;
    protocol::Iec61850ReportEvent rpt;
    while (s->takeReport(&rpt)) {
        reports.append(rpt);
    }
    QVector<protocol::Iec61850ControlEvent> ctrls;
    protocol::Iec61850ControlEvent ctrl;
    while (s->takeControlEvent(&ctrl)) {
        ctrls.append(ctrl);
    }
    for (int i = 0; i < eids.size(); ++i) {
        emit entryIdUpdated(eids.at(i).rcbKey, eids.at(i).entryId);
    }
    for (int i = 0; i < reports.size(); ++i) {
        emit reportReceived(reports.at(i));
    }
    for (int i = 0; i < ctrls.size(); ++i) {
        emit controlEventReceived(ctrls.at(i));
    }
}

}  // namespace front
}  // namespace arp
