#include "arp/front/bundle_port_source.h"

#include "arp/front/fep_bundle.h"

namespace arp {
namespace front {

BundlePortSource::BundlePortSource(const QString& bundlePath)
    : m_bundlePath(bundlePath)
{
}

QString BundlePortSource::bundlePath() const
{
    return m_bundlePath;
}

bool BundlePortSource::load(QVector<PortConfig>* ports, QString* error) const
{
    QVector<PortConfig> forwards;
    return loadChannels(ports, &forwards, error);
}

bool BundlePortSource::loadChannels(QVector<PortConfig>* ports, QVector<PortConfig>* forwards,
                                    QString* error) const
{
    if (ports == nullptr || forwards == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("输出参数为空");
        }
        return false;
    }
    FepBundle bundle;
    if (!FepBundle::loadFromFile(m_bundlePath, &bundle, error)) {
        return false;
    }
    *ports = bundle.ports;
    *forwards = bundle.forwards;
    return true;
}

bool BundlePortSource::loadWfTables(wf::WfTables* tables, QString* error) const
{
    if (tables == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("五防表输出参数为空");
        }
        return false;
    }
    FepBundle bundle;
    if (!FepBundle::loadFromFile(m_bundlePath, &bundle, error)) {
        return false;
    }
    if (bundle.hasWfTables) {
        *tables = bundle.wfTables;
        return true;
    }
    if (!bundle.forwards.isEmpty()) {
        // 包含调度转发通道的配置包缺少五防表：按故障安全（fail-closed）返回失败，
        // 触发前置 DispatchWf 不可用闭锁，严禁按空表无五防放行调度遥控。
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包包含调度转发通道但缺少五防配置表，拒绝按无五防放行");
        }
        return false;
    }
    // 纯采集配置包（无调度转发通道）不涉及调度遥控五防校验，返回空表不影响采集运行。
    *tables = wf::WfTables();
    return true;
}

}  // namespace front
}  // namespace arp
