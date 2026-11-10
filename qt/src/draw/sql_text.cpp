#include "sql_text.h"

#include <ctime>

namespace draw {

namespace {

char hex_digit(unsigned int value) {
    return value < 10 ? static_cast<char>('0' + value) : static_cast<char>('A' + (value - 10));
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

}

std::string to_hex(const std::string& bytes) {
    std::string out;
    out.resize(bytes.size() * 2);
    for (size_t i = 0; i < bytes.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(bytes[i]);
        out[i * 2] = hex_digit(c >> 4);
        out[i * 2 + 1] = hex_digit(c & 0x0f);
    }
    return out;
}

bool from_hex(const std::string& hex, std::string* bytes) {
    if (!bytes || (hex.size() % 2) != 0) {
        return false;
    }
    bytes->clear();
    bytes->reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        int hi = hex_value(hex[i]);
        int lo = hex_value(hex[i + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        bytes->push_back(static_cast<char>((hi << 4) | lo));
    }
    return true;
}

std::string sql_quote(const std::string& text) {
    std::string out;
    out.push_back('\'');
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\'') {
            out.append("''");
        } else {
            out.push_back(text[i]);
        }
    }
    out.push_back('\'');
    return out;
}

std::string sql_hex_blob(const std::string& bytes) {
    return "HEXTORAW(" + sql_quote(to_hex(bytes)) + ")";
}

std::string sql_date(const std::string& stamp) {
    return "TO_DATE(" + sql_quote(stamp) + ", 'YYYY-MM-DD HH24:MI:SS')";
}

std::string now_stamp() {
    std::time_t now = std::time(0);
    std::tm parts;
#if defined(_WIN32)
    gmtime_s(&parts, &now);
#else
    gmtime_r(&now, &parts);
#endif
    char buf[32];
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &parts) == 0) {
        return "2026-11-09 00:00:00";
    }
    return std::string(buf);
}

bool is_number_literal(const std::string& text) {
    if (text.empty()) {
        return false;
    }
    size_t i = 0;
    if (text[i] == '-') {
        ++i;
        if (i >= text.size()) {
            return false;
        }
    }
    bool digit = false;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
        digit = true;
        ++i;
    }
    if (i < text.size() && text[i] == '.') {
        ++i;
        bool frac = false;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            frac = true;
            ++i;
        }
        if (!frac) {
            return false;
        }
    }
    return digit && i == text.size();
}

}
