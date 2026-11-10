#include "draw_repository.h"
#include "memory_session.h"
#include "sample_seed.h"
#include "arp/symbols/symbol_kind.h"
#include "sig_type.h"

#include <cstdio>
#include <string>

namespace {

int fail(const std::string& message) {
    std::fprintf(stderr, "失败 %s\n", message.c_str());
    return 1;
}

const draw::PictureRow* find_picture(const draw::DrawRepository& repo, int picId) {
    return repo.picture(picId);
}

bool trace_has(const std::vector<draw::ExecTrace>& trace, const char* fragment) {
    for (size_t i = 0; i < trace.size(); ++i) {
        if (trace[i].statement.find(fragment) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}

int main() {
    std::string error;
    if (!draw::attributes_match_schema(&error)) {
        return fail(error);
    }
    arp_db::MemorySession session;
    if (!draw::seed_sample(session, &error)) {
        return fail(error);
    }
    draw::DrawRepository repo(session);
    if (!repo.reload(&error)) {
        return fail(error);
    }
    if (repo.pictures().size() != 2) {
        return fail("画面数量不对");
    }
    if (repo.symbols().size() != 30) {
        return fail("图元数量不对");
    }
    const draw::SymbolRow* remoteLocal = repo.symbol(arp::symbols::SymbolKindRemoteLocal);
    const draw::SymbolRow* netStatus = repo.symbol(arp::symbols::SymbolKindNetStatus);
    const draw::SymbolRow* analog = repo.symbol(arp::symbols::SymbolKindAnalogDisplay);
    const draw::SymbolRow* control = repo.symbol(arp::symbols::SymbolKindRemoteControl);
    const draw::SymbolRow* setpoint = repo.symbol(arp::symbols::SymbolKindSetpoint);
    if (!remoteLocal || remoteLocal->graName != "远方就地" || remoteLocal->graType != 0 ||
        remoteLocal->grpId != arp::symbols::kGrpRunStatus) {
        return fail("缺少远方就地");
    }
    if (!netStatus || netStatus->graName != "网络状态" || netStatus->graType != 0 ||
        netStatus->grpId != arp::symbols::kGrpRunStatus) {
        return fail("缺少网络状态");
    }
    if (!analog || analog->graName != "遥测显示" || analog->graType != 0 || analog->grpId != arp::symbols::kGrpFourRemote ||
        !control || control->graName != "遥控" || control->graType != 0 || control->grpId != arp::symbols::kGrpFourRemote ||
        !setpoint || setpoint->graName != "遥调" || setpoint->graType != 0 ||
        setpoint->grpId != arp::symbols::kGrpFourRemote) {
        return fail("缺少四遥显示图元");
    }
    const char* required[] = {"断路器", "隔离开关", "接地刀闸", "双绕组变压器", "三绕组变压器", "母线",
                              "电流互感器", "电压互感器", "避雷器", "电容器", "电抗器", "发电机",
                              "光伏", "风电", "储能", "逆变器", "SVG", "箱变"};
    for (size_t i = 0; i < sizeof(required) / sizeof(required[0]); ++i) {
        bool found = false;
        for (size_t s = 0; s < repo.symbols().size(); ++s) {
            if (repo.symbols()[s].graName == required[i] && repo.symbols()[s].graType == static_cast<int>(i + 1)) {
                found = true;
                break;
            }
        }
        if (!found) {
            return fail(std::string("缺少标准图元 ") + required[i]);
        }
    }
    const int addedIds[] = {arp::symbols::SymbolKindDcPanel, arp::symbols::SymbolKindFeeder, arp::symbols::SymbolKindBayDoor, arp::symbols::SymbolKindGroundWire,
                            arp::symbols::SymbolKindStationTransformer, arp::symbols::SymbolKindGroundingTransformer, arp::symbols::SymbolKindOltcTransformer};
    const char* addedNames[] = {"直流屏", "馈线", "网门", "地线", "站用变", "接地变", "有载调压"};
    const char* addedRemarks[] = {"一次设备", "一次设备", "开/闭", "与接地刀闸分开", "绕组数为 2", "绕组数为 2",
                                  "绕组数为 2"};
    for (size_t i = 0; i < sizeof(addedIds) / sizeof(addedIds[0]); ++i) {
        const draw::SymbolRow* symbol = repo.symbol(addedIds[i]);
        if (!symbol || symbol->graId != addedIds[i] || symbol->graName != addedNames[i] ||
            symbol->graType != symbol->graId || symbol->grpId != 1 || symbol->remark != addedRemarks[i]) {
            return fail(std::string("缺少一次图元 ") + addedNames[i]);
        }
    }

    const draw::PictureRow* picture = find_picture(repo, 1);
    if (!picture || picture->elements.size() != 12) {
        return fail("一次画面图元数量不对");
    }
    draw::SaveRequest request;
    request.picId = picture->picId;
    request.remark = "样例画面-已改";
    request.scenePicType = picture->scenePicType;
    request.picVersion = picture->picVersion;
    request.elements = picture->elements;
    bool rebound = false;
    for (size_t i = 0; i < request.elements.size(); ++i) {
        if (request.elements[i].signalId == 201) {
            request.elements[i].signalId = 202;
            request.elements[i].x = request.elements[i].x + 20;
            rebound = true;
        }
    }
    if (!rebound) {
        return fail("没有找到断路器绑定");
    }
    draw::PointUpdate update;
    update.sigType = draw::SigYc;
    update.signalId = 101;
    draw::FieldValue scale;
    scale.column = "SCALE";
    scale.value = "2.5";
    scale.text = false;
    update.fields.push_back(scale);
    request.points.push_back(update);

    draw::SaveResult saved;
    if (!repo.save(request, &saved) || !saved.ok || !saved.changed) {
        return fail(saved.error.empty() ? "保存失败" : saved.error);
    }
    if (saved.version.modifyFlag != 1 || saved.version.modifyResult != 0 || saved.version.dbVersion.empty()) {
        return fail("版本通道没有更新");
    }
    if (saved.version.dbVersion == "2026-11-09 00:00:00") {
        return fail("库版本没有前进");
    }
    if (!trace_has(saved.trace, "UPDATE PICFILEINFO") || !trace_has(saved.trace, "HEXTORAW") ||
        !trace_has(saved.trace, "UPDATE PICENGINEERINFO") || !trace_has(saved.trace, "UPDATE SCENEFILEINFO") ||
        !trace_has(saved.trace, "UPDATE RTANALOG") || !trace_has(saved.trace, "UPDATE DBMODIFYVERSION") ||
        !trace_has(saved.trace, "MODIFYFLAG = 1") || !trace_has(saved.trace, "MODIFYRESULT = 0")) {
        return fail("写回语句不完整");
    }
    const std::string versionStamp = saved.version.dbVersion;

    picture = find_picture(repo, 1);
    if (!picture || picture->remark != "样例画面-已改") {
        return fail("画面备注没有写回");
    }
    bool saw = false;
    for (size_t i = 0; i < picture->elements.size(); ++i) {
        if (picture->elements[i].graId == arp::symbols::SymbolKindBreaker) {
            if (picture->elements[i].signalId != 202) {
                return fail("图元绑定没有写回");
            }
            saw = true;
        }
    }
    if (!saw) {
        return fail("断路器图元丢失");
    }
    const draw::PointRow* point = repo.point(draw::SigYc, 101);
    if (!point || point->fields.at("SCALE") != "2.5") {
        return fail("系数没有写回 RTANALOG");
    }

    arp_db::ExecResult file = session.exec("SELECT PICCONTENT, QTCONTENT FROM PICFILEINFO WHERE PICID = 1");
    arp_db::ExecResult engineer = session.exec("SELECT PICCONTENT FROM PICENGINEERINFO WHERE PICID = 1");
    if (file.code != 0 || file.rows.size() != 1 || engineer.code != 0 || engineer.rows.size() != 1) {
        return fail("画面内容读回失败");
    }
    if (file.rows[0][0] != file.rows[0][1]) {
        return fail("PICCONTENT 和 QTCONTENT 不一致");
    }
    if (engineer.rows[0][0] != file.rows[0][0] || engineer.rows[0][0].find("ELEM|3|1|2|202|") == std::string::npos) {
        return fail("工程画面没有同一份图元内容");
    }

    draw::SaveResult again;
    request.elements = picture->elements;
    request.remark = picture->remark;
    if (!repo.save(request, &again) || !again.ok || again.changed) {
        return fail("重复保存不应再写版本通道");
    }
    if (again.version.dbVersion != versionStamp) {
        return fail("未改动时版本被推进");
    }

    arp_db::ExecResult badColumn = session.exec("UPDATE RTANALOG SET NOT_A_COLUMN = 1 WHERE YCSIGNALID = 101");
    if (badColumn.code == 0) {
        return fail("接受了不存在的列");
    }
    arp_db::ExecResult badTable = session.exec("UPDATE DRAW_ELEM SET GRAID = 1");
    if (badTable.code == 0) {
        return fail("接受了新图形表");
    }
    arp_db::ExecResult missing = session.exec("INSERT INTO DBMODIFYVERSION (MODIFYFLAG) VALUES (1)");
    if (missing.code == 0) {
        return fail("接受了缺少主键的版本行");
    }
    arp_db::ExecResult version = session.exec("SELECT MODIFYFLAG, MODIFYRESULT FROM DBMODIFYVERSION WHERE ID = 1");
    if (version.code != 0 || version.rows.size() != 1 || version.rows[0][0] != "1" || version.rows[0][1] != "0") {
        return fail("版本通道结果被破坏");
    }

    const draw::PictureRow* energy = find_picture(repo, 2);
    if (!energy) {
        return fail("缺少新能源画面");
    }
    int mask = 0;
    for (size_t i = 0; i < energy->elements.size(); ++i) {
        const draw::SymbolRow* symbol = repo.symbol(energy->elements[i].graId);
        if (!symbol) {
            return fail("新能源图元不在 SYMBOLFILEINFO");
        }
        if (symbol->graType >= arp::symbols::SymbolKindPhotovoltaic && symbol->graType <= arp::symbols::SymbolKindBoxTransformer) {
            mask |= 1 << (symbol->graType - arp::symbols::SymbolKindPhotovoltaic);
        }
    }
    if (mask != 0x3f) {
        return fail("新能源画面没有齐光伏、风电、储能、逆变器、SVG、箱变");
    }

    std::printf("通过\n");
    return 0;
}
