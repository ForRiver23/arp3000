#include "db_self_check.h"

#include "arp/canvas/document.h"
#include "arp/canvas/mock_data.h"
#include "arp/canvas/picture_repository.h"
#include "arp/canvas/runtime_catalog_loader.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/canvas/template_repository.h"
#include "arp/commcfg/comm_validator.h"
#include "arp/db/database.h"
#include "arp/hisstore/curve_codec.h"
#include "arp/realtime/live_data_source.h"
#include "arp/report/document.h"
#include "arp/report/repository.h"
#include "arp/report/run_engine.h"
#include "arp/studio/message_log.h"
#include "arp/studio/param_form.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_validator.h"
#include "arp/studio/studio_window.h"
#include "arp/ui/user_directory.h"
#include "database_pages.h"
#include "sample_alignment_check.h"
#include "studio_modules.h"
#include "synthetic_fixture.h"
#include "unit_model.h"

#include <QAction>
#include <QDate>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QIODevice>
#include <QScopedPointer>
#include <QString>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUndoCommand>
#include <QUuid>

namespace arp {
namespace studio {

namespace {

int failWith(const QString &text) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_studio: DB_SELF_CHECK_FAIL ") << text << QStringLiteral("\n");
    return 1;
}

/* 逐表逐格比较两份缓存，返回第一处不同的位置；相同返回空串。 */
QString firstDifference(const StudioStore &left, const StudioStore &right) {
    const QVector<TableDef> &tables = studioTables();
    for (int t = 0; t < tables.size(); ++t) {
        const TableDef &def = tables.at(t);
        if (left.rowCount(def.name) != right.rowCount(def.name)) {
            return QStringLiteral("%1 行数").arg(def.name);
        }
        for (int row = 0; row < left.rowCount(def.name); ++row) {
            for (int c = 0; c < def.columns.size(); ++c) {
                if (left.cell(def.name, row, c) != right.cell(def.name, row, c)) {
                    return QStringLiteral("%1 第 %2 行 %3").arg(def.name).arg(row).arg(def.columns.at(c).name);
                }
            }
        }
    }
    return QString();
}

/* 库里一条计数查询的结果；查不出来是 -1。 */
qint64 countIn(arp::db::Database *db, const QString &sql) {
    QList<DbRow> rows;
    QString ignored;
    return db != nullptr && db->queryRows(sql, QList<DbParam>(), &rows, &ignored) && !rows.isEmpty()
               ? rows.first().first().text().toLongLong()
               : -1;
}

qint64 versionsIn(arp::db::Database *db) {
    return countIn(db, QStringLiteral("SELECT COUNT(*) FROM CFGMODIFYINDEXLOG"));
}

int countWhere(const StudioStore &store, const QString &table, const QString &column, const QString &value) {
    int count = 0;
    for (int r = 0; r < store.rowCount(table); ++r) {
        count += sameKey(store.cell(table, r, column), value) ? 1 : 0;
    }
    return count;
}

bool checkStore(const QString &iniPath, QString *failure) {
    QString error;
    StudioStore store;
    if (!store.connectDb(iniPath, &error)) {
        *failure = QStringLiteral("接库失败: ") + error;
        return false;
    }
    if (!store.dbBacked() || store.rowCount(QStringLiteral("CFGSITE")) != 0) {
        *failure = QStringLiteral("新库应为空且处于接库状态");
        return false;
    }
    if (!fillSyntheticFixture(&store, &error)) {
        *failure = QStringLiteral("合成数据写库失败: ") + error;
        return false;
    }
    if (versionsIn(store.database()) != 0) {
        *failure = QStringLiteral("合成数据不该记版本");
        return false;
    }
    StudioStore reopened;
    if (!reopened.connectDb(iniPath, &error)) {
        *failure = QStringLiteral("重新接库失败: ") + error;
        return false;
    }
    const QString diff = firstDifference(store, reopened);
    if (!diff.isEmpty()) {
        *failure = QStringLiteral("读回的数据与写入时不一致: ") + diff;
        return false;
    }
    if (!checkSampleAlignment(reopened, failure)) {
        *failure = QStringLiteral("示例数据与合成主接线图不配套: ") + *failure;
        return false;
    }

    const QString site = QStringLiteral("CFGSITE");
    RecordRow row = reopened.blankRow(site);
    const QString newId = reopened.suggestId(site);
    row[reopened.columnIndex(site, QStringLiteral("SITEID"))] = newId;
    row[reopened.columnIndex(site, QStringLiteral("SITENAME"))] = QStringLiteral("合成测试站二");
    row[reopened.columnIndex(site, QStringLiteral("SITETYPE"))] = QStringLiteral("0");
    reopened.setOperatorName(QStringLiteral("合成维护"));
    if (!reopened.insertRow(site, row, &error)) {
        *failure = QStringLiteral("新增厂站失败: ") + error;
        return false;
    }
    arp::db::Database *db = reopened.database();
    if (versionsIn(db) != 1 ||
        countIn(db, QStringLiteral("SELECT COUNT(*) FROM RTMODIFYONLINE WHERE TABLENAME = 'CFGSITE' AND "
                                   "MODIFYTYPE = 1 AND RECORDID = %1").arg(newId)) != 1 ||
        countIn(db, QStringLiteral("SELECT COUNT(*) FROM CFGMODIFYINDEXLOG WHERE MODIFYUSER = '合成维护' "
                                   "AND INDEXTYPE = 1")) != 1) {
        *failure = QStringLiteral("新增厂站没有记成一个版本");
        return false;
    }
    if (reopened.insertRow(site, row, &error)) {
        *failure = QStringLiteral("重复主键没有被拒绝");
        return false;
    }
    if (versionsIn(db) != 1) {
        *failure = QStringLiteral("被拒绝的新增也记了版本");
        return false;
    }
    /* 一次保存里第二步失败：第一步回滚，不记版本，缓存照库重读，与库一致。 */
    RecordRow good = row;
    const QString goodId = reopened.suggestId(site);
    good[reopened.columnIndex(site, QStringLiteral("SITEID"))] = goodId;
    reopened.beginBatch();
    const bool first = reopened.insertRow(site, good, &error);
    const bool second = reopened.insertRow(site, row, &error);
    QString batchError;
    const bool saved = reopened.endBatch(&batchError);
    StudioStore fresh;
    if (!first || second || saved || batchError.isEmpty() || versionsIn(db) != 1 ||
        countIn(db, QStringLiteral("SELECT COUNT(*) FROM CFGSITE WHERE SITEID = %1").arg(goodId)) != 0 ||
        reopened.findRow(site, QStringLiteral("SITEID"), goodId) >= 0 || !fresh.connectDb(iniPath, &error) ||
        !firstDifference(reopened, fresh).isEmpty()) {
        *failure = QStringLiteral("失败的保存没有整次回滚或缓存与库不一致: ") + batchError;
        return false;
    }
    if (reopened.removeRow(site, reopened.findRow(site, QStringLiteral("SITEID"), QStringLiteral("1")), &error)) {
        *failure = QStringLiteral("仍被间隔引用的厂站没有被拒绝删除");
        return false;
    }
    StudioStore afterInsert;
    if (!afterInsert.connectDb(iniPath, &error) ||
        afterInsert.findRow(site, QStringLiteral("SITEID"), newId) < 0) {
        *failure = QStringLiteral("新增没有写进库");
        return false;
    }
    return true;
}

/* 点表页的写回：副本里增、改、删，保存后从库里重读核对；撤销命令在保存前生效。 */
bool checkBuffer(const QString &iniPath, QString *failure) {
    QString error;
    StudioStore store;
    if (!store.connectDb(iniPath, &error)) {
        *failure = QStringLiteral("接库失败: ") + error;
        return false;
    }
    const QString analog = QStringLiteral("RTANALOG");
    RecordBuffer buffer(&store, analog, QStringLiteral("UNITID"), QStringLiteral("1"));
    const int before = buffer.count();
    const int expected = countWhere(store, analog, QStringLiteral("UNITID"), QStringLiteral("1"));
    if (before == 0 || before != expected) {
        *failure = QStringLiteral("装置 1 应有 %1 个遥测，实际 %2").arg(expected).arg(before);
        return false;
    }
    QHash<QString, QString> defaults;
    defaults.insert(QStringLiteral("UNITID"), QStringLiteral("1"));
    defaults.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    QScopedPointer<QUndoCommand> insert(RecordBuffer::makeInsert(&buffer, before, buffer.newRow(defaults)));
    insert->redo();
    const int nameColumn = buffer.definition()->indexOf(QStringLiteral("YCSIGNALNAME"));
    QScopedPointer<QUndoCommand> rename(
        RecordBuffer::makeSetCell(&buffer, before, nameColumn, QStringLiteral("合成新增遥测")));
    rename->redo();
    const QString removedKey = buffer.keyOf(0);
    QScopedPointer<QUndoCommand> remove(RecordBuffer::makeRemove(&buffer, 0));
    remove->redo();
    const qint64 versionsBefore = versionsIn(store.database());
    if (!buffer.isModified() || !buffer.save(&error)) {
        *failure = QStringLiteral("点表写回失败: ") + error;
        return false;
    }
    /* 点表页一次保存（删一行，加一行并改了它的名字）记一个版本、两条明细。 */
    const qint64 modifiedAt = versionsBefore + 1;
    if (versionsIn(store.database()) != modifiedAt ||
        countIn(store.database(), QStringLiteral("SELECT COUNT(*) FROM RTMODIFYONLINE WHERE "
                                                 "UPDATEDBVERSION = %1 AND TABLENAME = 'RTANALOG'")
                                      .arg(modifiedAt)) != 2) {
        *failure = QStringLiteral("点表页一次保存没有记成一个版本两条明细");
        return false;
    }
    StudioStore reopened;
    if (!reopened.connectDb(iniPath, &error)) {
        *failure = QStringLiteral("写回后重新接库失败: ") + error;
        return false;
    }
    if (countWhere(reopened, analog, QStringLiteral("UNITID"), QStringLiteral("1")) != before ||
        reopened.findRow(analog, QStringLiteral("YCSIGNALID"), removedKey) >= 0 ||
        reopened.findRow(analog, QStringLiteral("YCSIGNALNAME"), QStringLiteral("合成新增遥测")) < 0) {
        *failure = QStringLiteral("点表写回的增、改、删没有全部落库");
        return false;
    }
    /* 模板点表不在库里：不写，也不建表。 */
    QVector<RecordRow> points;
    points.append(RecordRow(unitModelPointTable().columns.size()));
    if (reopened.saveModelPoints(QStringLiteral("ARP_CHECK_NO_SUCH_MODEL"), points, &error)) {
        *failure = QStringLiteral("库里没有的模板点表应拒绝写入");
        return false;
    }
    QVector<RecordRow> probe;
    if (reopened.loadModelPoints(QStringLiteral("ARP_CHECK_NO_SUCH_MODEL"), &probe, &error)) {
        *failure = QStringLiteral("拒绝写入后不应建出模板点表");
        return false;
    }
    return true;
}

/* 合成库里离线装置（RTUNITINFO.ONLINESTATUS 为 0）所在间隔的点品质带无效位：把库里的值和品质原样
 * 放进数据源，按合成主接线图的绑定判一次，通讯中断的图元正好是这些间隔里的，且不是空的。 */
bool checkOfflineBay(const QString &iniPath, QString *failure) {
    QString error;
    StudioStore store;
    arp::canvas::RuntimeCatalog catalog;
    if (!store.connectDb(iniPath, &error) ||
        !arp::canvas::loadRuntimeCatalog(*store.database(), arp::canvas::MockData::pictureFileName(),
                                         &catalog, &error)) {
        *failure = QStringLiteral("装运行目录失败: ") + error;
        return false;
    }
    QSet<qint64> offlineBays;
    const QString units = QStringLiteral("RTUNITINFO");
    for (int r = 0; r < store.rowCount(units); ++r) {
        if (store.cell(units, r, QStringLiteral("ONLINESTATUS")).toLongLong() == 0) {
            offlineBays.insert(store.cell(units, r, QStringLiteral("BAYID")).toLongLong());
        }
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    arp::realtime::MemoryLiveDataSource source;
    const QString tables[] = {QStringLiteral("RTDIGITAL"), QStringLiteral("RTANALOG")};
    for (int t = 0; t < 2; ++t) {
        const QString idColumn = t == 0 ? QStringLiteral("YXSIGNALID") : QStringLiteral("YCSIGNALID");
        for (int r = 0; r < store.rowCount(tables[t]); ++r) {
            arp::realtime::LivePoint point;
            point.value = store.cell(tables[t], r, QStringLiteral("REALVALUE")).toDouble();
            point.status = store.cell(tables[t], r, QStringLiteral("STATUS")).toLongLong();
            point.timeTag = now;
            const qint64 id = store.cell(tables[t], r, idColumn).toLongLong();
            if (t == 0) {
                source.setDigital(id, point);
            } else {
                source.setAnalog(id, point);
            }
        }
    }
    arp::canvas::Document document;
    arp::canvas::MockData::fillSampleDocument(&document);
    const QList<arp::canvas::ElementBinding> bindings =
        arp::canvas::compileBindings(document.sceneData(), catalog);
    arp::canvas::SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(bindings);
    refresher.refreshAt(now);
    /* 图元的点落在离线间隔里就该中断，否则不该。 */
    QStringList expected;
    for (int i = 0; i < bindings.size(); ++i) {
        const arp::canvas::ElementBinding &binding = bindings.at(i);
        const qint64 points[] = {binding.closedPointId, binding.openPointId};
        bool offline = binding.analogPointId > 0 &&
                       offlineBays.contains(catalog.analogPlaces.value(binding.analogPointId).bayId);
        for (int p = 0; p < 2; ++p) {
            offline = offline || (points[p] > 0 &&
                                  offlineBays.contains(catalog.digitalPlaces.value(points[p]).bayId));
        }
        if (offline) {
            expected.append(binding.elementId);
        }
    }
    QStringList interrupted = refresher.interruptedElements();
    interrupted.sort();
    expected.sort();
    if (offlineBays.isEmpty() || expected.isEmpty() || interrupted != expected) {
        *failure = QStringLiteral("离线间隔在主接线图上没有显示通讯中断：应 %1 个，实际 %2 个")
                       .arg(expected.size())
                       .arg(interrupted.size());
        return false;
    }
    return true;
}

/* 画面的新建、改名、删除经在线修改统一入口：每次一个版本，画面行和场景行各一条明细，
 * 修改人是登录用户，来源是画面（INDEXTYPE 2）。 */
bool checkPictureVersions(const QString &iniPath, QString *failure) {
    QString error;
    StudioStore store;
    if (!store.connectDb(iniPath, &error)) {
        *failure = QStringLiteral("接库失败: ") + error;
        return false;
    }
    MessageLog log;
    StudioContext context(&store, &log);
    arp::ui::Session session;
    session.begin(QStringLiteral("合成维护"), arp::ui::Role::Maintenance);
    context.setSession(session, SessionOrigin::Local);
    arp::canvas::PictureRepository *pictures = arp::canvas::PictureRepository::of(&context);
    arp::db::Database *db = store.database();
    const auto count = [db](const QString &sql) {
        QList<DbRow> rows;
        QString ignored;
        return db->queryRows(sql, QList<DbParam>(), &rows, &ignored) && !rows.isEmpty()
                   ? rows.first().first().text().toLongLong()
                   : -1;
    };
    const qint64 before = count(QStringLiteral("SELECT COUNT(*) FROM CFGMODIFYINDEXLOG WHERE INDEXTYPE = 2"));
    qint64 picId = 0;
    if (!pictures->create(QStringLiteral("合成画面"), 1, &picId, &error) ||
        !pictures->rename(picId, QStringLiteral("合成画面二"), &error) || !pictures->remove(picId, &error)) {
        *failure = QStringLiteral("画面新建、改名、删除失败: ") + error;
        return false;
    }
    const QString picture = QString::number(picId);
    if (count(QStringLiteral("SELECT COUNT(*) FROM CFGMODIFYINDEXLOG WHERE INDEXTYPE = 2 AND "
                             "MODIFYUSER = '合成维护'")) != before + 3 ||
        count(QStringLiteral("SELECT COUNT(*) FROM RTMODIFYONLINE WHERE RECORDID = %1 AND "
                             "TABLENAME = 'PICFILEINFO'").arg(picture)) != 3 ||
        count(QStringLiteral("SELECT COUNT(*) FROM CFGMODIFYLOG WHERE RECORDID = %1").arg(picture)) != 6 ||
        count(QStringLiteral("SELECT MODIFYTYPE FROM RTMODIFYONLINE WHERE ID = (SELECT MAX(ID) FROM "
                             "RTMODIFYONLINE)")) != 3) {
        *failure = QStringLiteral("画面改动没有按版本记进在线修改记录");
        return false;
    }
    return true;
}

/* 模板图元（用户 2026-11-17）：存成模板写进 SYMBOLFILEINFO（GRPID 7）和 FILECONF（内容 BLOB），
 * 重新读出来内容一样；改名、删除也落库；三次各记一个在线修改版本。 */
bool checkTemplateStore(const QString &iniPath, QString *failure) {
    QString error;
    StudioStore store;
    if (!store.connectDb(iniPath, &error)) {
        *failure = QStringLiteral("接库失败: ") + error;
        return false;
    }
    MessageLog log;
    StudioContext context(&store, &log);
    arp::ui::Session session;
    session.begin(QStringLiteral("合成维护"), arp::ui::Role::Maintenance);
    context.setSession(session, SessionOrigin::Local);
    arp::canvas::TemplateRepository *templates = arp::canvas::TemplateRepository::of(&context);
    arp::db::Database *db = store.database();
    const auto count = [db](const QString &sql) {
        QList<DbRow> rows;
        QString ignored;
        return db->queryRows(sql, QList<DbParam>(), &rows, &ignored) && !rows.isEmpty()
                   ? rows.first().first().text().toLongLong()
                   : -1;
    };
    const qint64 versions =
        count(QStringLiteral("SELECT COUNT(*) FROM CFGMODIFYINDEXLOG WHERE INDEXTYPE = 2"));
    arp::canvas::SceneData source;
    source.ensureDefaultLayers();
    arp::canvas::Element rect;
    rect.id = QStringLiteral("r");
    rect.layerId = source.layers().first().id;
    rect.kind = QLatin1String(arp::canvas::kShapeKindPrefix) + QStringLiteral("rect");
    rect.x = 40.0;
    rect.y = 60.0;
    rect.width = 80.0;
    rect.height = 30.0;
    source.elements().append(rect);
    qint64 graId = 0;
    if (!templates->create(QStringLiteral("合成模板"), source, QStringList() << rect.id, &graId,
                           &error)) {
        *failure = QStringLiteral("存模板失败: ") + error;
        return false;
    }
    const QString id = QString::number(graId);
    arp::canvas::TemplateRepository *reread = templates;
    if (!reread->refresh(&error) || reread->entry(graId).name != QStringLiteral("合成模板") ||
        reread->entry(graId).content !=
            arp::canvas::TemplateRepository::buildContent(source, QStringList() << rect.id) ||
        count(QStringLiteral("SELECT COUNT(*) FROM SYMBOLFILEINFO WHERE GRAID = %1 AND GRPID = 7")
                  .arg(id)) != 1 ||
        count(QStringLiteral(
                  "SELECT COUNT(*) FROM FILECONF WHERE FILEID = (SELECT FILEID FROM SYMBOLFILEINFO "
                  "WHERE GRAID = %1) AND FILETYPE = 7")
                  .arg(id)) != 1) {
        *failure =
            QStringLiteral("模板没有写进 SYMBOLFILEINFO、FILECONF，或读回来不一样: ") + error;
        return false;
    }
    if (!templates->rename(graId, QStringLiteral("合成模板二"), &error) ||
        count(QStringLiteral("SELECT COUNT(*) FROM SYMBOLFILEINFO WHERE GRANAME = '合成模板二'")) !=
            1 ||
        !templates->remove(graId, &error) ||
        count(QStringLiteral("SELECT COUNT(*) FROM SYMBOLFILEINFO WHERE GRAID = %1").arg(id)) !=
            0 ||
        count(QStringLiteral("SELECT COUNT(*) FROM CFGMODIFYINDEXLOG WHERE INDEXTYPE = 2")) !=
            versions + 3) {
        *failure = QStringLiteral("模板改名、删除没有落库或没记版本: ") + error;
        return false;
    }
    return true;
}

/* 夹具 5：ICD/CID 7 张表双生命周期真库闭环自检：
 * 1) 模板导入期写 CFGUNITMODEL(UNITTYPE=6, SERVERNAME61850=<IED>)、ICDFILE、LDTABLE61850、
 *    RCBTABLE61850、SGCBTABLE61850(DEVICEID=0)、GOCBTABLE61850 及动态 147 列 <UNITMODELNAME> 点表，
 *    且不写假 VARASSOCTABLE61850 / SOEASSOCTABLE61850；
 * 2) 两台装置共用同一 TEMPLATE 通用模板实例化（IED_A / IED_B），核对 MMSVARNAME 前缀替换、
 *    CID 双网 IP 带入、VARASSOCTABLE61850(APPDATATYPE 1/2) 与 SOEASSOCTABLE61850 真实
 * DEVICEID/SCADALINKID 隔离； 3) 删除装置与模板后全部 6 张 61850 表零残留且动态模板点表被清理。 */
bool checkIcdImport(const QString &iniPath, QString *failure) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        *failure = QStringLiteral("无法建 ICD 自检临时目录");
        return false;
    }
    const QString icdPath = dir.filePath(QStringLiteral("db_test_relay.cid"));
    QFile file(icdPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *failure = QStringLiteral("无法写入临时 ICD 文件");
        return false;
    }
    file.write(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        "  <Communication>\n"
        "    <SubNetwork name=\"SubA\" type=\"8-MMS\">\n"
        "      <ConnectedAP iedName=\"TEMPLATE\" apName=\"S1\"><Address>"
        "        <P type=\"IP\">192.0.2.21</P><P type=\"MMS-Port\">102</P>"
        "      </Address></ConnectedAP>\n"
        "    </SubNetwork>\n"
        "    <SubNetwork name=\"SubB\" type=\"8-MMS\">\n"
        "      <ConnectedAP iedName=\"TEMPLATE\" apName=\"S1\"><Address>"
        "        <P type=\"IP\">198.51.100.21</P><P type=\"MMS-Port\">102</P>"
        "      </Address></ConnectedAP>\n"
        "    </SubNetwork>\n"
        "  </Communication>\n"
        "  <IED name=\"TEMPLATE\" type=\"ARP_DB_ICD_MODEL\" manufacturer=\"合成厂家\">\n"
        "    <AccessPoint name=\"S1\">\n"
        "      <Server>\n"
        "        <LDevice inst=\"MEAS\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "            <DataSet name=\"dsAin\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"MMXU\" lnInst=\"1\" doName=\"PhV\" "
        "fc=\"MX\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsDin\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" "
        "fc=\"ST\"/>\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"IndNoT\" "
        "fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <ReportControl name=\"brcbDin\" datSet=\"dsDin\" "
        "buffered=\"true\"><RptEnabled max=\"2\"/></ReportControl>\n"
        "            <SettingControl numOfSGs=\"4\" actSG=\"1\"/>\n"
        "            <GSEControl name=\"gocb1\" datSet=\"dsDin\" appID=\"1001\"/>\n"
        "          </LN0>\n"
        "          <LN lnClass=\"MMXU\" inst=\"1\" lnType=\"T_MMXU\">\n"
        "            <DOI name=\"PhV\"><DAI name=\"dU\" "
        "sAddr=\"YC1\"><Val>A相电压</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T_GGIO\">\n"
        "            <DOI name=\"Ind1\"><DAI name=\"dU\" "
        "sAddr=\"YX1\"><Val>断路器合位</Val></DAI></DOI>\n"
        "            <DOI name=\"IndNoT\"><DAI name=\"dU\"><Val>无时标遥信</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"CSWI\" inst=\"1\" lnType=\"T_CSWI\">\n"
        "            <DOI name=\"Pos\"><DAI name=\"dU\" "
        "sAddr=\"YK1\"><Val>断路器遥控</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"MMTR\" inst=\"1\" lnType=\"T_MMTR\">\n"
        "            <DOI name=\"TotWh\"><DAI name=\"dU\" "
        "sAddr=\"YM1\"><Val>正向有功</Val></DAI></DOI>\n"
        "          </LN>\n"
        "        </LDevice>\n"
        "        <LDevice inst=\"PROT\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "            <DataSet name=\"dsTrip\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"PTRC\" lnInst=\"1\" doName=\"Tr\" "
        "fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "          </LN0>\n"
        "          <LN lnClass=\"PTRC\" inst=\"1\" lnType=\"T_PTRC\">\n"
        "            <DOI name=\"Tr\"><DAI name=\"dU\"><Val>过流动作</Val></DAI></DOI>\n"
        "          </LN>\n"
        "        </LDevice>\n"
        "      </Server>\n"
        "    </AccessPoint>\n"
        "  </IED>\n"
        "  <DataTypeTemplates>\n"
        "    <LNodeType id=\"T_LLN0\" lnClass=\"LLN0\"/>\n"
        "    <LNodeType id=\"T_MMXU\" lnClass=\"MMXU\"><DO name=\"PhV\" "
        "type=\"D_MV\"/></LNodeType>\n"
        "    <LNodeType id=\"T_GGIO\" lnClass=\"GGIO\"><DO name=\"Ind1\" type=\"D_SPS\"/><DO "
        "name=\"IndNoT\" type=\"D_SPS_NOT\"/></LNodeType>\n"
        "    <LNodeType id=\"T_CSWI\" lnClass=\"CSWI\"><DO name=\"Pos\" "
        "type=\"D_DPC\"/></LNodeType>\n"
        "    <LNodeType id=\"T_MMTR\" lnClass=\"MMTR\"><DO name=\"TotWh\" "
        "type=\"D_BCR\"/></LNodeType>\n"
        "    <LNodeType id=\"T_PTRC\" lnClass=\"PTRC\"><DO name=\"Tr\" "
        "type=\"D_ACT\"/></LNodeType>\n"
        "    <DOType id=\"D_MV\" cdc=\"MV\"><DA name=\"mag\" fc=\"MX\" "
        "bType=\"Struct\"/></DOType>\n"
        "    <DOType id=\"D_SPS\" cdc=\"SPS\"><DA name=\"stVal\" fc=\"ST\" bType=\"BOOLEAN\"/><DA "
        "name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" "
        "bType=\"Timestamp\"/></DOType>\n"
        "    <DOType id=\"D_SPS_NOT\" cdc=\"SPS\"><DA name=\"stVal\" fc=\"ST\" "
        "bType=\"BOOLEAN\"/></DOType>\n"
        "    <DOType id=\"D_DPC\" cdc=\"DPC\"><DA name=\"SBOw\" fc=\"CO\" "
        "bType=\"Struct\"/></DOType>\n"
        "    <DOType id=\"D_BCR\" cdc=\"BCR\"><DA name=\"actVal\" fc=\"ST\" "
        "bType=\"INT64\"/></DOType>\n"
        "    <DOType id=\"D_ACT\" cdc=\"ACT\"><DA name=\"general\" fc=\"ST\" "
        "bType=\"BOOLEAN\"/></DOType>\n"
        "  </DataTypeTemplates>\n"
        "</SCL>\n");
    file.close();

    QString error;
    StudioStore store;
    if (!store.connectDb(iniPath, &error)) {
        *failure = QStringLiteral("ICD 自检接库失败: ") + error;
        return false;
    }
    MessageLog log;
    StudioContext context(&store, &log);
    arp::ui::Session session;
    session.begin(QStringLiteral("合成维护"), arp::ui::Role::Maintenance);
    context.setSession(session, SessionOrigin::Local);
    arp::db::Database *db = store.database();
    const qint64 versionsBefore = versionsIn(db);
    QString modelId;
    if (!importUnitModel(&context, icdPath, &modelId, &error) || modelId.isEmpty()) {
        *failure = QStringLiteral("真库导入 ICD 模板失败: ") + error;
        return false;
    }
    if (versionsIn(db) != versionsBefore + 1) {
        *failure = QStringLiteral("导入 ICD 模板未记成一个在线修改版本");
        return false;
    }
    if (countIn(db,
                QStringLiteral("SELECT LENGTH(ICDFILE) FROM CFGUNITMODEL WHERE UNITMODELID = %1")
                    .arg(modelId)) <= 0 ||
        countIn(db, QStringLiteral("SELECT COUNT(*) FROM CFGUNITMODEL WHERE UNITMODELID = %1 AND "
                                   "UNITTYPE = 6 AND SERVERNAME61850 = 'TEMPLATE'")
                        .arg(modelId)) != 1 ||
        countIn(
            db,
            QStringLiteral("SELECT COUNT(*) FROM LDTABLE61850 WHERE MODELID = %1").arg(modelId)) !=
            2 ||
        countIn(
            db,
            QStringLiteral("SELECT COUNT(*) FROM RCBTABLE61850 WHERE MODELID = %1").arg(modelId)) !=
            2 ||
        countIn(db, QStringLiteral(
                        "SELECT COUNT(*) FROM SGCBTABLE61850 WHERE MODELID = %1 AND DEVICEID = 0")
                        .arg(modelId)) != 1 ||
        countIn(db, QStringLiteral(
                        "SELECT COUNT(*) FROM GOCBTABLE61850 WHERE MODELID = %1 AND APPID = '1001'")
                        .arg(modelId)) != 1 ||
        countIn(db, QStringLiteral("SELECT COUNT(*) FROM VARASSOCTABLE61850 WHERE MODELID = %1")
                        .arg(modelId)) != 0 ||
        countIn(db, QStringLiteral("SELECT COUNT(*) FROM SOEASSOCTABLE61850 WHERE MODELID = %1")
                        .arg(modelId)) != 0 ||
        countIn(db, QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND "
                                   "name = 'ARP_DB_ICD_MODEL'")) != 1 ||
        countIn(db, QStringLiteral("SELECT COUNT(*) FROM ARP_DB_ICD_MODEL")) != 6) {
        *failure = QStringLiteral(
            "ICD 模板 5 "
            "张模板期表落库校验失败（UNITTYPE/LD/RCB/SGCB/GOCB/动态模板点表或意外写入假关联）");
        return false;
    }
    if (importUnitModel(&context, icdPath, nullptr, &error)) {
        *failure = QStringLiteral("同名 ICD 模板重复导入未被拒绝");
        return false;
    }
    int replacedCount = 0;
    if (!replaceUnitModelPointsFromFile(&context, modelId, icdPath, &replacedCount, &error) ||
        replacedCount != 6) {
        *failure = QStringLiteral("真库用 ICD 替换点表失败: ") + error;
        return false;
    }

    // 重开库后验证 6 张 61850 表及动态模板点表均与写入一致。
    StudioStore reopened;
    if (!reopened.connectDb(iniPath, &error)) {
        *failure = QStringLiteral("ICD 导入后重新接库失败: ") + error;
        return false;
    }
    QVector<RecordRow> points;
    if (!reopened.loadModelPoints(QStringLiteral("ARP_DB_ICD_MODEL"), &points, &error) ||
        points.size() != 6) {
        *failure = QStringLiteral("重开库后从动态模板点表读点失败: ") + error;
        return false;
    }
    QByteArray loadedIcd;
    IcdNetworkInfo loadedNet;
    if (!reopened.loadModelIcd(modelId, &loadedIcd, &error) ||
        !readIcdNetworkInfo(loadedIcd, &loadedNet, QStringLiteral("TEMPLATE"), &error) ||
        loadedNet.ipA != QLatin1String("192.0.2.21") ||
        loadedNet.ipB != QLatin1String("198.51.100.21") || loadedNet.portA != 102 ||
        loadedNet.portB != 102 || !loadedNet.doubleNet) {
        *failure = QStringLiteral("重开库后从 ICDFILE 读取双网通信参数失败: ") + error;
        return false;
    }

    // 实例化两台共用此 TEMPLATE 通用模板的装置（IED_A 与 IED_B），核对双生命周期关联表完全隔离。
    const auto createInstantiatedUnit = [&](const QString &unitName, const QString &iedName,
                                            QString *outUnitId) -> bool {
        const TableDef *uDef = findTable(QStringLiteral("RTUNITINFO"));
        RecordRow uRow = reopened.blankRow(QStringLiteral("RTUNITINFO"));
        const QString uId = reopened.suggestId(QStringLiteral("RTUNITINFO"));
        QHash<QString, QString> vals;
        vals.insert(QStringLiteral("UNITID"), uId);
        vals.insert(QStringLiteral("UNITNAME"), unitName);
        vals.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        vals.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        vals.insert(QStringLiteral("UNITMODELID"), modelId);
        vals.insert(QStringLiteral("IEDNAME"), iedName);
        for (QHash<QString, QString>::const_iterator it = vals.constBegin(); it != vals.constEnd();
             ++it) {
            uRow[uDef->indexOf(it.key())] = it.value();
        }
        reopened.beginBatch();
        bool ok = reopened.insertRow(QStringLiteral("RTUNITINFO"), uRow, &error);
        const QList<GeneratedPoints> gen = generateUnitPoints(&reopened, points, vals);
        for (int g = 0; ok && g < gen.size(); ++g) {
            for (int r = 0; ok && r < gen.at(g).rows.size(); ++r) {
                ok = reopened.insertRow(gen.at(g).table, gen.at(g).rows.at(r), &error);
            }
        }
        ok = ok && reopened.syncUnit61850Assoc(uId, &error);
        ok = reopened.endBatch(&error) && ok;
        if (ok && outUnitId != nullptr) {
            *outUnitId = uId;
        }
        return ok;
    };

    QString unitA;
    QString unitB;
    if (!createInstantiatedUnit(QStringLiteral("合成61850装置A"), QStringLiteral("IED_A"),
                                &unitA) ||
        !createInstantiatedUnit(QStringLiteral("合成61850装置B"), QStringLiteral("IED_B"),
                                &unitB)) {
        *failure = QStringLiteral("多装置实例化 61850 模板失败: ") + error;
        return false;
    }
    arp::db::Database *rdb = reopened.database();
    // 每台装置 1 YC + 3 YX(含保护动作 dsTrip) = 4 条 VARASSOC，其中仅 Ind1 有 TLEVEL → 1 条 SOEASSOC。
    if (countIn(rdb, QStringLiteral(
                         "SELECT COUNT(*) FROM VARASSOCTABLE61850 WHERE DEVICEID = %1 AND "
                         "APPDATATYPE = 1 AND MMSVARNAME = 'IED_AMEAS/MMXU1$MX$PhV$mag$f' AND "
                         "DATASETNAME = 'IED_AMEAS/LLN0$dsAin' AND MMSLEVEL = '1,0,1,1'")
                         .arg(unitA)) != 1 ||
        countIn(rdb, QStringLiteral(
                         "SELECT COUNT(*) FROM VARASSOCTABLE61850 WHERE DEVICEID = %1 AND "
                         "APPDATATYPE = 2 AND MMSVARNAME = 'IED_BMEAS/GGIO1$ST$Ind1$stVal' AND "
                         "DATASETNAME = 'IED_BMEAS/LLN0$dsDin' AND MMSLEVEL = '1,0,1'")
                         .arg(unitB)) != 1 ||
        countIn(rdb, QStringLiteral(
                         "SELECT COUNT(*) FROM VARASSOCTABLE61850 WHERE DEVICEID = %1 AND "
                         "APPDATATYPE = 2 AND MMSVARNAME = 'IED_APROT/PTRC1$ST$Tr$general' AND "
                         "DATASETNAME = 'IED_APROT/LLN0$dsTrip' AND MMSLEVEL = '1,0,1'")
                         .arg(unitA)) != 1 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM VARASSOCTABLE61850 WHERE DEVICEID = %1")
                         .arg(unitA)) != 4 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM VARASSOCTABLE61850 WHERE DEVICEID = %1")
                         .arg(unitB)) != 4 ||
        countIn(rdb,
                QStringLiteral("SELECT COUNT(*) FROM SOEASSOCTABLE61850 WHERE DEVICEID = %1 AND "
                               "STATEIDX = 0 AND STVALLEVEL = '1,0,1' AND QLEVEL = '1,0,2' AND "
                               "TLEVEL = '1,0,3'")
                    .arg(unitA)) != 1 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM SOEASSOCTABLE61850 WHERE DEVICEID = %1")
                         .arg(unitB)) != 1 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM RTCONTROL WHERE UNITID = %1 AND "
                                    "MMSVARNAME = 'IED_AMEAS/CSWI1$CO$Pos$SBOw$ctlVal'")
                         .arg(unitA)) != 1 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM RTPOWER WHERE UNITID = %1 AND "
                                    "MMSVARNAME = 'IED_BMEAS/MMTR1$ST$TotWh$actVal'")
                         .arg(unitB)) != 1) {
        *failure = QStringLiteral("多装置 61850 实例化前缀替换或 VARASSOC/SOEASSOC 隔离校验失败");
        return false;
    }

    // 删除装置 A：A 的关联归零，B 的关联保持不变。
    const auto deleteUnitAndPoints = [&](const QString &uId) -> bool {
        static const char *const kPtTables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER",
                                                "ARPSET"};
        reopened.beginBatch();
        bool ok = true;
        for (size_t t = 0; ok && t < sizeof(kPtTables) / sizeof(kPtTables[0]); ++t) {
            const QString tbl = QLatin1String(kPtTables[t]);
            for (int r = reopened.rowCount(tbl) - 1; ok && r >= 0; --r) {
                if (sameKey(reopened.cell(tbl, r, QStringLiteral("UNITID")), uId)) {
                    ok = reopened.removeRow(tbl, r, &error);
                }
            }
        }
        const int uRow =
            reopened.findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), uId);
        ok = ok && uRow >= 0 && reopened.removeRow(QStringLiteral("RTUNITINFO"), uRow, &error);
        return reopened.endBatch(&error) && ok;
    };
    if (!deleteUnitAndPoints(unitA) ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM VARASSOCTABLE61850 WHERE DEVICEID = %1")
                         .arg(unitA)) != 0 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM SOEASSOCTABLE61850 WHERE DEVICEID = %1")
                         .arg(unitA)) != 0 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM VARASSOCTABLE61850 WHERE DEVICEID = %1")
                         .arg(unitB)) != 4 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM SOEASSOCTABLE61850 WHERE DEVICEID = %1")
                         .arg(unitB)) != 1) {
        *failure = QStringLiteral("删除装置 A 后未正确清理 A 或误伤装置 B 的 61850 关联表");
        return false;
    }
    if (!deleteUnitAndPoints(unitB)) {
        *failure = QStringLiteral("删除装置 B 失败: ") + error;
        return false;
    }

    // 删除模板：全部 6 张 61850 表零残留且动态模板点表被清理。
    const int row = reopened.findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"), modelId);
    if (row < 0 || !reopened.removeRow(QStringLiteral("CFGUNITMODEL"), row, &error)) {
        *failure = QStringLiteral("删除 ICD 模板失败: ") + error;
        return false;
    }
    if (countIn(
            rdb,
            QStringLiteral("SELECT COUNT(*) FROM LDTABLE61850 WHERE MODELID = %1").arg(modelId)) !=
            0 ||
        countIn(
            rdb,
            QStringLiteral("SELECT COUNT(*) FROM RCBTABLE61850 WHERE MODELID = %1").arg(modelId)) !=
            0 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM SGCBTABLE61850 WHERE MODELID = %1")
                         .arg(modelId)) != 0 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM GOCBTABLE61850 WHERE MODELID = %1")
                         .arg(modelId)) != 0 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM VARASSOCTABLE61850 WHERE MODELID = %1")
                         .arg(modelId)) != 0 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM SOEASSOCTABLE61850 WHERE MODELID = %1")
                         .arg(modelId)) != 0 ||
        countIn(rdb, QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND "
                                    "name = 'ARP_DB_ICD_MODEL'")) != 0) {
        *failure = QStringLiteral("删除 ICD 模板后 6 张 61850 表或动态模板点表存在残留");
        return false;
    }
    return true;
}

/* 示例数据库启动接入：首次自动建 SQLite 库并灌入合成数据与合成主接线图；支持空口令维护登录；
 * 修改配置和新增画面落库后，重启再次 openSampleDatabase 会保留已写入的数据而不覆盖。 */
bool checkSampleDatabaseBootstrap(QString *failure) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        *failure = QStringLiteral("无法建示例库自检临时目录");
        return false;
    }
    QString error;
    qint64 createdPicId = 0;
    {
        StudioApp first(studioProduct());
        if (!first.openSampleDatabase(&error, dir.path(), seedSamplePicture)) {
            *failure = QStringLiteral("首次打开示例配置库失败: ") + error;
            return false;
        }
        if (!first.store()->dbBacked() || !first.isSampleDatabase() ||
            !QFileInfo::exists(first.databaseConfigPath())) {
            *failure = QStringLiteral("示例配置库未处于接库状态或缺少配置文件");
            return false;
        }
        if (first.store()->rowCount(QStringLiteral("CFGSITE")) != 1 ||
            first.store()->cell(QStringLiteral("CFGSITE"), 0, QStringLiteral("SITENAME")) !=
                QStringLiteral("测试站") ||
            first.store()->rowCount(QStringLiteral("RTANALOG")) <= 0) {
            *failure = QStringLiteral("示例配置库未写入合成配置数据或厂站名称不符");
            return false;
        }
        // 核对示例站健全度：历史存储登记、历史曲线、五防标示牌/规则/操作票、报表模板与日报、事件、计算量、值班角色。
        arp::db::Database *sampleDb = first.store()->database();
        if (first.store()->rowCount(QStringLiteral("HTDAYSTORE")) != 50 ||
            countIn(sampleDb, QStringLiteral("SELECT COUNT(*) FROM \"HTDAYSTORE_DATA\"")) < 80 ||
            countIn(sampleDb, QStringLiteral("SELECT COUNT(*) FROM \"CFGSIGNMODEL\"")) < 7 ||
            countIn(sampleDb, QStringLiteral("SELECT COUNT(*) FROM \"HISSIGNDATA\"")) < 2 ||
            countIn(sampleDb, QStringLiteral("SELECT COUNT(*) FROM \"CFGWFRULE\"")) < 13 ||
            countIn(sampleDb, QStringLiteral("SELECT COUNT(*) FROM \"WFTICKET\"")) < 3 ||
            countIn(sampleDb, QStringLiteral("SELECT COUNT(*) FROM \"REPORTMODEL\"")) < 1 ||
            countIn(sampleDb, QStringLiteral("SELECT COUNT(*) FROM \"REPORTINFOU\"")) < 2 ||
            countIn(sampleDb, QStringLiteral("SELECT COUNT(*) FROM \"HTCOSLOG\"")) < 3 ||
            countIn(sampleDb, QStringLiteral("SELECT COUNT(*) FROM \"RTCALCULATION\"")) < 1 ||
            first.store()->rowCount(QStringLiteral("CFGSYSUSER")) < 5) {
            *failure = QStringLiteral("示例配置库缺少健全度预置数据（历史/五防/报表/事件/用户）");
            return false;
        }
        // 当天预置的历史曲线不应包含当前时刻之后的未来时段数据。
        {
            const qint64 checkNowMs = QDateTime::currentMSecsSinceEpoch();
            const QDate today = QDateTime::fromMSecsSinceEpoch(checkNowMs).date();
            const qint64 todayStartMs = QDateTime(today, QTime(0, 0, 0)).toMSecsSinceEpoch();
            const QString todayYmd =
                QDateTime(today, QTime(0, 0, 0)).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
            QList<arp::DbRow> todayRows;
            QList<arp::DbParam> todayParams;
            todayParams << arp::DbParam::text(todayYmd);
            if (!sampleDb->queryRows(
                    QStringLiteral("SELECT \"CURVEVALUE\" FROM \"HTDAYSTORE_DATA\" WHERE \"YMD\" = ?"),
                    todayParams, &todayRows, &error) ||
                todayRows.isEmpty()) {
                *failure = QStringLiteral("未能读回当天的示例历史曲线段: ") + error;
                return false;
            }
            for (int r = 0; r < todayRows.size(); ++r) {
                QList<double> slotValues;
                if (!arp::hisstore::CurveCodec::decode(todayRows.at(r).at(0).bytes(), &slotValues) ||
                    slotValues.isEmpty()) {
                    *failure = QStringLiteral("当天示例历史曲线解码失败");
                    return false;
                }
                const qint64 periodMs = 86400000LL / slotValues.size();
                for (int s = 0; s < slotValues.size(); ++s) {
                    const qint64 slotMs = todayStartMs + static_cast<qint64>(s) * periodMs;
                    if (slotMs > checkNowMs &&
                        !arp::hisstore::CurveCodec::isMissing(slotValues.at(s))) {
                        *failure = QStringLiteral("当天示例历史曲线写入了未来时刻数据（slot=%1）").arg(s);
                        return false;
                    }
                }
            }
        }
        // 核对通讯配置自检零报错零警告、单点遥信极性与遥脉量纲一致，且预置示例日报在昨天整天可完整算出全部 7×24 个信号格与汇总公式。
        const QVector<ValidationIssue> commIssues = arp::commcfg::validateCommConfig(first.store());
        for (int i = 0; i < commIssues.size(); ++i) {
            if (commIssues.at(i).level == MessageLevel::Error ||
                commIssues.at(i).level == MessageLevel::Warning) {
                *failure = QStringLiteral("示例配置库存在通讯校验问题: ") + commIssues.at(i).text;
                return false;
            }
        }
        const int yx844 = first.store()->findRow(QStringLiteral("RTDIGITAL"),
                                                 QStringLiteral("YXSIGNALID"), QStringLiteral("4"));
        const int yx5030 = first.store()->findRow(QStringLiteral("RTDIGITAL"),
                                                  QStringLiteral("YXSIGNALID"), QStringLiteral("11"));
        const int yx515 = first.store()->findRow(QStringLiteral("RTDIGITAL"),
                                                 QStringLiteral("YXSIGNALID"), QStringLiteral("26"));
        const int ym1 = first.store()->findRow(QStringLiteral("RTPOWER"),
                                               QStringLiteral("YMSIGNALID"), QStringLiteral("1"));
        if (yx844 < 0 || yx5030 < 0 || yx515 < 0 || ym1 < 0 ||
            first.store()->cell(QStringLiteral("RTDIGITAL"), yx844, QStringLiteral("REALVALUE")).toInt() != 1 ||
            first.store()->cell(QStringLiteral("RTDIGITAL"), yx5030, QStringLiteral("REALVALUE")).toInt() != 0 ||
            first.store()->cell(QStringLiteral("RTDIGITAL"), yx515, QStringLiteral("REALVALUE")).toInt() != 0 ||
            first.store()->cell(QStringLiteral("RTPOWER"), ym1, QStringLiteral("SIGUNITNAMEID")).toInt() != 7) {
            *failure = QStringLiteral("示例配置库遥信极性（0分/1合）或遥脉量纲（MWh）不符合预期");
            return false;
        }
        arp::report::Repository rptRepo(sampleDb);
        arp::report::Document rptDoc;
        if (!rptRepo.loadReport(1, &rptDoc, &error)) {
            *failure = QStringLiteral("加载示例日报失败: ") + error;
            return false;
        }
        arp::report::RunEngine rptEngine(&rptDoc, sampleDb);
        if (!rptEngine.run(QDate::currentDate().addDays(-1), &error)) {
            *failure = QStringLiteral("运行示例日报失败: ") + error;
            return false;
        }
        if (rptEngine.diagnostics().linkedSignalCells != 7 * 24 ||
            rptEngine.diagnostics().valueCells != 7 * 24 ||
            rptEngine.diagnostics().missingCells != 0 ||
            !rptDoc.cellAt(29, 2).hasRunValue || rptDoc.cellAt(29, 2).runValue <= 10.0) {
            *failure = QStringLiteral("示例日报取数或汇总公式异常（linked=%1 value=%2 missing=%3 maxP=%4）")
                           .arg(rptEngine.diagnostics().linkedSignalCells)
                           .arg(rptEngine.diagnostics().valueCells)
                           .arg(rptEngine.diagnostics().missingCells)
                           .arg(rptDoc.cellAt(29, 2).runValue);
            return false;
        }
        if (first.login(QStringLiteral("维护"), QStringLiteral("错口令"), &error) ||
            !first.login(QStringLiteral("维护"), QString(), &error)) {
            *failure = QStringLiteral("示例配置库维护用户登录检查失败: ") + error;
            return false;
        }
        // 通过 --db-config 显式连接同一份 sample.ini 时，也应列出示例用户并允许空口令登录。
        {
            StudioApp viaIni(studioProduct());
            viaIni.registerModules();
            if (!viaIni.openDatabase(first.databaseConfigPath(), &error) ||
                viaIni.userDirectory()->users().size() < 5 ||
                viaIni.login(QStringLiteral("维护"), QStringLiteral("错口令"), &error) ||
                !viaIni.login(QStringLiteral("维护"), QString(), &error)) {
                *failure = QStringLiteral("经 sample.ini 连接示例库时用户列表或登录检查失败: ") + error;
                return false;
            }
        }
        arp::canvas::PictureRepository *pictures =
            arp::canvas::PictureRepository::of(first.context());
        arp::canvas::Document sampleDoc;
        arp::canvas::Document overviewDoc;
        arp::canvas::Document monitorDoc;
        if (pictures->pictures().size() != 3 || !pictures->load(1, &sampleDoc, &error) ||
            sampleDoc.sceneData().elements().isEmpty() ||
            !pictures->load(2, &overviewDoc, &error) ||
            overviewDoc.sceneData().elements().isEmpty() ||
            !pictures->load(3, &monitorDoc, &error) ||
            monitorDoc.sceneData().elements().isEmpty()) {
            *failure = QStringLiteral("示例配置库未写入或无法加载三张示例画面: ") + error;
            return false;
        }
        const QString sysTable = QStringLiteral("SYSINFOTABLE");
        const int sysRow = first.store()->findRow(sysTable, QStringLiteral("ID"), QStringLiteral("1"));
        QHash<QString, QString> changes;
        changes.insert(QStringLiteral("PROJECTNAME"), QStringLiteral("示例库持久化站"));
        if (sysRow < 0 || !first.store()->updateCells(sysTable, sysRow, changes, &error)) {
            *failure = QStringLiteral("示例配置库写回工程名称失败: ") + error;
            return false;
        }
        if (!pictures->create(QStringLiteral("示例新建画面"), 1, &createdPicId, &error) ||
            createdPicId <= 3) {
            *failure = QStringLiteral("示例配置库新建画面失败: ") + error;
            return false;
        }
    }
    {
        StudioApp second(studioProduct());
        if (!second.openSampleDatabase(&error, dir.path(), seedSamplePicture)) {
            *failure = QStringLiteral("重开示例配置库失败: ") + error;
            return false;
        }
        const QString sysTable = QStringLiteral("SYSINFOTABLE");
        const int sysRow = second.store()->findRow(sysTable, QStringLiteral("ID"), QStringLiteral("1"));
        if (sysRow < 0 ||
            second.store()->cell(sysTable, sysRow, QStringLiteral("PROJECTNAME")) !=
                QStringLiteral("示例库持久化站")) {
            *failure = QStringLiteral("重开示例配置库后先前保存的工程名称未持久化");
            return false;
        }
        arp::canvas::PictureRepository *pictures =
            arp::canvas::PictureRepository::of(second.context());
        if (pictures->pictures().size() != 4 ||
            pictures->entry(createdPicId).name != QStringLiteral("示例新建画面")) {
            *failure = QStringLiteral("重开示例配置库后新建的画面未持久化");
            return false;
        }
        if (versionsIn(second.store()->database()) < 2) {
            *failure = QStringLiteral("示例配置库未记录在线修改版本");
            return false;
        }
        // 模拟旧版示例库（缺少 STDVALUNIT、HTDAYSTORE、五防编号/挂载列、值班用户、旧 1/2 遥信极性、第 3 张画面站级点），验证重开时自动补齐且不覆盖用户改动。
        if (!second.store()->database()->exec(QStringLiteral("DELETE FROM \"STDVALUNIT\""), &error) ||
            !second.store()->database()->exec(QStringLiteral("UPDATE \"RTANALOG\" SET \"SIGUNITNAMEID\" = 0"),
                                              &error) ||
            !second.store()->database()->exec(QStringLiteral("UPDATE \"RTPOWER\" SET \"SIGUNITNAMEID\" = 0"),
                                              &error) ||
            !second.store()->database()->exec(QStringLiteral("DELETE FROM \"RTANALOG\" WHERE \"YCSIGNALID\" >= 50"),
                                              &error) ||
            !second.store()->database()->exec(QStringLiteral("DELETE FROM \"RTDIGITAL\" WHERE \"YXSIGNALID\" >= 29"),
                                              &error) ||
            !second.store()->database()->exec(QStringLiteral("UPDATE \"RTDIGITAL\" SET \"REALVALUE\" = 2 WHERE \"YXSIGNALID\" = 4"),
                                              &error) ||
            !second.store()->database()->exec(QStringLiteral("UPDATE \"RTDIGITAL\" SET \"REALVALUE\" = 1 WHERE \"YXSIGNALID\" = 11"),
                                              &error) ||
            !second.store()->database()->exec(QStringLiteral("DELETE FROM \"HTDAYSTORE\""), &error) ||
            !second.store()->database()->exec(QStringLiteral("UPDATE \"CFGEQUIP\" SET \"WFEQUIPSN\" = ''"),
                                              &error) ||
            !second.store()->database()->exec(QStringLiteral("UPDATE \"RTUNITINFO\" SET \"PORTLOGICID\" = 0"),
                                              &error) ||
            !second.store()->database()->exec(QStringLiteral("DELETE FROM \"CFGSYSUSER\" WHERE \"PERSONID\" >= 3"),
                                              &error) ||
            !second.store()->database()->exec(
                QStringLiteral("DELETE FROM \"STDVOLTAGETYPE\" WHERE \"VOLTAGEID\" > 4"), &error)) {
            *failure = QStringLiteral("构造旧版示例库失败: ") + error;
            return false;
        }
    }
    {
        StudioApp third(studioProduct());
        if (!third.openSampleDatabase(&error, dir.path(), seedSamplePicture)) {
            *failure = QStringLiteral("旧版示例配置库升级重开失败: ") + error;
            return false;
        }
        const QString sysTable = QStringLiteral("SYSINFOTABLE");
        const int sysRow = third.store()->findRow(sysTable, QStringLiteral("ID"), QStringLiteral("1"));
        const int uaRow = third.store()->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"),
                                                 QStringLiteral("5"));
        const int socRow = third.store()->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"),
                                                  QStringLiteral("50"));
        const int ymRow = third.store()->findRow(QStringLiteral("RTPOWER"), QStringLiteral("YMSIGNALID"),
                                                 QStringLiteral("1"));
        const int yx4Row = third.store()->findRow(QStringLiteral("RTDIGITAL"), QStringLiteral("YXSIGNALID"),
                                                  QStringLiteral("4"));
        const int yx11Row = third.store()->findRow(QStringLiteral("RTDIGITAL"), QStringLiteral("YXSIGNALID"),
                                                   QStringLiteral("11"));
        const int eq5Row = third.store()->findRow(QStringLiteral("CFGEQUIP"), QStringLiteral("EQUIPID"),
                                                  QStringLiteral("5"));
        const int u1Row = third.store()->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"),
                                                 QStringLiteral("1"));
        if (third.store()->rowCount(QStringLiteral("STDVALUNIT")) != 11 || uaRow < 0 ||
            third.store()->cell(QStringLiteral("RTANALOG"), uaRow, QStringLiteral("SIGUNITNAMEID")).toInt() != 1 ||
            socRow < 0 ||
            third.store()->cell(QStringLiteral("RTANALOG"), socRow, QStringLiteral("SIGUNITNAMEID")).toInt() != 10 ||
            third.store()->rowCount(QStringLiteral("RTANALOG")) != 55 ||
            third.store()->rowCount(QStringLiteral("RTDIGITAL")) != 45 ||
            ymRow < 0 ||
            third.store()->cell(QStringLiteral("RTPOWER"), ymRow, QStringLiteral("SIGUNITNAMEID")).toInt() != 7 ||
            yx4Row < 0 ||
            third.store()->cell(QStringLiteral("RTDIGITAL"), yx4Row, QStringLiteral("REALVALUE")).toInt() != 1 ||
            yx11Row < 0 ||
            third.store()->cell(QStringLiteral("RTDIGITAL"), yx11Row, QStringLiteral("REALVALUE")).toInt() != 0 ||
            third.store()->rowCount(QStringLiteral("HTDAYSTORE")) != 50 ||
            eq5Row < 0 ||
            third.store()->cell(QStringLiteral("CFGEQUIP"), eq5Row, QStringLiteral("WFEQUIPSN")) !=
                QStringLiteral("QF844") ||
            u1Row < 0 ||
            third.store()->cell(QStringLiteral("RTUNITINFO"), u1Row, QStringLiteral("PORTLOGICID")).toInt() != 1 ||
            third.store()->rowCount(QStringLiteral("CFGSYSUSER")) < 5 ||
            third.store()->rowCount(QStringLiteral("STDVOLTAGETYPE")) < 21 ||
            sysRow < 0 ||
            third.store()->cell(sysTable, sysRow, QStringLiteral("PROJECTNAME")) !=
                QStringLiteral("示例库持久化站")) {
            *failure = QStringLiteral("旧版示例配置库未补齐升级数据或破坏了已有修改");
            return false;
        }
    }
    return true;
}

/* UI-01 回归：StudioStore::adopt() 切库与 detach() 断库时，StudioApp 必须监听切库前/后信号及时
 * 解绑并重建 m_directory，避免切库后注销/重新登录解引用已释放的 Database* 触发 UAF。 */
bool checkDatabaseSwitchSession(const QString &driverPath, const QString &schemaPath,
                                QString *failure) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        *failure = QStringLiteral("UI-01 自检无法建立临时目录");
        return false;
    }
    const QString pwd1 = QUuid::createUuid().toString();
    const QString pwd2 = QUuid::createUuid().toString();
    const auto prepareDb = [&](const QString &name, const QString &pwd, bool extraUser,
                               QString *iniOut) -> bool {
        const QString dbPath = dir.filePath(name + QStringLiteral(".sqlite"));
        const QString iniPath = dir.filePath(name + QStringLiteral(".ini"));
        QFile ini(iniPath);
        if (!ini.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            *failure = QStringLiteral("UI-01 无法写入配置 ") + iniPath;
            return false;
        }
        ini.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                      .arg(driverPath, dbPath)
                      .toUtf8());
        ini.close();
        QString err;
        arp::db::Database db;
        int statements = 0;
        if (!db.loadFromIni(iniPath, &err) || !db.open(&err) ||
            !db.execScript(schemaPath, &statements, &err)) {
            *failure = QStringLiteral("UI-01 建库失败: ") + err;
            return false;
        }
        StudioStore seedStore;
        if (!seedStore.attach(&db, &err) || !fillSyntheticFixture(&seedStore, &err)) {
            *failure = QStringLiteral("UI-01 写入合成夹具失败: ") + err;
            return false;
        }
        seedStore.detach();
        if (!db.execParams(QStringLiteral("UPDATE \"CFGSYSUSER\" SET \"PASSWORD\" = ? "
                                          "WHERE \"PERSONNAME\" = ?"),
                           QList<arp::DbParam>() << arp::DbParam::text(pwd)
                                                 << arp::DbParam::text(QStringLiteral("维护")),
                           &err)) {
            *failure = QStringLiteral("UI-01 设置测试口令失败: ") + err;
            return false;
        }
        if (extraUser) {
            if (!db.execParams(
                    QStringLiteral("INSERT INTO \"CFGSYSUSER\" (\"PERSONID\", \"PERSONNAME\", "
                                   "\"PASSWORD\", \"USERGROUPID\", \"USERAUTHORITY\", "
                                   "\"ALLOWOPER\", \"ALLOWMON\") VALUES (?, ?, ?, 1, 0, 1, 1)"),
                    QList<arp::DbParam>() << arp::DbParam::integerParam(99)
                                          << arp::DbParam::text(QStringLiteral("切换测试维护"))
                                          << arp::DbParam::text(pwd),
                    &err)) {
                *failure = QStringLiteral("UI-01 写入第二库用户失败: ") + err;
                return false;
            }
        }
        db.close();
        *iniOut = iniPath;
        return true;
    };

    QString ini1;
    QString ini2;
    if (!prepareDb(QStringLiteral("switch_a"), pwd1, false, &ini1) ||
        !prepareDb(QStringLiteral("switch_b"), pwd2, true, &ini2)) {
        return false;
    }

    QStringList events;
    arp::db::Database *seenBeforeSwitch = nullptr;
    arp::db::Database *lastChangedDb = nullptr;
    StudioApp app(studioProduct());
    QObject::connect(app.store(), &StudioStore::databaseAboutToChange, &app, [&]() {
        events << QStringLiteral("about");
        seenBeforeSwitch = app.store()->database();
    });
    QObject::connect(app.store(), &StudioStore::databaseChanged, &app,
                     [&](arp::db::Database *db) {
                         events << QStringLiteral("changed");
                         lastChangedDb = db;
                     });

    QString error;
    // 先打开示例库（允许空口令），再经 connectDb 切往非示例生产库：必须自动复位 sample 标志并拒绝空口令。
    if (!app.openSampleDatabase(&error, dir.filePath(QStringLiteral("sample_dir"))) ||
        !app.isSampleDatabase()) {
        *failure = QStringLiteral("UI-01 打开初始示例库失败: ") + error;
        return false;
    }
    events.clear();
    if (!app.store()->connectDb(ini1, &error)) {
        *failure = QStringLiteral("UI-01 连接第一库失败: ") + error;
        return false;
    }
    if (app.isSampleDatabase() || app.login(QStringLiteral("监视"), QString(), &error)) {
        *failure = QStringLiteral("UI-01 从示例库切往正式库后仍允许空口令或残留 sample 标志");
        return false;
    }
    arp::db::Database *firstDb = app.store()->database();
    if (firstDb == nullptr || lastChangedDb != firstDb) {
        *failure = QStringLiteral("UI-01 首次连接未触发 databaseChanged");
        return false;
    }
    if (!app.login(QStringLiteral("维护"), pwd1, &error) ||
        !app.context()->session().isLoggedIn()) {
        *failure = QStringLiteral("UI-01 第一库登录失败: ") + error;
        return false;
    }

    // 切到第二库：adopt() 释放旧 Database* 前必须先解绑，再按新库重建用户目录。
    events.clear();
    if (!app.store()->connectDb(ini2, &error)) {
        *failure = QStringLiteral("UI-01 切换至第二库失败: ") + error;
        return false;
    }
    arp::db::Database *secondDb = app.store()->database();
    if (events != (QStringList() << QStringLiteral("about") << QStringLiteral("changed")) ||
        seenBeforeSwitch != firstDb || lastChangedDb != secondDb || secondDb == nullptr) {
        *failure = QStringLiteral("UI-01 切库信号顺序或新旧库指针不符合预期");
        return false;
    }
    bool foundExtraUser = false;
    const QList<arp::ui::UserRecord> users = app.userDirectory()->users();
    for (int i = 0; i < users.size(); ++i) {
        if (users.at(i).name == QStringLiteral("切换测试维护")) {
            foundExtraUser = true;
            break;
        }
    }
    if (!foundExtraUser) {
        *failure = QStringLiteral("UI-01 切库后用户目录未切换到新库");
        return false;
    }

    // 切库后注销：不得访问已释放的旧 Database*，且注销记录写入新库。
    app.logout();
    if (app.context()->session().isLoggedIn() ||
        countIn(secondDb, QStringLiteral("SELECT COUNT(*) FROM \"HTUSERLOG\" WHERE \"LOGTYPE\" = 0")) <
            1) {
        *failure = QStringLiteral("UI-01 切库后注销失败或未在新库记入注销日志");
        return false;
    }

    // 切库后重新登录：旧库口令必须被拒绝，新库口令与新库特有账号均应正常登录并切换。
    if (app.login(QStringLiteral("维护"), pwd1, &error)) {
        *failure = QStringLiteral("UI-01 切库后旧库口令仍能登录");
        return false;
    }
    if (!app.login(QStringLiteral("维护"), pwd2, &error) ||
        !app.login(QStringLiteral("切换测试维护"), pwd2, &error)) {
        *failure = QStringLiteral("UI-01 切库后使用新库账号重新登录失败: ") + error;
        return false;
    }

    // 切到无库状态（detach）：释放第二库前解绑，置空目录后再注销不崩溃。
    events.clear();
    app.store()->detach();
    if (events != (QStringList() << QStringLiteral("about") << QStringLiteral("changed")) ||
        seenBeforeSwitch != secondDb || lastChangedDb != nullptr ||
        app.store()->database() != nullptr) {
        *failure = QStringLiteral("UI-01 断库信号或置空状态不符合预期");
        return false;
    }
    app.logout();
    if (app.context()->session().isLoggedIn()) {
        *failure = QStringLiteral("UI-01 断库后注销未能结束会话");
        return false;
    }
    return true;
}

bool checkPhase4StudioFixes(const QString &iniPath, QString *failure) {
    // UI-05：MMS IED 前缀单遍幂等替换与数字后缀边界保护。
    const QString once = replaceMmsIedPrefix(QStringLiteral("IED1MEAS/MMXU1$MX$TotW"),
                                             QStringLiteral("IED1"), QStringLiteral("IED101"));
    const QString twice =
        replaceMmsIedPrefix(once, QStringLiteral("IED1"), QStringLiteral("IED101"));
    const QString otherIed = replaceMmsIedPrefix(QStringLiteral("IED10MEAS/MMXU1$MX$TotW"),
                                                 QStringLiteral("IED1"), QStringLiteral("IED2"));
    if (once != QLatin1String("IED101MEAS/MMXU1$MX$TotW") || twice != once ||
        otherIed != QLatin1String("IED10MEAS/MMXU1$MX$TotW")) {
        *failure = QStringLiteral("UI-05 replaceMmsIedPrefix 幂等/边界替换失败: %1 / %2 / %3")
                       .arg(once, twice, otherIed);
        return false;
    }

    // UI-04（非接库态快照回滚）& UI-09（UTF-8 字节长度校验）& UI-06（RTCONTROL 点号生成）& UI-07（校验器）& UI-08（引用守卫）。
    {
        QString err;
        StudioStore memStore;
        if (!fillSyntheticFixture(&memStore, &err)) {
            *failure = QStringLiteral("UI-04 内存合成数据失败: ") + err;
            return false;
        }
        const int sitesBefore = memStore.rowCount(QStringLiteral("CFGSITE"));
        RecordRow goodSite = memStore.blankRow(QStringLiteral("CFGSITE"));
        goodSite[memStore.columnIndex(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"))] =
            QStringLiteral("91");
        goodSite[memStore.columnIndex(QStringLiteral("CFGSITE"), QStringLiteral("SITENAME"))] =
            QStringLiteral("待回滚内存站");
        goodSite[memStore.columnIndex(QStringLiteral("CFGSITE"), QStringLiteral("SITETYPE"))] =
            QStringLiteral("0");
        memStore.beginBatch();
        const bool ins1 = memStore.insertRow(QStringLiteral("CFGSITE"), goodSite, &err);
        memStore.failBatch(QStringLiteral("模拟批量失败"));
        const bool committed = memStore.endBatch(&err);
        if (!ins1 || committed || memStore.rowCount(QStringLiteral("CFGSITE")) != sitesBefore) {
            *failure = QStringLiteral("UI-04 非接库态 StudioStore 批量失败未回滚内存快照");
            return false;
        }

        // UI-09：IEDNAME VARCHAR(20) 对 8 个汉字（24 UTF-8 字节）必须拦截。
        const int u0 = memStore.findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"),
                                        QStringLiteral("1"));
        if (u0 < 0) {
            *failure = QStringLiteral("合成数据缺少装置 1");
            return false;
        }
        RecordRow badIed = memStore.row(QStringLiteral("RTUNITINFO"), u0);
        badIed[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("IEDNAME"))] =
            QStringLiteral("超长八个中文字符");  // 8 chars = 24 UTF-8 bytes > 20
        if (memStore.validate(QStringLiteral("RTUNITINFO"), badIed, u0, nullptr, &err)) {
            *failure = QStringLiteral("UI-09 field_rules 未按 UTF-8 字节长度拦截超长中文 IEDNAME");
            return false;
        }

        // UI-06：按模板生成 RTCONTROL 点时 CLOSEPOINTID / TRIPPOINTID 填模板点号。
        const TableDef &ptDef = unitModelPointTable();
        RecordRow tplRow(ptDef.columns.size());
        tplRow[ptDef.indexOf(QStringLiteral("ID"))] = QStringLiteral("15");
        tplRow[ptDef.indexOf(QStringLiteral("YKTYPE"))] = QStringLiteral("断路器遥控");
        tplRow[ptDef.indexOf(QStringLiteral("YKCPUADR"))] = QStringLiteral("2");
        QVector<RecordRow> tplRows;
        tplRows.append(tplRow);
        const QString firstModelName =
            memStore.cell(QStringLiteral("CFGUNITMODEL"), 0, QStringLiteral("UNITMODELNAME"));
        const QString firstModelId =
            memStore.cell(QStringLiteral("CFGUNITMODEL"), 0, QStringLiteral("UNITMODELID"));
        memStore.setFixtureModelPoints(firstModelName, tplRows);
        QHash<QString, QString> unitCtx;
        unitCtx.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        unitCtx.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        unitCtx.insert(QStringLiteral("UNITID"), QStringLiteral("1"));
        unitCtx.insert(QStringLiteral("UNITMODELID"), firstModelId);
        const QList<GeneratedPoints> gen = generateUnitPoints(&memStore, tplRows, unitCtx);
        bool sawCtrlPts = false;
        const TableDef *ykDef = findTable(QStringLiteral("RTCONTROL"));
        for (int g = 0; g < gen.size(); ++g) {
            if (gen.at(g).table == QLatin1String("RTCONTROL") && !gen.at(g).rows.isEmpty() &&
                ykDef != nullptr) {
                const RecordRow &r = gen.at(g).rows.first();
                sawCtrlPts =
                    r.value(ykDef->indexOf(QStringLiteral("CLOSEPOINTID"))) == QLatin1String("15") &&
                    r.value(ykDef->indexOf(QStringLiteral("TRIPPOINTID"))) == QLatin1String("15") &&
                    r.value(ykDef->indexOf(QStringLiteral("CLOSECPUADR"))) == QLatin1String("2");
            }
        }
        if (!sawCtrlPts) {
            *failure = QStringLiteral("UI-06 RTCONTROL 模板生点未写入 CLOSEPOINTID/TRIPPOINTID");
            return false;
        }

        // UI-07：HTDAYSTORE SIGTYPE/SIGID 悬空检测 + 网关第 3 台装置撞地址检测 + 计算量缺失公式检测。
        RecordRow danglingHist = memStore.blankRow(QStringLiteral("HTDAYSTORE"));
        danglingHist[memStore.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("ID"))] =
            memStore.suggestId(QStringLiteral("HTDAYSTORE"));
        danglingHist[memStore.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("SIGTYPE"))] =
            QStringLiteral("1");
        danglingHist[memStore.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("SIGID"))] =
            QStringLiteral("999999");
        danglingHist[memStore.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("STOREMODE"))] =
            QStringLiteral("1");
        danglingHist[memStore.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("STOREPERIOD"))] =
            QStringLiteral("5");
        if (!memStore.appendFixture(QStringLiteral("HTDAYSTORE"), danglingHist, &err)) {
            *failure = QStringLiteral("写入测试 HTDAYSTORE 失败: ") + err;
            return false;
        }
        for (int k = 0; k < 3; ++k) {
            RecordRow gwUnit = memStore.row(QStringLiteral("RTUNITINFO"), u0);
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"))] =
                QString::number(800 + k);
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITNAME"))] =
                QStringLiteral("网关装置%1").arg(k + 1);
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITLOGICID"))] =
                QStringLiteral("-1");
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITLOGICNAME"))] =
                QString();
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("PROTOCOL"))] =
                QStringLiteral("104");
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("PORTLOGICID"))] =
                QStringLiteral("1");
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("IPA"))] =
                QStringLiteral("10.9.8.7");
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("PORTA"))] =
                QStringLiteral("2404");
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("IPB"))] =
                QString();
            // 第 1 台地址 1，第 2 台地址 2，第 3 台同为地址 2（与第 2 台冲突！）
            gwUnit[memStore.columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("COMMADDR"))] =
                (k == 0) ? QStringLiteral("1") : QStringLiteral("2");
            if (!memStore.appendFixture(QStringLiteral("RTUNITINFO"), gwUnit, &err)) {
                *failure = QStringLiteral("写入网关测试装置失败: ") + err;
                return false;
            }
        }
        const QVector<ValidationIssue> issues = validateDatabaseConfig(&memStore);
        bool sawHistIssue = false;
        bool sawGw3Issue = false;
        for (int i = 0; i < issues.size(); ++i) {
            if (issues.at(i).objectKey.startsWith(QStringLiteral("HTDAYSTORE:"))) {
                sawHistIssue = true;
            }
            if (issues.at(i).ruleId == QLatin1String("DB.UNIT_NET") &&
                issues.at(i).pageKey == QLatin1String("db.unit:802")) {
                sawGw3Issue = true;
            }
        }
        if (!sawHistIssue || !sawGw3Issue) {
            *failure = QStringLiteral("UI-07 校验器漏检 HTDAYSTORE(%1) 或第 3 台网关撞地址(%2)")
                           .arg(sawHistIssue)
                           .arg(sawGw3Issue);
            return false;
        }

        // UI-08：AGVC 机组表引用的装置禁止直接删除。
        RecordRow agvcUnit = memStore.blankRow(QStringLiteral("CFGAGVCUNIT"));
        agvcUnit[memStore.columnIndex(QStringLiteral("CFGAGVCUNIT"), QStringLiteral("ID"))] =
            QStringLiteral("1");
        agvcUnit[memStore.columnIndex(QStringLiteral("CFGAGVCUNIT"), QStringLiteral("AGVCADJUSTOBJID"))] =
            QStringLiteral("1");
        agvcUnit[memStore.columnIndex(QStringLiteral("CFGAGVCUNIT"), QStringLiteral("SEQNO"))] =
            QStringLiteral("1");
        agvcUnit[memStore.columnIndex(QStringLiteral("CFGAGVCUNIT"), QStringLiteral("UNITID"))] =
            QStringLiteral("800");
        if (!memStore.appendFixture(QStringLiteral("CFGAGVCUNIT"), agvcUnit, &err)) {
            *failure = QStringLiteral("写入测试 CFGAGVCUNIT 失败: ") + err;
            return false;
        }
        const int u800 = memStore.findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"),
                                          QStringLiteral("800"));
        if (u800 < 0 || memStore.canRemove(QStringLiteral("RTUNITINFO"), u800, &err)) {
            *failure = QStringLiteral("UI-08 仍被 CFGAGVCUNIT 引用的装置未被 canRemove 拦截");
            return false;
        }
    }

    // UI-08（删测点级联删 HTDAYSTORE）、UI-09（同事务先删后增同主键）与 UI-03（注销只读后禁存与禁撤销）。
    {
        QString err;
        StudioStore store;
        if (!store.connectDb(iniPath, &err)) {
            *failure = QStringLiteral("UI-08/09 接库失败: ") + err;
            return false;
        }
        RecordBuffer ycBuf(&store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"),
                           QStringLiteral("1"));
        if (ycBuf.count() == 0) {
            *failure = QStringLiteral("装置 1 无遥测用于 UI-09 测试");
            return false;
        }
        const RecordRow origRow = ycBuf.line(0).values;
        const QString samePk = ycBuf.keyOf(0);
        const int nameCol = ycBuf.definition()->indexOf(QStringLiteral("YCSIGNALNAME"));
        RecordRow replacement = origRow;
        replacement[nameCol] = QStringLiteral("同主键重建遥测");
        QScopedPointer<QUndoCommand> delCmd(RecordBuffer::makeRemove(&ycBuf, 0));
        delCmd->redo();
        QScopedPointer<QUndoCommand> insCmd(RecordBuffer::makeInsert(&ycBuf, 0, replacement));
        insCmd->redo();
        if (!ycBuf.save(&err)) {
            *failure = QStringLiteral("UI-09 RecordBuffer 同事务删后增同主键失败: ") + err;
            return false;
        }

        // UI-08：登记一条 HTDAYSTORE 指向该遥测，删除该遥测后 HTDAYSTORE 应一并级联删除，再恢复原行。
        RecordRow reg = store.blankRow(QStringLiteral("HTDAYSTORE"));
        const QString regId = store.suggestId(QStringLiteral("HTDAYSTORE"));
        reg[store.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("ID"))] = regId;
        reg[store.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("SIGTYPE"))] =
            QStringLiteral("1");
        reg[store.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("SIGID"))] = samePk;
        reg[store.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("STOREMODE"))] =
            QStringLiteral("1");
        reg[store.columnIndex(QStringLiteral("HTDAYSTORE"), QStringLiteral("STOREPERIOD"))] =
            QStringLiteral("5");
        if (!store.insertRow(QStringLiteral("HTDAYSTORE"), reg, &err)) {
            *failure = QStringLiteral("UI-08 插入 HTDAYSTORE 失败: ") + err;
            return false;
        }
        const int ycStoreRow =
            store.findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"), samePk);
        if (ycStoreRow < 0 || !store.removeRow(QStringLiteral("RTANALOG"), ycStoreRow, &err)) {
            *failure = QStringLiteral("UI-08 删除遥测失败: ") + err;
            return false;
        }
        if (store.findRow(QStringLiteral("HTDAYSTORE"), QStringLiteral("ID"), regId) >= 0) {
            *failure = QStringLiteral("UI-08 删除遥测后未级联清理 HTDAYSTORE 登记");
            return false;
        }
        if (!store.insertRow(QStringLiteral("RTANALOG"), origRow, &err)) {
            *failure = QStringLiteral("恢复遥测原行失败: ") + err;
            return false;
        }

        // UI-03：维护角色修改页面后注销，只读态下撤销动作禁用、saveCurrent/closePage(Save)/page->save 全部拦截。
        StudioApp app(studioProduct());
        if (!app.loadFixture(&err)) {
            *failure = QStringLiteral("UI-03 加载合成数据失败: ") + err;
            return false;
        }
        app.registerModules();
        StudioWindow *win = app.createWindow();
        win->setPersistLayout(false);
        win->setAttribute(Qt::WA_DontShowOnScreen, true);
        if (!app.login(QStringLiteral("维护"), QString(), &err)) {
            *failure = QStringLiteral("UI-03 维护登录失败: ") + err;
            return false;
        }
        RecordPage *sysPage =
            qobject_cast<RecordPage *>(win->openPage(QStringLiteral("db.sys:system")));
        if (sysPage == nullptr || sysPage->forms().isEmpty()) {
            *failure = QStringLiteral("UI-03 打开系统参数页失败");
            return false;
        }
        RecordBuffer *sysBuf = sysPage->forms().first()->buffer();
        const int projCol = sysBuf->definition()->indexOf(QStringLiteral("PROJECTNAME"));
        sysPage->undoStack()->push(
            RecordBuffer::makeSetCell(sysBuf, 0, projCol, QStringLiteral("越权保存拦截测试")));
        if (!sysPage->isModified() || !win->undoAction()->isEnabled()) {
            *failure = QStringLiteral("UI-03 维护态修改后应处于已修改且可撤销");
            return false;
        }
        app.logout();
        win->setCloseAnswer(CloseAnswer::Save);
        const bool undoBlocked = !win->undoAction()->isEnabled();
        const bool saveBlocked = !win->saveCurrent() && !sysPage->save(&err);
        const bool closeSaveBlocked = !win->closePage(sysPage);
        win->setCloseAnswer(CloseAnswer::Discard);
        const bool closeDiscardOk = win->closePage(sysPage);
        if (!undoBlocked || !saveBlocked || !closeSaveBlocked || !closeDiscardOk) {
            *failure = QStringLiteral("UI-03 注销后只读拦截失效 (undo=%1 save=%2 closeSave=%3 discard=%4)")
                           .arg(undoBlocked)
                           .arg(saveBlocked)
                           .arg(closeSaveBlocked)
                           .arg(closeDiscardOk);
            return false;
        }
        const int sysRow =
            app.store()->findRow(QStringLiteral("SYSINFOTABLE"), QStringLiteral("ID"), QStringLiteral("1"));
        if (app.store()->cell(QStringLiteral("SYSINFOTABLE"), sysRow, QStringLiteral("PROJECTNAME")) ==
            QLatin1String("越权保存拦截测试")) {
            *failure = QStringLiteral("UI-03 注销后仍将未保存修改写回 StudioStore");
            return false;
        }
    }
    return true;
}

}  // namespace

int runStudioDbSelfCheck(const QString &driverPath, const QString &schemaPath) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        return failWith(QStringLiteral("无法建临时目录"));
    }
    const QString dbPath = dir.filePath(QStringLiteral("studio.db"));
    const QString iniPath = dir.filePath(QStringLiteral("studio.ini"));
    QFile ini(iniPath);
    if (!ini.open(QIODevice::WriteOnly)) {
        return failWith(QStringLiteral("无法写入临时配置"));
    }
    ini.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                  .arg(driverPath, dbPath)
                  .toUtf8());
    ini.close();

    QString error;
    {
        arp::db::Database builder;
        int statements = 0;
        if (!builder.loadFromIni(iniPath, &error) || !builder.open(&error) ||
            !builder.execScript(schemaPath, &statements, &error)) {
            return failWith(QStringLiteral("建库失败: ") + error);
        }
        builder.close();
    }
    QString failure;
    if (!checkStore(iniPath, &failure) || !checkOfflineBay(iniPath, &failure) ||
        !checkBuffer(iniPath, &failure) || !checkPictureVersions(iniPath, &failure) ||
        !checkTemplateStore(iniPath, &failure) || !checkIcdImport(iniPath, &failure) ||
        !checkSampleDatabaseBootstrap(&failure) ||
        !checkDatabaseSwitchSession(driverPath, schemaPath, &failure) ||
        !checkPhase4StudioFixes(iniPath, &failure)) {
        return failWith(failure);
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("DB_SELF_CHECK_OK\n");
    return 0;
}

}  // namespace studio
}  // namespace arp
