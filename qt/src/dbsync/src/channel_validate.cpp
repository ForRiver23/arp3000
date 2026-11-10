#include "arp/dbsync/version_channel.h"

namespace arp {
namespace dbsync {
namespace {

QString zh(const char* text)
{
    return QString::fromUtf8(text);
}

} // namespace

QString validateVersionChannel(const VersionChannelSnapshot& snapshot)
{
    const QString indexTable = QString::fromLatin1(col::kCfgModifyIndexLog);
    for (int i = 0; i < snapshot.indexes.size(); ++i) {
        const CfgModifyIndexRow& row = snapshot.indexes.at(i);
        if (!row.modifyTime.isValid()) {
            return zh("%1.ID=%2 的 %3 为空")
                .arg(indexTable)
                .arg(row.id)
                .arg(QString::fromLatin1(col::kModifyTime));
        }
        if (row.modifyContent.size() > kModifyContentMax) {
            return zh("%1.ID=%2 的 %3 超过 %4")
                .arg(indexTable)
                .arg(row.id)
                .arg(QString::fromLatin1(col::kModifyContent))
                .arg(kModifyContentMax);
        }
        if (row.modifyUser.size() > kModifyUserMax) {
            return zh("%1.ID=%2 的 %3 超过 %4")
                .arg(indexTable)
                .arg(row.id)
                .arg(QString::fromLatin1(col::kModifyUser))
                .arg(kModifyUserMax);
        }
        if (row.saveUser.size() > kSaveUserMax) {
            return zh("%1.ID=%2 的 %3 超过 %4")
                .arg(indexTable)
                .arg(row.id)
                .arg(QString::fromLatin1(col::kSaveUser))
                .arg(kSaveUserMax);
        }
    }
    return QString();
}

} // namespace dbsync
} // namespace arp
