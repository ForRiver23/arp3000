#include "arp/dbmaint/package_service.h"

#include "arp/db/database.h"
#include "arp/db/transaction.h"
#include "arp/dbmaint/archive_reader.h"
#include "arp/dbmaint/archive_writer.h"
#include "arp/dbmaint/table_titles.h"
#include "arp/operate/online_modify.h"
#include "sql_dialect.h"
#include "table_io.h"
#include "table_merger.h"

#include <QDateTime>
#include <QJsonArray>

#include <memory>

namespace arp {
namespace dbmaint {

namespace {

/* 按厂站：有 SITEID 列的配置表（docs/data/backup-design.md 附录 B）。 */
const char *const kSiteTables[] = {
    "CFGSITE", "CFGBAY", "RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET", "RTCALCULATION",
    "RTNODEINFO", "RTUNITINFO", "RTUNITINFO1", "SIGYXANDOR", "WHOLEYKSIGS", "CFGCOMMPORT", "CFGSECTION",
    "CFGHOST", "CFGDIAODU", "CFGDIAODUSIG", "PICFILEINFO", "SCENEFILEINFO", "REPORTINFO", "REPORTINFO1",
    "REPORTINFOU", "REPORTMODEL", "SEQCTRLTICKET", "SEQDEVSTATUSGROUP", "VQCADJUSTOBJ", "VQCSYS",
    "CFGWFDEFAULTOPERTERM", "CFGWFRULE", "WFTYPICALTICKET", "WFPRESAVEDTICKET", "WFTEMPSAVEDTICKET",
    "WFEXECUTETICKET"};

/* 按厂站：经 AGVCSITEID 过滤的 AGVC 调节对象主表。 */
const char kAgvcAdjustObjTable[] = "AGVCADJUSTOBJ";
const char kAgvcSiteIdColumn[] = "AGVCSITEID";

/* 按厂站：没有厂站列（或厂站列可空）、经上级带出的表，以及带出它们的条件（? 是厂站编号）。 */
struct LinkedTable {
    const char *table;
    const char *column;
    const char *parent;
    const char *parentKey;
    const char *parentSiteColumn;
};

const LinkedTable kLinkedTables[] = {
    {"CFGEQUIP", "BAYID", "CFGBAY", "BAYID", "SITEID"},
    {"SIGYXANDOR_CONTENT", "SIGYXANDORID", "SIGYXANDOR", "ID", "SITEID"},
    {"CFGCVT", "UNITID", "RTUNITINFO", "UNITID", "SITEID"},
    {"WFSIGMAP", "UNITID", "RTUNITINFO", "UNITID", "SITEID"},
    {"CFGAGVCPARAM", "AGVCADJUSTOBJID", "AGVCADJUSTOBJ", "AGVCADJUSTOBJID", "AGVCSITEID"},
    {"CFGAGVCUNIT", "AGVCADJUSTOBJID", "AGVCADJUSTOBJ", "AGVCADJUSTOBJID", "AGVCSITEID"},
    {"CFGAGVCVIRTUAL", "AGVCADJUSTOBJID", "AGVCADJUSTOBJ", "AGVCADJUSTOBJID", "AGVCSITEID"},
    {"CELLINFO", "REPORTID", "REPORTINFO", "REPORTID", "SITEID"},
    {"RPTTIMECELL", "REPORTID", "REPORTINFO", "REPORTID", "SITEID"},
    {"RULEINFO", "REPORTID", "REPORTINFO", "REPORTID", "SITEID"},
    {"CELLINFOU", "REPORTID", "REPORTINFOU", "REPORTID", "SITEID"},
    {"RPTTIMECELLU", "REPORTID", "REPORTINFOU", "REPORTID", "SITEID"},
    {"RULEINFOU", "REPORTID", "REPORTINFOU", "REPORTID", "SITEID"},
    {"REPORTFILEINFOU", "ID", "REPORTINFOU", "REPORTID", "SITEID"},
    {"SEQCTRLTICKETITEM", "SEQCTRLTICKETID", "SEQCTRLTICKET", "SEQCTRLTICKETID", "SITEID"},
    {"SEQDEVSTATUS", "DEVSTATUSGROUPID", "SEQDEVSTATUSGROUP", "DEVSTATUSGROUPID", "SITEID"},
};

const char *const kEquipLinkedSiteTables[] = {
    "CFGWFEQUIPLOCK", "CFGWFEQUIPOPERTERM", "CFGWFLINKDEFINE", "WFEQUIPLOCK", "WFEQUIPOPERTERM"};
const char kWfTicketItemTable[] = "WFTICKETITEM";

bool isEquipLinkedSiteTable(const QString &name) {
    for (const char *item : kEquipLinkedSiteTables) {
        if (name == QLatin1String(item)) {
            return true;
        }
    }
    return false;
}

bool isLinkedSiteTable(const QString &name) {
    for (const LinkedTable &link : kLinkedTables) {
        if (name == QLatin1String(link.table)) {
            return true;
        }
    }
    return isEquipLinkedSiteTable(name) || name == QLatin1String(kWfTicketItemTable);
}

bool isModifyLogChainTable(const QString &name) {
    return name == QLatin1String("CFGMODIFYINDEXLOG") || name == QLatin1String("CFGMODIFYLOG")
           || name == QLatin1String("RTMODIFYONLINE") || name == QLatin1String("TABLEMODIFYTIME")
           || name == QLatin1String("DBMODIFYVERSION");
}

const char *const kCommonTables[] = {"STDEQUIPTYPE", "STDVOLTAGETYPE", "STDVALUNIT", "STDPROTOCOL", "PROTOCOLS",
                                     "SYMBOLFILEINFO", "SYMBOLGRPINFO", "SYMBOLGRPPOLICYINFO", "PICCONTROLINFO",
                                     "PICENGINEERINFO", "FILECONF", "FUNCTABLE"};

const char *const kTemplateTables[] = {
    "CFGUNITMODEL", "PORTMODEL", "PORTMODEL1", "SECTMODEL", "YCDDSCOPEMODEL", "CFGSIGNMODEL", "后台AGVC_1",
    "升压站数据", "通讯机虚装置模板", "虚装置模版", "远景风机scada数据", "LDTABLE61850", "RCBTABLE61850",
    "GOCBTABLE61850", "SGCBTABLE61850", "SOEASSOCTABLE61850", "VARASSOCTABLE61850"};

template <int N>
QStringList listOf(const char *const (&names)[N]) {
    QStringList out;
    for (int i = 0; i < N; ++i) {
        out.append(QString::fromUtf8(names[i]));
    }
    return out;
}

/* 按表目录顺序排列，去重。 */
QStringList inCatalogOrder(const QStringList &names) {
    QStringList out;
    int count = 0;
    const CatalogTable *tables = catalogTables(&count);
    for (int i = 0; i < count; ++i) {
        const QString name = tableName(tables[i]);
        if (names.contains(name)) {
            out.append(name);
        }
    }
    return out;
}

/* 一张表在这个范围里的条件。整表时 where 为空。 */
void scopeFilter(const PackageScope &scope, const CatalogTable &table, Dialect dialect, QString *where,
                 QList<DbParam> *params) {
    where->clear();
    params->clear();
    if (scope.kind != PackageScopeKind::Site) {
        return;
    }
    const QString name = tableName(table);
    if (listOf(kSiteTables).contains(name)) {
        *where = quoteIdent(dialect, QStringLiteral("SITEID")) + QStringLiteral(" = ?");
        params->append(DbParam::integerParam(scope.siteId));
        return;
    }
    if (name == QLatin1String(kAgvcAdjustObjTable)) {
        *where = quoteIdent(dialect, QLatin1String(kAgvcSiteIdColumn)) + QStringLiteral(" = ?");
        params->append(DbParam::integerParam(scope.siteId));
        return;
    }
    for (const LinkedTable &link : kLinkedTables) {
        if (name == QLatin1String(link.table)) {
            *where = QStringLiteral("%1 IN (SELECT %2 FROM %3 WHERE %4 = ?)")
                         .arg(quoteIdent(dialect, QLatin1String(link.column)),
                              quoteIdent(dialect, QLatin1String(link.parentKey)),
                              quoteIdent(dialect, QLatin1String(link.parent)),
                              quoteIdent(dialect, QLatin1String(link.parentSiteColumn)));
            params->append(DbParam::integerParam(scope.siteId));
            return;
        }
    }
    if (isEquipLinkedSiteTable(name)) {
        *where = QStringLiteral("%1 IN (SELECT E.%2 FROM %3 E JOIN %4 B ON E.%5 = B.%5 WHERE B.%6 = ?)")
                     .arg(quoteIdent(dialect, QStringLiteral("EQUIPID")),
                          quoteIdent(dialect, QStringLiteral("EQUIPID")),
                          quoteIdent(dialect, QStringLiteral("CFGEQUIP")),
                          quoteIdent(dialect, QStringLiteral("CFGBAY")),
                          quoteIdent(dialect, QStringLiteral("BAYID")),
                          quoteIdent(dialect, QStringLiteral("SITEID")));
        params->append(DbParam::integerParam(scope.siteId));
        return;
    }
    if (name == QLatin1String(kWfTicketItemTable)) {
        const QString idCol = quoteIdent(dialect, QStringLiteral("ID"));
        const QString siteCol = quoteIdent(dialect, QStringLiteral("SITEID"));
        *where = QStringLiteral("%1 IN (SELECT %2 FROM %3 WHERE %4 = ? "
                                "UNION ALL SELECT %2 FROM %5 WHERE %4 = ? "
                                "UNION ALL SELECT %2 FROM %6 WHERE %4 = ? "
                                "UNION ALL SELECT %2 FROM %7 WHERE %4 = ?)")
                     .arg(quoteIdent(dialect, QStringLiteral("TICKETID")), idCol,
                          quoteIdent(dialect, QStringLiteral("WFTYPICALTICKET")), siteCol,
                          quoteIdent(dialect, QStringLiteral("WFPRESAVEDTICKET")),
                          quoteIdent(dialect, QStringLiteral("WFTEMPSAVEDTICKET")),
                          quoteIdent(dialect, QStringLiteral("WFEXECUTETICKET")));
        for (int i = 0; i < 4; ++i) {
            params->append(DbParam::integerParam(scope.siteId));
        }
        return;
    }
}

QJsonObject scopeToJson(const PackageScope &scope, const QStringList &tables) {
    QJsonObject json;
    const char *kinds[] = {"tables", "site", "template"};
    json.insert(QStringLiteral("kind"), QLatin1String(kinds[static_cast<int>(scope.kind)]));
    if (scope.kind == PackageScopeKind::Site) {
        json.insert(QStringLiteral("siteId"), QString::number(scope.siteId));
        json.insert(QStringLiteral("common"), scope.includeCommon);
    }
    json.insert(QStringLiteral("tables"), QJsonArray::fromStringList(tables));
    return json;
}

PackageScope scopeFromJson(const QJsonObject &json) {
    PackageScope scope;
    const QString kind = json.value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("site")) {
        scope.kind = PackageScopeKind::Site;
    } else if (kind == QLatin1String("template")) {
        scope.kind = PackageScopeKind::Template;
    }
    scope.siteId = json.value(QStringLiteral("siteId")).toString().toLongLong();
    scope.includeCommon = json.value(QStringLiteral("common")).toBool();
    const QJsonArray tables = json.value(QStringLiteral("tables")).toArray();
    for (int i = 0; i < tables.size(); ++i) {
        scope.tables.append(tables.at(i).toString());
    }
    return scope;
}

/* 数据包逐表并入库（预览时不写）。 */
class ImportVisitor : public ArchiveTableVisitor {
public:
    ImportVisitor(arp::db::Database *db, const PackageScope &scope, ConflictPolicy policy, bool apply,
                  RowProgress *progress)
        : m_db(db), m_dialect(dialectOf(*db)), m_scope(scope), m_policy(policy), m_apply(apply), m_progress(progress) {}

    bool beginTable(const ArchiveTableInfo &info, QString *errorMessage) override {
        const CatalogTable *table = findCatalogTable(info.name);
        if (table == nullptr) {
            return fail(errorMessage, QString::fromUtf8("数据包里的%1不在当前库结构里").arg(tableTitle(info.name)));
        }
        QString where;
        QList<DbParam> params;
        scopeFilter(m_scope, *table, m_dialect, &where, &params);
        ConflictPolicy effectivePolicy = m_policy;
        if (m_scope.kind == PackageScopeKind::Site && m_policy == ConflictPolicy::Replace
            && where.isEmpty()) {
            effectivePolicy = ConflictPolicy::Overwrite;
        }
        m_merger.reset(new TableMerger(m_db, m_dialect, *table, effectivePolicy, m_apply));
        return m_merger->start(info.columns, where, params, errorMessage);
    }

    bool row(const DbRow &row, QString *errorMessage) override {
        if (!m_merger->add(row, errorMessage)) {
            return false;
        }
        ++m_progress->done;
        if (m_progress->done % 200 == 0) {
            if (m_progress->cancelled()) {
                return fail(errorMessage, QString::fromUtf8("已取消"));
            }
            m_progress->step(m_merger->preview().table);
        }
        return true;
    }

    bool endTable(const ArchiveTableInfo &info, QString *errorMessage) override {
        Q_UNUSED(info);
        if (m_progress->cancelled()) {
            return fail(errorMessage, QString::fromUtf8("已取消"));
        }
        if (m_merger->inserted() > 0 || m_merger->updated() > 0 || m_merger->deleted() > 0) {
            if (!changedTables.contains(m_merger->preview().table)) {
                changedTables.append(m_merger->preview().table);
            }
        }
        previews.append(m_merger->preview());
        summary.inserted += m_merger->inserted();
        summary.updated += m_merger->updated();
        summary.skipped += m_merger->skipped();
        summary.deleted += m_merger->deleted();
        summary.rows += m_merger->preview().fileRows;
        ++summary.tables;
        m_progress->step(m_merger->preview().table);
        return true;
    }

    QList<TablePreview> previews;
    QStringList changedTables;
    ArchiveSummary summary;

private:
    arp::db::Database *m_db;
    Dialect m_dialect;
    PackageScope m_scope;
    ConflictPolicy m_policy;
    bool m_apply;
    RowProgress *m_progress;
    std::unique_ptr<TableMerger> m_merger;
};

/* 按厂站 Replace 导入时，父表（如 AGVCADJUSTOBJ、CFGBAY）按目录顺序可能先于关联子表被替换；
 * 在事务内先按目标库当前父表归属清理包内涉及的关联子表，防止目标站已被移除的父对象遗留孤儿子行。 */
bool preCleanLinkedSiteTables(arp::db::Database *db, Dialect dialect, const PackageScope &scope,
                              const QList<ArchiveTableInfo> &tables, qint64 *deletedRows,
                              QStringList *changedTables, QString *errorMessage) {
    if (scope.kind != PackageScopeKind::Site) {
        return true;
    }
    for (int i = 0; i < tables.size(); ++i) {
        const QString &name = tables.at(i).name;
        if (!isLinkedSiteTable(name)) {
            continue;
        }
        const CatalogTable *spec = findCatalogTable(name);
        if (spec == nullptr) {
            return fail(errorMessage,
                        QString::fromUtf8("数据包里的%1不在当前库结构里").arg(tableTitle(name)));
        }
        QString where;
        QList<DbParam> params;
        scopeFilter(scope, *spec, dialect, &where, &params);
        if (where.isEmpty()) {
            continue;
        }
        qint64 removed = 0;
        if (!db->execParams(deleteSql(dialect, *spec, where), params, &removed, errorMessage)) {
            const QString reason = errorMessage != nullptr ? *errorMessage : QString();
            return fail(errorMessage,
                        QString::fromUtf8("清除%1原有的行失败: %2").arg(tableTitle(name), reason));
        }
        if (removed > 0) {
            if (deletedRows != nullptr) {
                *deletedRows += removed;
            }
            if (changedTables != nullptr && !changedTables->contains(name)) {
                changedTables->append(name);
            }
        }
    }
    return true;
}

bool openPackage(const QString &path, ArchiveReader *reader, QString *errorMessage) {
    if (!reader->open(path, errorMessage)) {
        return false;
    }
    if (reader->manifest().purpose != ArchivePurpose::Package) {
        return fail(errorMessage, QString::fromUtf8("这是备份文件，不是数据包，请用「恢复」"));
    }
    return true;
}

bool needOpen(arp::db::Database *db, QString *errorMessage) {
    if (db == nullptr || !db->isOpen()) {
        return fail(errorMessage, QString::fromUtf8("数据库没有连接"));
    }
    return true;
}

}  // namespace

bool loadSites(arp::db::Database *db, QList<SiteEntry> *sites, QString *errorMessage) {
    if (sites == nullptr) {
        return fail(errorMessage, QString::fromUtf8("厂站列表输出指针为空"));
    }
    sites->clear();
    if (!needOpen(db, errorMessage)) {
        return false;
    }
    const Dialect dialect = dialectOf(*db);
    const CatalogTable *table = findCatalogTable(QStringLiteral("CFGSITE"));
    QVector<int> columns;
    columns << columnIndex(*table, QStringLiteral("SITEID")) << columnIndex(*table, QStringLiteral("SITENAME"));
    QList<DbRow> rows;
    if (!db->queryRows(selectSql(dialect, *table, columns, QString(), true), QList<DbParam>(), &rows, errorMessage)) {
        return false;
    }
    for (const DbRow &row : rows) {
        if (row.size() < 2) {
            continue;
        }
        SiteEntry entry;
        entry.id = row.at(0).toInteger(0);
        entry.name = row.at(1).text();
        sites->append(entry);
    }
    return true;
}

QStringList siteScopeTables() {
    QStringList names = listOf(kSiteTables);
    names.append(QLatin1String(kAgvcAdjustObjTable));
    for (const LinkedTable &link : kLinkedTables) {
        names.append(QLatin1String(link.table));
    }
    for (const char *item : kEquipLinkedSiteTables) {
        names.append(QLatin1String(item));
    }
    names.append(QLatin1String(kWfTicketItemTable));
    return inCatalogOrder(names);
}

QStringList commonScopeTables() {
    return inCatalogOrder(listOf(kCommonTables));
}

QStringList templateScopeTables() {
    return inCatalogOrder(listOf(kTemplateTables));
}

QStringList packageTableNames(const PackageScope &scope) {
    switch (scope.kind) {
    case PackageScopeKind::Site:
        return inCatalogOrder(siteScopeTables() + (scope.includeCommon ? commonScopeTables() : QStringList()));
    case PackageScopeKind::Template:
        return templateScopeTables();
    case PackageScopeKind::Tables:
    default:
        return inCatalogOrder(scope.tables);
    }
}

bool ImportPreview::valid() const {
    if (!problems.isEmpty()) {
        return false;
    }
    for (int i = 0; i < tables.size(); ++i) {
        if (tables.at(i).problemCount > 0) {
            return false;
        }
    }
    return true;
}

qint64 ImportPreview::conflicts() const {
    qint64 total = 0;
    for (int i = 0; i < tables.size(); ++i) {
        total += tables.at(i).differentRows;
    }
    return total;
}

bool exportPackage(arp::db::Database *db, const QString &path, const PackageScope &scope, const QString &note,
                   ArchiveProgress *progressSink, ArchiveSummary *summary, QString *errorMessage) {
    if (!needOpen(db, errorMessage)) {
        return false;
    }
    const QStringList names = packageTableNames(scope);
    if (names.isEmpty()) {
        return fail(errorMessage, QString::fromUtf8("没有选择要导出的表"));
    }
    for (int i = 0; i < scope.tables.size() && scope.kind == PackageScopeKind::Tables; ++i) {
        if (findCatalogTable(scope.tables.at(i)) == nullptr) {
            return fail(errorMessage, QString::fromUtf8("当前库结构里没有表 %1").arg(scope.tables.at(i)));
        }
    }
    const Dialect dialect = dialectOf(*db);
    RowProgress progress;
    progress.sink = progressSink;
    for (int i = 0; i < names.size(); ++i) {
        QString where;
        QList<DbParam> params;
        const CatalogTable *table = findCatalogTable(names.at(i));
        scopeFilter(scope, *table, dialect, &where, &params);
        qint64 count = 0;
        if (!countRows(db, dialect, *table, where, params, &count, errorMessage)) {
            return false;
        }
        progress.total += count;
    }
    ArchiveManifest header;
    header.formatVersion = 1;
    header.purpose = ArchivePurpose::Package;
    header.created = QDateTime::currentDateTimeUtc();
    header.sourceDriver = db->driver();
    header.schemaVersion = catalogSchemaVersion();
    header.program = programText();
    header.note = note;
    header.scope = scopeToJson(scope, names);
    ArchiveWriter writer;
    if (!writer.open(path, header, errorMessage)) {
        return false;
    }
    for (int i = 0; i < names.size(); ++i) {
        QString where;
        QList<DbParam> params;
        const CatalogTable *table = findCatalogTable(names.at(i));
        scopeFilter(scope, *table, dialect, &where, &params);
        if (!dumpTable(db, dialect, *table, where, params, &writer, &progress, errorMessage)) {
            return false;
        }
    }
    if (!writer.finish(errorMessage)) {
        return false;
    }
    if (summary != nullptr) {
        summary->path = path;
        summary->tables = writer.manifest().tables.size();
        summary->rows = writer.manifest().totalRows();
    }
    return true;
}

bool previewPackage(arp::db::Database *db, const QString &path, ImportPreview *preview, ArchiveProgress *progressSink,
                    QString *errorMessage) {
    if (preview == nullptr) {
        return fail(errorMessage, QString::fromUtf8("预览输出指针为空"));
    }
    ArchiveReader reader;
    if (!needOpen(db, errorMessage) || !openPackage(path, &reader, errorMessage) ||
        !reader.verify(progressSink, errorMessage)) {
        return false;
    }
    RowProgress progress;
    progress.sink = progressSink;
    progress.total = reader.manifest().totalRows();
    ImportVisitor visitor(db, scopeFromJson(reader.manifest().scope), ConflictPolicy::Stop, false, &progress);
    if (!reader.read(&visitor, nullptr, errorMessage)) {
        return false;
    }
    *preview = ImportPreview();
    preview->tables = visitor.previews;
    return true;
}

bool importPackage(arp::db::Database *db, const QString &path, ConflictPolicy policy, ArchiveProgress *progressSink,
                   ArchiveSummary *summary, QString *errorMessage) {
    ArchiveReader reader;
    if (!needOpen(db, errorMessage) || !openPackage(path, &reader, errorMessage) ||
        !reader.verify(progressSink, errorMessage)) {
        return false;
    }
    if (!db->supportsTransactions()) {
        return fail(errorMessage, QString::fromUtf8("数据库驱动不支持事务，不能导入，请更新驱动"));
    }
    const Dialect dialect = dialectOf(*db);
    if (!prepareWriteSession(db, dialect, errorMessage)) {
        return false;
    }
    RowProgress progress;
    progress.sink = progressSink;
    progress.total = reader.manifest().totalRows();
    const PackageScope scope = scopeFromJson(reader.manifest().scope);
    ImportVisitor visitor(db, scope, policy, true, &progress);
    arp::db::Transaction tx(db);
    qint64 preDeleted = 0;
    if (!tx.begin(errorMessage)
        || (policy == ConflictPolicy::Replace
            && !preCleanLinkedSiteTables(db, dialect, scope, reader.manifest().tables, &preDeleted,
                                         &visitor.changedTables, errorMessage))
        || !reader.read(&visitor, nullptr, errorMessage)) {
        return false;
    }
    arp::operate::OnlineModifyRequest modReq;
    modReq.summary = QString::fromUtf8("导入数据包");
    modReq.modifyUser = QStringLiteral("dbmaint");
    modReq.saveUser = QStringLiteral("dbmaint");
    modReq.source = arp::operate::OnlineModifySourceMaintenance;
    for (int i = 0; i < visitor.changedTables.size(); ++i) {
        const QString &t = visitor.changedTables.at(i);
        if (!isModifyLogChainTable(t) && arp::operate::tableTypeOf(t) > 0) {
            modReq.changes.append(arp::operate::OnlineModifyChange::update(t, 0));
        }
    }
    if (!modReq.changes.isEmpty()) {
        arp::operate::OnlineModifyLog log(db);
        if (!log.commit(modReq, nullptr, errorMessage)) {
            return false;
        }
    }
    if (!tx.commit(errorMessage)) {
        return false;
    }
    visitor.summary.deleted += preDeleted;
    if (summary != nullptr) {
        *summary = visitor.summary;
        summary->path = path;
    }
    return true;
}

}  // namespace dbmaint
}  // namespace arp
