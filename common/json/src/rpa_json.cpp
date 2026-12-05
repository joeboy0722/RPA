#include "rpa_json.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rpa {
namespace {

class JsonParser {
public:
    JsonParser(std::string_view input, size_t max_depth)
        : input_(input), max_depth_(max_depth) {}

    bool Parse(JsonValue& out_value, JsonError& out_error) {
        SkipWhitespace();
        if (!ParseValue(out_value, 0)) {
            out_error = error_;
            return false;
        }
        SkipWhitespace();
        if (pos_ != input_.size()) {
            SetError("JSON 文件結尾存在多餘的非空白字元");
            out_error = error_;
            return false;
        }
        return true;
    }

private:
    std::string_view input_;
    size_t           pos_       = 0;
    size_t           line_      = 1;
    size_t           column_    = 1;
    size_t           max_depth_ = 128;
    JsonError        error_;

    bool AtEnd() const noexcept { return pos_ >= input_.size(); }
    char Peek() const noexcept { return AtEnd() ? '\0' : input_[pos_]; }

    void Advance() noexcept {
        if (AtEnd()) return;
        if (input_[pos_] == '\n') {
            ++line_;
            column_ = 1;
        } else {
            ++column_;
        }
        ++pos_;
    }

    void SetError(const std::string& msg) {
        if (error_.message.empty()) {
            error_.offset  = pos_;
            error_.line    = line_;
            error_.column  = column_;
            error_.message = msg;
        }
    }

    void SkipWhitespace() noexcept {
        while (!AtEnd()) {
            char c = Peek();
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                Advance();
            } else {
                break;
            }
        }
    }

    bool ParseValue(JsonValue& out, size_t depth) {
        if (depth > max_depth_) {
            SetError("JSON 巢狀深度超過上限");
            return false;
        }
        SkipWhitespace();
        if (AtEnd()) {
            SetError("預期 JSON 數值，但已達輸入結尾");
            return false;
        }

        char c = Peek();
        switch (c) {
            case 'n': return ParseNull(out);
            case 't':
            case 'f': return ParseBool(out);
            case '"': {
                std::string s;
                if (!ParseString(s)) return false;
                out = JsonValue(std::move(s));
                return true;
            }
            case '[': return ParseArray(out, depth);
            case '{': return ParseObject(out, depth);
            default:
                if (c == '-' || (c >= '0' && c <= '9')) {
                    return ParseNumber(out);
                }
                SetError("無效的 JSON 字元");
                return false;
        }
    }

    bool MatchLiteral(std::string_view lit) {
        if (input_.size() - pos_ < lit.size()) {
            return false;
        }
        if (input_.substr(pos_, lit.size()) != lit) {
            return false;
        }
        for (size_t i = 0; i < lit.size(); ++i) {
            Advance();
        }
        return true;
    }

    bool ParseNull(JsonValue& out) {
        if (!MatchLiteral("null")) {
            SetError("無效的 null 常值");
            return false;
        }
        out = JsonValue(nullptr);
        return true;
    }

    bool ParseBool(JsonValue& out) {
        if (Peek() == 't') {
            if (!MatchLiteral("true")) {
                SetError("無效的 true 常值");
                return false;
            }
            out = JsonValue(true);
            return true;
        }
        if (!MatchLiteral("false")) {
            SetError("無效的 false 常值");
            return false;
        }
        out = JsonValue(false);
        return true;
    }

    static bool ParseHex4(std::string_view sv, size_t pos, uint32_t& out_cp) {
        if (sv.size() - pos < 4) return false;
        uint32_t val = 0;
        for (size_t i = 0; i < 4; ++i) {
            char c = sv[pos + i];
            val <<= 4;
            if (c >= '0' && c <= '9')      val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        out_cp = val;
        return true;
    }

    static void AppendUtf8(std::string& dst, uint32_t cp) {
        if (cp <= 0x7Fu) {
            dst.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            dst.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            dst.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            dst.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool ParseString(std::string& out) {
        if (Peek() != '"') {
            SetError("預期 '\"' 字串開頭");
            return false;
        }
        Advance(); /* 跳過開頭引號 */

        std::string result;
        while (!AtEnd()) {
            unsigned char uc = static_cast<unsigned char>(Peek());
            if (uc == '"') {
                Advance();
                out = std::move(result);
                return true;
            }
            if (uc < 0x20u) {
                SetError("字串內不得包含未跳脫的控制字元");
                return false;
            }
            if (uc == '\\') {
                Advance();
                if (AtEnd()) {
                    SetError("字串跳脫序列未完成");
                    return false;
                }
                char esc = Peek();
                Advance();
                switch (esc) {
                    case '"':  result.push_back('"');  break;
                    case '\\': result.push_back('\\'); break;
                    case '/':  result.push_back('/');  break;
                    case 'b':  result.push_back('\b'); break;
                    case 'f':  result.push_back('\f'); break;
                    case 'n':  result.push_back('\n'); break;
                    case 'r':  result.push_back('\r'); break;
                    case 't':  result.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp1 = 0;
                        if (!ParseHex4(input_, pos_, cp1)) {
                            SetError("無效的 \\uXXXX Unicode 跳脫序列");
                            return false;
                        }
                        for (int i = 0; i < 4; ++i) Advance();

                        /* 處理 UTF-16 Surrogate Pair */
                        if (cp1 >= 0xD800u && cp1 <= 0xDBFFu) {
                            if (input_.size() - pos_ < 6 || input_[pos_] != '\\' || input_[pos_ + 1] != 'u') {
                                SetError("缺少 UTF-16 低代理項 (Low Surrogate)");
                                return false;
                            }
                            Advance(); Advance(); /* 跳過 \u */
                            uint32_t cp2 = 0;
                            if (!ParseHex4(input_, pos_, cp2) || cp2 < 0xDC00u || cp2 > 0xDFFFu) {
                                SetError("無效的 UTF-16 低代理項 (Low Surrogate)");
                                return false;
                            }
                            for (int i = 0; i < 4; ++i) Advance();
                            uint32_t full_cp = 0x10000u + (((cp1 - 0xD800u) << 10) | (cp2 - 0xDC00u));
                            AppendUtf8(result, full_cp);
                        } else if (cp1 >= 0xDC00u && cp1 <= 0xDFFFu) {
                            SetError("出現孤立的 UTF-16 低代理項");
                            return false;
                        } else {
                            AppendUtf8(result, cp1);
                        }
                        break;
                    }
                    default:
                        SetError("不支援的跳脫字元");
                        return false;
                }
            } else {
                result.push_back(static_cast<char>(uc));
                Advance();
            }
        }

        SetError("字串缺少結尾引號 '\"'");
        return false;
    }

    bool ParseNumber(JsonValue& out) {
        size_t start = pos_;
        bool is_float = false;

        if (Peek() == '-') {
            Advance();
        }
        if (AtEnd()) {
            SetError("無效的數字格式");
            return false;
        }

        if (Peek() == '0') {
            Advance();
            if (!AtEnd() && Peek() >= '0' && Peek() <= '9') {
                SetError("JSON 數字不允許前導零");
                return false;
            }
        } else if (Peek() >= '1' && Peek() <= '9') {
            while (!AtEnd() && Peek() >= '0' && Peek() <= '9') {
                Advance();
            }
        } else {
            SetError("無效的數字格式");
            return false;
        }

        if (!AtEnd() && Peek() == '.') {
            is_float = true;
            Advance();
            if (AtEnd() || Peek() < '0' || Peek() > '9') {
                SetError("小數點後必須至少有一個數字");
                return false;
            }
            while (!AtEnd() && Peek() >= '0' && Peek() <= '9') {
                Advance();
            }
        }

        if (!AtEnd() && (Peek() == 'e' || Peek() == 'E')) {
            is_float = true;
            Advance();
            if (!AtEnd() && (Peek() == '+' || Peek() == '-')) {
                Advance();
            }
            if (AtEnd() || Peek() < '0' || Peek() > '9') {
                SetError("指數符號後必須至少有一個數字");
                return false;
            }
            while (!AtEnd() && Peek() >= '0' && Peek() <= '9') {
                Advance();
            }
        }

        std::string_view num_sv = input_.substr(start, pos_ - start);
        if (!is_float) {
            int64_t val = 0;
            auto res = std::from_chars(num_sv.data(), num_sv.data() + num_sv.size(), val);
            if (res.ec == std::errc() && res.ptr == num_sv.data() + num_sv.size()) {
                out = JsonValue(val);
                return true;
            }
            /* 若整數超出 int64 範圍，退回浮點數解析 */
        }

        std::string buf(num_sv);
        char* end_ptr = nullptr;
        double dval = std::strtod(buf.c_str(), &end_ptr);
        if (end_ptr != buf.c_str() + buf.size() || !std::isfinite(dval)) {
            SetError("數字超出範圍或格式無效");
            return false;
        }
        out = JsonValue(dval);
        return true;
    }

    bool ParseArray(JsonValue& out, size_t depth) {
        Advance(); /* 跳過 '[' */
        SkipWhitespace();

        JsonValue::ArrayType arr;
        if (!AtEnd() && Peek() == ']') {
            Advance();
            out = JsonValue(std::move(arr));
            return true;
        }

        while (true) {
            JsonValue elem;
            if (!ParseValue(elem, depth + 1)) return false;
            arr.push_back(std::move(elem));

            SkipWhitespace();
            if (AtEnd()) {
                SetError("陣列未正確閉合，預期 ']'");
                return false;
            }
            if (Peek() == ']') {
                Advance();
                out = JsonValue(std::move(arr));
                return true;
            }
            if (Peek() != ',') {
                SetError("陣列元素之間預期 ',' 或 ']'");
                return false;
            }
            Advance();
        }
    }

    bool ParseObject(JsonValue& out, size_t depth) {
        Advance(); /* 跳過 '{' */
        SkipWhitespace();

        JsonValue::ObjectType obj;
        if (!AtEnd() && Peek() == '}') {
            Advance();
            out = JsonValue(std::move(obj));
            return true;
        }

        while (true) {
            SkipWhitespace();
            std::string key;
            if (!ParseString(key)) return false;

            SkipWhitespace();
            if (AtEnd() || Peek() != ':') {
                SetError("物件鍵名後預期 ':'");
                return false;
            }
            Advance();

            JsonValue val;
            if (!ParseValue(val, depth + 1)) return false;

            /* 若出現重複鍵名，覆寫既有項目以維持唯一性 */
            bool updated = false;
            for (auto& kv : obj) {
                if (kv.first == key) {
                    kv.second = std::move(val);
                    updated = true;
                    break;
                }
            }
            if (!updated) {
                obj.emplace_back(std::move(key), std::move(val));
            }

            SkipWhitespace();
            if (AtEnd()) {
                SetError("物件未正確閉合，預期 '}'");
                return false;
            }
            if (Peek() == '}') {
                Advance();
                out = JsonValue(std::move(obj));
                return true;
            }
            if (Peek() != ',') {
                SetError("物件成員之間預期 ',' 或 '}'");
                return false;
            }
            Advance();
        }
    }
};

void SerializeString(std::string_view s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

void SerializeIndent(std::string& out, int depth, int indent_spaces) {
    out.push_back('\n');
    out.append(static_cast<size_t>(depth * indent_spaces), ' ');
}

void SerializeImpl(const JsonValue& v, std::string& out, bool pretty, int indent_spaces, int depth) {
    switch (v.Type()) {
        case JsonType::Null:
            out += "null";
            break;
        case JsonType::Bool:
            out += (v.AsBool() ? "true" : "false");
            break;
        case JsonType::Int64: {
            char buf[32];
            auto res = std::to_chars(buf, buf + sizeof(buf), v.AsInt64());
            out.append(buf, res.ptr);
            break;
        }
        case JsonType::Double: {
            double d = v.AsDouble();
            if (!std::isfinite(d)) {
                out += "null";
            } else {
                char buf[64];
                auto res = std::to_chars(buf, buf + sizeof(buf), d);
                out.append(buf, res.ptr);
            }
            break;
        }
        case JsonType::String:
            SerializeString(v.AsString(), out);
            break;
        case JsonType::Array: {
            const auto& arr = v.AsArray();
            if (arr.empty()) {
                out += "[]";
                break;
            }
            out.push_back('[');
            for (size_t i = 0; i < arr.size(); ++i) {
                if (i > 0) out.push_back(',');
                if (pretty) SerializeIndent(out, depth + 1, indent_spaces);
                SerializeImpl(arr[i], out, pretty, indent_spaces, depth + 1);
            }
            if (pretty) SerializeIndent(out, depth, indent_spaces);
            out.push_back(']');
            break;
        }
        case JsonType::Object: {
            const auto& obj = v.AsObject();
            if (obj.empty()) {
                out += "{}";
                break;
            }
            out.push_back('{');
            for (size_t i = 0; i < obj.size(); ++i) {
                if (i > 0) out.push_back(',');
                if (pretty) SerializeIndent(out, depth + 1, indent_spaces);
                SerializeString(obj[i].first, out);
                out.push_back(':');
                if (pretty) out.push_back(' ');
                SerializeImpl(obj[i].second, out, pretty, indent_spaces, depth + 1);
            }
            if (pretty) SerializeIndent(out, depth, indent_spaces);
            out.push_back('}');
            break;
        }
    }
}

} /* namespace */

bool ParseJson(
    std::string_view input,
    JsonValue&       out_value,
    JsonError&       out_error,
    size_t           max_depth
) {
    out_error = JsonError{};
    JsonParser parser(input, max_depth);
    return parser.Parse(out_value, out_error);
}

std::string SerializeJson(
    const JsonValue& value,
    bool             pretty,
    int              indent_spaces
) {
    std::string out;
    out.reserve(256);
    SerializeImpl(value, out, pretty, indent_spaces, 0);
    return out;
}

} /* namespace rpa */
