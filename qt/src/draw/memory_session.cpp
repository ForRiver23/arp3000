#include "memory_session.h"

#include "draw_schema.h"
#include "sql_text.h"

#include <cctype>
#include <utility>
#include <vector>

namespace arp_db {

namespace {

struct Cell {
    bool isNull;
    std::string text;

    Cell() : isNull(true) {}
};

struct SqlValue {
    bool isNull;
    int kind;
    std::string text;

    SqlValue() : isNull(true), kind(draw::ColNumber) {}
};

enum TokKind {
    TokEnd,
    TokIdent,
    TokNumber,
    TokString,
    TokComma,
    TokLParen,
    TokRParen,
    TokEq,
    TokStar,
    TokSemi
};

struct Tok {
    TokKind kind;
    std::string text;

    Tok() : kind(TokEnd) {}
};

struct TableData {
    const draw::TableDef* def;
    std::vector<std::vector<Cell> > rows;
};

struct Parser {
    const std::vector<Tok>& toks;
    size_t index;
    std::string error;

    explicit Parser(const std::vector<Tok>& in) : toks(in), index(0) {}

    const Tok& cur() const { return toks[index]; }

    bool is_kw(const char* kw) const {
        return cur().kind == TokIdent && cur().text == kw;
    }

    bool take_kw(const char* kw) {
        if (!is_kw(kw)) {
            return false;
        }
        ++index;
        return true;
    }

    bool take(TokKind kind) {
        if (cur().kind != kind) {
            return false;
        }
        ++index;
        return true;
    }

    bool take_ident(std::string* out) {
        if (cur().kind != TokIdent) {
            return false;
        }
        *out = cur().text;
        ++index;
        return true;
    }

    bool parse_value(SqlValue* out);
};

bool tokenize(const std::string& sql, std::vector<Tok>* toks, std::string* error) {
    size_t i = 0;
    while (i < sql.size()) {
        unsigned char c = static_cast<unsigned char>(sql[i]);
        if (std::isspace(c)) {
            ++i;
            continue;
        }
        Tok tok;
        if (c == ',') {
            tok.kind = TokComma;
            ++i;
        } else if (c == '(') {
            tok.kind = TokLParen;
            ++i;
        } else if (c == ')') {
            tok.kind = TokRParen;
            ++i;
        } else if (c == '=') {
            tok.kind = TokEq;
            ++i;
        } else if (c == '*') {
            tok.kind = TokStar;
            ++i;
        } else if (c == ';') {
            tok.kind = TokSemi;
            ++i;
        } else if (c == '\'') {
            tok.kind = TokString;
            ++i;
            bool closed = false;
            while (i < sql.size()) {
                if (sql[i] == '\'') {
                    if (i + 1 < sql.size() && sql[i + 1] == '\'') {
                        tok.text.push_back('\'');
                        i += 2;
                    } else {
                        closed = true;
                        ++i;
                        break;
                    }
                } else {
                    tok.text.push_back(sql[i]);
                    ++i;
                }
            }
            if (!closed) {
                *error = "字符串未闭合";
                return false;
            }
        } else if (c == '"') {
            tok.kind = TokIdent;
            ++i;
            bool closed = false;
            std::string ident;
            while (i < sql.size()) {
                if (sql[i] == '"') {
                    closed = true;
                    ++i;
                    break;
                }
                ident.push_back(sql[i]);
                ++i;
            }
            if (!closed) {
                *error = "标识符引号未闭合";
                return false;
            }
            for (size_t n = 0; n < ident.size(); ++n) {
                unsigned char ch = static_cast<unsigned char>(ident[n]);
                if (ch < 128) {
                    ident[n] = static_cast<char>(std::toupper(ch));
                }
            }
            tok.text = ident;
        } else if (c == '-' || std::isdigit(c)) {
            tok.kind = TokNumber;
            if (c == '-') {
                tok.text.push_back('-');
                ++i;
                if (i >= sql.size() || !std::isdigit(static_cast<unsigned char>(sql[i]))) {
                    *error = "数字不完整";
                    return false;
                }
            }
            while (i < sql.size() && std::isdigit(static_cast<unsigned char>(sql[i]))) {
                tok.text.push_back(sql[i]);
                ++i;
            }
            if (i < sql.size() && sql[i] == '.') {
                tok.text.push_back('.');
                ++i;
                bool frac = false;
                while (i < sql.size() && std::isdigit(static_cast<unsigned char>(sql[i]))) {
                    frac = true;
                    tok.text.push_back(sql[i]);
                    ++i;
                }
                if (!frac) {
                    *error = "小数不完整";
                    return false;
                }
            }
        } else if (std::isalpha(c) || c == '_') {
            tok.kind = TokIdent;
            while (i < sql.size()) {
                unsigned char n = static_cast<unsigned char>(sql[i]);
                if (!std::isalnum(n) && n != '_') {
                    break;
                }
                tok.text.push_back(static_cast<char>(std::toupper(n)));
                ++i;
            }
        } else {
            *error = "无法识别的字符";
            return false;
        }
        toks->push_back(tok);
    }
    Tok end;
    end.kind = TokEnd;
    toks->push_back(end);
    return true;
}

bool Parser::parse_value(SqlValue* out) {
    if (is_kw("NULL")) {
        ++index;
        out->isNull = true;
        return true;
    }
    if (cur().kind == TokIdent && index + 1 < toks.size() && toks[index + 1].kind == TokLParen) {
        std::string fn = cur().text;
        index += 2;
        if (fn == "TO_DATE") {
            if (cur().kind != TokString) {
                error = "TO_DATE 需要日期文本";
                return false;
            }
            out->isNull = false;
            out->kind = draw::ColDate;
            out->text = cur().text;
            ++index;
            if (!take(TokComma) || cur().kind != TokString) {
                error = "TO_DATE 格式不正确";
                return false;
            }
            ++index;
            if (!take(TokRParen)) {
                error = "TO_DATE 未闭合";
                return false;
            }
            return true;
        }
        if (fn == "HEXTORAW") {
            if (cur().kind != TokString) {
                error = "HEXTORAW 需要十六进制文本";
                return false;
            }
            std::string bytes;
            if (!draw::from_hex(cur().text, &bytes)) {
                error = "HEXTORAW 内容无效";
                return false;
            }
            ++index;
            if (!take(TokRParen)) {
                error = "HEXTORAW 未闭合";
                return false;
            }
            out->isNull = false;
            out->kind = draw::ColBlob;
            out->text = bytes;
            return true;
        }
        error = "不支持的函数";
        return false;
    }
    if (cur().kind == TokNumber) {
        out->isNull = false;
        out->kind = draw::ColNumber;
        out->text = cur().text;
        ++index;
        return true;
    }
    if (cur().kind == TokString) {
        out->isNull = false;
        out->kind = draw::ColText;
        out->text = cur().text;
        ++index;
        return true;
    }
    error = "缺少值";
    return false;
}

int column_index(const draw::TableDef* def, const std::string& name) {
    for (int i = 0; i < def->columnCount; ++i) {
        if (name == def->columns[i].name) {
            return i;
        }
    }
    return -1;
}

TableData* find_data(std::vector<TableData>& tables, const std::string& name) {
    for (size_t i = 0; i < tables.size(); ++i) {
        if (name == tables[i].def->name) {
            return &tables[i];
        }
    }
    return 0;
}

bool value_ok(const draw::ColumnDef& col, const SqlValue& value, std::string* error) {
    if (value.isNull) {
        if (col.notNull) {
            *error = std::string("列不能为空: ") + col.name;
            return false;
        }
        return true;
    }
    if (value.kind != col.kind) {
        *error = std::string("列类型不符: ") + col.name;
        return false;
    }
    if (col.kind == draw::ColText && col.maxLen > 0 &&
        static_cast<int>(value.text.size()) > col.maxLen) {
        *error = std::string("文本超长: ") + col.name;
        return false;
    }
    if (col.kind == draw::ColNumber && !draw::is_number_literal(value.text)) {
        *error = std::string("数字无效: ") + col.name;
        return false;
    }
    return true;
}

bool same_pk(const draw::TableDef* def, const std::vector<Cell>& row, const std::vector<Cell>& other) {
    bool any = false;
    for (int i = 0; i < def->columnCount; ++i) {
        if (!def->columns[i].primaryKey) {
            continue;
        }
        any = true;
        if (row[i].isNull || other[i].isNull || row[i].text != other[i].text) {
            return false;
        }
    }
    return any;
}

bool pk_taken(const TableData& table, const std::vector<Cell>& row, int skip) {
    for (size_t i = 0; i < table.rows.size(); ++i) {
        if (static_cast<int>(i) == skip) {
            continue;
        }
        if (same_pk(table.def, row, table.rows[i])) {
            return true;
        }
    }
    return false;
}

bool row_matches(const std::vector<Cell>& row, const std::vector<std::pair<int, SqlValue> >& conds) {
    for (size_t i = 0; i < conds.size(); ++i) {
        const Cell& cell = row[conds[i].first];
        const SqlValue& value = conds[i].second;
        if (value.isNull) {
            if (!cell.isNull) {
                return false;
            }
        } else if (cell.isNull || cell.text != value.text) {
            return false;
        }
    }
    return true;
}

ExecResult fail(const std::string& message) {
    ExecResult result;
    result.code = 1;
    result.message = message.empty() ? "写回失败" : message;
    return result;
}

bool finish(Parser* parser) {
    parser->take(TokSemi);
    if (parser->cur().kind != TokEnd) {
        parser->error = "语句后面还有多余内容";
        return false;
    }
    return true;
}

bool parse_where(Parser* parser, const draw::TableDef* def, std::vector<std::pair<int, SqlValue> >* conds) {
    if (!parser->is_kw("WHERE")) {
        return true;
    }
    ++parser->index;
    while (true) {
        std::string name;
        if (!parser->take_ident(&name) || !parser->take(TokEq)) {
            parser->error = "WHERE 条件不正确";
            return false;
        }
        int index = column_index(def, name);
        if (index < 0) {
            parser->error = "未知列: " + name;
            return false;
        }
        SqlValue value;
        if (!parser->parse_value(&value)) {
            return false;
        }
        std::string typeError;
        if (!value_ok(def->columns[index], value, &typeError)) {
            parser->error = typeError;
            return false;
        }
        conds->push_back(std::make_pair(index, value));
        if (!parser->take_kw("AND")) {
            break;
        }
    }
    return true;
}

std::string cell_text(const Cell& cell) {
    return cell.isNull ? std::string() : cell.text;
}

ExecResult do_select(std::vector<TableData>& tables, Parser* parser) {
    std::vector<std::string> names;
    bool star = false;
    if (parser->take(TokStar)) {
        star = true;
    } else {
        while (true) {
            std::string name;
            if (!parser->take_ident(&name)) {
                return fail("SELECT 缺少列");
            }
            names.push_back(name);
            if (!parser->take(TokComma)) {
                break;
            }
        }
    }
    if (!parser->take_kw("FROM")) {
        return fail("SELECT 缺少 FROM");
    }
    std::string tableName;
    if (!parser->take_ident(&tableName)) {
        return fail("SELECT 缺少表");
    }
    TableData* table = find_data(tables, tableName);
    if (!table) {
        return fail("未知表: " + tableName);
    }
    std::vector<int> indexes;
    if (star) {
        for (int i = 0; i < table->def->columnCount; ++i) {
            indexes.push_back(i);
            names.push_back(table->def->columns[i].name);
        }
    } else {
        indexes.resize(names.size());
        for (size_t i = 0; i < names.size(); ++i) {
            int index = column_index(table->def, names[i]);
            if (index < 0) {
                return fail("未知列: " + names[i]);
            }
            indexes[i] = index;
        }
    }
    std::vector<std::pair<int, SqlValue> > conds;
    if (!parse_where(parser, table->def, &conds)) {
        return fail(parser->error);
    }
    if (!finish(parser)) {
        return fail(parser->error);
    }
    ExecResult result;
    result.code = 0;
    result.columns = names;
    for (size_t r = 0; r < table->rows.size(); ++r) {
        if (!row_matches(table->rows[r], conds)) {
            continue;
        }
        std::vector<std::string> row;
        for (size_t c = 0; c < indexes.size(); ++c) {
            row.push_back(cell_text(table->rows[r][indexes[c]]));
        }
        result.rows.push_back(row);
    }
    result.affected = static_cast<int>(result.rows.size());
    return result;
}

ExecResult do_update(std::vector<TableData>& tables, Parser* parser) {
    std::string tableName;
    if (!parser->take_ident(&tableName) || !parser->take_kw("SET")) {
        return fail("UPDATE 语句不正确");
    }
    TableData* table = find_data(tables, tableName);
    if (!table) {
        return fail("未知表: " + tableName);
    }
    std::vector<std::pair<int, SqlValue> > sets;
    while (true) {
        std::string name;
        if (!parser->take_ident(&name) || !parser->take(TokEq)) {
            return fail("SET 赋值不正确");
        }
        int index = column_index(table->def, name);
        if (index < 0) {
            return fail("未知列: " + name);
        }
        SqlValue value;
        if (!parser->parse_value(&value)) {
            return fail(parser->error.empty() ? "SET 缺少值" : parser->error);
        }
        std::string typeError;
        if (!value_ok(table->def->columns[index], value, &typeError)) {
            return fail(typeError);
        }
        sets.push_back(std::make_pair(index, value));
        if (!parser->take(TokComma)) {
            break;
        }
    }
    std::vector<std::pair<int, SqlValue> > conds;
    if (!parse_where(parser, table->def, &conds)) {
        return fail(parser->error);
    }
    if (!finish(parser)) {
        return fail(parser->error);
    }
    int affected = 0;
    for (size_t r = 0; r < table->rows.size(); ++r) {
        if (!row_matches(table->rows[r], conds)) {
            continue;
        }
        std::vector<Cell> next = table->rows[r];
        for (size_t s = 0; s < sets.size(); ++s) {
            Cell cell;
            cell.isNull = sets[s].second.isNull;
            cell.text = sets[s].second.isNull ? std::string() : sets[s].second.text;
            next[sets[s].first] = cell;
        }
        if (pk_taken(*table, next, static_cast<int>(r))) {
            return fail("主键重复");
        }
        table->rows[r] = next;
        ++affected;
    }
    ExecResult result;
    result.code = 0;
    result.affected = affected;
    return result;
}

ExecResult do_insert(std::vector<TableData>& tables, Parser* parser) {
    if (!parser->take_kw("INTO")) {
        return fail("INSERT 缺少 INTO");
    }
    std::string tableName;
    if (!parser->take_ident(&tableName) || !parser->take(TokLParen)) {
        return fail("INSERT 缺少表或列");
    }
    TableData* table = find_data(tables, tableName);
    if (!table) {
        return fail("未知表: " + tableName);
    }
    std::vector<std::string> names;
    while (true) {
        std::string name;
        if (!parser->take_ident(&name)) {
            return fail("INSERT 列不正确");
        }
        if (column_index(table->def, name) < 0) {
            return fail("未知列: " + name);
        }
        names.push_back(name);
        if (parser->take(TokRParen)) {
            break;
        }
        if (!parser->take(TokComma)) {
            return fail("INSERT 列清单未闭合");
        }
    }
    if (!parser->take_kw("VALUES") || !parser->take(TokLParen)) {
        return fail("INSERT 缺少 VALUES");
    }
    std::vector<SqlValue> values;
    while (true) {
        SqlValue value;
        if (!parser->parse_value(&value)) {
            return fail(parser->error.empty() ? "INSERT 值不正确" : parser->error);
        }
        values.push_back(value);
        if (parser->take(TokRParen)) {
            break;
        }
        if (!parser->take(TokComma)) {
            return fail("INSERT 值清单未闭合");
        }
    }
    if (!finish(parser)) {
        return fail(parser->error);
    }
    if (names.size() != values.size()) {
        return fail("INSERT 列和值数量不一致");
    }
    std::vector<Cell> row(static_cast<size_t>(table->def->columnCount));
    for (size_t i = 0; i < names.size(); ++i) {
        int index = column_index(table->def, names[i]);
        std::string typeError;
        if (!value_ok(table->def->columns[index], values[i], &typeError)) {
            return fail(typeError);
        }
        if (!row[index].isNull) {
            return fail("INSERT 列重复: " + names[i]);
        }
        row[index].isNull = values[i].isNull;
        row[index].text = values[i].isNull ? std::string() : values[i].text;
    }
    for (int i = 0; i < table->def->columnCount; ++i) {
        if (table->def->columns[i].notNull && row[i].isNull) {
            return fail(std::string("缺少必填列: ") + table->def->columns[i].name);
        }
    }
    if (pk_taken(*table, row, -1)) {
        return fail("主键重复");
    }
    table->rows.push_back(row);
    ExecResult result;
    result.code = 0;
    result.affected = 1;
    return result;
}

ExecResult execute_statement(std::vector<TableData>& tables, const std::string& sql) {
    std::vector<Tok> toks;
    std::string error;
    if (!tokenize(sql, &toks, &error)) {
        return fail(error.empty() ? "语句无法解析" : error);
    }
    Parser parser(toks);
    if (parser.take_kw("SELECT")) {
        return do_select(tables, &parser);
    }
    if (parser.take_kw("UPDATE")) {
        return do_update(tables, &parser);
    }
    if (parser.take_kw("INSERT")) {
        return do_insert(tables, &parser);
    }
    return fail("只接受 SELECT、UPDATE、INSERT");
}

}

struct MemorySession::Impl {
    std::vector<TableData> tables;
};

MemorySession::MemorySession() : impl_(new Impl()) {
    int count = draw::table_count();
    for (int i = 0; i < count; ++i) {
        TableData table;
        table.def = draw::table_at(i);
        impl_->tables.push_back(table);
    }
}

MemorySession::~MemorySession() {
    delete impl_;
    impl_ = 0;
}

ExecResult MemorySession::exec(const std::string& statement) {
    return execute_statement(impl_->tables, statement);
}

}
