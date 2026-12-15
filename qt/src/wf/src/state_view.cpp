#include "arp/wf/state_view.h"

#include "arp/wf/rtdb_state_view.h"

#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/quality.h"

namespace arp {
namespace wf {

namespace {

class DetachedStateView : public StateView {
public:
    DetachedStateView(const QHash<qint64, PointState> &digital,
                      const QHash<qint64, PointState> &analog,
                      const QSet<qint64> &absentDigital,
                      const QSet<qint64> &absentAnalog,
                      const std::shared_ptr<StateView> &ownedBase)
        : m_digital(digital),
          m_analog(analog),
          m_absentDigital(absentDigital),
          m_absentAnalog(absentAnalog),
          m_ownedBase(ownedBase) {}

    bool readDigital(qint64 YXSIGNALID, PointState *out) const override {
        const auto it = m_digital.constFind(YXSIGNALID);
        if (it != m_digital.constEnd()) {
            *out = it.value();
            return true;
        }
        if (m_absentDigital.contains(YXSIGNALID) || !m_ownedBase) {
            return false;
        }
        return m_ownedBase->readDigital(YXSIGNALID, out);
    }

    bool readAnalog(qint64 YCSIGNALID, PointState *out) const override {
        const auto it = m_analog.constFind(YCSIGNALID);
        if (it != m_analog.constEnd()) {
            *out = it.value();
            return true;
        }
        if (m_absentAnalog.contains(YCSIGNALID) || !m_ownedBase) {
            return false;
        }
        return m_ownedBase->readAnalog(YCSIGNALID, out);
    }

private:
    QHash<qint64, PointState> m_digital;
    QHash<qint64, PointState> m_analog;
    QSet<qint64> m_absentDigital;
    QSet<qint64> m_absentAnalog;
    std::shared_ptr<StateView> m_ownedBase;
};

}  // namespace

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

std::shared_ptr<StateView> SimulatedStateView::detachedSnapshot() const {
    std::shared_ptr<StateView> ownedBase;
    if (m_base != nullptr) {
        if (const SimulatedStateView *baseSim = dynamic_cast<const SimulatedStateView *>(m_base)) {
            ownedBase = baseSim->detachedSnapshot();
        } else if (const RtdbStateView *rtdbBase = dynamic_cast<const RtdbStateView *>(m_base)) {
            if (rtdbBase->realtime() == &rtdb::RtdbMng::instance()) {
                ownedBase.reset(new RtdbStateView(&rtdb::RtdbMng::instance()));
            }
        }
    }
    return std::shared_ptr<StateView>(
        new DetachedStateView(m_digital, m_analog, m_absentDigital, m_absentAnalog, ownedBase));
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
