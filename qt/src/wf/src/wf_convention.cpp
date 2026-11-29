#include "arp/wf/wf_convention.h"

#include <QByteArray>
#include <QCoreApplication>

namespace arp {
namespace wf {

WfMode wfModeOf(qint64 ISWFEXIST, qint64 WFTYPE) {
    if (ISWFEXIST == 0) {
        return WfMode::None;
    }
    if (WFTYPE == kWfTypeIntegrated) {
        return WfMode::Integrated;
    }
    if (WFTYPE == kWfTypeDevice) {
        return WfMode::Device;
    }
    return WfMode::Unknown;
}

bool controlSkipsWf(qint64 ISWFEXIST, qint64 NEEDWFCHECK) {
    return ISWFEXIST == 0 || NEEDWFCHECK == 0;
}

bool wfLockOn(qint64 WFLOCK) { return WFLOCK != 0; }

bool controlAllowedWhenWfUnavailable(qint64 WFINVALIDYK) { return WFINVALIDYK != 0; }

Permit permitOf(qint64 WFLOCK, qint64 WFINVALIDYK, qint64 wfResult) {
    if (wfResult == WfResultPassed) {
        return Permit::Passed;
    }
    if (!wfLockOn(WFLOCK)) {
        return Permit::LockReleased;
    }
    if (wfResult == WfResultUnavailable && controlAllowedWhenWfUnavailable(WFINVALIDYK)) {
        return Permit::BySetting;
    }
    return Permit::Refused;
}

bool permitAllows(Permit permit) { return permit != Permit::Refused; }

bool targetPositionOf(qint64 OPERTYPE, double *value) {
    if (OPERTYPE == kOperTypeOpen) {
        *value = 0.0;
        return true;
    }
    if (OPERTYPE == kOperTypeClose) {
        *value = 1.0;
        return true;
    }
    return false;
}

bool ruleValid(qint64 VALID) { return VALID != 0; }

qint64 ruleTypeOf(qint64 OPERTYPE) { return OPERTYPE; }

QString serialDeviceNameOf(qint64 comNo) {
#if defined(Q_OS_WIN)
    return QStringLiteral("COM%1").arg(comNo);
#else
    return QStringLiteral("ttyS%1").arg(comNo > 0 ? comNo - 1 : 0);
#endif
}

bool signBansOperation(qint64 BANTYPE, qint64 OPERTYPE) {
    if (BANTYPE == kSignBanNone) {
        return false;
    }
    if (BANTYPE == kSignBanClose) {
        return OPERTYPE == kOperTypeClose;
    }
    if (BANTYPE == kSignBanOpen) {
        return OPERTYPE == kOperTypeOpen;
    }
    // kSignBanAll(3) 或任何未识别的非零禁控值：从严一律禁止。
    return true;
}

QString signBanText(qint64 BANTYPE) {
    if (BANTYPE == kSignBanNone) {
        return QCoreApplication::translate("arp::wf", "提示");
    }
    if (BANTYPE == kSignBanClose) {
        return QCoreApplication::translate("arp::wf", "禁止合闸");
    }
    if (BANTYPE == kSignBanOpen) {
        return QCoreApplication::translate("arp::wf", "禁止分闸");
    }
    return QCoreApplication::translate("arp::wf", "禁止操作");
}

QString fitUtf8(const QString &text, int maxBytes) {
    if (text.toUtf8().size() <= maxBytes) {
        return text;
    }
    // 按字（含代理对）往回减，直到装得下。
    QString result = text;
    while (!result.isEmpty() && result.toUtf8().size() > maxBytes) {
        result.chop(result.size() >= 2 && result.at(result.size() - 1).isLowSurrogate() ? 2 : 1);
    }
    return result;
}

}  // namespace wf
}  // namespace arp
