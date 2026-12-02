#include "arp/agvc/plant_simulator.h"

#include <cmath>

namespace arp {
namespace agvc {

PlantSimulator::PlantSimulator(const ObjectPackage& pkg)
    : m_pkg(pkg)
    , m_units(pkg.units.size())
    , m_baseVoltageKv(pkg.avc.targetVoltageKv)
    , m_kvPerMvar(0.05)
    , m_freqHz(pkg.pfr.nominalFreqHz)
    , m_tauSec(0.5)
{
}

void PlantSimulator::setInitialOutput(int unitIndex, double pMw, double qMvar)
{
    if (unitIndex < 0 || unitIndex >= m_units.size()) {
        return;
    }
    m_units[unitIndex].pActual = pMw;
    m_units[unitIndex].pCmd = pMw;
    m_units[unitIndex].qActual = qMvar;
    m_units[unitIndex].qCmd = qMvar;
}

void PlantSimulator::setBaseVoltageKv(double baseKv)
{
    m_baseVoltageKv = baseKv;
}

void PlantSimulator::setVoltageSensitivityKvPerMvar(double kvPerMvar)
{
    m_kvPerMvar = kvPerMvar;
}

void PlantSimulator::setGridFrequencyHz(double freqHz)
{
    m_freqHz = freqHz;
}

void PlantSimulator::setTimeConstantSec(double tauSec)
{
    m_tauSec = tauSec > 0.01 ? tauSec : 0.01;
}

void PlantSimulator::setUnitOnline(int unitIndex, bool online)
{
    if (unitIndex < 0 || unitIndex >= m_units.size()) {
        return;
    }
    m_units[unitIndex].online = online;
    if (!online) {
        m_units[unitIndex].pActual = 0.0;
        m_units[unitIndex].qActual = 0.0;
    }
}

void PlantSimulator::applySetpoints(const QVector<rtdb::AutoSetpointRequest>& reqs)
{
    for (int r = 0; r < reqs.size(); ++r) {
        const rtdb::AutoSetpointRequest& req = reqs.at(r);
        for (int i = 0; i < m_pkg.units.size(); ++i) {
            const UnitConfig& uc = m_pkg.units.at(i);
            if (uc.pSetTargetId > 0 && req.targetKind == uc.pSetTargetKind
                && req.targetId == uc.pSetTargetId) {
                m_units[i].pCmd = req.value;
                m_units[i].hasLastSentP = true;
            }
            if (uc.qSetTargetId > 0 && req.targetKind == uc.qSetTargetKind
                && req.targetId == uc.qSetTargetId) {
                m_units[i].qCmd = req.value;
                m_units[i].hasLastSentQ = true;
            }
        }
    }
}

void PlantSimulator::advance(double dtSec)
{
    if (dtSec <= 0.0) {
        return;
    }
    const double alpha = 1.0 - std::exp(-dtSec / m_tauSec);
    for (int i = 0; i < m_units.size(); ++i) {
        if (!m_units.at(i).online) {
            continue;
        }
        m_units[i].pActual += (m_units[i].pCmd - m_units[i].pActual) * alpha;
        m_units[i].qActual += (m_units[i].qCmd - m_units[i].qActual) * alpha;
    }
}

double PlantSimulator::gridPMw() const
{
    double sum = 0.0;
    for (int i = 0; i < m_units.size(); ++i) {
        if (m_units.at(i).online) {
            sum += m_units.at(i).pActual;
        }
    }
    return sum;
}

double PlantSimulator::gridQMvar() const
{
    double sum = 0.0;
    for (int i = 0; i < m_units.size(); ++i) {
        if (m_units.at(i).online) {
            sum += m_units.at(i).qActual;
        }
    }
    return sum;
}

double PlantSimulator::gridVKv() const
{
    return m_baseVoltageKv + gridQMvar() * m_kvPerMvar;
}

double PlantSimulator::gridFreqHz() const
{
    return m_freqHz;
}

double PlantSimulator::unitPMw(int unitIndex) const
{
    return (unitIndex >= 0 && unitIndex < m_units.size()) ? m_units.at(unitIndex).pActual : 0.0;
}

double PlantSimulator::unitQMvar(int unitIndex) const
{
    return (unitIndex >= 0 && unitIndex < m_units.size()) ? m_units.at(unitIndex).qActual : 0.0;
}

TickInput PlantSimulator::buildTickInput(qint64 nowUtcMs, qint64 nowMonoMs, int role,
                                         quint32 epoch) const
{
    TickInput in;
    in.nowUtcMs = nowUtcMs;
    in.nowMonoMs = nowMonoMs;
    in.effectiveRole = role;
    in.roleEpoch = epoch;
    in.frontDataBeatUtcMs = nowUtcMs;
    in.requireFrontBeat = true;

    in.gridP.present = true;
    in.gridP.value = gridPMw();
    in.gridP.monoMs = nowMonoMs;

    in.gridQ.present = true;
    in.gridQ.value = gridQMvar();
    in.gridQ.monoMs = nowMonoMs;

    in.gridV.present = true;
    in.gridV.value = gridVKv();
    in.gridV.monoMs = nowMonoMs;

    in.gridFreq.present = true;
    in.gridFreq.value = m_freqHz;
    in.gridFreq.monoMs = nowMonoMs;

    in.gridBreaker.present = true;
    in.gridBreaker.value = 1;
    in.emergencyStop.present = true;
    in.emergencyStop.value = 0;
    in.bayWfLock.present = true;
    in.bayWfLock.value = 0;

    in.units.reserve(m_units.size());
    for (int i = 0; i < m_units.size(); ++i) {
        UnitRuntimeInput ui;
        ui.pMeas.present = true;
        ui.pMeas.value = m_units.at(i).pActual;
        ui.pMeas.monoMs = nowMonoMs;
        ui.qMeas.present = true;
        ui.qMeas.value = m_units.at(i).qActual;
        ui.qMeas.monoMs = nowMonoMs;
        ui.online.present = true;
        ui.online.value = m_units.at(i).online ? 1 : 0;
        ui.commFault.present = true;
        ui.commFault.value = 0;
        ui.localLock.present = true;
        ui.localLock.value = 0;
        ui.hasLastSentP = m_units.at(i).hasLastSentP;
        ui.lastSentP = m_units.at(i).pCmd;
        ui.hasLastSentQ = m_units.at(i).hasLastSentQ;
        ui.lastSentQ = m_units.at(i).qCmd;
        in.units.append(ui);
    }
    return in;
}

}  // namespace agvc
}  // namespace arp
