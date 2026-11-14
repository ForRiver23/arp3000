#include "arp/wf/state_view.h"

#include "arp/scada/quality.h"

namespace arp {
namespace wf {

StateView::~StateView() {}

bool qualityUsable(qint64 quality) { return !scada::quality::blocksValue(quality); }

SimulatedStateView::SimulatedStateView(const StateView *base, bool freezeBase)
    : m_base(base), m_freezeBase(freezeBase) {}

void SimulatedStateView::setDigital(qint64 YXSIGNALID, double value, qint64 quality) {
    PointState state;
    state.value = value;
    state.quality = quality;
    state.usable = qualityUsable(quality);
    m_digital.insert(YXSIGNALID, state);
    m_absentDigital.remove(YXSIGNALID);
}

void SimulatedStateView::setAnalog(qint64 YCSIGNALID, double value, qint64 quality) {
    PointState state;
    state.value = value;
    state.quality = quality;
    state.usable = qualityUsable(quality);
    m_analog.insert(YCSIGNALID, state);
    m_absentAnalog.remove(YCSIGNALID);
}

void SimulatedStateView::removeDigital(qint64 YXSIGNALID) {
    m_digital.remove(YXSIGNALID);
    m_absentDigital.remove(YXSIGNALID);
}

void SimulatedStateView::clear() {
    m_digital.clear();
    m_analog.clear();
    m_absentDigital.clear();
    m_absentAnalog.clear();
}

bool SimulatedStateView::readDigital(qint64 YXSIGNALID, PointState *out) const {
    return readPoint(true, YXSIGNALID, out);
}

bool SimulatedStateView::readAnalog(qint64 YCSIGNALID, PointState *out) const {
    return readPoint(false, YCSIGNALID, out);
}

bool SimulatedStateView::readPoint(bool digital, qint64 id, PointState *out) const {
    QHash<qint64, PointState> &points = digital ? m_digital : m_analog;
    QSet<qint64> &absent = digital ? m_absentDigital : m_absentAnalog;
    const auto it = points.constFind(id);
    if (it != points.constEnd()) {
        *out = it.value();
        return true;
    }
    if (absent.contains(id) || m_base == nullptr) {
        return false;
    }
    PointState state;
    const bool found = digital ? m_base->readDigital(id, &state) : m_base->readAnalog(id, &state);
    if (m_freezeBase) {
        // 预演：第一次读到的值记住，之后不再跟实时断面变；读不到的也记住。
        if (found) {
            points.insert(id, state);
        } else {
            absent.insert(id);
        }
    }
    if (found) {
        *out = state;
    }
    return found;
}

}  // namespace wf
}  // namespace arp
