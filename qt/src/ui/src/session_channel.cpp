#include "arp/ui/session_channel.h"

#include "arp/core/text.h"

#include <QByteArray>
#include <QStringList>

#include <cstdlib>
#include <string>

namespace arp {
namespace ui {

namespace {

const char kNoneLine[] = "none";
const char kUserTag[] = "user";

/* 角色数值的合法范围：与 Role 的枚举一一对应。 */
const int kRoleCount = 4;

} // namespace

QString currentSystemUserName()
{
#if defined(_WIN32)
    // qgetenv 在 Windows 上按本地代码页取字节（中文系统是 GBK），按 UTF-8 解会乱码；
    // 改取宽字符环境变量，经系统边界唯一的转换入口 wideToUtf8 还原。
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const wchar_t *wide = _wgetenv(L"USERNAME");
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
    std::string utf8;
    if (wide != nullptr && arp::core::wideToUtf8(std::wstring(wide), &utf8)) {
        return QString::fromUtf8(utf8.c_str(), static_cast<int>(utf8.size()));
    }
    return QString();
#else
    return QString::fromUtf8(qgetenv("USER"));
#endif
}

QString defaultSessionChannelName()
{
    /* Windows 用 USERNAME，其它平台用 USER；都没有时退回 user。 */
    QString user = currentSystemUserName();
    if (user.isEmpty()) {
        user = QStringLiteral("user");
    }
    return QStringLiteral("arp_session_") + user;
}

QString encodeSessionState(const Session &session)
{
    if (!session.isLoggedIn()) {
        return QString::fromLatin1(kNoneLine);
    }
    return QString::fromLatin1(kUserTag) + QLatin1Char('\t') + session.userName() + QLatin1Char('\t')
        + QString::number(roleRank(session.role()));
}

bool decodeSessionState(const QString &line, Session *session)
{
    if (session == nullptr) {
        return false;
    }
    if (line == QString::fromLatin1(kNoneLine)) {
        session->end();
        return true;
    }
    const QStringList fields = line.split(QLatin1Char('\t'));
    if (fields.size() != 3 || fields.at(0) != QString::fromLatin1(kUserTag)) {
        return false;
    }
    bool ok = false;
    const int rank = fields.at(2).toInt(&ok);
    if (!ok || rank < 0 || rank >= kRoleCount || fields.at(1).isEmpty()) {
        return false;
    }
    session->begin(fields.at(1), static_cast<Role>(rank));
    return true;
}

} // namespace ui
} // namespace arp
