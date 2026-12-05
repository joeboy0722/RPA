/*
 * core_mouse.cpp — 基礎滑鼠操控功能模塊 DLL (core.mouse.dll)
 *
 * 功能：使用 Win32 SendInput 與 GetCursorPos 執行移動、點擊、雙擊、按下、放開與座標讀取，
 *       支援多螢幕虛擬桌面 (MOUSEEVENTF_VIRTUALDESK)。
 */

#include "rpa_module_api.h"
#include "rpa_json.h"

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
        std::snprintf(err->source, sizeof(err->source), "%s", "core.mouse.action");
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
    RpaValue v{};
    v.type_id = RPA_TYPE_NULL;
    return v;
}

RpaValue MakePointValue(int32_t x, int32_t y) {
    RpaValue v{};
    v.type_id = RPA_TYPE_POINT;
    v.data.as_point.x = x;
    v.data.as_point.y = y;
    return v;
}

RpaValue MakeStringValue(const char* s) {
    RpaValue v{};
    v.type_id = RPA_TYPE_STRING;
    v.data.as_string.data = s;
    v.data.as_string.length = s ? std::strlen(s) : 0;
    return v;
}

RpaValue MakeIntValue(int64_t val) {
    RpaValue v{};
    v.type_id = RPA_TYPE_INT64;
    v.data.as_int = val;
    return v;
}

const RpaExecPortDescriptor kExecIn[] = {
    { "in", "進入", 1, {0,0,0}, "控制流進入" }
};

const RpaExecPortDescriptor kExecOut[] = {
    { "next", "下一步", 1, {0,0,0}, "滑鼠操作完成後繼續" }
};

const RpaInputPortDescriptor kInputs[] = {
    { "position", "目標座標", RPA_TYPE_POINT, nullptr, 0, 0, {0,0,0}, MakeNullValue(),      "覆寫目標螢幕座標（未連線則使用節點設定之 X/Y）" },
    { "offset",   "座標偏移", RPA_TYPE_POINT, nullptr, 0, 0, {0,0,0}, MakePointValue(0, 0), "加總至目標座標的偏移量" }
};

const RpaOutputPortDescriptor kOutputs[] = {
    { "current_pos", "目前滑鼠座標", RPA_TYPE_POINT, nullptr, 0, 1, {0,0,0}, "執行完成後的游標螢幕座標" }
};

const RpaConfigParamDescriptor kParams[] = {
    { "action", "動作類型", RPA_TYPE_STRING, 1, 0, {0,0}, MakeStringValue("click"),
      "{\"enum\":[\"move\",\"click\",\"double_click\",\"down\",\"up\",\"get_pos\"]}", "滑鼠操作動作" },
    { "button", "按鍵", RPA_TYPE_STRING, 0, 0, {0,0}, MakeStringValue("left"),
      "{\"enum\":[\"left\",\"right\",\"middle\"]}", "滑鼠按鍵選擇" },
    { "x", "預設 X 座標", RPA_TYPE_INT64, 0, 0, {0,0}, MakeIntValue(0), nullptr, "未連線 position 時使用的 X 座標" },
    { "y", "預設 Y 座標", RPA_TYPE_INT64, 0, 0, {0,0}, MakeIntValue(0), nullptr, "未連線 position 時使用的 Y 座標" }
};

const RpaModuleDescriptor kDescriptor = {
    sizeof(RpaModuleDescriptor),
    "core.mouse.action",
    "滑鼠操控",
    "輸入操控/滑鼠",
    { 1, 0, 0, 0 },
    "執行滑鼠移動、點擊、雙擊、按下、放開或讀取游標座標",
    RPA_NODE_ACTION,
    RPA_CAP_HAS_SIDE_EFFECTS,
    nullptr,
    kExecIn,  1,
    kExecOut, 1,
    kInputs,  2,
    kOutputs, 1,
    kParams,  4,
    nullptr
};

struct MouseModuleCtx {
    RpaHostContext host{};
};

struct MouseInstance {
    std::string action = "click";
    std::string button = "left";
    int32_t     x      = 0;
    int32_t     y      = 0;
};

struct MouseOutputBlock {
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

bool IsValidAction(const std::string& a) {
    return a == "move" || a == "click" || a == "double_click" ||
           a == "down" || a == "up" || a == "get_pos";
}

bool IsValidButton(const std::string& b) {
    return b == "left" || b == "right" || b == "middle";
}

void SendMouseMoveAbs(int32_t x, int32_t y) {
    const int vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 1 || vh <= 1) return;

    LONG norm_x = static_cast<LONG>(((static_cast<int64_t>(x) - vx) * 65535LL) / (vw - 1));
    LONG norm_y = static_cast<LONG>(((static_cast<int64_t>(y) - vy) * 65535LL) / (vh - 1));

    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = norm_x;
    in.mi.dy = norm_y;
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    ::SendInput(1, &in, sizeof(INPUT));
}

void SendMouseButtonFlag(DWORD flag) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = flag;
    ::SendInput(1, &in, sizeof(INPUT));
}

RpaStatus RPA_CALL Mouse_GetDescriptor(const RpaModuleDescriptor** out_desc) {
    try {
        if (!out_desc) return RPA_ERR_INVALID_ARG;
        *out_desc = &kDescriptor;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Mouse_ModuleInit(const RpaHostContext* host_ctx, RpaModuleHandle* out_mod) {
    try {
        if (!out_mod) return RPA_ERR_INVALID_ARG;
        auto* mod = new (std::nothrow) MouseModuleCtx();
        if (!mod) return RPA_ERR_OUT_OF_MEMORY;
        if (host_ctx) mod->host = *host_ctx;
        *out_mod = static_cast<RpaModuleHandle>(mod);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Mouse_ModuleShutdown(RpaModuleHandle mod) {
    try {
        delete static_cast<MouseModuleCtx*>(mod);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Mouse_InstanceCreate(RpaModuleHandle mod, RpaInstanceHandle* out_inst) {
    try {
        if (!mod || !out_inst) return RPA_ERR_INVALID_ARG;
        auto* inst = new (std::nothrow) MouseInstance();
        if (!inst) return RPA_ERR_OUT_OF_MEMORY;
        *out_inst = static_cast<RpaInstanceHandle>(inst);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Mouse_InstanceConfigure(RpaInstanceHandle inst_handle, const char* config_utf8, size_t config_len) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<MouseInstance*>(inst_handle);
        if (!config_utf8 || config_len == 0) return RPA_OK;

        rpa::JsonValue root;
        rpa::JsonError jerr;
        if (!rpa::ParseJson(std::string_view(config_utf8, config_len), root, jerr) || !root.IsObject()) {
            return RPA_ERR_INVALID_ARG;
        }
        if (const auto* a = root.Find("action")) {
            if (!a->IsString()) return RPA_ERR_TYPE_MISMATCH;
            inst->action = a->AsString();
        }
        if (const auto* b = root.Find("button")) {
            if (!b->IsString()) return RPA_ERR_TYPE_MISMATCH;
            inst->button = b->AsString();
        }
        if (const auto* xv = root.Find("x")) {
            if (!xv->IsInt64()) return RPA_ERR_TYPE_MISMATCH;
            inst->x = static_cast<int32_t>(xv->AsInt64());
        }
        if (const auto* yv = root.Find("y")) {
            if (!yv->IsInt64()) return RPA_ERR_TYPE_MISMATCH;
            inst->y = static_cast<int32_t>(yv->AsInt64());
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Mouse_InstanceValidate(RpaInstanceHandle inst_handle, RpaErrorInfo* out_err) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const MouseInstance*>(inst_handle);
        if (!IsValidAction(inst->action)) {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "無效的滑鼠 action 設定");
            return RPA_ERR_VALIDATION_FAILED;
        }
        if (!IsValidButton(inst->button)) {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "無效的滑鼠 button 設定");
            return RPA_ERR_VALIDATION_FAILED;
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Mouse_InstanceDestroy(RpaInstanceHandle inst_handle) {
    try {
        delete static_cast<MouseInstance*>(inst_handle);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Mouse_InstanceExecute(
    RpaInstanceHandle          inst_handle,
    const RpaExecutionContext* /*exec_ctx*/,
    const RpaPortValueList*    inputs,
    RpaPortValueList*          outputs,
    RpaExecResult*             exec_result
) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const MouseInstance*>(inst_handle);

        if (!IsValidAction(inst->action) || !IsValidButton(inst->button)) {
            FillExecError(exec_result, RPA_ERR_VALIDATION_FAILED, "滑鼠節點設定無效");
            return RPA_ERR_VALIDATION_FAILED;
        }

        int32_t target_x = inst->x;
        int32_t target_y = inst->y;

        if (const RpaPortValue* pos = FindInput(inputs, "position")) {
            if (pos->value.type_id == RPA_TYPE_POINT) {
                target_x = pos->value.data.as_point.x;
                target_y = pos->value.data.as_point.y;
            } else if (pos->value.type_id != RPA_TYPE_NULL) {
                return RPA_ERR_TYPE_MISMATCH;
            }
        }
        if (const RpaPortValue* off = FindInput(inputs, "offset")) {
            if (off->value.type_id == RPA_TYPE_POINT) {
                target_x += off->value.data.as_point.x;
                target_y += off->value.data.as_point.y;
            } else if (off->value.type_id != RPA_TYPE_NULL) {
                return RPA_ERR_TYPE_MISMATCH;
            }
        }

        DWORD down_flag = MOUSEEVENTF_LEFTDOWN;
        DWORD up_flag   = MOUSEEVENTF_LEFTUP;
        if (inst->button == "right") {
            down_flag = MOUSEEVENTF_RIGHTDOWN;
            up_flag   = MOUSEEVENTF_RIGHTUP;
        } else if (inst->button == "middle") {
            down_flag = MOUSEEVENTF_MIDDLEDOWN;
            up_flag   = MOUSEEVENTF_MIDDLEUP;
        }

        if (inst->action != "get_pos") {
            SendMouseMoveAbs(target_x, target_y);
        }

        if (inst->action == "click") {
            SendMouseButtonFlag(down_flag);
            SendMouseButtonFlag(up_flag);
        } else if (inst->action == "double_click") {
            SendMouseButtonFlag(down_flag);
            SendMouseButtonFlag(up_flag);
            SendMouseButtonFlag(down_flag);
            SendMouseButtonFlag(up_flag);
        } else if (inst->action == "down") {
            SendMouseButtonFlag(down_flag);
        } else if (inst->action == "up") {
            SendMouseButtonFlag(up_flag);
        }

        POINT cur{};
        ::GetCursorPos(&cur);

        if (outputs) {
            auto* block = new (std::nothrow) MouseOutputBlock();
            if (!block) return RPA_ERR_OUT_OF_MEMORY;
            block->item.port_id = "current_pos";
            block->item.value   = MakePointValue(static_cast<int32_t>(cur.x), static_cast<int32_t>(cur.y));

            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, items))        outputs->items = &block->item;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, count))        outputs->count = 1;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, internal_ctx)) outputs->internal_ctx = block;
        }

        if (exec_result && RPA_STRUCT_CAN_WRITE(exec_result->struct_size, RpaExecResult, next_exec_port_id)) {
            exec_result->next_exec_port_id = "next";
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Mouse_InstanceCancel(RpaInstanceHandle inst_handle) {
    return inst_handle ? RPA_OK : RPA_ERR_INVALID_ARG;
}

void RPA_CALL Mouse_ReleaseOutputs(RpaInstanceHandle /*inst*/, RpaPortValueList* outputs) {
    try {
        if (!outputs) return;
        delete static_cast<MouseOutputBlock*>(outputs->internal_ctx);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, get_descriptor))     out_vtable->get_descriptor     = &Mouse_GetDescriptor;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_init))        out_vtable->module_init        = &Mouse_ModuleInit;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_shutdown))    out_vtable->module_shutdown    = &Mouse_ModuleShutdown;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_create))    out_vtable->instance_create    = &Mouse_InstanceCreate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_configure)) out_vtable->instance_configure = &Mouse_InstanceConfigure;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_validate))  out_vtable->instance_validate  = &Mouse_InstanceValidate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_destroy))   out_vtable->instance_destroy   = &Mouse_InstanceDestroy;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_execute))   out_vtable->instance_execute   = &Mouse_InstanceExecute;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_cancel))    out_vtable->instance_cancel    = &Mouse_InstanceCancel;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, release_outputs))    out_vtable->release_outputs    = &Mouse_ReleaseOutputs;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
