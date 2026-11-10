#include "import_version_sync.h"

namespace arp {
namespace import {

ImportVersionSync::ImportVersionSync()
    : m_version(1)
{
}

qint64 ImportVersionSync::currentVersion() const
{
    return m_version;
}

qint64 ImportVersionSync::bumpForImport(const QString &reason)
{
    ++m_version;
    m_lastReason = reason;
    return m_version;
}

QString ImportVersionSync::lastReason() const
{
    return m_lastReason;
}

} // namespace import
} // namespace arp
