#include "arp/proto_debug/debug_filter.h"

namespace arp {
namespace proto_debug {
namespace {

bool knownDirection(int value) {
    return value == static_cast<int>(kDirReceive) || value == static_cast<int>(kDirSend);
}

bool knownStatusFilter(qint64 value) {
    return value == static_cast<qint64>(kMatchAny) || value >= 0;
}

bool sameOrUnset(qint64 expected, qint64 actual) {
    if (expected == static_cast<qint64>(kMatchAny)) {
        return true;
    }
    return expected == actual;
}

bool endpointMatches(const PortNodeRef& expected, const PortNodeRef& actual) {
    if (!sameOrUnset(expected.portId, actual.portId)) {
        return false;
    }
    if (!sameOrUnset(expected.portLogicId, actual.portLogicId)) {
        return false;
    }
    if (!sameOrUnset(expected.portInSectId, actual.portInSectId)) {
        return false;
    }
    if (!sameOrUnset(expected.nodeId, actual.nodeId)) {
        return false;
    }
    if (!sameOrUnset(expected.nodeAliaId, actual.nodeAliaId)) {
        return false;
    }
    if (!sameOrUnset(expected.sectId, actual.sectId)) {
        return false;
    }
    if (!sameOrUnset(expected.protocolId, actual.protocolId)) {
        return false;
    }
    if (!sameOrUnset(expected.portModelId, actual.portModelId)) {
        return false;
    }
    return true;
}

}  // namespace

DebugFilter::DebugFilter()
    : m_moduleEnabled(),
      m_categoryEnabled(),
      m_direction(kMatchAny),
      m_boundNet(kMatchAny),
      m_card1Status(kMatchAny),
      m_card2Status(kMatchAny),
      m_bDoubleNet(kMatchAny),
      m_endpoint(),
      m_iec61850Enabled(),
      m_direct103SendIntervalMs(kDirect103DefaultSendIntervalMs) {
    for (int i = 0; i < kModuleCount; ++i) {
        m_moduleEnabled[i] = true;
    }
    for (int i = 0; i < kCatCount; ++i) {
        m_categoryEnabled[i] = true;
    }
}

bool DebugFilter::setModuleEnabled(MonitorModule module, bool enabled) {
    const int index = static_cast<int>(module);
    if (index < 0 || index >= kModuleCount) {
        return false;
    }
    m_moduleEnabled[index] = enabled;
    return true;
}

bool DebugFilter::moduleEnabled(MonitorModule module) const {
    const int index = static_cast<int>(module);
    if (index < 0 || index >= kModuleCount) {
        return false;
    }
    return m_moduleEnabled[index];
}

bool DebugFilter::setCategoryEnabled(MessageCategory category, bool enabled) {
    const int index = static_cast<int>(category);
    if (index < 0 || index >= kCatCount) {
        return false;
    }
    m_categoryEnabled[index] = enabled;
    return true;
}

bool DebugFilter::categoryEnabled(MessageCategory category) const {
    const int index = static_cast<int>(category);
    if (index < 0 || index >= kCatCount) {
        return false;
    }
    return m_categoryEnabled[index];
}

bool DebugFilter::setDirectionFilter(int directionOrAny) {
    if (directionOrAny != kMatchAny && !knownDirection(directionOrAny)) {
        return false;
    }
    m_direction = directionOrAny;
    return true;
}

int DebugFilter::directionFilter() const {
    return m_direction;
}

bool DebugFilter::setBoundNetFilter(qint64 boundNetOrAny) {
    if (!knownStatusFilter(boundNetOrAny)) {
        return false;
    }
    m_boundNet = boundNetOrAny;
    return true;
}

qint64 DebugFilter::boundNetFilter() const {
    return m_boundNet;
}

bool DebugFilter::setCard1StatusFilter(qint64 statusOrAny) {
    if (!knownStatusFilter(statusOrAny)) {
        return false;
    }
    m_card1Status = statusOrAny;
    return true;
}

qint64 DebugFilter::card1StatusFilter() const {
    return m_card1Status;
}

bool DebugFilter::setCard2StatusFilter(qint64 statusOrAny) {
    if (!knownStatusFilter(statusOrAny)) {
        return false;
    }
    m_card2Status = statusOrAny;
    return true;
}

qint64 DebugFilter::card2StatusFilter() const {
    return m_card2Status;
}

bool DebugFilter::setDoubleNetFilter(qint64 valueOrAny) {
    if (!knownStatusFilter(valueOrAny)) {
        return false;
    }
    m_bDoubleNet = valueOrAny;
    return true;
}

qint64 DebugFilter::doubleNetFilter() const {
    return m_bDoubleNet;
}

void DebugFilter::setEndpointConstraint(const PortNodeRef& constraint) {
    m_endpoint = constraint;
}

void DebugFilter::clearEndpointConstraint() {
    m_endpoint.clear();
}

const PortNodeRef& DebugFilter::endpointConstraint() const {
    return m_endpoint;
}

bool DebugFilter::setIec61850Enabled(Iec61850DebugItem item, bool enabled) {
    const int index = static_cast<int>(item);
    if (index < 0 || index >= kIec61850DebugCount) {
        return false;
    }
    m_iec61850Enabled[index] = enabled;
    return true;
}

bool DebugFilter::iec61850Enabled(Iec61850DebugItem item) const {
    const int index = static_cast<int>(item);
    if (index < 0 || index >= kIec61850DebugCount) {
        return false;
    }
    return m_iec61850Enabled[index];
}

bool DebugFilter::setDirect103SendIntervalMs(int milliseconds) {
    if (milliseconds <= 0) {
        return false;
    }
    m_direct103SendIntervalMs = milliseconds;
    return true;
}

int DebugFilter::direct103SendIntervalMs() const {
    return m_direct103SendIntervalMs;
}

bool DebugFilter::accept(const DebugRecord& record) const {
    const int moduleIndex = static_cast<int>(record.module);
    if (moduleIndex < 0 || moduleIndex >= kModuleCount || !m_moduleEnabled[moduleIndex]) {
        return false;
    }

    const int categoryIndex = static_cast<int>(record.category);
    if (categoryIndex < 0 || categoryIndex >= kCatCount || !m_categoryEnabled[categoryIndex]) {
        return false;
    }

    // 直连三类不能出现在普通监视记录上。直连 103 仍按直连装置收录这三类。
    if (isDirectOnlyCategory(record.category) && !isDirectProfile(record.profile)) {
        return false;
    }

    const int direction = static_cast<int>(record.direction);
    if (!knownDirection(direction)) {
        return false;
    }
    if (m_direction != kMatchAny && m_direction != direction) {
        return false;
    }

    if (!sameOrUnset(m_boundNet, record.dualNet.boundNet)) {
        return false;
    }
    if (!sameOrUnset(m_card1Status, record.dualNet.card1Status)) {
        return false;
    }
    if (!sameOrUnset(m_card2Status, record.dualNet.card2Status)) {
        return false;
    }
    if (!sameOrUnset(m_bDoubleNet, record.dualNet.bDoubleNet)) {
        return false;
    }

    if (!endpointMatches(m_endpoint, record.endpoint)) {
        return false;
    }

    // 开关只决定这条 61850 调试记录进不进缓冲。
    if (record.iec61850) {
        const int item = static_cast<int>(record.iec61850Item);
        if (item < 0 || item >= kIec61850DebugCount || !m_iec61850Enabled[item]) {
            return false;
        }
    }
    return true;
}

}  // namespace proto_debug
}  // namespace arp
