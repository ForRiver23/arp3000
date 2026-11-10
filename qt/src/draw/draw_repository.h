#ifndef DRAW_REPOSITORY_H
#define DRAW_REPOSITORY_H

#include "arp_db_session.h"

#include <map>
#include <string>
#include <vector>

namespace draw {

struct ElementBind {
    int elemId;
    int graId;
    int sigType;
    int signalId;
    int x;
    int y;

    ElementBind() : elemId(0), graId(0), sigType(0), signalId(0), x(0), y(0) {}
};

struct SymbolRow {
    int graId;
    std::string graName;
    std::string remark;
    int fileId;
    int graType;
    int grpId;

    SymbolRow() : graId(0), fileId(0), graType(0), grpId(0) {}
};

struct PictureRow {
    int picId;
    std::string picName;
    std::string remark;
    int fileId;
    int scenePicType;
    int siteId;
    bool hasFile;
    std::string picFileName;
    std::string picVersion;
    std::string lastSaveTime;
    int filePicType;
    bool hasEngineer;
    std::string engineerFileName;
    std::string engineerVersion;
    std::string engineerSaveTime;
    std::vector<ElementBind> elements;

    PictureRow()
        : picId(0), fileId(0), scenePicType(0), siteId(0), hasFile(false), filePicType(0), hasEngineer(false) {}
};

struct PointRow {
    int sigType;
    int signalId;
    int pointId;
    std::string name;
    std::map<std::string, std::string> fields;

    PointRow() : sigType(0), signalId(0), pointId(0) {}
};

struct FieldValue {
    std::string column;
    std::string value;
    bool text;

    FieldValue() : text(false) {}
};

struct PointUpdate {
    int sigType;
    int signalId;
    std::vector<FieldValue> fields;

    PointUpdate() : sigType(0), signalId(0) {}
};

struct SaveRequest {
    int picId;
    std::string remark;
    int scenePicType;
    std::string picVersion;
    std::vector<ElementBind> elements;
    std::vector<PointUpdate> points;

    SaveRequest() : picId(0), scenePicType(0) {}
};

struct ExecTrace {
    std::string statement;
    int code;
    int affected;
    std::string message;

    ExecTrace() : code(1), affected(0) {}
};

struct VersionRow {
    int id;
    int modifyFlag;
    std::string dbVersion;
    int modifyResult;

    VersionRow() : id(0), modifyFlag(0), modifyResult(0) {}
};

struct SaveResult {
    bool ok;
    bool changed;
    std::string error;
    std::vector<ExecTrace> trace;
    VersionRow version;

    SaveResult() : ok(false), changed(false) {}
};

struct AttrDef {
    const char* column;
    const char* label;
    int isText;
};

std::string encode_elements(const std::vector<ElementBind>& elements);
bool decode_elements(const std::string& text, std::vector<ElementBind>* elements, std::string* error);
const char* sig_type_name(int sigType);
const AttrDef* attributes_for(int sigType);
bool attributes_match_schema(std::string* error);

class DrawRepository {
public:
    explicit DrawRepository(arp_db::Session& session);

    bool reload(std::string* error);
    const std::vector<PictureRow>& pictures() const;
    const std::vector<SymbolRow>& symbols() const;
    const std::vector<PointRow>& points() const;
    const PictureRow* picture(int picId) const;
    const SymbolRow* symbol(int graId) const;
    const PointRow* point(int sigType, int signalId) const;
    const VersionRow& version() const;
    bool save(const SaveRequest& request, SaveResult* result);

private:
    arp_db::Session& session_;
    std::vector<PictureRow> pictures_;
    std::vector<SymbolRow> symbols_;
    std::vector<PointRow> points_;
    std::vector<VersionRow> versions_;
};

}

#endif
