/*
 * core_delay.cpp — 基礎延遲功能模塊 DLL (core.delay.dll)
 *
 * 功能：精確等待指定毫秒數，並透過實例專屬 Win32 Event 與 ExecutionContext
 *       提供的雙重中止信號實現毫秒級協作式中止。
 */

#include "rpa_module_api.h"
#include "rpa_json.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

namespace {

void FillErrorInfo(RpaErrorInfo* err, RpaStatus code, const char* msg) {
    if (!err) return;
    if (RPA_STRUCT_CAN_WRITE(err->struct_size, RpaErrorInfo, code)) {
        err->code = code;
    }
    if (RPA_STRUCT_CAN_WRITE(err->struct_size, RpaErrorInfo, message) && msg) {
        std::snprintf(err->message, sizeof(err->message), "%s", msg);
    }
    if (RPA_STRUCT_CAN_WRITE(err->struct_size, RpaErrorInfo, source)) {
        std::snprintf(err->source, sizeof(err->source), "%s", "core.delay");
    }
}

void FillExecError(RpaExecResult* exec_result, RpaStatus code, const char* msg) {
    if (!exec_result || !RPA_STRUCT_CAN_WRITE(exec_result->struct_size, RpaExecResult, error_info)) {
        return;
    }
    if (exec_result->error_info.struct_size == 0) {
        exec_result->error_info.struct_size = sizeof(RpaErrorInfo);
    }
    FillErrorInfo(&exec_result->error_info, code, msg);
}

RpaValue MakeNullValue() {
    RpaValue val{};
    val.type_id = RPA_TYPE_NULL;
    return val;
}

RpaValue MakeIntValue(int64_t v) {
    RpaValue val{};
    val.type_id = RPA_TYPE_INT64;
    val.data.as_int = v;
    return val;
}

const RpaExecPortDescriptor kExecIn[] = {
    { "in", "進入", 1, {0,0,0}, "控制流進入" }
};

const RpaExecPortDescriptor kExecOut[] = {
    { "next", "下一步", 1, {0,0,0}, "等待完成後繼續" }
};

const RpaInputPortDescriptor kInputs[] = {
    { "duration_ms", "延遲時間 (毫秒)", RPA_TYPE_INT64, nullptr, 0, 1, {0,0,0}, MakeNullValue(), "覆寫等待毫秒數（未連線且留空時使用節點設定）" }
};

const RpaOutputPortDescriptor kOutputs[] = {
    { "elapsed_ms", "實際耗時 (毫秒)", RPA_TYPE_INT64, nullptr, 0, 0, {0,0,0}, "實際等待經過的毫秒數" }
};

const RpaConfigParamDescriptor kParams[] = {
    {
        "default_duration_ms",
        "預設延遲時間 (毫秒)",
        RPA_TYPE_INT64,
        0,
        1,
        {0,0},
        MakeIntValue(1000),
        "{\"min\":0,\"max\":86400000}",
        "當未連線指定 duration_ms 時使用的預設等待毫秒數"
    }
};

const RpaModuleDescriptor kDescriptor = {
    sizeof(RpaModuleDescriptor),
    "core.delay",
    "延遲等待",
    "基礎/時間",
    { 1, 0, 0, 0 },
    "等待指定毫秒數，支援協作式即時中止",
    RPA_NODE_ACTION,
    RPA_CAP_SUPPORTS_CANCEL | RPA_CAP_STATELESS,
    nullptr,
    kExecIn,  1,
    kExecOut, 1,
    kInputs,  1,
    kOutputs, 1,
    kParams,  1,
    nullptr
};

struct DelayModuleCtx {
    RpaHostContext host{};
};

struct DelayInstance {
    int64_t           default_duration_ms = 1000;
    HANDLE            cancel_event        = nullptr;
    std::atomic<bool> cancelled{false};
};

struct DelayOutputBlock {
    RpaPortValue item{};
};

const RpaPortValue* FindInput(const RpaPortValueList* inputs, const char* port_id) {
    if (!inputs || !inputs->items || !port_id) return nullptr;
    for (size_t i = 0; i < inputs->count; ++i) {
        if (inputs->items[i].port_id && std::strcmp(inputs->items[i].port_id, port_id) == 0) {
            return &inputs->items[i];
        }
    }
    return nullptr;
}

RpaStatus RPA_CALL Delay_GetDescriptor(const RpaModuleDescriptor** out_desc) {
    try {
        if (!out_desc) return RPA_ERR_INVALID_ARG;
        *out_desc = &kDescriptor;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Delay_ModuleInit(const RpaHostContext* host_ctx, RpaModuleHandle* out_mod) {
    try {
        if (!out_mod) return RPA_ERR_INVALID_ARG;
        auto* mod = new (std::nothrow) DelayModuleCtx();
        if (!mod) return RPA_ERR_OUT_OF_MEMORY;
        if (host_ctx) {
            mod->host = *host_ctx;
        }
        *out_mod = static_cast<RpaModuleHandle>(mod);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Delay_ModuleShutdown(RpaModuleHandle mod) {
    try {
        delete static_cast<DelayModuleCtx*>(mod);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Delay_InstanceCreate(RpaModuleHandle mod, RpaInstanceHandle* out_inst) {
    try {
        if (!mod || !out_inst) return RPA_ERR_INVALID_ARG;
        auto* inst = new (std::nothrow) DelayInstance();
        if (!inst) return RPA_ERR_OUT_OF_MEMORY;

        inst->cancel_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!inst->cancel_event) {
            delete inst;
            return RPA_ERR_INTERNAL;
        }
        *out_inst = static_cast<RpaInstanceHandle>(inst);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Delay_InstanceConfigure(RpaInstanceHandle inst_handle, const char* config_utf8, size_t config_len) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<DelayInstance*>(inst_handle);

        if (!config_utf8 || config_len == 0) {
            inst->default_duration_ms = 1000;
            return RPA_OK;
        }

        rpa::JsonValue root;
        rpa::JsonError jerr;
        if (!rpa::ParseJson(std::string_view(config_utf8, config_len), root, jerr) || !root.IsObject()) {
            return RPA_ERR_INVALID_ARG;
        }

        if (const auto* dv = root.Find("default_duration_ms")) {
            if (!dv->IsInt64()) return RPA_ERR_TYPE_MISMATCH;
            inst->default_duration_ms = dv->AsInt64();
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Delay_InstanceValidate(RpaInstanceHandle inst_handle, RpaErrorInfo* out_err) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const DelayInstance*>(inst_handle);
        if (inst->default_duration_ms < 0 || inst->default_duration_ms > 86400000LL) {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "default_duration_ms 必須介於 0 與 86400000 之間");
            return RPA_ERR_VALIDATION_FAILED;
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Delay_InstanceDestroy(RpaInstanceHandle inst_handle) {
    try {
        auto* inst = static_cast<DelayInstance*>(inst_handle);
        if (!inst) return;
        if (inst->cancel_event) {
            ::CloseHandle(inst->cancel_event);
            inst->cancel_event = nullptr;
        }
        delete inst;
    } catch (...) {
    }
}

RpaStatus RPA_CALL Delay_InstanceExecute(
    RpaInstanceHandle          inst_handle,
    const RpaExecutionContext* exec_ctx,
    const RpaPortValueList*    inputs,
    RpaPortValueList*          outputs,
    RpaExecResult*             exec_result
) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<DelayInstance*>(inst_handle);

        /* 每次執行開始時重設實例中止狀態 */
        inst->cancelled.store(false, std::memory_order_release);
        ::ResetEvent(inst->cancel_event);

        int64_t target_ms = inst->default_duration_ms;
        if (const RpaPortValue* p = FindInput(inputs, "duration_ms")) {
            if (p->value.type_id == RPA_TYPE_INT64) {
                target_ms = p->value.data.as_int;
            } else if (p->value.type_id != RPA_TYPE_NULL) {
                FillExecError(exec_result, RPA_ERR_TYPE_MISMATCH, "duration_ms 型態必須為 Int64");
                return RPA_ERR_TYPE_MISMATCH;
            }
        }

        if (target_ms < 0) {
            FillExecError(exec_result, RPA_ERR_VALIDATION_FAILED, "duration_ms 不得為負數");
            return RPA_ERR_VALIDATION_FAILED;
        }

        if (exec_ctx && exec_ctx->is_cancelled && exec_ctx->is_cancelled(exec_ctx->ctx)) {
            return RPA_ERR_CANCELLED;
        }

        LARGE_INTEGER freq{}, start_tick{}, end_tick{};
        ::QueryPerformanceFrequency(&freq);
        ::QueryPerformanceCounter(&start_tick);

        if (target_ms > 0) {
            HANDLE wait_handles[2] = { inst->cancel_event, nullptr };
            DWORD handle_count = 1;
            if (exec_ctx && exec_ctx->get_cancel_event) {
                HANDLE ctx_evt = static_cast<HANDLE>(exec_ctx->get_cancel_event(exec_ctx->ctx));
                if (ctx_evt && ctx_evt != INVALID_HANDLE_VALUE) {
                    wait_handles[1] = ctx_evt;
                    handle_count = 2;
                }
            }

            DWORD timeout_dw = (target_ms > 0x7FFFFFFFLL) ? 0x7FFFFFFFu : static_cast<DWORD>(target_ms);
            DWORD wr = ::WaitForMultipleObjects(handle_count, wait_handles, FALSE, timeout_dw);
            if (wr == WAIT_OBJECT_0 || wr == (WAIT_OBJECT_0 + 1)) {
                return RPA_ERR_CANCELLED;
            }
        }

        if (inst->cancelled.load(std::memory_order_acquire) ||
            (exec_ctx && exec_ctx->is_cancelled && exec_ctx->is_cancelled(exec_ctx->ctx))) {
            return RPA_ERR_CANCELLED;
        }

        ::QueryPerformanceCounter(&end_tick);
        int64_t elapsed_ms = static_cast<int64_t>(
            ((end_tick.QuadPart - start_tick.QuadPart) * 1000LL) / freq.QuadPart
        );

        if (outputs) {
            auto* block = new (std::nothrow) DelayOutputBlock();
            if (!block) return RPA_ERR_OUT_OF_MEMORY;
            block->item.port_id = "elapsed_ms";
            block->item.value   = MakeIntValue(elapsed_ms);

            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, items)) {
                outputs->items = &block->item;
            }
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, count)) {
                outputs->count = 1;
            }
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, internal_ctx)) {
                outputs->internal_ctx = block;
            }
        }

        if (exec_result && RPA_STRUCT_CAN_WRITE(exec_result->struct_size, RpaExecResult, next_exec_port_id)) {
            exec_result->next_exec_port_id = "next";
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Delay_InstanceCancel(RpaInstanceHandle inst_handle) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<DelayInstance*>(inst_handle);
        inst->cancelled.store(true, std::memory_order_release);
        if (inst->cancel_event) {
            ::SetEvent(inst->cancel_event);
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Delay_ReleaseOutputs(RpaInstanceHandle /*inst*/, RpaPortValueList* outputs) {
    try {
        if (!outputs) return;
        auto* block = static_cast<DelayOutputBlock*>(outputs->internal_ctx);
        delete block;
        outputs->items        = nullptr;
        outputs->count        = 0;
        outputs->internal_ctx = nullptr;
    } catch (...) {
    }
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

        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, abi_version))        out_vtable->abi_version        = RPA_ABI_VERSION_CURRENT;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, get_descriptor))     out_vtable->get_descriptor     = &Delay_GetDescriptor;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_init))        out_vtable->module_init        = &Delay_ModuleInit;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_shutdown))    out_vtable->module_shutdown    = &Delay_ModuleShutdown;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_create))    out_vtable->instance_create    = &Delay_InstanceCreate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_configure)) out_vtable->instance_configure = &Delay_InstanceConfigure;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_validate))  out_vtable->instance_validate  = &Delay_InstanceValidate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_destroy))   out_vtable->instance_destroy   = &Delay_InstanceDestroy;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_execute))   out_vtable->instance_execute   = &Delay_InstanceExecute;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_cancel))    out_vtable->instance_cancel    = &Delay_InstanceCancel;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, release_outputs))    out_vtable->release_outputs    = &Delay_ReleaseOutputs;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
