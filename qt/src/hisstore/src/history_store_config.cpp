#include "arp/hisstore/history_store_config.h"

#include "arp/hisstore/clickhouse_backend.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/relational_backend.h"

#include "arp/db/database.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QTextStream>

#include <cmath>

namespace arp {
namespace hisstore {

namespace {

const char *const kKeys[] = {"backend", "url", "database", "user", "password_env", "timeout_ms"};
const char kFileName[] = "history.ini";

bool knownKey(const QString &key) {
    for (const char *known : kKeys) {
        if (key == QLatin1String(known)) {
            return true;
        }
    }
    return false;
}

bool fail(QString *error, const QString &path, const QString &text) {
    if (error != nullptr) {
        *error = QStringLiteral("%1: %2").arg(path, text);
    }
    return false;
}

QMutex &defaultMutex() {
    static QMutex mutex;
    return mutex;
}

HistoryStoreConfig &defaultSlot() {
    static HistoryStoreConfig config;
    return config;
}

} // namespace

HistoryStoreConfig::HistoryStoreConfig()
    : kind(Kind::Relational)
    , timeoutMs(30000)
{
}

bool loadHistoryStoreConfig(const QString &path, HistoryStoreConfig *config, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(error, path, QStringLiteral("打不开"));
    }
    QTextStream in(&file);
    in.setCodec("UTF-8");
    QHash<QString, QString> values;
    int lineNo = 0;
    while (!in.atEnd()) {
        QString line = in.readLine();
        ++lineNo;
        if (lineNo == 1 && !line.isEmpty() && line.at(0).unicode() == 0xFEFF) {
            line = line.mid(1);
        }
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#'))
            || trimmed.startsWith(QLatin1Char(';'))) {
            continue;
        }
        if (trimmed.startsWith(QLatin1Char('['))) {
            return fail(error, path, QStringLiteral("第 %1 行：不支持分段").arg(lineNo));
        }
        const int eq = trimmed.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            return fail(error, path, QStringLiteral("第 %1 行：不是「键=值」").arg(lineNo));
        }
        const QString key = trimmed.left(eq).trimmed();
        if (key.compare(QLatin1String("password"), Qt::CaseInsensitive) == 0) {
            return fail(error, path,
                        QStringLiteral("第 %1 行：不能写口令，只能用 password_env 指定环境变量")
                            .arg(lineNo));
        }
        if (!knownKey(key)) {
            return fail(error, path, QStringLiteral("第 %1 行：不认识的配置项 %2").arg(lineNo).arg(key));
        }
        if (values.contains(key)) {
            return fail(error, path, QStringLiteral("第 %1 行：配置项 %2 重复").arg(lineNo).arg(key));
        }
        values.insert(key, trimmed.mid(eq + 1).trimmed());
    }

    HistoryStoreConfig parsed;
    const QString backend = values.value(QStringLiteral("backend"));
    if (backend.isEmpty() || backend == QLatin1String("relational")) {
        parsed.kind = HistoryStoreConfig::Kind::Relational;
    } else if (backend == QLatin1String("clickhouse")) {
        parsed.kind = HistoryStoreConfig::Kind::ClickHouse;
    } else {
        return fail(error, path, QStringLiteral("backend 只能是 relational 或 clickhouse：%1").arg(backend));
    }
    parsed.url = values.value(QStringLiteral("url"));
    parsed.database = values.value(QStringLiteral("database"));
    parsed.user = values.value(QStringLiteral("user"));
    parsed.passwordEnv = values.value(QStringLiteral("password_env"));
    const QString timeout = values.value(QStringLiteral("timeout_ms"));
    if (!timeout.isEmpty()) {
        bool ok = false;
        parsed.timeoutMs = timeout.toInt(&ok);
        if (!ok || parsed.timeoutMs < 100 || parsed.timeoutMs > 3600000) {
            return fail(error, path, QStringLiteral("timeout_ms 要在 100 到 3600000 之间：%1").arg(timeout));
        }
    }
    static const QRegularExpression envName(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    if (!parsed.passwordEnv.isEmpty() && !envName.match(parsed.passwordEnv).hasMatch()) {
        return fail(error, path,
                    QStringLiteral("password_env 不是合法的环境变量名：%1").arg(parsed.passwordEnv));
    }
    if (parsed.kind == HistoryStoreConfig::Kind::ClickHouse) {
        QString urlError;
        if (!ClickHouseBackend::checkUrl(parsed.url, &urlError)) {
            return fail(error, path, urlError);
        }
    }
    *config = parsed;
    return true;
}

QString historyStoreConfigBeside(const QString &databaseIniPath) {
    return QFileInfo(databaseIniPath).absoluteDir().filePath(QLatin1String(kFileName));
}

bool loadHistoryStoreBeside(const QString &databaseIniPath, HistoryStoreConfig *config,
                            QString *error) {
    const QString path = historyStoreConfigBeside(databaseIniPath);
    if (!QFileInfo::exists(path)) {
        *config = HistoryStoreConfig();
        return true;
    }
    return loadHistoryStoreConfig(path, config, error);
}

void setDefaultHistoryStore(const HistoryStoreConfig &config) {
    QMutexLocker lock(&defaultMutex());
    defaultSlot() = config;
}

HistoryStoreConfig defaultHistoryStore() {
    QMutexLocker lock(&defaultMutex());
    return defaultSlot();
}

std::unique_ptr<HistoryBackend> createHistoryBackend(const HistoryStoreConfig &config,
                                                     arp::db::Database *configDb, QString *error) {
    if (config.kind == HistoryStoreConfig::Kind::Relational) {
        if (configDb == nullptr) {
            *error = QStringLiteral("历史数据存在关系库，但没有数据库连接");
            return std::unique_ptr<HistoryBackend>();
        }
        return std::unique_ptr<HistoryBackend>(new RelationalBackend(configDb));
    }
    if (!ClickHouseBackend::checkUrl(config.url, error)) {
        return std::unique_ptr<HistoryBackend>();
    }
    /* 口令只从 password_env 指向的环境变量读；写了名字而变量没设，与 database.ini 一样报错。 */
    QString password;
    if (!config.passwordEnv.isEmpty()) {
        if (!qEnvironmentVariableIsSet(config.passwordEnv.toLatin1().constData())) {
            *error = QStringLiteral("ClickHouse 的口令环境变量 %1 没有设").arg(config.passwordEnv);
            return std::unique_ptr<HistoryBackend>();
        }
        password = qEnvironmentVariable(config.passwordEnv.toLatin1().constData());
    }
    /* 清理时按存储方式找登记：配置库的 HTDAYSTORE（ID 是 HTDAYSTORE_DATA.LINKID）。 */
    const ClickHouseBackend::LinkSource links = [configDb](int storeMode, QList<qint64> *ids,
                                                           QString *linkError) {
        if (configDb == nullptr) {
            *linkError = QStringLiteral("没有配置库，不知道哪些登记是这种存储方式");
            return false;
        }
        QList<DbParam> params;
        params << DbParam::integerParam(storeMode);
        QList<DbRow> rows;
        if (!configDb->queryRows(QStringLiteral("SELECT ID FROM HTDAYSTORE WHERE STOREMODE = ?"),
                                 params, &rows, linkError)) {
            return false;
        }
        ids->clear();
        for (int i = 0; i < rows.size(); ++i) {
            /* MySQL 的 NUMBER 是 DECIMAL(38,10)，读回来带小数位，按数值取整。 */
            bool ok = false;
            const double id = rows.at(i).at(0).text().toDouble(&ok);
            if (ok) {
                ids->append(static_cast<qint64>(std::llround(id)));
            }
        }
        return true;
    };
    return std::unique_ptr<HistoryBackend>(new ClickHouseBackend(config, password, links));
}

} // namespace hisstore
} // namespace arp
