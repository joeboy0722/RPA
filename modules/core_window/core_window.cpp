/*
 * core_window.cpp — 視窗搜尋與狀態操控功能模塊 DLL (core.window.dll)
 *
 * module_id: "core.window.find"
 * 功能：透過 Win32 EnumWindows 依標題子字串與視窗類別名稱搜尋視窗，
 *       輸出 WindowHandle、Rect、found 與 matched_title，支援雙控制流出口 ("found" / "not_found")。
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
        std::snprintf(err->source, sizeof(err->source), "%s", "core.window.find");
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

RpaValue MakeBoolValue(bool b) {
    RpaValue v{};
    v.type_id      = RPA_TYPE_BOOL;
    v.data.as_bool = b ? 1 : 0;
    return v;
}

const RpaExecPortDescriptor kExecIn[] = {
    { "in", "進入", 1, {0,0,0}, "控制流進入" }
};

const RpaExecPortDescriptor kExecOut[] = {
    { "found",     "已找到", 1, {0,0,0}, "找到符合條件的視窗時進入" },
    { "not_found", "未找到", 1, {0,0,0}, "未找到符合條件的視窗時進入" }
};

const RpaInputPortDescriptor kInputs[] = {
    { "title_contains", "標題包含文字", RPA_TYPE_STRING, nullptr, 0, 0, {0,0,0}, MakeStrValue(""), "覆寫要搜尋的視窗標題子字串" },
    { "class_name",     "視窗類別名稱", RPA_TYPE_STRING, nullptr, 0, 0, {0,0,0}, MakeStrValue(""), "覆寫要精確比對的視窗類別名" }
};

const RpaOutputPortDescriptor kOutputs[] = {
    { "window_handle", "視窗控制代碼", RPA_TYPE_WINDOW_HANDLE, nullptr, 0, 1, {0,0,0}, "找到的目標視窗 HWND" },
    { "window_rect",   "視窗矩形區域", RPA_TYPE_RECT,          nullptr, 0, 1, {0,0,0}, "目標視窗的螢幕座標矩形" },
    { "found",         "是否找到",     RPA_TYPE_BOOL,          nullptr, 0, 0, {0,0,0}, "布林搜尋結果" },
    { "matched_title", "完整視窗標題", RPA_TYPE_STRING,        nullptr, 0, 0, {0,0,0}, "實際匹配到的視窗標題" }
};

const RpaConfigParamDescriptor kParams[] = {
    { "title_contains", "標題包含文字", RPA_TYPE_STRING, 0, 1, {0,0}, MakeStrValue(""), nullptr, "目標視窗標題應包含的 UTF-8 子字串" },
    { "class_name",     "視窗類別名稱", RPA_TYPE_STRING, 0, 1, {0,0}, MakeStrValue(""), nullptr, "目標視窗 Win32 類別名稱" },
    { "only_visible",   "僅搜尋可見視窗", RPA_TYPE_BOOL, 0, 0, {0,0}, MakeBoolValue(true), nullptr, "是否忽略隱藏視窗" },
    { "activate",       "找到後啟用前景", RPA_TYPE_BOOL, 0, 0, {0,0}, MakeBoolValue(false), nullptr, "是否於找到後切換至前景" }
};

const RpaModuleDescriptor kDescriptor = {
    sizeof(RpaModuleDescriptor),
    "core.window.find",
    "搜尋視窗",
    "系統/視窗",
    { 1, 0, 0, 0 },
    "依標題或類別名稱搜尋視窗並輸出控制代碼與座標矩形",
    RPA_NODE_ACTION,
    RPA_CAP_STATELESS,
    nullptr,
    kExecIn,  1,
    kExecOut, 2,
    kInputs,  2,
    kOutputs, 4,
    kParams,  4,
    nullptr
};

struct WindowModuleCtx {
    RpaHostContext host{};
};

struct WindowInstance {
    std::string title_contains;
    std::string class_name;
    bool        only_visible = true;
    bool        activate     = false;
};

struct WindowOutputBlock {
    RpaPortValue items[4]{};
    std::string  title_storage;
};

struct EnumSearchCtx {
    std::string title_filter;
    std::string class_filter;
    bool        only_visible = true;
    HWND        found_hwnd   = nullptr;
    RECT        found_rect{};
    std::string found_title;
};

BOOL CALLBACK EnumWindowProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumSearchCtx*>(lParam);
    if (!ctx) return FALSE;

    if (ctx->only_visible && !::IsWindowVisible(hwnd)) {
        return TRUE;
    }

    if (!ctx->class_filter.empty()) {
        wchar_t cls_buf[256]{};
        int clen = ::GetClassNameW(hwnd, cls_buf, 256);
        std::string cls_utf8 = rpa::WideToUtf8(std::wstring_view(cls_buf, clen > 0 ? clen : 0));
        if (cls_utf8 != ctx->class_filter) {
            return TRUE;
        }
    }

    int tlen = ::GetWindowTextLengthW(hwnd);
    std::string title_utf8;
    if (tlen > 0) {
        std::wstring wtitle(static_cast<size_t>(tlen + 1), L'\0');
        int got = ::GetWindowTextW(hwnd, wtitle.data(), tlen + 1);
        wtitle.resize(static_cast<size_t>(got > 0 ? got : 0));
        title_utf8 = rpa::WideToUtf8(wtitle);
    }

    if (!ctx->title_filter.empty() && title_utf8.find(ctx->title_filter) == std::string::npos) {
        return TRUE;
    }

    RECT rc{};
    ::GetWindowRect(hwnd, &rc);
    ctx->found_hwnd  = hwnd;
    ctx->found_rect  = rc;
    ctx->found_title = std::move(title_utf8);
    return FALSE;
}

const RpaPortValue* FindInput(const RpaPortValueList* inputs, const char* port_id) {
    if (!inputs || !inputs->items || !port_id) return nullptr;
    for (size_t i = 0; i < inputs->count; ++i) {
        if (inputs->items[i].port_id && std::strcmp(inputs->items[i].port_id, port_id) == 0) {
            return &inputs->items[i];
        }
    }
    return nullptr;
}

RpaStatus RPA_CALL Win_GetDescriptor(const RpaModuleDescriptor** out_desc) {
    try {
        if (!out_desc) return RPA_ERR_INVALID_ARG;
        *out_desc = &kDescriptor;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Win_ModuleInit(const RpaHostContext* host_ctx, RpaModuleHandle* out_mod) {
    try {
        if (!out_mod) return RPA_ERR_INVALID_ARG;
        auto* mod = new (std::nothrow) WindowModuleCtx();
        if (!mod) return RPA_ERR_OUT_OF_MEMORY;
        if (host_ctx) mod->host = *host_ctx;
        *out_mod = static_cast<RpaModuleHandle>(mod);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Win_ModuleShutdown(RpaModuleHandle mod) {
    try {
        delete static_cast<WindowModuleCtx*>(mod);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Win_InstanceCreate(RpaModuleHandle mod, RpaInstanceHandle* out_inst) {
    try {
        if (!mod || !out_inst) return RPA_ERR_INVALID_ARG;
        auto* inst = new (std::nothrow) WindowInstance();
        if (!inst) return RPA_ERR_OUT_OF_MEMORY;
        *out_inst = static_cast<RpaInstanceHandle>(inst);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Win_InstanceConfigure(RpaInstanceHandle inst_handle, const char* config_utf8, size_t config_len) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<WindowInstance*>(inst_handle);
        if (!config_utf8 || config_len == 0) return RPA_OK;

        rpa::JsonValue root;
        rpa::JsonError jerr;
        if (!rpa::ParseJson(std::string_view(config_utf8, config_len), root, jerr) || !root.IsObject()) {
            return RPA_ERR_INVALID_ARG;
        }
        if (const auto* v = root.Find("title_contains")) { if (!v->IsString()) return RPA_ERR_TYPE_MISMATCH; inst->title_contains = v->AsString(); }
        if (const auto* v = root.Find("class_name"))     { if (!v->IsString()) return RPA_ERR_TYPE_MISMATCH; inst->class_name     = v->AsString(); }
        if (const auto* v = root.Find("only_visible"))   { if (!v->IsBool())   return RPA_ERR_TYPE_MISMATCH; inst->only_visible   = v->AsBool(); }
        if (const auto* v = root.Find("activate"))       { if (!v->IsBool())   return RPA_ERR_TYPE_MISMATCH; inst->activate       = v->AsBool(); }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Win_InstanceValidate(RpaInstanceHandle inst_handle, RpaErrorInfo* out_err) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const WindowInstance*>(inst_handle);
        if (inst->title_contains.empty() && inst->class_name.empty()) {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "title_contains 與 class_name 不可同時為空");
            return RPA_ERR_VALIDATION_FAILED;
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Win_InstanceDestroy(RpaInstanceHandle inst_handle) {
    try {
        delete static_cast<WindowInstance*>(inst_handle);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Win_InstanceExecute(
    RpaInstanceHandle          inst_handle,
    const RpaExecutionContext* /*exec_ctx*/,
    const RpaPortValueList*    inputs,
    RpaPortValueList*          outputs,
    RpaExecResult*             exec_result
) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const WindowInstance*>(inst_handle);

        EnumSearchCtx search;
        search.title_filter = inst->title_contains;
        search.class_filter = inst->class_name;
        search.only_visible = inst->only_visible;

        if (const RpaPortValue* tv = FindInput(inputs, "title_contains")) {
            if (tv->value.type_id == RPA_TYPE_STRING && tv->value.data.as_string.data && tv->value.data.as_string.length > 0) {
                search.title_filter.assign(tv->value.data.as_string.data, tv->value.data.as_string.length);
            } else if (tv->value.type_id != RPA_TYPE_NULL && tv->value.type_id != RPA_TYPE_STRING) {
                FillExecError(exec_result, RPA_ERR_TYPE_MISMATCH, "title_contains 型態必須為 String");
                return RPA_ERR_TYPE_MISMATCH;
            }
        }
        if (const RpaPortValue* cv = FindInput(inputs, "class_name")) {
            if (cv->value.type_id == RPA_TYPE_STRING && cv->value.data.as_string.data && cv->value.data.as_string.length > 0) {
                search.class_filter.assign(cv->value.data.as_string.data, cv->value.data.as_string.length);
            } else if (cv->value.type_id != RPA_TYPE_NULL && cv->value.type_id != RPA_TYPE_STRING) {
                FillExecError(exec_result, RPA_ERR_TYPE_MISMATCH, "class_name 型態必須為 String");
                return RPA_ERR_TYPE_MISMATCH;
            }
        }

        if (search.title_filter.empty() && search.class_filter.empty()) {
            FillExecError(exec_result, RPA_ERR_VALIDATION_FAILED, "title_contains 與 class_name 不可同時為空");
            return RPA_ERR_VALIDATION_FAILED;
        }

        ::EnumWindows(&EnumWindowProc, reinterpret_cast<LPARAM>(&search));

        const bool is_found = (search.found_hwnd != nullptr);
        if (is_found && inst->activate) {
            if (::IsIconic(search.found_hwnd)) {
                ::ShowWindow(search.found_hwnd, SW_RESTORE);
            }
            ::SetForegroundWindow(search.found_hwnd);
        }

        if (outputs) {
            auto* blk = new (std::nothrow) WindowOutputBlock();
            if (!blk) return RPA_ERR_OUT_OF_MEMORY;
            blk->title_storage = std::move(search.found_title);

            blk->items[0].port_id = "window_handle";
            blk->items[0].value.type_id = RPA_TYPE_WINDOW_HANDLE;
            blk->items[0].value.data.as_handle = is_found
                ? static_cast<uint64_t>(reinterpret_cast<uintptr_t>(search.found_hwnd)) : 0ULL;

            blk->items[1].port_id = "window_rect";
            blk->items[1].value.type_id = RPA_TYPE_RECT;
            blk->items[1].value.data.as_rect.x      = is_found ? search.found_rect.left : 0;
            blk->items[1].value.data.as_rect.y      = is_found ? search.found_rect.top  : 0;
            blk->items[1].value.data.as_rect.width  = is_found ? (search.found_rect.right - search.found_rect.left) : 0;
            blk->items[1].value.data.as_rect.height = is_found ? (search.found_rect.bottom - search.found_rect.top) : 0;

            blk->items[2].port_id = "found";
            blk->items[2].value   = MakeBoolValue(is_found);

            blk->items[3].port_id = "matched_title";
            blk->items[3].value.type_id = RPA_TYPE_STRING;
            blk->items[3].value.data.as_string.data   = blk->title_storage.data();
            blk->items[3].value.data.as_string.length = blk->title_storage.size();

            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, items))        outputs->items = blk->items;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, count))        outputs->count = 4;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, internal_ctx)) outputs->internal_ctx = blk;
        }

        if (exec_result && RPA_STRUCT_CAN_WRITE(exec_result->struct_size, RpaExecResult, next_exec_port_id)) {
            exec_result->next_exec_port_id = is_found ? "found" : "not_found";
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Win_InstanceCancel(RpaInstanceHandle inst_handle) {
    return inst_handle ? RPA_OK : RPA_ERR_INVALID_ARG;
}

void RPA_CALL Win_ReleaseOutputs(RpaInstanceHandle /*inst*/, RpaPortValueList* outputs) {
    try {
        if (!outputs) return;
        delete static_cast<WindowOutputBlock*>(outputs->internal_ctx);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, get_descriptor))     out_vtable->get_descriptor     = &Win_GetDescriptor;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_init))        out_vtable->module_init        = &Win_ModuleInit;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_shutdown))    out_vtable->module_shutdown    = &Win_ModuleShutdown;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_create))    out_vtable->instance_create    = &Win_InstanceCreate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_configure)) out_vtable->instance_configure = &Win_InstanceConfigure;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_validate))  out_vtable->instance_validate  = &Win_InstanceValidate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_destroy))   out_vtable->instance_destroy   = &Win_InstanceDestroy;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_execute))   out_vtable->instance_execute   = &Win_InstanceExecute;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_cancel))    out_vtable->instance_cancel    = &Win_InstanceCancel;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, release_outputs))    out_vtable->release_outputs    = &Win_ReleaseOutputs;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
