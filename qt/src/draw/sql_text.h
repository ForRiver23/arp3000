#ifndef SQL_TEXT_H
#define SQL_TEXT_H

#include <string>

namespace draw {

std::string to_hex(const std::string& bytes);
bool from_hex(const std::string& hex, std::string* bytes);
std::string sql_quote(const std::string& text);
std::string sql_hex_blob(const std::string& bytes);
std::string sql_date(const std::string& stamp);
std::string now_stamp();
bool is_number_literal(const std::string& text);

}

#endif
