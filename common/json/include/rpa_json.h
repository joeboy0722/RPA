#ifndef RPA_JSON_H
#define RPA_JSON_H

/*
 * rpa_json.h — 自研極簡 RFC 8259 UTF-8 JSON 解析與序列化器
 *
 * 本模組為內部共用靜態庫 (common/)，不對外暴露於跨 DLL ABI。
 * 零第三方套件依賴，僅使用 C++17 標準函式庫。
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rpa {

enum class JsonType {
    Null,
    Bool,
    Int64,
    Double,
    String,
    Array,
    Object
};

struct JsonError {
    size_t      offset = 0;  /* 錯誤發生的位元組位移 */
    size_t      line   = 1;  /* 1-based 行號 */
    size_t      column = 1;  /* 1-based 欄號 */
    std::string message;     /* UTF-8 錯誤說明 */
};

class JsonValue {
public:
    using ArrayType  = std::vector<JsonValue>;
    using ObjectType = std::vector<std::pair<std::string, JsonValue>>;

    JsonValue() noexcept : type_(JsonType::Null) {}
    JsonValue(std::nullptr_t) noexcept : type_(JsonType::Null) {}
    JsonValue(bool v) noexcept : type_(JsonType::Bool), bool_val_(v) {}
    JsonValue(int v) noexcept : type_(JsonType::Int64), int_val_(static_cast<int64_t>(v)) {}
    JsonValue(int64_t v) noexcept : type_(JsonType::Int64), int_val_(v) {}
    JsonValue(double v) noexcept : type_(JsonType::Double), double_val_(v) {}
    JsonValue(const char* s) : type_(JsonType::String), str_val_(s ? s : "") {}
    JsonValue(std::string s) : type_(JsonType::String), str_val_(std::move(s)) {}
    JsonValue(std::string_view sv) : type_(JsonType::String), str_val_(sv) {}
    JsonValue(ArrayType arr) : type_(JsonType::Array), arr_val_(std::move(arr)) {}
    JsonValue(ObjectType obj) : type_(JsonType::Object), obj_val_(std::move(obj)) {}

    static JsonValue MakeNull() { return JsonValue(); }
    static JsonValue MakeArray() { return JsonValue(ArrayType{}); }
    static JsonValue MakeObject() { return JsonValue(ObjectType{}); }

    JsonType Type() const noexcept { return type_; }
    bool IsNull() const noexcept { return type_ == JsonType::Null; }
    bool IsBool() const noexcept { return type_ == JsonType::Bool; }
    bool IsInt64() const noexcept { return type_ == JsonType::Int64; }
    bool IsDouble() const noexcept { return type_ == JsonType::Double; }
    bool IsNumber() const noexcept { return type_ == JsonType::Int64 || type_ == JsonType::Double; }
    bool IsString() const noexcept { return type_ == JsonType::String; }
    bool IsArray() const noexcept { return type_ == JsonType::Array; }
    bool IsObject() const noexcept { return type_ == JsonType::Object; }

    bool AsBool(bool fallback = false) const noexcept {
        return IsBool() ? bool_val_ : fallback;
    }

    int64_t AsInt64(int64_t fallback = 0) const noexcept {
        return IsInt64() ? int_val_ : fallback;
    }

    double AsDouble(double fallback = 0.0) const noexcept {
        if (IsDouble()) return double_val_;
        if (IsInt64()) return static_cast<double>(int_val_);
        return fallback;
    }

    const std::string& AsString() const noexcept { return str_val_; }
    const ArrayType& AsArray() const noexcept { return arr_val_; }
    ArrayType& AsArray() noexcept { return arr_val_; }
    const ObjectType& AsObject() const noexcept { return obj_val_; }
    ObjectType& AsObject() noexcept { return obj_val_; }

    /* Array 操作 */
    void PushBack(JsonValue v) {
        if (type_ != JsonType::Array) {
            type_ = JsonType::Array;
            arr_val_.clear();
        }
        arr_val_.push_back(std::move(v));
    }

    /* Object 查詢與設值（保留插入順序；重複鍵則更新既有項目） */
    const JsonValue* Find(std::string_view key) const noexcept {
        if (type_ != JsonType::Object) return nullptr;
        for (const auto& kv : obj_val_) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    JsonValue* Find(std::string_view key) noexcept {
        if (type_ != JsonType::Object) return nullptr;
        for (auto& kv : obj_val_) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    void Set(std::string key, JsonValue val) {
        if (type_ != JsonType::Object) {
            type_ = JsonType::Object;
            obj_val_.clear();
        }
        for (auto& kv : obj_val_) {
            if (kv.first == key) {
                kv.second = std::move(val);
                return;
            }
        }
        obj_val_.emplace_back(std::move(key), std::move(val));
    }

private:
    JsonType    type_       = JsonType::Null;
    bool        bool_val_   = false;
    int64_t     int_val_    = 0;
    double      double_val_ = 0.0;
    std::string str_val_;
    ArrayType   arr_val_;
    ObjectType  obj_val_;
};

/*
 * 解析 UTF-8 JSON 字串。
 * 成功回傳 true；失敗回傳 false 並填入 out_error（含行號、欄號與原因）。
 * max_depth 用於防止惡意過深巢狀導致堆疊溢位。
 */
bool ParseJson(
    std::string_view input,
    JsonValue&       out_value,
    JsonError&       out_error,
    size_t           max_depth = 128
);

/* 將 JsonValue 序列化為標準 UTF-8 JSON 字串 */
std::string SerializeJson(
    const JsonValue& value,
    bool             pretty = false,
    int              indent_spaces = 2
);

} /* namespace rpa */

#endif /* RPA_JSON_H */
