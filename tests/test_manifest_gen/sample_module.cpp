/*
 * sample_module.cpp — Phase 0 驗證用最小自描述功能模塊 DLL
 * 驗證純 C ABI、struct_size 容量保護與 rpa_manifest_gen 自動產生 Manifest。
 */

#include "rpa_module_api.h"
#include <cstring>

namespace {

const RpaExecPortDescriptor kExecIn[] = {
    { "in", "進入", 1, {0,0,0}, "控制流進入" }
};

const RpaExecPortDescriptor kExecOut[] = {
    { "next", "下一步", 1, {0,0,0}, "執行完成後繼續" }
};

static RpaValue MakeIntDefault(int64_t v) {
    RpaValue val{};
    val.type_id = RPA_TYPE_INT64;
    val.data.as_int = v;
    return val;
}

const RpaInputPortDescriptor kInputs[] = {
    { "delay_ms", "延遲毫秒", RPA_TYPE_INT64, nullptr, 0, 1, {0,0,0}, MakeIntDefault(100), "等待時間" }
};

const RpaOutputPortDescriptor kOutputs[] = {
    { "actual_ms", "實際耗時", RPA_TYPE_INT64, nullptr, 0, 0, {0,0,0}, "實際等待毫秒數" }
};

const RpaModuleDescriptor kDescriptor = {
    sizeof(RpaModuleDescriptor),
    "test.sample.delay",
    "測試延遲節點",
    "測試/基礎",
    { 1, 0, 0, 0 },
    "Phase 0 ABI 與 Manifest 產生驗證用最小模塊",
    RPA_NODE_ACTION,
    RPA_CAP_SUPPORTS_CANCEL | RPA_CAP_STATELESS,
    nullptr,
    kExecIn,  1,
    kExecOut, 1,
    kInputs,  1,
    kOutputs, 1,
    nullptr,  0,
    nullptr
};

RpaStatus RPA_CALL Sample_GetDescriptor(const RpaModuleDescriptor** out_desc) {
    if (!out_desc) return RPA_ERR_INVALID_ARG;
    *out_desc = &kDescriptor;
    return RPA_OK;
}

} /* namespace */

extern "C" RPA_EXPORT RpaStatus RPA_CALL RpaModule_QueryInterface(
    uint32_t         requested_abi_version,
    RpaModuleVTable* out_vtable
) {
    try {
        if (!out_vtable) return RPA_ERR_INVALID_ARG;
        if (RPA_VERSION_MAJOR(requested_abi_version) != RPA_ABI_VERSION_MAJOR) {
            return RPA_ERR_ABI_MISMATCH;
        }

        const uint32_t caller_size = out_vtable->struct_size;
        if (!RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, get_descriptor)) {
            return RPA_ERR_BUFFER_TOO_SMALL;
        }

        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, abi_version)) {
            out_vtable->abi_version = RPA_ABI_VERSION_CURRENT;
        }
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, get_descriptor)) {
            out_vtable->get_descriptor = &Sample_GetDescriptor;
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
