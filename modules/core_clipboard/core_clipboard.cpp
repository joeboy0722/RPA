/*
 * core_clipboard.cpp — 系統剪貼簿讀寫功能模塊 DLL (core.clipboard.dll)
 *
 * module_id: "core.clipboard"
 * 功能：使用 Win32 OpenClipboard / GetClipboardData / SetClipboardData 讀寫 UTF-8 文字。
 */

#include "rpa_module_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <new>
#include <string>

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
        std::snprintf(err->source, sizeof(err->source), "%s", "core.clipboard");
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

RpaValue MakeStrValue(const char* s) {
    RpaValue v{};
    v.type_id = RPA_TYPE_STRING;
    v.data.as_string.data   = s;
    v.data.as_string.length = s ? std::strlen(s) : 0;
    return v;
}

const RpaExecPortDescriptor kExecIn[] = {
    { "in", "進入", 1, {0,0,0}, "控制流進入" }
};

const RpaExecPortDescriptor kExecOut[] = {
    { "next", "下一步", 1, {0,0,0}, "剪貼簿操作完成後繼續" }
};

const RpaInputPortDescriptor kInputs[] = {
    { "text", "寫入文字", RPA_TYPE_STRING, nullptr, 0, 0, {0,0,0}, MakeStrValue(""), "set 模式下要寫入剪貼簿的 UTF-8 文字" }
};

const RpaOutputPortDescriptor kOutputs[] = {
    { "text", "剪貼簿文字", RPA_TYPE_STRING, nullptr, 0, 1, {0,0,0}, "讀取或寫入後的剪貼簿文字" }
};

const RpaConfigParamDescriptor kParams[] = {
    { "mode", "操作模式", RPA_TYPE_STRING, 1, 0, {0,0}, MakeStrValue("get"),
      "{\"enum\":[\"get\",\"set\"]}", "get: 讀取剪貼簿；set: 寫入剪貼簿" }
};

const RpaModuleDescriptor kDescriptor = {
    sizeof(RpaModuleDescriptor),
    "core.clipboard",
    "系統剪貼簿",
    "系統/剪貼簿",
    { 1, 0, 0, 0 },
    "讀取或寫入 Windows 系統剪貼簿純文字內容",
    RPA_NODE_ACTION,
    RPA_CAP_HAS_SIDE_EFFECTS,
    nullptr,
    kExecIn,  1,
    kExecOut, 1,
    kInputs,  1,
    kOutputs, 1,
    kParams,  1,
    nullptr
};

struct ClipboardModuleCtx {
    RpaHostContext host{};
};

struct ClipboardInstance {
    std::string mode = "get";
};

struct ClipboardOutputBlock {
    RpaPortValue item{};
    std::string  text_storage;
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

RpaStatus RPA_CALL Clip_GetDescriptor(const RpaModuleDescriptor** out_desc) {
    try {
        if (!out_desc) return RPA_ERR_INVALID_ARG;
        *out_desc = &kDescriptor;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Clip_ModuleInit(const RpaHostContext* host_ctx, RpaModuleHandle* out_mod) {
    try {
        if (!out_mod) return RPA_ERR_INVALID_ARG;
        auto* mod = new (std::nothrow) ClipboardModuleCtx();
        if (!mod) return RPA_ERR_OUT_OF_MEMORY;
        if (host_ctx) mod->host = *host_ctx;
        *out_mod = static_cast<RpaModuleHandle>(mod);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Clip_ModuleShutdown(RpaModuleHandle mod) {
    try {
        delete static_cast<ClipboardModuleCtx*>(mod);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Clip_InstanceCreate(RpaModuleHandle mod, RpaInstanceHandle* out_inst) {
    try {
        if (!mod || !out_inst) return RPA_ERR_INVALID_ARG;
        auto* inst = new (std::nothrow) ClipboardInstance();
        if (!inst) return RPA_ERR_OUT_OF_MEMORY;
        *out_inst = static_cast<RpaInstanceHandle>(inst);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Clip_InstanceConfigure(RpaInstanceHandle inst_handle, const char* config_utf8, size_t config_len) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<ClipboardInstance*>(inst_handle);
        if (!config_utf8 || config_len == 0) return RPA_OK;

        rpa::JsonValue root;
        rpa::JsonError jerr;
        if (!rpa::ParseJson(std::string_view(config_utf8, config_len), root, jerr) || !root.IsObject()) {
            return RPA_ERR_INVALID_ARG;
        }
        if (const auto* mv = root.Find("mode")) {
            if (!mv->IsString()) return RPA_ERR_TYPE_MISMATCH;
            inst->mode = mv->AsString();
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Clip_InstanceValidate(RpaInstanceHandle inst_handle, RpaErrorInfo* out_err) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const ClipboardInstance*>(inst_handle);
        if (inst->mode != "get" && inst->mode != "set") {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "mode 必須為 'get' 或 'set'");
            return RPA_ERR_VALIDATION_FAILED;
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Clip_InstanceDestroy(RpaInstanceHandle inst_handle) {
    try {
        delete static_cast<ClipboardInstance*>(inst_handle);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Clip_InstanceExecute(
    RpaInstanceHandle          inst_handle,
    const RpaExecutionContext* /*exec_ctx*/,
    const RpaPortValueList*    inputs,
    RpaPortValueList*          outputs,
    RpaExecResult*             exec_result
) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const ClipboardInstance*>(inst_handle);

        RpaErrorInfo val_err{};
        val_err.struct_size = sizeof(RpaErrorInfo);
        RpaStatus vst = Clip_InstanceValidate(inst_handle, &val_err);
        if (vst != RPA_OK) {
            FillExecError(exec_result, vst, val_err.message);
            return vst;
        }

        std::string result_text;
        if (inst->mode == "set") {
            if (const RpaPortValue* tv = FindInput(inputs, "text")) {
                if (tv->value.type_id == RPA_TYPE_STRING && tv->value.data.as_string.data) {
                    result_text.assign(tv->value.data.as_string.data, tv->value.data.as_string.length);
                } else if (tv->value.type_id != RPA_TYPE_NULL) {
                    FillExecError(exec_result, RPA_ERR_TYPE_MISMATCH, "text 型態必須為 String");
                    return RPA_ERR_TYPE_MISMATCH;
                }
            }

            std::wstring wtext = rpa::Utf8ToWide(result_text);
            size_t bytes = (wtext.size() + 1) * sizeof(wchar_t);
            HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (!hMem) return RPA_ERR_OUT_OF_MEMORY;

            void* locked = ::GlobalLock(hMem);
            if (locked) {
                std::memcpy(locked, wtext.c_str(), bytes);
                ::GlobalUnlock(hMem);
            }

            if (!::OpenClipboard(nullptr)) {
                ::GlobalFree(hMem);
                FillExecError(exec_result, RPA_ERR_INTERNAL, "無法開啟系統剪貼簿");
                return RPA_ERR_INTERNAL;
            }
            ::EmptyClipboard();
            if (!::SetClipboardData(CF_UNICODETEXT, hMem)) {
                ::CloseClipboard();
                ::GlobalFree(hMem);
                FillExecError(exec_result, RPA_ERR_INTERNAL, "寫入剪貼簿失敗");
                return RPA_ERR_INTERNAL;
            }
            ::CloseClipboard();
        } else {
            if (!::OpenClipboard(nullptr)) {
                FillExecError(exec_result, RPA_ERR_INTERNAL, "無法開啟系統剪貼簿");
                return RPA_ERR_INTERNAL;
            }
            HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
            if (hData) {
                const wchar_t* wptr = static_cast<const wchar_t*>(::GlobalLock(hData));
                if (wptr) {
                    result_text = rpa::WideToUtf8(wptr);
                    ::GlobalUnlock(hData);
                }
            }
            ::CloseClipboard();
        }

        if (outputs) {
            auto* blk = new (std::nothrow) ClipboardOutputBlock();
            if (!blk) return RPA_ERR_OUT_OF_MEMORY;
            blk->text_storage = std::move(result_text);

            blk->item.port_id = "text";
            blk->item.value.type_id = RPA_TYPE_STRING;
            blk->item.value.data.as_string.data   = blk->text_storage.data();
            blk->item.value.data.as_string.length = blk->text_storage.size();

            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, items))        outputs->items = &blk->item;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, count))        outputs->count = 1;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, internal_ctx)) outputs->internal_ctx = blk;
        }

        if (exec_result && RPA_STRUCT_CAN_WRITE(exec_result->struct_size, RpaExecResult, next_exec_port_id)) {
            exec_result->next_exec_port_id = "next";
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Clip_InstanceCancel(RpaInstanceHandle inst_handle) {
    return inst_handle ? RPA_OK : RPA_ERR_INVALID_ARG;
}

void RPA_CALL Clip_ReleaseOutputs(RpaInstanceHandle /*inst*/, RpaPortValueList* outputs) {
    try {
        if (!outputs) return;
        delete static_cast<ClipboardOutputBlock*>(outputs->internal_ctx);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, get_descriptor))     out_vtable->get_descriptor     = &Clip_GetDescriptor;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_init))        out_vtable->module_init        = &Clip_ModuleInit;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_shutdown))    out_vtable->module_shutdown    = &Clip_ModuleShutdown;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_create))    out_vtable->instance_create    = &Clip_InstanceCreate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_configure)) out_vtable->instance_configure = &Clip_InstanceConfigure;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_validate))  out_vtable->instance_validate  = &Clip_InstanceValidate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_destroy))   out_vtable->instance_destroy   = &Clip_InstanceDestroy;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_execute))   out_vtable->instance_execute   = &Clip_InstanceExecute;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_cancel))    out_vtable->instance_cancel    = &Clip_InstanceCancel;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, release_outputs))    out_vtable->release_outputs    = &Clip_ReleaseOutputs;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
