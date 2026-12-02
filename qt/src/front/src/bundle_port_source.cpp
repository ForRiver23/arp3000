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
    // 配置包未携带五防表（例如仅做采集或已由中心 SCADA 统一判五防）：返回空五防表且无强制闭锁。
    *tables = wf::WfTables();
    return true;
}

}  // namespace front
}  // namespace arp
