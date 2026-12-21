#pragma once
#include <format>
#include <string>

namespace hm {
inline std::string jstr(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) o += std::format("\\u{:04x}", c);
                else o += (char)c;
        }
    }
    return o + "\"";
}
inline const char* jbool(bool b) { return b ? "true" : "false"; }
} // namespace hm
