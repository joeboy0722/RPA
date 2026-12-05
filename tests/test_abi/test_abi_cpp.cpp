/*
 * test_abi_cpp.cpp — 驗證 C++17 相容性、struct_size 容量保護與版本巨集
 */

#include "../test_framework.h"
#include "rpa_abi.h"
#include "rpa_types.h"
#include "rpa_module_api.h"
#include "rpa_module_ui_api.h"
#include "rpa_engine_api.h"

extern "C" int test_sdk_pure_c_entry(void);

RPA_TEST_CASE(pure_c11_compatibility) {
    RPA_EXPECT_EQ(test_sdk_pure_c_entry(), 0);
}

RPA_TEST_CASE(version_macros) {
    uint32_t ver = RPA_MAKE_VERSION(2, 15);
    RPA_EXPECT_EQ(RPA_VERSION_MAJOR(ver), 2u);
    RPA_EXPECT_EQ(RPA_VERSION_MINOR(ver), 15u);
    RPA_EXPECT_EQ(RPA_ABI_VERSION_CURRENT, RPA_MAKE_VERSION(1u, 0u));
}

RPA_TEST_CASE(struct_size_bounds_check) {
    /* 模擬舊版呼叫端僅提供極小 struct_size */
    uint32_t tiny_size = static_cast<uint32_t>(offsetof(RpaModuleVTable, abi_version));
    RPA_EXPECT_TRUE(RPA_STRUCT_CAN_WRITE(tiny_size, RpaModuleVTable, struct_size));
    RPA_EXPECT_TRUE(!RPA_STRUCT_CAN_WRITE(tiny_size, RpaModuleVTable, abi_version));
    RPA_EXPECT_TRUE(!RPA_STRUCT_CAN_WRITE(tiny_size, RpaModuleVTable, release_outputs));

    /* 完整 struct_size 應涵蓋至尾端欄位 */
    uint32_t full_size = static_cast<uint32_t>(sizeof(RpaModuleVTable));
    RPA_EXPECT_TRUE(RPA_STRUCT_CAN_WRITE(full_size, RpaModuleVTable, release_outputs));
}

RPA_TEST_CASE(custom_type_ops_header) {
    RpaCustomTypeOpsHeader hdr{};
    hdr.struct_size      = sizeof(RpaCustomTypeOpsHeader);
    hdr.contract_version = RPA_MAKE_VERSION(1, 2);

    RpaOpaqueRef ref{};
    ref.type_name    = "ext.test.handle";
    ref.type_version = RPA_MAKE_VERSION(1, 2);
    ref.ops_vtable   = &hdr;

    RPA_EXPECT_EQ(RPA_VERSION_MAJOR(ref.type_version), 1u);
    RPA_EXPECT_EQ(RPA_VERSION_MINOR(ref.type_version), 2u);
    RPA_EXPECT_TRUE(ref.ops_vtable->struct_size == sizeof(RpaCustomTypeOpsHeader));
}

int main() {
    RPA_RUN_TEST(pure_c11_compatibility);
    RPA_RUN_TEST(version_macros);
    RPA_RUN_TEST(struct_size_bounds_check);
    RPA_RUN_TEST(custom_type_ops_header);
    RPA_TEST_SUMMARY();
}
