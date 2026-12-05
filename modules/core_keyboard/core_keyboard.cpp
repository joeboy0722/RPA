/*
 * core_keyboard.cpp — 基礎鍵盤輸入功能模塊 DLL (core.keyboard.dll)
 *
 * 功能：支援 UTF-8 文字輸入 (KEYEVENTF_UNICODE) 與組合熱鍵模擬 (如 CTRL+C, ALT+TAB)，
 *       文字輸入間隔支援協作式中止。
 */

#include "rpa_module_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>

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
        std::snprintf(err->source, sizeof(err->source), "%s", "core.keyboard.input");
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

RpaValue MakeStringValue(const char* s) {
    RpaValue v{};
    v.type_id = RPA_TYPE_STRING;
    v.data.as_string.data = s;
    v.data.as_string.length = s ? std::strlen(s) : 0;
    return v;
}

RpaValue MakeNullValue() {
    RpaValue v{};
    v.type_id = RPA_TYPE_NULL;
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
    { "next", "下一步", 1, {0,0,0}, "鍵盤輸入完成後繼續" }
};

const RpaInputPortDescriptor kInputs[] = {
    { "text",        "輸入文字",      RPA_TYPE_STRING, nullptr, 0, 0, {0,0,0}, MakeStringValue(""), "text 模式下要輸入的 UTF-8 文字" },
    { "interval_ms", "字元間隔 (毫秒)", RPA_TYPE_INT64,  nullptr, 0, 0, {0,0,0}, MakeNullValue(),     "覆寫每個字元之間的延遲毫秒數（未連線則用節點設定）" }
};

const RpaOutputPortDescriptor kOutputs[] = {
    { "sent_count", "已送出字元/按鍵數", RPA_TYPE_INT64, nullptr, 0, 0, {0,0,0}, "成功送出的輸入事件數量" }
};

const RpaConfigParamDescriptor kParams[] = {
    { "mode", "輸入模式", RPA_TYPE_STRING, 1, 0, {0,0}, MakeStringValue("text"),
      "{\"enum\":[\"text\",\"key\"]}", "text: 輸入字串；key: 組合熱鍵" },
    { "hotkey", "熱鍵組合", RPA_TYPE_STRING, 0, 0, {0,0}, MakeStringValue(""),
      nullptr, "key 模式下的按鍵組合，例如 CTRL+C、ALT+TAB、ENTER" },
    { "interval_ms", "預設字元間隔 (毫秒)", RPA_TYPE_INT64, 0, 1, {0,0}, MakeIntValue(0),
      "{\"min\":0,\"max\":60000}", "每個字元之間預設等待毫秒數" }
};

const RpaModuleDescriptor kDescriptor = {
    sizeof(RpaModuleDescriptor),
    "core.keyboard.input",
    "鍵盤輸入",
    "輸入操控/鍵盤",
    { 1, 0, 0, 0 },
    "送出 UTF-8 文字或虛擬按鍵組合，支援輸入間隔協作式中止",
    RPA_NODE_ACTION,
    RPA_CAP_SUPPORTS_CANCEL | RPA_CAP_HAS_SIDE_EFFECTS,
    nullptr,
    kExecIn,  1,
    kExecOut, 1,
    kInputs,  2,
    kOutputs, 1,
    kParams,  3,
    nullptr
};

struct KeyboardModuleCtx {
    RpaHostContext host{};
};

struct KeyboardInstance {
    std::string       mode        = "text";
    std::string       hotkey      = "";
    int64_t           interval_ms = 0;
    HANDLE            cancel_event = nullptr;
    std::atomic<bool> cancelled{false};
};

struct KeyboardOutputBlock {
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

std::string ToUpperTrim(std::string_view sv) {
    size_t b = 0;
    size_t e = sv.size();
    while (b < e && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    std::string out;
    out.reserve(e - b);
    for (size_t i = b; i < e; ++i) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(sv[i]))));
    }
    return out;
}

bool TokenToVk(const std::string& tok, WORD& out_vk) {
    if (tok.size() == 1) {
        char c = tok[0];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            out_vk = static_cast<WORD>(c);
            return true;
        }
    }
    if (tok == "CTRL" || tok == "CONTROL") { out_vk = VK_CONTROL; return true; }
    if (tok == "ALT"  || tok == "MENU")    { out_vk = VK_MENU;    return true; }
    if (tok == "SHIFT")                    { out_vk = VK_SHIFT;   return true; }
    if (tok == "WIN"  || tok == "LWIN")    { out_vk = VK_LWIN;    return true; }
    if (tok == "ENTER" || tok == "RETURN") { out_vk = VK_RETURN;  return true; }
    if (tok == "TAB")                      { out_vk = VK_TAB;     return true; }
    if (tok == "ESC"  || tok == "ESCAPE")  { out_vk = VK_ESCAPE;  return true; }
    if (tok == "SPACE")                    { out_vk = VK_SPACE;   return true; }
    if (tok == "BACKSPACE" || tok == "BS") { out_vk = VK_BACK;    return true; }
    if (tok == "DELETE" || tok == "DEL")   { out_vk = VK_DELETE;  return true; }
    if (tok == "UP")                       { out_vk = VK_UP;      return true; }
    if (tok == "DOWN")                     { out_vk = VK_DOWN;    return true; }
    if (tok == "LEFT")                     { out_vk = VK_LEFT;    return true; }
    if (tok == "RIGHT")                    { out_vk = VK_RIGHT;   return true; }
    if (tok == "HOME")                     { out_vk = VK_HOME;    return true; }
    if (tok == "END")                      { out_vk = VK_END;     return true; }
    if (tok.size() >= 2 && tok[0] == 'F') {
        int num = std::atoi(tok.c_str() + 1);
        if (num >= 1 && num <= 12) {
            out_vk = static_cast<WORD>(VK_F1 + (num - 1));
            return true;
        }
    }
    return false;
}

bool ParseHotkey(const std::string& hotkey, std::vector<WORD>& out_vks) {
    out_vks.clear();
    if (hotkey.empty()) return false;
    size_t start = 0;
    while (start <= hotkey.size()) {
        size_t plus = hotkey.find('+', start);
        std::string_view part = (plus == std::string::npos)
            ? std::string_view(hotkey).substr(start)
            : std::string_view(hotkey).substr(start, plus - start);
        std::string tok = ToUpperTrim(part);
        WORD vk = 0;
        if (tok.empty() || !TokenToVk(tok, vk)) {
            return false;
        }
        out_vks.push_back(vk);
        if (plus == std::string::npos) break;
        start = plus + 1;
    }
    return !out_vks.empty();
}

RpaStatus RPA_CALL Kb_GetDescriptor(const RpaModuleDescriptor** out_desc) {
    try {
        if (!out_desc) return RPA_ERR_INVALID_ARG;
        *out_desc = &kDescriptor;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Kb_ModuleInit(const RpaHostContext* host_ctx, RpaModuleHandle* out_mod) {
    try {
        if (!out_mod) return RPA_ERR_INVALID_ARG;
        auto* mod = new (std::nothrow) KeyboardModuleCtx();
        if (!mod) return RPA_ERR_OUT_OF_MEMORY;
        if (host_ctx) mod->host = *host_ctx;
        *out_mod = static_cast<RpaModuleHandle>(mod);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Kb_ModuleShutdown(RpaModuleHandle mod) {
    try {
        delete static_cast<KeyboardModuleCtx*>(mod);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Kb_InstanceCreate(RpaModuleHandle mod, RpaInstanceHandle* out_inst) {
    try {
        if (!mod || !out_inst) return RPA_ERR_INVALID_ARG;
        auto* inst = new (std::nothrow) KeyboardInstance();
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

RpaStatus RPA_CALL Kb_InstanceConfigure(RpaInstanceHandle inst_handle, const char* config_utf8, size_t config_len) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<KeyboardInstance*>(inst_handle);
        if (!config_utf8 || config_len == 0) return RPA_OK;

        rpa::JsonValue root;
        rpa::JsonError jerr;
        if (!rpa::ParseJson(std::string_view(config_utf8, config_len), root, jerr) || !root.IsObject()) {
            return RPA_ERR_INVALID_ARG;
        }
        if (const auto* m = root.Find("mode")) {
            if (!m->IsString()) return RPA_ERR_TYPE_MISMATCH;
            inst->mode = m->AsString();
        }
        if (const auto* hk = root.Find("hotkey")) {
            if (!hk->IsString()) return RPA_ERR_TYPE_MISMATCH;
            inst->hotkey = hk->AsString();
        }
        if (const auto* iv = root.Find("interval_ms")) {
            if (!iv->IsInt64()) return RPA_ERR_TYPE_MISMATCH;
            inst->interval_ms = iv->AsInt64();
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Kb_InstanceValidate(RpaInstanceHandle inst_handle, RpaErrorInfo* out_err) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const KeyboardInstance*>(inst_handle);
        if (inst->mode != "text" && inst->mode != "key") {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "mode 必須為 'text' 或 'key'");
            return RPA_ERR_VALIDATION_FAILED;
        }
        if (inst->interval_ms < 0 || inst->interval_ms > 60000) {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "interval_ms 必須介於 0 與 60000 之間");
            return RPA_ERR_VALIDATION_FAILED;
        }
        if (inst->mode == "key") {
            std::vector<WORD> vks;
            if (!ParseHotkey(inst->hotkey, vks)) {
                FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "hotkey 格式無效或包含不支援的按鍵名稱");
                return RPA_ERR_VALIDATION_FAILED;
            }
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Kb_InstanceDestroy(RpaInstanceHandle inst_handle) {
    try {
        auto* inst = static_cast<KeyboardInstance*>(inst_handle);
        if (!inst) return;
        if (inst->cancel_event) {
            ::CloseHandle(inst->cancel_event);
            inst->cancel_event = nullptr;
        }
        delete inst;
    } catch (...) {
    }
}

RpaStatus RPA_CALL Kb_InstanceExecute(
    RpaInstanceHandle          inst_handle,
    const RpaExecutionContext* exec_ctx,
    const RpaPortValueList*    inputs,
    RpaPortValueList*          outputs,
    RpaExecResult*             exec_result
) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<KeyboardInstance*>(inst_handle);

        inst->cancelled.store(false, std::memory_order_release);
        ::ResetEvent(inst->cancel_event);

        RpaErrorInfo val_err{};
        val_err.struct_size = sizeof(RpaErrorInfo);
        RpaStatus vst = Kb_InstanceValidate(inst_handle, &val_err);
        if (vst != RPA_OK) {
            FillExecError(exec_result, val_err.code, val_err.message);
            return vst;
        }

        int64_t interval = inst->interval_ms;
        if (const RpaPortValue* iv = FindInput(inputs, "interval_ms")) {
            if (iv->value.type_id == RPA_TYPE_INT64) {
                interval = iv->value.data.as_int;
            } else if (iv->value.type_id != RPA_TYPE_NULL) {
                return RPA_ERR_TYPE_MISMATCH;
            }
        }
        if (interval < 0) return RPA_ERR_VALIDATION_FAILED;

        int64_t sent_count = 0;

        if (inst->mode == "text") {
            std::string utf8_text;
            if (const RpaPortValue* tv = FindInput(inputs, "text")) {
                if (tv->value.type_id == RPA_TYPE_STRING && tv->value.data.as_string.data) {
                    utf8_text.assign(tv->value.data.as_string.data, tv->value.data.as_string.length);
                } else if (tv->value.type_id != RPA_TYPE_NULL) {
                    return RPA_ERR_TYPE_MISMATCH;
                }
            }

            std::wstring wtext = rpa::Utf8ToWide(utf8_text);
            HANDLE wait_handles[2] = { inst->cancel_event, nullptr };
            DWORD handle_count = 1;
            if (exec_ctx && exec_ctx->get_cancel_event) {
                HANDLE ctx_evt = static_cast<HANDLE>(exec_ctx->get_cancel_event(exec_ctx->ctx));
                if (ctx_evt && ctx_evt != INVALID_HANDLE_VALUE) {
                    wait_handles[1] = ctx_evt;
                    handle_count = 2;
                }
            }

            for (size_t i = 0; i < wtext.size(); ++i) {
                if (inst->cancelled.load(std::memory_order_acquire) ||
                    (exec_ctx && exec_ctx->is_cancelled && exec_ctx->is_cancelled(exec_ctx->ctx))) {
                    return RPA_ERR_CANCELLED;
                }

                INPUT seq[2]{};
                seq[0].type = INPUT_KEYBOARD;
                seq[0].ki.wScan = static_cast<WORD>(wtext[i]);
                seq[0].ki.dwFlags = KEYEVENTF_UNICODE;
                seq[1].type = INPUT_KEYBOARD;
                seq[1].ki.wScan = static_cast<WORD>(wtext[i]);
                seq[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
                ::SendInput(2, seq, sizeof(INPUT));
                ++sent_count;

                if (interval > 0 && (i + 1) < wtext.size()) {
                    DWORD wr = ::WaitForMultipleObjects(handle_count, wait_handles, FALSE, static_cast<DWORD>(interval));
                    if (wr == WAIT_OBJECT_0 || wr == (WAIT_OBJECT_0 + 1)) {
                        return RPA_ERR_CANCELLED;
                    }
                }
            }
        } else {
            std::vector<WORD> vks;
            if (!ParseHotkey(inst->hotkey, vks)) {
                return RPA_ERR_VALIDATION_FAILED;
            }
            std::vector<INPUT> seq;
            seq.reserve(vks.size() * 2);
            for (WORD vk : vks) {
                INPUT in{};
                in.type = INPUT_KEYBOARD;
                in.ki.wVk = vk;
                seq.push_back(in);
            }
            for (auto it = vks.rbegin(); it != vks.rend(); ++it) {
                INPUT in{};
                in.type = INPUT_KEYBOARD;
                in.ki.wVk = *it;
                in.ki.dwFlags = KEYEVENTF_KEYUP;
                seq.push_back(in);
            }
            if (!seq.empty()) {
                ::SendInput(static_cast<UINT>(seq.size()), seq.data(), sizeof(INPUT));
                sent_count = static_cast<int64_t>(vks.size());
            }
        }

        if (outputs) {
            auto* block = new (std::nothrow) KeyboardOutputBlock();
            if (!block) return RPA_ERR_OUT_OF_MEMORY;
            block->item.port_id = "sent_count";
            block->item.value   = MakeIntValue(sent_count);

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

RpaStatus RPA_CALL Kb_InstanceCancel(RpaInstanceHandle inst_handle) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<KeyboardInstance*>(inst_handle);
        inst->cancelled.store(true, std::memory_order_release);
        if (inst->cancel_event) ::SetEvent(inst->cancel_event);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Kb_ReleaseOutputs(RpaInstanceHandle /*inst*/, RpaPortValueList* outputs) {
    try {
        if (!outputs) return;
        delete static_cast<KeyboardOutputBlock*>(outputs->internal_ctx);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, get_descriptor))     out_vtable->get_descriptor     = &Kb_GetDescriptor;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_init))        out_vtable->module_init        = &Kb_ModuleInit;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_shutdown))    out_vtable->module_shutdown    = &Kb_ModuleShutdown;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_create))    out_vtable->instance_create    = &Kb_InstanceCreate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_configure)) out_vtable->instance_configure = &Kb_InstanceConfigure;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_validate))  out_vtable->instance_validate  = &Kb_InstanceValidate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_destroy))   out_vtable->instance_destroy   = &Kb_InstanceDestroy;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_execute))   out_vtable->instance_execute   = &Kb_InstanceExecute;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_cancel))    out_vtable->instance_cancel    = &Kb_InstanceCancel;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, release_outputs))    out_vtable->release_outputs    = &Kb_ReleaseOutputs;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
