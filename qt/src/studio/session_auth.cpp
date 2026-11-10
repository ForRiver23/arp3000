#include "session_auth.h"

#include "schema.h"
#include "store.h"
#include "studio_modules.h"
#include "studio_ui.h"

#include <QByteArray>
#include <QDateTime>
#include <QVector>

#if ARP_STUDIO_CALL_OPERATE_DB
extern "C" int arp_operate_db_login(const char* person_name, const char* password,
                                    char* error_text, int error_bytes);
#endif

namespace arp {
namespace studio {

namespace {

void putColumn(QVector<QString>* row, const TableDef* def, const char* column, const QString& value) {
    if (row == nullptr || def == nullptr) {
        return;
    }
    const int index = def->indexOf(QString::fromLatin1(column));
    if (index < 0 || index >= row->size()) {
        return;
    }
    (*row)[index] = value;
}

bool realDatabase(const StudioStore* store) {
    if (store == nullptr) {
        return false;
    }
    const QString text = store->dataSourceText();
    if (text.isEmpty()
        || text.contains(QString::fromUtf8("内存"))
        || text.contains(QLatin1String("memory"), Qt::CaseInsensitive)) {
        return false;
    }
    return true;
}

#if ARP_STUDIO_CALL_OPERATE_DB
bool operateAccepts(const QString& personName, const QString& password, QString* error) {
    QByteArray name = personName.toUtf8();
    QByteArray secret = password.toUtf8();
    char buffer[192];
    buffer[0] = '\0';
    const int code = arp_operate_db_login(name.constData(), secret.constData(), buffer, int(sizeof(buffer)));
    secret.fill('\0');
    if (code == 0) {
        return true;
    }
    if (error != nullptr) {
        const QString remote = QString::fromUtf8(buffer).trimmed();
        if (remote.isEmpty()) {
            *error = StudioUi::tr("登录失败");
        } else {
            *error = remote;
        }
    }
    return false;
}
#endif

void appendLog(StudioStore* store, const char* tableName, const StudioLoginResult& result) {
    const QString table = QString::fromLatin1(tableName);
    const TableDef* def = findTable(table);
    if (store == nullptr || def == nullptr) {
        return;
    }
    QVector<QString> row = store->blankRow(table);
    if (row.size() != def->columns.size()) {
        return;
    }
    const QString now = QDateTime::currentDateTime().toString(QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
    const QString id = store->suggestId(table);
    putColumn(&row, def, "LOGID", id);
    putColumn(&row, def, "LOCALID", id);
    putColumn(&row, def, "REMOTEID", QString::fromLatin1("0"));
    putColumn(&row, def, "USERID", result.personId);
    putColumn(&row, def, "USERNAME", result.personName);
    putColumn(&row, def, "LOGTIME", now);
    putColumn(&row, def, "STARTTIME", now);
    putColumn(&row, def, "LOGSTATUS", QString::fromLatin1("1"));
    putColumn(&row, def, "LOGTYPE", QString::fromLatin1("1"));
    putColumn(&row, def, "LOGTYPENAME", StudioUi::tr("登录"));
    QString ignored;
    store->insertRow(table, row, &ignored);
}

}  // namespace

StudioLoginResult authenticateUser(StudioStore* store, const QString& personName, const QString& password) {
    StudioLoginResult result;
    if (store == nullptr) {
        result.error = StudioUi::tr("没有这个用户");
        return result;
    }
    const QString wanted = personName.trimmed();
    int matched = -1;
    const int count = store->rowCount(QLatin1String("CFGSYSUSER"));
    for (int row = 0; row < count; ++row) {
        if (store->cell(QLatin1String("CFGSYSUSER"), row, QLatin1String("PERSONNAME")).trimmed() == wanted) {
            matched = row;
            break;
        }
    }
    if (matched < 0) {
        result.error = StudioUi::tr("没有这个用户");
        return result;
    }
    result.personId = store->cell(QLatin1String("CFGSYSUSER"), matched, QLatin1String("PERSONID"));
    result.personName = store->cell(QLatin1String("CFGSYSUSER"), matched, QLatin1String("PERSONNAME")).trimmed();
    result.groupId = store->cell(QLatin1String("CFGSYSUSER"), matched, QLatin1String("USERGROUPID")).trimmed();
    const QString stored = store->cell(QLatin1String("CFGSYSUSER"), matched, QLatin1String("PASSWORD"));

    if (realDatabase(store)) {
#if ARP_STUDIO_CALL_OPERATE_DB
        QString error;
        if (!operateAccepts(result.personName, password, &error)) {
            result.error = error.isEmpty() ? StudioUi::tr("登录失败") : error;
            result.personId.clear();
            result.personName.clear();
            result.groupId.clear();
            return result;
        }
        result.accepted = true;
        return result;
#else
        Q_UNUSED(password);
        result.error = StudioUi::tr("登录失败");
        result.personId.clear();
        result.personName.clear();
        result.groupId.clear();
        return result;
#endif
    }

    if (stored.isEmpty()) {
        if (!password.isEmpty()) {
            result.error = StudioUi::tr("该用户未设置口令");
            result.personId.clear();
            result.personName.clear();
            result.groupId.clear();
            return result;
        }
    } else if (password.trimmed().isEmpty()) {
        result.error = StudioUi::tr("请输入口令");
        result.personId.clear();
        result.personName.clear();
        result.groupId.clear();
        return result;
    }
    result.accepted = true;
    return result;
}

void noteLogin(StudioStore* store, const StudioLoginResult& result) {
    if (store == nullptr || !result.accepted) {
        return;
    }
    appendLog(store, "USERLOGINFO", result);
    appendLog(store, "HTUSERLOG", result);
}

}  // namespace studio
}  // namespace arp

