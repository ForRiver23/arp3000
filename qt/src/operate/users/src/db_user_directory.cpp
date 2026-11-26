#include "arp/operate/db_user_directory.h"

#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"
#include "arp/db/transaction.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QtDebug>

namespace arp {
namespace operate {

namespace {

/* USERLOGINFO.USERNAME 与 HTUSERLOG.USERNAME 均为 VARCHAR2(50)，按 UTF-8 字节上限截断。 */
const int kUserNameMaxBytes = 50;

/* USERLOGINFO.LOGSTATUS 与 HTUSERLOG.LOGTYPE：1 登录、0 注销（与原系统值班日志及历史查询夹具一致）。 */
const qint64 kLogStatusLogin = 1;
const qint64 kLogStatusLogout = 0;

QString translateUsers(const char *text) {
    return QCoreApplication::translate("arp::operate::DbUserDirectory", text);
}

QString truncateUtf8Bytes(const QString &text, int maxBytes) {
    if (text.toUtf8().size() <= maxBytes) {
        return text;
    }
    QString out;
    for (int i = 0; i < text.size(); ++i) {
        const QString next = out + text.at(i);
        if (next.toUtf8().size() > maxBytes) {
            break;
        }
        out = next;
    }
    return out;
}

qint64 readMaxId(db::Database *database, const QString &sql, QString *error, bool *ok) {
    QList<DbRow> rows;
    if (!database->queryRows(sql, QList<DbParam>(), &rows, error)) {
        *ok = false;
        return 0;
    }
    *ok = true;
    if (rows.isEmpty() || rows.at(0).isEmpty() || rows.at(0).at(0).isNull()) {
        return 0;
    }
    qint64 value = 0;
    if (rows.at(0).at(0).readInteger(&value)) {
        return value;
    }
    bool parsed = false;
    const double real = rows.at(0).at(0).text().trimmed().toDouble(&parsed);
    return parsed ? qRound64(real) : 0;
}

/* 与 NS3000 一样，一次查询带出用户和它所在组的权限列。LEFT JOIN：组不存在时组列为 NULL，按无权限处理。 */
const char kSelectAccounts[] =
    "SELECT u.\"PERSONID\", u.\"PERSONNAME\", u.\"PASSWORD\", u.\"ALLOWOPER\", u.\"ALLOWMON\", "
    "g.\"SUPERUSERGROUP\", g.\"ALLOWOPER\", g.\"ALLOWMON\" "
    "FROM \"CFGSYSUSER\" u LEFT JOIN \"CFGSYSUSERGROUP\" g ON g.\"ID\" = u.\"USERGROUPID\"";

struct Account {
    QString name;
    QString password;
    bool allowOper;
    bool allowMon;
    bool groupSuper;
    bool groupAllowOper;
    bool groupAllowMon;
};

/* 权限列：NULL 和 0 都算没有权限，其余非零算有。 */
bool flagOf(const DbValue &value) {
    qint64 number = 0;
    return value.readInteger(&number) && number != 0;
}

QString textOf(const DbValue &value) {
    return value.isNull() ? QString() : value.text();
}

/* 行的列顺序与 kSelectAccounts 一致。 */
Account accountOf(const DbRow &row) {
    Account account;
    account.name = textOf(row.at(1));
    account.password = textOf(row.at(2));
    account.allowOper = flagOf(row.at(3));
    account.allowMon = flagOf(row.at(4));
    account.groupSuper = flagOf(row.at(5));
    account.groupAllowOper = flagOf(row.at(6));
    account.groupAllowMon = flagOf(row.at(7));
    return account;
}

/*
 * 角色（假定，见 README）。用户和组都允许才算允许：用户的 ALLOWOPER、ALLOWMON 缺省为 1，
 * 所以组的设置是上限。
 *   操作和监视都不允许 → 停用，不能登录；
 *   所在组 SUPERUSERGROUP 非零 → 维护；
 *   允许操作 → 值班员；
 *   其余 → 监视。
 */
bool roleOf(const Account &account, ui::Role *role) {
    const bool operate = account.allowOper && account.groupAllowOper;
    const bool monitor = account.allowMon && account.groupAllowMon;
    if (!operate && !monitor) {
        return false;
    }
    if (account.groupSuper) {
        *role = ui::Role::Maintenance;
    } else if (operate) {
        *role = ui::Role::Operator;
    } else {
        *role = ui::Role::Monitor;
    }
    return true;
}

QString badLogin() {
    return QString::fromUtf8("用户名或口令错误");
}

QString unavailable() {
    return QString::fromUtf8("用户目录不可用");
}

/* 常量时间字节串比较，减少口令逐字节比对的时序侧信道泄露。 */
bool constantTimeEquals(const QString &a, const QString &b) {
    const QByteArray ab = a.toUtf8();
    const QByteArray bb = b.toUtf8();
    const int maxLen = ab.size() > bb.size() ? ab.size() : bb.size();
    unsigned char diff = static_cast<unsigned char>(ab.size() != bb.size() ? 1 : 0);
    for (int i = 0; i < maxLen; ++i) {
        const unsigned char ca = i < ab.size() ? static_cast<unsigned char>(ab.at(i)) : 0;
        const unsigned char cb = i < bb.size() ? static_cast<unsigned char>(bb.at(i)) : 0;
        diff |= static_cast<unsigned char>(ca ^ cb);
    }
    return diff == 0;
}

} // namespace

DbUserDirectory::DbUserDirectory(db::Database *database, bool allowEmptyPassword)
    : m_database(database),
      m_allowEmptyPassword(allowEmptyPassword) {
}

QList<ui::UserRecord> DbUserDirectory::users() const {
    QList<ui::UserRecord> out;
    if (m_database == nullptr || !m_database->isOpen()) {
        return out;
    }
    const QString sql = QString::fromLatin1(kSelectAccounts) + QString::fromLatin1(" ORDER BY u.\"PERSONID\"");
    QList<DbRow> rows;
    QString error;
    if (!m_database->queryRows(sql, QList<DbParam>(), &rows, &error)) {
        return out;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const Account account = accountOf(rows.at(i));
        ui::Role role = ui::Role::Monitor;
        if ((!m_allowEmptyPassword && account.password.isEmpty()) || !roleOf(account, &role)) {
            continue;
        }
        ui::UserRecord record;
        record.name = account.name;
        record.role = role;
        record.passwordRequired = !account.password.isEmpty();
        out.append(record);
    }
    return out;
}

bool DbUserDirectory::authenticate(const QString &name, const QString &password,
                                   ui::Role *role, QString *error) const {
    if (m_database == nullptr || !m_database->isOpen()) {
        if (error != nullptr) {
            *error = unavailable();
        }
        return false;
    }
    const QString sql = QString::fromLatin1(kSelectAccounts)
        + QString::fromLatin1(" WHERE u.\"PERSONNAME\" = ? ORDER BY u.\"PERSONID\"");
    QList<DbParam> params;
    params.append(DbParam::text(name));
    QList<DbRow> rows;
    QString dbError;
    if (!m_database->queryRows(sql, params, &rows, &dbError)) {
        if (error != nullptr) {
            *error = unavailable();
        }
        return false;
    }
    if (rows.isEmpty()) {
        if (error != nullptr) {
            *error = badLogin();
        }
        return false;
    }
    const Account account = accountOf(rows.at(0));
    /* 生产库里没有口令的用户不能用空串登录；示例库允许空口令用户以空串登录，设了口令仍须匹配。 */
    if ((!m_allowEmptyPassword && account.password.isEmpty())
        || !constantTimeEquals(account.password, password)) {
        if (error != nullptr) {
            *error = badLogin();
        }
        return false;
    }
    ui::Role decided = ui::Role::Monitor;
    if (!roleOf(account, &decided)) {
        if (error != nullptr) {
            *error = QString::fromUtf8("用户已停用，不能登录");
        }
        return false;
    }
    if (role != nullptr) {
        *role = decided;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

void DbUserDirectory::recordLogin(const QString &name) const {
    QString error;
    if (!writeLoginLog(name, true, false, &error) && !error.isEmpty()) {
        qWarning("arp_operate_users: 写入登录记录失败：%s", qUtf8Printable(error));
    }
}

void DbUserDirectory::recordLogout(const QString &name, bool timedOut) const {
    QString error;
    if (!writeLoginLog(name, false, timedOut, &error) && !error.isEmpty()) {
        qWarning("arp_operate_users: 写入注销记录失败：%s", qUtf8Printable(error));
    }
}

bool DbUserDirectory::writeLoginLog(const QString &name, bool loggedIn, bool timedOut,
                                    QString *error) const {
    if (m_database == nullptr || !m_database->isOpen()) {
        if (error != nullptr) {
            *error = unavailable();
        }
        return false;
    }
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        if (error != nullptr) {
            *error = translateUsers("用户名为空");
        }
        return false;
    }

    qint64 userId = 0;
    {
        QList<DbParam> params;
        params.append(DbParam::text(trimmed));
        QList<DbRow> rows;
        QString queryError;
        if (m_database->queryRows(
                QStringLiteral("SELECT \"PERSONID\" FROM \"CFGSYSUSER\" WHERE \"PERSONNAME\" = ? "
                               "ORDER BY \"PERSONID\""),
                params, &rows, &queryError) &&
            !rows.isEmpty() && !rows.at(0).isEmpty()) {
            rows.at(0).at(0).readInteger(&userId);
        }
    }

    const QString storedName = truncateUtf8Bytes(trimmed, kUserNameMaxBytes);
    const QDateTime now = QDateTime::currentDateTime();
    const db::SqlDialect dialect = m_database->dialect();
    const QString dateSlot = dialect.dateSlot();
    const DbParam timeParam = db::SqlDialect::dateParam(now);
    const qint64 status = loggedIn ? kLogStatusLogin : kLogStatusLogout;
    const QString typeName = loggedIn   ? translateUsers("登录")
                             : timedOut ? translateUsers("超时注销")
                                        : translateUsers("注销");

    const bool transactional = m_database->supportsTransactions();
    db::Transaction transaction(m_database);
    if (transactional && !transaction.begin(error)) {
        return false;
    }

    bool ok = false;
    const qint64 nextLogId =
        readMaxId(m_database, QStringLiteral("SELECT MAX(\"LOGID\") FROM \"USERLOGINFO\""), error, &ok) + 1;
    if (!ok) {
        return false;
    }
    const QString userLogSql = QStringLiteral(
                                   "INSERT INTO \"USERLOGINFO\" "
                                   "(\"LOGID\", \"USERID\", \"USERNAME\", \"LOGTIME\", \"LOGSTATUS\") "
                                   "VALUES (?, ?, ?, %1, ?)")
                                   .arg(dateSlot);
    QList<DbParam> userLogParams;
    userLogParams << DbParam::integerParam(nextLogId) << DbParam::integerParam(userId)
                  << DbParam::text(storedName) << timeParam << DbParam::integerParam(status);
    if (!m_database->execParams(userLogSql, userLogParams, error)) {
        return false;
    }

    const qint64 nextLocalId =
        readMaxId(m_database,
                  QStringLiteral("SELECT MAX(\"LOCALID\") FROM \"HTUSERLOG\" WHERE \"REMOTEID\" = 0"),
                  error, &ok) +
        1;
    if (!ok) {
        return false;
    }
    const QString htLogSql = QStringLiteral(
                                 "INSERT INTO \"HTUSERLOG\" "
                                 "(\"LOCALID\", \"REMOTEID\", \"USERNAME\", \"STARTTIME\", \"LOGTYPE\", "
                                 "\"LOGTYPENAME\") VALUES (?, ?, ?, %1, ?, ?)")
                                 .arg(dateSlot);
    QList<DbParam> htLogParams;
    htLogParams << DbParam::integerParam(nextLocalId) << DbParam::integerParam(0)
                << DbParam::text(storedName) << timeParam << DbParam::integerParam(status)
                << DbParam::text(typeName);
    if (!m_database->execParams(htLogSql, htLogParams, error)) {
        return false;
    }

    if (transactional && !transaction.commit(error)) {
        return false;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

} // namespace operate
} // namespace arp
