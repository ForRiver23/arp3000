#include "sample_seed.h"

#include "draw_repository.h"
#include "draw_schema.h"
#include "sql_text.h"
#include "arp/symbols/symbol_kind.h"
#include "sig_type.h"

#include <map>
#include <sstream>

namespace draw {

namespace {

const char* kStamp = "2026-11-09 00:00:00";

bool exec_ok(arp_db::Session& session, const std::string& sql, std::string* error) {
    arp_db::ExecResult result = session.exec(sql);
    if (result.code != 0) {
        if (error) {
            *error = result.message.empty() ? "样例写入失败" : result.message;
        }
        return false;
    }
    return true;
}

bool insert_row(arp_db::Session& session, const char* table, std::map<std::string, std::string> values,
                std::string* error) {
    const TableDef* def = find_table(table);
    if (!def) {
        if (error) {
            *error = "样例表不存在";
        }
        return false;
    }
    for (int i = 0; i < def->columnCount; ++i) {
        const ColumnDef& column = def->columns[i];
        if (values.find(column.name) != values.end() || !column.notNull) {
            continue;
        }
        if (column.kind == ColNumber) {
            values[column.name] = "0";
        } else if (column.kind == ColDate) {
            values[column.name] = sql_date(kStamp);
        } else {
            if (error) {
                *error = std::string("样例缺少必填文本: ") + column.name;
            }
            return false;
        }
    }
    std::ostringstream columns;
    std::ostringstream literals;
    bool first = true;
    for (int i = 0; i < def->columnCount; ++i) {
        std::map<std::string, std::string>::const_iterator found = values.find(def->columns[i].name);
        if (found == values.end()) {
            continue;
        }
        if (!first) {
            columns << ", ";
            literals << ", ";
        }
        first = false;
        columns << found->first;
        literals << found->second;
    }
    std::ostringstream sql;
    sql << "INSERT INTO " << table << " (" << columns.str() << ") VALUES (" << literals.str() << ")";
    return exec_ok(session, sql.str(), error);
}

void put_num(std::map<std::string, std::string>* values, const char* column, int number) {
    std::ostringstream text;
    text << number;
    (*values)[column] = text.str();
}

void put_text(std::map<std::string, std::string>* values, const char* column, const char* text) {
    (*values)[column] = sql_quote(text);
}

ElementBind elem(int id, int graId, int sigType, int signalId, int x, int y) {
    ElementBind element;
    element.elemId = id;
    element.graId = graId;
    element.sigType = sigType;
    element.signalId = signalId;
    element.x = x;
    element.y = y;
    return element;
}

bool insert_symbol(arp_db::Session& session, int id, int type, int group, const char* name, const char* remark,
                   std::string* error) {
    std::map<std::string, std::string> values;
    put_num(&values, "GRAID", id);
    put_text(&values, "GRANAME", name);
    put_text(&values, "REMARK", remark);
    put_num(&values, "FILEID", 0);
    put_num(&values, "GRATYPE", type);
    put_num(&values, "GRPID", group);
    return insert_row(session, "SYMBOLFILEINFO", values, error);
}

bool insert_picture(arp_db::Session& session, int picId, const char* name, int picType,
                    const std::vector<ElementBind>& elements, std::string* error) {
    std::string blob = sql_hex_blob(encode_elements(elements));
    std::map<std::string, std::string> scene;
    put_num(&scene, "PICID", picId);
    put_text(&scene, "PICNAME", name);
    put_text(&scene, "REMARK", name);
    put_num(&scene, "FILEID", 0);
    put_num(&scene, "PICTYPE", picType);
    put_num(&scene, "SITEID", 1);
    if (!insert_row(session, "SCENEFILEINFO", scene, error)) {
        return false;
    }
    std::map<std::string, std::string> file;
    put_num(&file, "PICID", picId);
    put_text(&file, "PICFILENAME", name);
    put_text(&file, "PICVERSIONINFO", "1");
    file["LASTSAVETIME"] = sql_date(kStamp);
    file["PICCONTENT"] = blob;
    put_num(&file, "SITEID", 1);
    put_num(&file, "PICTYPE", picType);
    file["QTCONTENT"] = blob;
    if (!insert_row(session, "PICFILEINFO", file, error)) {
        return false;
    }
    std::map<std::string, std::string> engineer;
    put_num(&engineer, "PICID", picId);
    put_text(&engineer, "PICFILENAME", name);
    put_text(&engineer, "PICVERSIONINFO", "1");
    put_text(&engineer, "LASTSAVETIME", kStamp);
    engineer["PICCONTENT"] = blob;
    return insert_row(session, "PICENGINEERINFO", engineer, error);
}

}

bool seed_sample(arp_db::Session& session, std::string* error) {
    arp_db::ExecResult existing = session.exec("SELECT PICID FROM SCENEFILEINFO");
    if (existing.code != 0) {
        if (error) {
            *error = existing.message;
        }
        return false;
    }
    if (!existing.rows.empty()) {
        return true;
    }

    const int primary = 1;
    const int energy = 2;
    if (!insert_symbol(session, arp::symbols::SymbolKindBreaker, arp::symbols::SymbolKindBreaker, primary, "断路器", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindDisconnector, arp::symbols::SymbolKindDisconnector, primary, "隔离开关", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindEarthingSwitch, arp::symbols::SymbolKindEarthingSwitch, primary, "接地刀闸", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindTransformer2, arp::symbols::SymbolKindTransformer2, primary, "双绕组变压器", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindTransformer3, arp::symbols::SymbolKindTransformer3, primary, "三绕组变压器", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindBusbar, arp::symbols::SymbolKindBusbar, primary, "母线", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindCurrentTransformer, arp::symbols::SymbolKindCurrentTransformer, primary, "电流互感器", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindVoltageTransformer, arp::symbols::SymbolKindVoltageTransformer, primary, "电压互感器", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindArrester, arp::symbols::SymbolKindArrester, primary, "避雷器", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindCapacitor, arp::symbols::SymbolKindCapacitor, primary, "电容器", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindReactor, arp::symbols::SymbolKindReactor, primary, "电抗器", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindGenerator, arp::symbols::SymbolKindGenerator, primary, "发电机", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindPhotovoltaic, arp::symbols::SymbolKindPhotovoltaic, energy, "光伏", "光伏方阵", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindWind, arp::symbols::SymbolKindWind, energy, "风电", "风力发电机", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindStorage, arp::symbols::SymbolKindStorage, energy, "储能", "储能电池", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindInverter, arp::symbols::SymbolKindInverter, energy, "逆变器", "直交变换", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindSvg, arp::symbols::SymbolKindSvg, energy, "SVG", "静止无功发生器", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindBoxTransformer, arp::symbols::SymbolKindBoxTransformer, energy, "箱变", "箱式变压器", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindRemoteLocal, 0, arp::symbols::kGrpRunStatus, "远方就地", "远方/就地", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindNetStatus, 0, arp::symbols::kGrpRunStatus, "网络状态", "断线/正常", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindAnalogDisplay, 0, arp::symbols::kGrpFourRemote, "遥测显示", "实时值、单位和品质", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindRemoteControl, 0, arp::symbols::kGrpFourRemote, "遥控", "合/分，仅形状与绑定，不执行", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindSetpoint, 0, arp::symbols::kGrpFourRemote, "遥调", "设定/升/降", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindDcPanel, arp::symbols::SymbolKindDcPanel, primary, "直流屏", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindFeeder, arp::symbols::SymbolKindFeeder, primary, "馈线", "一次设备", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindBayDoor, arp::symbols::SymbolKindBayDoor, primary, "网门", "开/闭", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindGroundWire, arp::symbols::SymbolKindGroundWire, primary, "地线", "与接地刀闸分开", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindStationTransformer, arp::symbols::SymbolKindStationTransformer, primary, "站用变", "绕组数为 2", error) ||
        !insert_symbol(session, arp::symbols::SymbolKindGroundingTransformer, arp::symbols::SymbolKindGroundingTransformer, primary, "接地变", "绕组数为 2",
                       error) ||
        !insert_symbol(session, arp::symbols::SymbolKindOltcTransformer, arp::symbols::SymbolKindOltcTransformer, primary, "有载调压", "绕组数为 2", error)) {
        return false;
    }

    std::map<std::string, std::string> yc;
    put_num(&yc, "YCSIGNALID", 101);
    put_text(&yc, "YCSIGNALNAME", "测点-电压");
    put_num(&yc, "SITEID", 1);
    put_num(&yc, "BAYID", 1);
    put_num(&yc, "POINTID", 1001);
    put_num(&yc, "SCALE", 1);
    put_num(&yc, "ALARMTOP", 110);
    put_num(&yc, "ALARMBOTTOM", 90);
    put_num(&yc, "ALARMFLASHFLAG", 0);
    put_num(&yc, "TIMESPARA", 1);
    put_num(&yc, "ADDPARA", 0);
    put_num(&yc, "SCOPE", 220);
    put_text(&yc, "YCPROPERTYNAME", "电压");
    put_num(&yc, "LINKCTRLID", 301);
    put_num(&yc, "LINKYSID", 401);
    if (!insert_row(session, "RTANALOG", yc, error)) {
        return false;
    }
    yc.clear();
    put_num(&yc, "YCSIGNALID", 102);
    put_text(&yc, "YCSIGNALNAME", "测点-电流");
    put_num(&yc, "SITEID", 1);
    put_num(&yc, "BAYID", 1);
    put_num(&yc, "POINTID", 1002);
    put_num(&yc, "SCALE", 10);
    put_num(&yc, "ALARMTOP", 100);
    put_num(&yc, "ALARMBOTTOM", 0);
    put_num(&yc, "ALARMFLASHFLAG", 0);
    put_num(&yc, "TIMESPARA", 1);
    put_num(&yc, "ADDPARA", 0);
    put_num(&yc, "SCOPE", 100);
    put_text(&yc, "YCPROPERTYNAME", "电流");
    put_num(&yc, "LINKCTRLID", 0);
    put_num(&yc, "LINKYSID", 0);
    if (!insert_row(session, "RTANALOG", yc, error)) {
        return false;
    }

    std::map<std::string, std::string> yx;
    put_num(&yx, "YXSIGNALID", 201);
    put_text(&yx, "YXSIGNALNAME", "测点-位置");
    put_num(&yx, "SITEID", 1);
    put_num(&yx, "BAYID", 1);
    put_num(&yx, "POINTID", 2001);
    put_num(&yx, "ALARMFLAGOPEN", 1);
    put_num(&yx, "ALARMFLAGCLOSE", 1);
    put_num(&yx, "LINKCTRLID", 301);
    put_num(&yx, "ALWAYSONOFF", 0);
    put_num(&yx, "CLOSEPOINTID", 2001);
    put_num(&yx, "OPENPOINTID", 2002);
    if (!insert_row(session, "RTDIGITAL", yx, error)) {
        return false;
    }
    yx.clear();
    put_num(&yx, "YXSIGNALID", 202);
    put_text(&yx, "YXSIGNALNAME", "测点-状态");
    put_num(&yx, "SITEID", 1);
    put_num(&yx, "BAYID", 1);
    put_num(&yx, "POINTID", 2002);
    put_num(&yx, "ALARMFLAGOPEN", 1);
    put_num(&yx, "ALARMFLAGCLOSE", 0);
    put_num(&yx, "LINKCTRLID", 0);
    put_num(&yx, "ALWAYSONOFF", 0);
    put_num(&yx, "CLOSEPOINTID", 2003);
    put_num(&yx, "OPENPOINTID", 2004);
    if (!insert_row(session, "RTDIGITAL", yx, error)) {
        return false;
    }

    std::map<std::string, std::string> yk;
    put_num(&yk, "CTRLSIGNALID", 301);
    put_text(&yk, "CTRLSIGNALNAME", "测点-开关");
    put_num(&yk, "SITEID", 1);
    put_num(&yk, "BAYID", 1);
    put_num(&yk, "CLOSEPOINTID", 3001);
    put_num(&yk, "TRIPPOINTID", 3002);
    put_num(&yk, "STOPPOINTID", 3003);
    put_num(&yk, "SETTINGVALUE", 0);
    put_num(&yk, "CONTROLTYPE", 0);
    put_num(&yk, "NEEDCHECKSTATE", 1);
    put_num(&yk, "OPERTYPE", 0);
    if (!insert_row(session, "RTCONTROL", yk, error)) {
        return false;
    }

    std::map<std::string, std::string> ys;
    put_num(&ys, "YSSIGNALID", 401);
    put_text(&ys, "YSSIGNALNAME", "测点-设定");
    put_num(&ys, "SITEID", 1);
    put_num(&ys, "BAYID", 1);
    put_num(&ys, "POINTID", 4001);
    put_num(&ys, "NEEDCHECKVALUE", 0);
    put_num(&ys, "SEQINNODE", 1);
    put_num(&ys, "CHANNELTYPE", 0);
    if (!insert_row(session, "ARPSET", ys, error)) {
        return false;
    }
    ys.clear();
    put_num(&ys, "YSSIGNALID", 402);
    put_text(&ys, "YSSIGNALNAME", "测点-无功");
    put_num(&ys, "SITEID", 1);
    put_num(&ys, "BAYID", 1);
    put_num(&ys, "POINTID", 4002);
    put_num(&ys, "NEEDCHECKVALUE", 1);
    put_num(&ys, "SEQINNODE", 2);
    put_num(&ys, "CHANNELTYPE", 0);
    if (!insert_row(session, "ARPSET", ys, error)) {
        return false;
    }

    std::vector<ElementBind> primaryBay;
    primaryBay.push_back(elem(1, arp::symbols::SymbolKindBusbar, SigNone, 0, 500, 70));
    primaryBay.push_back(elem(2, arp::symbols::SymbolKindDisconnector, SigNone, 0, 150, 230));
    primaryBay.push_back(elem(3, arp::symbols::SymbolKindBreaker, SigYx, 201, 150, 450));
    primaryBay.push_back(elem(4, arp::symbols::SymbolKindEarthingSwitch, SigNone, 0, 150, 690));
    primaryBay.push_back(elem(5, arp::symbols::SymbolKindCurrentTransformer, SigYc, 101, 380, 250));
    primaryBay.push_back(elem(6, arp::symbols::SymbolKindVoltageTransformer, SigNone, 0, 380, 520));
    primaryBay.push_back(elem(7, arp::symbols::SymbolKindTransformer2, SigNone, 0, 620, 250));
    primaryBay.push_back(elem(8, arp::symbols::SymbolKindTransformer3, SigNone, 0, 620, 520));
    primaryBay.push_back(elem(9, arp::symbols::SymbolKindGenerator, SigNone, 0, 620, 790));
    primaryBay.push_back(elem(10, arp::symbols::SymbolKindArrester, SigNone, 0, 860, 230));
    primaryBay.push_back(elem(11, arp::symbols::SymbolKindCapacitor, SigNone, 0, 860, 450));
    primaryBay.push_back(elem(12, arp::symbols::SymbolKindReactor, SigNone, 0, 860, 690));
    if (!insert_picture(session, 1, "样例画面", 1, primaryBay, error)) {
        return false;
    }

    std::vector<ElementBind> energyBay;
    energyBay.push_back(elem(1, arp::symbols::SymbolKindBusbar, SigNone, 0, 500, 80));
    energyBay.push_back(elem(2, arp::symbols::SymbolKindPhotovoltaic, SigYc, 102, 200, 320));
    energyBay.push_back(elem(3, arp::symbols::SymbolKindInverter, SigYk, 301, 200, 680));
    energyBay.push_back(elem(4, arp::symbols::SymbolKindWind, SigYx, 202, 500, 320));
    energyBay.push_back(elem(5, arp::symbols::SymbolKindStorage, SigYs, 401, 500, 700));
    energyBay.push_back(elem(6, arp::symbols::SymbolKindSvg, SigYs, 402, 800, 320));
    energyBay.push_back(elem(7, arp::symbols::SymbolKindBoxTransformer, SigNone, 0, 800, 700));
    if (!insert_picture(session, 2, "样例画面二", 2, energyBay, error)) {
        return false;
    }

    std::map<std::string, std::string> version;
    put_num(&version, "ID", 1);
    put_num(&version, "MODIFYFLAG", 0);
    version["DBVERSION"] = sql_date(kStamp);
    put_num(&version, "MODIFYRESULT", 0);
    return insert_row(session, "DBMODIFYVERSION", version, error);
}

}
