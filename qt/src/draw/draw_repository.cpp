#include "draw_repository.h"

#include "draw_schema.h"
#include "sql_text.h"
#include "arp/symbols/symbol_kind.h"
#include "sig_type.h"

#include <cstdlib>
#include <sstream>

namespace draw {

namespace {

struct SigBinding {
    int sigType;
    const char* table;
    const char* pk;
    const char* nameColumn;
    const char* pointColumn;
};

const SigBinding kBindings[] = {
    {SigYc, "RTANALOG", "YCSIGNALID", "YCSIGNALNAME", "POINTID"},
    {SigYx, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", "POINTID"},
    {SigYk, "RTCONTROL", "CTRLSIGNALID", "CTRLSIGNALNAME", "CLOSEPOINTID"},
    {SigYs, "ARPSET", "YSSIGNALID", "YSSIGNALNAME", "POINTID"}
};

const AttrDef kYcAttrs[] = {
    {"YCSIGNALNAME", "测点名称", 1},
    {"POINTID", "点号", 0},
    {"SCALE", "系数", 0},
    {"ALARMTOP", "上限", 0},
    {"ALARMBOTTOM", "下限", 0},
    {"ALARMFLASHFLAG", "告警闪烁", 0},
    {"TIMESPARA", "乘系数", 0},
    {"ADDPARA", "加系数", 0},
    {"SCOPE", "量程", 0},
    {"YCPROPERTYNAME", "属性名", 1},
    {"LINKCTRLID", "关联遥控", 0},
    {"LINKYSID", "关联遥设", 0},
    {0, 0, 0}
};

const AttrDef kYxAttrs[] = {
    {"YXSIGNALNAME", "测点名称", 1},
    {"POINTID", "点号", 0},
    {"ALARMFLAGOPEN", "分告警", 0},
    {"ALARMFLAGCLOSE", "合告警", 0},
    {"LINKCTRLID", "关联遥控", 0},
    {"ALWAYSONOFF", "常合常分", 0},
    {"CLOSEPOINTID", "合点号", 0},
    {"OPENPOINTID", "分点号", 0},
    {0, 0, 0}
};

const AttrDef kYkAttrs[] = {
    {"CTRLSIGNALNAME", "测点名称", 1},
    {"CLOSEPOINTID", "合点号", 0},
    {"TRIPPOINTID", "分点号", 0},
    {"STOPPOINTID", "停点号", 0},
    {"SETTINGVALUE", "设定值", 0},
    {"CONTROLTYPE", "控制类型", 0},
    {"NEEDCHECKSTATE", "检状态", 0},
    {"OPERTYPE", "操作类型", 0},
    {0, 0, 0}
};

const AttrDef kYsAttrs[] = {
    {"YSSIGNALNAME", "测点名称", 1},
    {"POINTID", "点号", 0},
    {"NEEDCHECKVALUE", "核对值", 0},
    {"SEQINNODE", "节点序号", 0},
    {"CHANNELTYPE", "通道类型", 0},
    {0, 0, 0}
};

const SigBinding* binding_for(int sigType) {
    for (size_t i = 0; i < sizeof(kBindings) / sizeof(kBindings[0]); ++i) {
        if (kBindings[i].sigType == sigType) {
            return &kBindings[i];
        }
    }
    return 0;
}

int column_of(const arp_db::ExecResult& result, const char* name) {
    for (size_t i = 0; i < result.columns.size(); ++i) {
        if (result.columns[i] == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool to_int(const std::string& text, int* out) {
    if (text.empty() || !out) {
        return false;
    }
    char* end = 0;
    long value = std::strtol(text.c_str(), &end, 10);
    if (!end || *end != '\0') {
        return false;
    }
    *out = static_cast<int>(value);
    return true;
}

std::string cell_at(const arp_db::ExecResult& result, int row, const char* name, bool* ok) {
    int index = column_of(result, name);
    if (index < 0 || row < 0 || row >= static_cast<int>(result.rows.size())) {
        if (ok) {
            *ok = false;
        }
        return std::string();
    }
    if (ok) {
        *ok = true;
    }
    return result.rows[row][index];
}

bool run_exec(arp_db::Session& session, const std::string& sql, std::vector<ExecTrace>* trace, std::string* error) {
    arp_db::ExecResult result = session.exec(sql);
    ExecTrace step;
    step.statement = sql;
    step.code = result.code;
    step.affected = result.affected;
    step.message = result.message;
    trace->push_back(step);
    if (result.code != 0) {
        *error = result.message.empty() ? "写回失败" : result.message;
        return false;
    }
    if (result.affected < 1) {
        *error = "写回未命中行";
        return false;
    }
    return true;
}

class VersionChannel {
public:
    explicit VersionChannel(arp_db::Session& session) : session_(session) {}

    arp_db::ExecResult exec(const std::string& statement) {
        return session_.exec(statement);
    }

    arp_db::ExecResult publish(int id, int modifyFlag, int modifyResult, const std::string& stamp, bool insertRow) {
        std::ostringstream sql;
        if (insertRow) {
            sql << "INSERT INTO DBMODIFYVERSION (ID, MODIFYFLAG, DBVERSION, MODIFYRESULT) VALUES ("
                << id << ", " << modifyFlag << ", " << sql_date(stamp) << ", " << modifyResult << ")";
        } else {
            sql << "UPDATE DBMODIFYVERSION SET MODIFYFLAG = " << modifyFlag
                << ", DBVERSION = " << sql_date(stamp)
                << ", MODIFYRESULT = " << modifyResult
                << " WHERE ID = " << id;
        }
        return exec(sql.str());
    }

private:
    arp_db::Session& session_;
};

bool same_element(const ElementBind& left, const ElementBind& right) {
    return left.elemId == right.elemId && left.graId == right.graId && left.sigType == right.sigType &&
           left.signalId == right.signalId && left.x == right.x && left.y == right.y;
}

bool split_pipe(const std::string& line, std::vector<std::string>* parts) {
    parts->clear();
    std::string current;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '|') {
            parts->push_back(current);
            current.clear();
        } else if (line[i] != '\r') {
            current.push_back(line[i]);
        }
    }
    parts->push_back(current);
    return true;
}

}

std::string encode_elements(const std::vector<ElementBind>& elements) {
    std::ostringstream out;
    out << "ARP_DRAW_QT|1\n";
    for (size_t i = 0; i < elements.size(); ++i) {
        const ElementBind& element = elements[i];
        out << "ELEM|" << element.elemId << "|" << element.graId << "|" << element.sigType << "|"
            << element.signalId << "|" << element.x << "|" << element.y << "\n";
    }
    return out.str();
}

bool decode_elements(const std::string& text, std::vector<ElementBind>* elements, std::string* error) {
    if (!elements) {
        return false;
    }
    elements->clear();
    std::string line;
    bool header = false;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '\n') {
            if (!line.empty() && line[line.size() - 1] == '\r') {
                line.erase(line.size() - 1);
            }
            if (!line.empty()) {
                std::vector<std::string> parts;
                split_pipe(line, &parts);
                if (!header) {
                    if (parts.size() != 2 || parts[0] != "ARP_DRAW_QT" || parts[1] != "1") {
                        if (error) {
                            *error = "画面内容头无法识别";
                        }
                        return false;
                    }
                    header = true;
                } else if (parts.size() != 7 || parts[0] != "ELEM") {
                    if (error) {
                        *error = "画面图元内容无法识别";
                    }
                    return false;
                } else {
                    ElementBind element;
                    if (!to_int(parts[1], &element.elemId) || !to_int(parts[2], &element.graId) ||
                        !to_int(parts[3], &element.sigType) || !to_int(parts[4], &element.signalId) ||
                        !to_int(parts[5], &element.x) || !to_int(parts[6], &element.y)) {
                        if (error) {
                            *error = "画面图元数字无法识别";
                        }
                        return false;
                    }
                    elements->push_back(element);
                }
            }
            line.clear();
        } else {
            line.push_back(text[i]);
        }
    }
    if (!header) {
        if (error) {
            *error = "画面内容为空";
        }
        return false;
    }
    return true;
}

const char* sig_type_name(int sigType) {
    switch (sigType) {
    case SigYc:
        return "遥测";
    case SigYx:
        return "遥信";
    case SigYk:
        return "遥控";
    case SigYs:
        return "遥调";
    default:
        return "不绑定";
    }
}

const AttrDef* attributes_for(int sigType) {
    switch (sigType) {
    case SigYc:
        return kYcAttrs;
    case SigYx:
        return kYxAttrs;
    case SigYk:
        return kYkAttrs;
    case SigYs:
        return kYsAttrs;
    default:
        return 0;
    }
}

bool attributes_match_schema(std::string* error) {
    for (size_t i = 0; i < sizeof(kBindings) / sizeof(kBindings[0]); ++i) {
        const TableDef* table = find_table(kBindings[i].table);
        if (!table) {
            if (error) {
                *error = "点表不在已有结构中";
            }
            return false;
        }
        if (!find_column(table, kBindings[i].pk) || !find_column(table, kBindings[i].nameColumn) ||
            !find_column(table, kBindings[i].pointColumn)) {
            if (error) {
                *error = "点表主键或点号列不存在";
            }
            return false;
        }
        const AttrDef* attrs = attributes_for(kBindings[i].sigType);
        for (int a = 0; attrs[a].column; ++a) {
            const ColumnDef* column = find_column(table, attrs[a].column);
            if (!column) {
                if (error) {
                    *error = std::string("常用属性列不存在: ") + attrs[a].column;
                }
                return false;
            }
            int expect = attrs[a].isText ? ColText : ColNumber;
            if (column->kind != expect) {
                if (error) {
                    *error = std::string("常用属性类型不符: ") + attrs[a].column;
                }
                return false;
            }
        }
    }
    if (!find_table("PICFILEINFO") || !find_table("SCENEFILEINFO") || !find_table("SYMBOLFILEINFO") ||
        !find_table("PICENGINEERINFO") || !find_table("DBMODIFYVERSION")) {
        if (error) {
            *error = "画面表不在已有结构中";
        }
        return false;
    }
    return true;
}

DrawRepository::DrawRepository(arp_db::Session& session) : session_(session) {}

const std::vector<PictureRow>& DrawRepository::pictures() const { return pictures_; }
const std::vector<SymbolRow>& DrawRepository::symbols() const { return symbols_; }
const std::vector<PointRow>& DrawRepository::points() const { return points_; }

const PictureRow* DrawRepository::picture(int picId) const {
    for (size_t i = 0; i < pictures_.size(); ++i) {
        if (pictures_[i].picId == picId) {
            return &pictures_[i];
        }
    }
    return 0;
}

const SymbolRow* DrawRepository::symbol(int graId) const {
    for (size_t i = 0; i < symbols_.size(); ++i) {
        if (symbols_[i].graId == graId) {
            return &symbols_[i];
        }
    }
    return 0;
}

const PointRow* DrawRepository::point(int sigType, int signalId) const {
    for (size_t i = 0; i < points_.size(); ++i) {
        if (points_[i].sigType == sigType && points_[i].signalId == signalId) {
            return &points_[i];
        }
    }
    return 0;
}

const VersionRow& DrawRepository::version() const {
    static VersionRow empty;
    if (versions_.empty()) {
        return empty;
    }
    return versions_[0];
}

bool DrawRepository::reload(std::string* error) {
    pictures_.clear();
    symbols_.clear();
    points_.clear();
    versions_.clear();

    arp_db::ExecResult symbols = session_.exec(
        "SELECT GRAID, GRANAME, REMARK, FILEID, GRATYPE, GRPID FROM SYMBOLFILEINFO");
    if (symbols.code != 0) {
        if (error) {
            *error = symbols.message;
        }
        return false;
    }
    for (size_t i = 0; i < symbols.rows.size(); ++i) {
        bool ok = true;
        SymbolRow row;
        if (!to_int(cell_at(symbols, static_cast<int>(i), "GRAID", &ok), &row.graId) || !ok) {
            if (error) {
                *error = "SYMBOLFILEINFO 缺少 GRAID";
            }
            return false;
        }
        row.graName = cell_at(symbols, static_cast<int>(i), "GRANAME", &ok);
        row.remark = cell_at(symbols, static_cast<int>(i), "REMARK", &ok);
        to_int(cell_at(symbols, static_cast<int>(i), "FILEID", &ok), &row.fileId);
        to_int(cell_at(symbols, static_cast<int>(i), "GRATYPE", &ok), &row.graType);
        to_int(cell_at(symbols, static_cast<int>(i), "GRPID", &ok), &row.grpId);
        symbols_.push_back(row);
    }

    for (size_t b = 0; b < sizeof(kBindings) / sizeof(kBindings[0]); ++b) {
        std::ostringstream sql;
        sql << "SELECT " << kBindings[b].pk;
        const AttrDef* attrs = attributes_for(kBindings[b].sigType);
        for (int a = 0; attrs[a].column; ++a) {
            if (std::string(attrs[a].column) == kBindings[b].pk) {
                continue;
            }
            sql << ", " << attrs[a].column;
        }
        sql << " FROM " << kBindings[b].table;
        arp_db::ExecResult result = session_.exec(sql.str());
        if (result.code != 0) {
            if (error) {
                *error = result.message;
            }
            return false;
        }
        for (size_t r = 0; r < result.rows.size(); ++r) {
            PointRow pointRow;
            pointRow.sigType = kBindings[b].sigType;
            bool ok = true;
            if (!to_int(cell_at(result, static_cast<int>(r), kBindings[b].pk, &ok), &pointRow.signalId)) {
                if (error) {
                    *error = "点表主键无法读取";
                }
                return false;
            }
            pointRow.name = cell_at(result, static_cast<int>(r), kBindings[b].nameColumn, &ok);
            std::string pointText = cell_at(result, static_cast<int>(r), kBindings[b].pointColumn, &ok);
            to_int(pointText, &pointRow.pointId);
            for (size_t c = 0; c < result.columns.size(); ++c) {
                pointRow.fields[result.columns[c]] = result.rows[r][c];
            }
            points_.push_back(pointRow);
        }
    }

    arp_db::ExecResult scenes = session_.exec(
        "SELECT PICID, PICNAME, REMARK, FILEID, PICTYPE, SITEID FROM SCENEFILEINFO");
    arp_db::ExecResult files = session_.exec(
        "SELECT PICID, PICFILENAME, PICVERSIONINFO, LASTSAVETIME, SITEID, PICTYPE, PICCONTENT, QTCONTENT FROM PICFILEINFO");
    arp_db::ExecResult engineers = session_.exec(
        "SELECT PICID, PICFILENAME, PICVERSIONINFO, LASTSAVETIME, PICCONTENT FROM PICENGINEERINFO");
    if (scenes.code != 0 || files.code != 0 || engineers.code != 0) {
        if (error) {
            *error = scenes.code != 0 ? scenes.message : (files.code != 0 ? files.message : engineers.message);
        }
        return false;
    }
    for (size_t i = 0; i < scenes.rows.size(); ++i) {
        PictureRow picture;
        bool ok = true;
        if (!to_int(cell_at(scenes, static_cast<int>(i), "PICID", &ok), &picture.picId)) {
            if (error) {
                *error = "SCENEFILEINFO 缺少 PICID";
            }
            return false;
        }
        picture.picName = cell_at(scenes, static_cast<int>(i), "PICNAME", &ok);
        picture.remark = cell_at(scenes, static_cast<int>(i), "REMARK", &ok);
        to_int(cell_at(scenes, static_cast<int>(i), "FILEID", &ok), &picture.fileId);
        to_int(cell_at(scenes, static_cast<int>(i), "PICTYPE", &ok), &picture.scenePicType);
        to_int(cell_at(scenes, static_cast<int>(i), "SITEID", &ok), &picture.siteId);
        for (size_t f = 0; f < files.rows.size(); ++f) {
            int picId = 0;
            if (!to_int(cell_at(files, static_cast<int>(f), "PICID", &ok), &picId) || picId != picture.picId) {
                continue;
            }
            picture.hasFile = true;
            picture.picFileName = cell_at(files, static_cast<int>(f), "PICFILENAME", &ok);
            picture.picVersion = cell_at(files, static_cast<int>(f), "PICVERSIONINFO", &ok);
            picture.lastSaveTime = cell_at(files, static_cast<int>(f), "LASTSAVETIME", &ok);
            to_int(cell_at(files, static_cast<int>(f), "PICTYPE", &ok), &picture.filePicType);
            std::string body = cell_at(files, static_cast<int>(f), "QTCONTENT", &ok);
            if (body.empty()) {
                body = cell_at(files, static_cast<int>(f), "PICCONTENT", &ok);
            }
            if (!body.empty() && !decode_elements(body, &picture.elements, error)) {
                return false;
            }
            break;
        }
        for (size_t e = 0; e < engineers.rows.size(); ++e) {
            int picId = 0;
            if (!to_int(cell_at(engineers, static_cast<int>(e), "PICID", &ok), &picId) || picId != picture.picId) {
                continue;
            }
            picture.hasEngineer = true;
            picture.engineerFileName = cell_at(engineers, static_cast<int>(e), "PICFILENAME", &ok);
            picture.engineerVersion = cell_at(engineers, static_cast<int>(e), "PICVERSIONINFO", &ok);
            picture.engineerSaveTime = cell_at(engineers, static_cast<int>(e), "LASTSAVETIME", &ok);
            break;
        }
        pictures_.push_back(picture);
    }

    arp_db::ExecResult versions = session_.exec(
        "SELECT ID, MODIFYFLAG, DBVERSION, MODIFYRESULT FROM DBMODIFYVERSION");
    if (versions.code != 0) {
        if (error) {
            *error = versions.message;
        }
        return false;
    }
    for (size_t i = 0; i < versions.rows.size(); ++i) {
        VersionRow row;
        bool ok = true;
        to_int(cell_at(versions, static_cast<int>(i), "ID", &ok), &row.id);
        to_int(cell_at(versions, static_cast<int>(i), "MODIFYFLAG", &ok), &row.modifyFlag);
        row.dbVersion = cell_at(versions, static_cast<int>(i), "DBVERSION", &ok);
        to_int(cell_at(versions, static_cast<int>(i), "MODIFYRESULT", &ok), &row.modifyResult);
        versions_.push_back(row);
    }
    return true;
}

bool DrawRepository::save(const SaveRequest& request, SaveResult* result) {
    if (!result) {
        return false;
    }
    result->ok = false;
    result->changed = false;
    result->trace.clear();
    result->version = version();
    const PictureRow* current = picture(request.picId);
    if (!current) {
        result->error = "画面不在 SCENEFILEINFO";
        return false;
    }
    if (!current->hasFile || !current->hasEngineer) {
        result->error = "画面缺少 PICFILEINFO 或 PICENGINEERINFO";
        return false;
    }
    const ColumnDef* remarkCol = find_column(find_table("SCENEFILEINFO"), "REMARK");
    const ColumnDef* versionCol = find_column(find_table("PICFILEINFO"), "PICVERSIONINFO");
    if ((remarkCol && remarkCol->maxLen > 0 && static_cast<int>(request.remark.size()) > remarkCol->maxLen) ||
        (versionCol && versionCol->maxLen > 0 && static_cast<int>(request.picVersion.size()) > versionCol->maxLen)) {
        result->error = "备注或版本超长";
        return false;
    }
    std::map<int, int> seenIds;
    for (size_t i = 0; i < request.elements.size(); ++i) {
        const ElementBind& element = request.elements[i];
        if (element.elemId <= 0 || seenIds[element.elemId]) {
            result->error = "图元序号重复或无效";
            return false;
        }
        seenIds[element.elemId] = 1;
        if (!symbol(element.graId)) {
            result->error = "图元不在 SYMBOLFILEINFO";
            return false;
        }
        if (element.x < 0 || element.x > 1000 || element.y < 0 || element.y > 1000) {
            result->error = "图元位置超出画面";
            return false;
        }
        if (element.sigType == SigNone) {
            if (element.signalId != 0) {
                result->error = "未绑定图元不能带信号号";
                return false;
            }
        } else if (!binding_for(element.sigType) || !point(element.sigType, element.signalId)) {
            result->error = "绑定的测点不在点表";
            return false;
        }
    }

    bool elementsDiffer = current->elements.size() != request.elements.size();
    if (!elementsDiffer) {
        for (size_t i = 0; i < request.elements.size(); ++i) {
            if (!same_element(current->elements[i], request.elements[i])) {
                elementsDiffer = true;
                break;
            }
        }
    }

    struct Assignment {
        std::string column;
        std::string literal;
    };
    std::vector<std::string> statements;
    for (size_t p = 0; p < request.points.size(); ++p) {
        const PointUpdate& update = request.points[p];
        const SigBinding* binding = binding_for(update.sigType);
        const PointRow* row = point(update.sigType, update.signalId);
        const AttrDef* attrs = attributes_for(update.sigType);
        if (!binding || !row || !attrs) {
            result->error = "点表更新目标不存在";
            return false;
        }
        const TableDef* table = find_table(binding->table);
        std::vector<Assignment> sets;
        for (size_t f = 0; f < update.fields.size(); ++f) {
            const FieldValue& field = update.fields[f];
            const AttrDef* allowed = 0;
            for (int a = 0; attrs[a].column; ++a) {
                if (field.column == attrs[a].column) {
                    allowed = &attrs[a];
                    break;
                }
            }
            if (!allowed || allowed->isText != (field.text ? 1 : 0)) {
                result->error = "只能改点表里的常用属性";
                return false;
            }
            const ColumnDef* column = find_column(table, field.column.c_str());
            if (!column) {
                result->error = "点表列不存在";
                return false;
            }
            if (field.text) {
                if (column->maxLen > 0 && static_cast<int>(field.value.size()) > column->maxLen) {
                    result->error = "点名称超长";
                    return false;
                }
                if (column->notNull && field.value.empty()) {
                    result->error = "测点名称不能为空";
                    return false;
                }
            } else if (!is_number_literal(field.value)) {
                result->error = "常用属性需要数字";
                return false;
            }
            std::map<std::string, std::string>::const_iterator found = row->fields.find(field.column);
            std::string previous = found == row->fields.end() ? std::string() : found->second;
            if (previous == field.value) {
                continue;
            }
            Assignment assignment;
            assignment.column = field.column;
            assignment.literal = field.text ? sql_quote(field.value) : field.value;
            sets.push_back(assignment);
        }
        if (!sets.empty()) {
            std::ostringstream sql;
            sql << "UPDATE " << binding->table << " SET ";
            for (size_t s = 0; s < sets.size(); ++s) {
                if (s) {
                    sql << ", ";
                }
                sql << sets[s].column << " = " << sets[s].literal;
            }
            sql << " WHERE " << binding->pk << " = " << update.signalId;
            statements.push_back(sql.str());
        }
    }

    std::string stamp = now_stamp();
    std::string blobLiteral = sql_hex_blob(encode_elements(request.elements));
    std::vector<Assignment> fileSets;
    if (elementsDiffer) {
        Assignment content;
        content.column = "QTCONTENT";
        content.literal = blobLiteral;
        fileSets.push_back(content);
        content.column = "PICCONTENT";
        fileSets.push_back(content);
    }
    if (current->picVersion != request.picVersion) {
        Assignment versionAssign;
        versionAssign.column = "PICVERSIONINFO";
        versionAssign.literal = sql_quote(request.picVersion);
        fileSets.push_back(versionAssign);
    }
    if (current->filePicType != request.scenePicType) {
        Assignment typeAssign;
        typeAssign.column = "PICTYPE";
        std::ostringstream typeText;
        typeText << request.scenePicType;
        typeAssign.literal = typeText.str();
        fileSets.push_back(typeAssign);
    }
    if (!fileSets.empty()) {
        Assignment saved;
        saved.column = "LASTSAVETIME";
        saved.literal = sql_date(stamp);
        fileSets.push_back(saved);
        std::ostringstream sql;
        sql << "UPDATE PICFILEINFO SET ";
        for (size_t i = 0; i < fileSets.size(); ++i) {
            if (i) {
                sql << ", ";
            }
            sql << fileSets[i].column << " = " << fileSets[i].literal;
        }
        sql << " WHERE PICID = " << request.picId;
        statements.push_back(sql.str());
    }

    std::vector<Assignment> engineerSets;
    if (elementsDiffer) {
        Assignment content;
        content.column = "PICCONTENT";
        content.literal = blobLiteral;
        engineerSets.push_back(content);
    }
    if (current->engineerVersion != request.picVersion) {
        Assignment versionAssign;
        versionAssign.column = "PICVERSIONINFO";
        versionAssign.literal = sql_quote(request.picVersion);
        engineerSets.push_back(versionAssign);
    }
    if (!engineerSets.empty()) {
        Assignment saved;
        saved.column = "LASTSAVETIME";
        saved.literal = sql_quote(stamp);
        engineerSets.push_back(saved);
        std::ostringstream sql;
        sql << "UPDATE PICENGINEERINFO SET ";
        for (size_t i = 0; i < engineerSets.size(); ++i) {
            if (i) {
                sql << ", ";
            }
            sql << engineerSets[i].column << " = " << engineerSets[i].literal;
        }
        sql << " WHERE PICID = " << request.picId;
        statements.push_back(sql.str());
    }

    std::vector<Assignment> sceneSets;
    if (current->remark != request.remark) {
        Assignment remark;
        remark.column = "REMARK";
        remark.literal = sql_quote(request.remark);
        sceneSets.push_back(remark);
    }
    if (current->scenePicType != request.scenePicType) {
        Assignment typeAssign;
        typeAssign.column = "PICTYPE";
        std::ostringstream typeText;
        typeText << request.scenePicType;
        typeAssign.literal = typeText.str();
        sceneSets.push_back(typeAssign);
    }
    if (!sceneSets.empty()) {
        std::ostringstream sql;
        sql << "UPDATE SCENEFILEINFO SET ";
        for (size_t i = 0; i < sceneSets.size(); ++i) {
            if (i) {
                sql << ", ";
            }
            sql << sceneSets[i].column << " = " << sceneSets[i].literal;
        }
        sql << " WHERE PICID = " << request.picId;
        statements.push_back(sql.str());
    }

    if (statements.empty()) {
        result->ok = true;
        result->changed = false;
        result->error = "没有改动";
        return true;
    }

    for (size_t i = 0; i < statements.size(); ++i) {
        if (!run_exec(session_, statements[i], &result->trace, &result->error)) {
            return false;
        }
    }

    VersionChannel channel(session_);
    arp_db::ExecResult published;
    if (versions_.empty()) {
        published = channel.publish(1, 1, 0, stamp, true);
    } else {
        published = channel.publish(versions_[0].id, 1, 0, stamp, false);
    }
    ExecTrace step;
    step.statement = "DBMODIFYVERSION";
    step.code = published.code;
    step.affected = published.affected;
    step.message = published.message;
    if (published.code != 0 || published.affected < 1) {
        result->error = published.message.empty() ? "版本通道写回失败" : published.message;
        result->trace.push_back(step);
        return false;
    }
    if (versions_.empty()) {
        step.statement = "INSERT INTO DBMODIFYVERSION (ID, MODIFYFLAG, DBVERSION, MODIFYRESULT) VALUES (...)";
    } else {
        std::ostringstream shown;
        shown << "UPDATE DBMODIFYVERSION SET MODIFYFLAG = 1, DBVERSION = " << sql_date(stamp)
              << ", MODIFYRESULT = 0 WHERE ID = " << versions_[0].id;
        step.statement = shown.str();
    }
    result->trace.push_back(step);

    std::string reloadError;
    if (!reload(&reloadError)) {
        result->error = reloadError.empty() ? "写回后重读失败" : reloadError;
        return false;
    }
    result->ok = true;
    result->changed = true;
    result->version = version();
    return true;
}

}
