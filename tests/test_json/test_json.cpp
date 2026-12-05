/*
 * test_json.cpp — RFC 8259 UTF-8 JSON 解析與序列化單元測試
 */

#include "../test_framework.h"
#include "rpa_json.h"

#include <cmath>
#include <string>

RPA_TEST_CASE(parse_primitives_and_utf8) {
    const char* raw = R"({
        "name": "自動登入測試",
        "enabled": true,
        "disabled": false,
        "empty": null,
        "count": -42,
        "ratio": 0.75,
        "sci": 1.5e2,
        "emoji": "\uD83D\uDE00",
        "escaped": "line1\nline2\t\"quoted\"\\"
    })";

    rpa::JsonValue root;
    rpa::JsonError err;
    bool ok = rpa::ParseJson(raw, root, err);
    RPA_EXPECT_TRUE(ok);
    RPA_EXPECT_TRUE(root.IsObject());
    RPA_EXPECT_EQ(root.Find("name")->AsString(), std::string("自動登入測試"));
    RPA_EXPECT_EQ(root.Find("enabled")->AsBool(), true);
    RPA_EXPECT_EQ(root.Find("disabled")->AsBool(), false);
    RPA_EXPECT_TRUE(root.Find("empty")->IsNull());
    RPA_EXPECT_EQ(root.Find("count")->AsInt64(), -42);
    RPA_EXPECT_TRUE(std::fabs(root.Find("ratio")->AsDouble() - 0.75) < 1e-9);
    RPA_EXPECT_TRUE(std::fabs(root.Find("sci")->AsDouble() - 150.0) < 1e-9);
    /* U+1F600 UTF-8 編碼為 F0 9F 98 80 */
    RPA_EXPECT_EQ(root.Find("emoji")->AsString(), std::string("\xF0\x9F\x98\x80"));
    RPA_EXPECT_EQ(root.Find("escaped")->AsString(), std::string("line1\nline2\t\"quoted\"\\"));
}

RPA_TEST_CASE(roundtrip_serialization) {
    rpa::JsonValue obj = rpa::JsonValue::MakeObject();
    obj.Set("module_id", "core.mouse.click");
    obj.Set("retries", static_cast<int64_t>(3));

    rpa::JsonValue arr = rpa::JsonValue::MakeArray();
    arr.PushBack("x");
    arr.PushBack("y");
    obj.Set("ports", std::move(arr));

    std::string text = rpa::SerializeJson(obj, true, 2);

    rpa::JsonValue parsed;
    rpa::JsonError err;
    RPA_EXPECT_TRUE(rpa::ParseJson(text, parsed, err));
    RPA_EXPECT_EQ(parsed.Find("module_id")->AsString(), std::string("core.mouse.click"));
    RPA_EXPECT_EQ(parsed.Find("retries")->AsInt64(), 3);
    RPA_EXPECT_EQ(parsed.Find("ports")->AsArray().size(), static_cast<size_t>(2));
    RPA_EXPECT_EQ(parsed.Find("ports")->AsArray()[1].AsString(), std::string("y"));
}

RPA_TEST_CASE(reject_invalid_inputs) {
    rpa::JsonValue out;
    rpa::JsonError err;

    /* 拒絕尾隨非空白字元 */
    RPA_EXPECT_TRUE(!rpa::ParseJson("{\"a\": 1} trailing", out, err));
    RPA_EXPECT_TRUE(!err.message.empty());

    /* 拒絕前導零 */
    RPA_EXPECT_TRUE(!rpa::ParseJson("0123", out, err));

    /* 拒絕未閉合字串與錯誤行號 */
    RPA_EXPECT_TRUE(!rpa::ParseJson("{\n  \"k\": \"unclosed\n}", out, err));
    RPA_EXPECT_TRUE(err.line >= 2);

    /* 深度限制防護 */
    std::string deep(40, '[');
    deep += std::string(40, ']');
    RPA_EXPECT_TRUE(!rpa::ParseJson(deep, out, err, 16));
}

int main() {
    RPA_RUN_TEST(parse_primitives_and_utf8);
    RPA_RUN_TEST(roundtrip_serialization);
    RPA_RUN_TEST(reject_invalid_inputs);
    RPA_TEST_SUMMARY();
}
