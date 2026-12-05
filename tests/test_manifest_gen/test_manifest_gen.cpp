/*
 * test_manifest_gen.cpp — 驗證 rpa_manifest_gen 產出之 .manifest.json 與 struct_size 截斷保護
 */

#include "../test_framework.h"
#include "rpa_module_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#include <cstring>
#include <string>

#ifndef RPA_TEST_SAMPLE_DLL_PATH
#error "必須定義 RPA_TEST_SAMPLE_DLL_PATH"
#endif

#ifndef RPA_TEST_SAMPLE_MANIFEST_PATH
#error "必須定義 RPA_TEST_SAMPLE_MANIFEST_PATH"
#endif

RPA_TEST_CASE(verify_generated_manifest_json) {
    std::string content;
    std::string err;
    RPA_EXPECT_TRUE(rpa::ReadFileUtf8(RPA_TEST_SAMPLE_MANIFEST_PATH, content, &err));

    rpa::JsonValue root;
    rpa::JsonError jerr;
    RPA_EXPECT_TRUE(rpa::ParseJson(content, root, jerr));

    RPA_EXPECT_EQ(root.Find("kind")->AsString(), std::string("module"));
    RPA_EXPECT_EQ(root.Find("module_id")->AsString(), std::string("test.sample.delay"));
    RPA_EXPECT_EQ(root.Find("display_name")->AsString(), std::string("測試延遲節點"));
    RPA_EXPECT_EQ(root.Find("version")->AsString(), std::string("1.0.0"));
    RPA_EXPECT_EQ(root.Find("node_kind")->AsString(), std::string("Action"));

    const auto* exec_in = root.Find("exec_in_ports");
    RPA_EXPECT_TRUE(exec_in != nullptr && exec_in->IsArray() && exec_in->AsArray().size() == 1);
    RPA_EXPECT_EQ(exec_in->AsArray()[0].Find("exec_port_id")->AsString(), std::string("in"));

    const auto* exec_out = root.Find("exec_out_ports");
    RPA_EXPECT_TRUE(exec_out != nullptr && exec_out->IsArray() && exec_out->AsArray().size() == 1);
    RPA_EXPECT_EQ(exec_out->AsArray()[0].Find("exec_port_id")->AsString(), std::string("next"));

    const auto* inputs = root.Find("input_ports");
    RPA_EXPECT_TRUE(inputs != nullptr && inputs->IsArray() && inputs->AsArray().size() == 1);
    RPA_EXPECT_EQ(inputs->AsArray()[0].Find("port_id")->AsString(), std::string("delay_ms"));
    RPA_EXPECT_EQ(inputs->AsArray()[0].Find("data_type")->AsString(), std::string("Int64"));
    RPA_EXPECT_EQ(inputs->AsArray()[0].Find("is_required")->AsBool(), true);
    RPA_EXPECT_EQ(inputs->AsArray()[0].Find("default_value")->AsInt64(), 100);

    const auto* outputs = root.Find("output_ports");
    RPA_EXPECT_TRUE(outputs != nullptr && outputs->IsArray() && outputs->AsArray().size() == 1);
    RPA_EXPECT_EQ(outputs->AsArray()[0].Find("default_visible")->AsBool(), false);
}

RPA_TEST_CASE(verify_dll_struct_size_protection) {
    rpa::SafeLibrary lib;
    std::string err;
    RPA_EXPECT_TRUE(lib.Load(RPA_TEST_SAMPLE_DLL_PATH, &err));

    auto query_fn = lib.GetSymbol<PFN_RpaModule_QueryInterface>(RPA_MODULE_QUERY_INTERFACE_SYMBOL);
    RPA_EXPECT_TRUE(query_fn != nullptr);

    /* 1. 傳入過小 struct_size 應回傳 RPA_ERR_BUFFER_TOO_SMALL */
    RpaModuleVTable tiny_vt{};
    tiny_vt.struct_size = static_cast<uint32_t>(offsetof(RpaModuleVTable, get_descriptor));
    RpaStatus st = query_fn(RPA_ABI_VERSION_CURRENT, &tiny_vt);
    RPA_EXPECT_EQ(st, RPA_ERR_BUFFER_TOO_SMALL);

    /* 2. 傳入部分大小（含 get_descriptor 但不含後續欄位）應成功且不越界寫入 */
    struct PartialVTable {
        RpaModuleVTable vt;
        uint64_t        sentinel;
    } partial{};
    partial.vt.struct_size = static_cast<uint32_t>(
        offsetof(RpaModuleVTable, get_descriptor) + sizeof(partial.vt.get_descriptor)
    );
    partial.sentinel = 0xDEADBEEFCAFEBABEULL;

    st = query_fn(RPA_ABI_VERSION_CURRENT, &partial.vt);
    RPA_EXPECT_EQ(st, RPA_OK);
    RPA_EXPECT_TRUE(partial.vt.get_descriptor != nullptr);
    RPA_EXPECT_EQ(partial.sentinel, 0xDEADBEEFCAFEBABEULL);
}

int main() {
    RPA_RUN_TEST(verify_generated_manifest_json);
    RPA_RUN_TEST(verify_dll_struct_size_protection);
    RPA_TEST_SUMMARY();
}
