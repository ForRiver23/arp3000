#include "import_version_sync.h"

namespace arp {
namespace import {

ImportVersionSync::ImportVersionSync()
    : version_(1)
{
}

qint64 ImportVersionSync::currentVersion() const
{
    return version_;
}

qint64 ImportVersionSync::bumpForImport(const QString &reason)
{
    ++version_;
    lastReason_ = reason;
    return version_;
}

QString ImportVersionSync::lastReason() const
{
    return lastReason_;
}

} // namespace import
} // namespace arp
