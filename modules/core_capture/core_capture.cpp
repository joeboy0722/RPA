/*
 * core_capture.cpp — 基礎螢幕截圖功能模塊 DLL (core.capture.dll)
 *
 * 功能：使用 Win32 GDI (BitBlt + 32-bit Top-Down DIBSection) 擷取指定螢幕區域，
 *       並透過原子參考計數 (CaptureImageBlock) 實現跨 DLL 零拷貝共享與安全釋放。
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
        std::snprintf(err->source, sizeof(err->source), "%s", "core.screen.capture");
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

RpaValue MakeRectValue(int32_t x, int32_t y, int32_t w, int32_t h) {
    RpaValue v{};
    v.type_id = RPA_TYPE_RECT;
    v.data.as_rect.x      = x;
    v.data.as_rect.y      = y;
    v.data.as_rect.width  = w;
    v.data.as_rect.height = h;
    return v;
}

RpaValue MakeIntValue(int64_t val) {
    RpaValue v{};
    v.type_id = RPA_TYPE_INT64;
    v.data.as_int = val;
    return v;
}

RpaValue MakeNullValue() {
    RpaValue v{};
    v.type_id = RPA_TYPE_NULL;
    return v;
}

RpaValue MakeWindowHandleValue(uint64_t hwnd_val) {
    RpaValue v{};
    v.type_id = RPA_TYPE_WINDOW_HANDLE;
    v.data.as_handle = hwnd_val;
    return v;
}

const RpaExecPortDescriptor kExecIn[] = {
    { "in", "進入", 1, {0,0,0}, "控制流進入" }
};

const RpaExecPortDescriptor kExecOut[] = {
    { "next", "下一步", 1, {0,0,0}, "截圖完成後繼續" }
};

const RpaInputPortDescriptor kInputs[] = {
    { "region",        "截圖區域", RPA_TYPE_RECT,          nullptr, 0, 0, {0,0,0}, MakeNullValue(),            "覆寫截圖區域（未連線且留空時使用節點設定）" },
    { "target_window", "目標視窗", RPA_TYPE_WINDOW_HANDLE, nullptr, 0, 0, {0,0,0}, MakeWindowHandleValue(0), "選填：非 0 時改為擷取指定視窗內容" }
};

const RpaOutputPortDescriptor kOutputs[] = {
    { "image",         "擷取影像", RPA_TYPE_IMAGE, nullptr, 0, 1, {0,0,0}, "32-bit BGRA 影像檢視（支援零拷貝共享）" },
    { "captured_rect", "實際區域", RPA_TYPE_RECT,  nullptr, 0, 0, {0,0,0}, "實際擷取的螢幕矩形區域" }
};

const RpaConfigParamDescriptor kParams[] = {
    { "x",      "X 座標", RPA_TYPE_INT64, 0, 0, {0,0}, MakeIntValue(0), nullptr, "預設截圖左上角 X" },
    { "y",      "Y 座標", RPA_TYPE_INT64, 0, 0, {0,0}, MakeIntValue(0), nullptr, "預設截圖左上角 Y" },
    { "width",  "寬度",   RPA_TYPE_INT64, 0, 0, {0,0}, MakeIntValue(0), "{\"min\":0}", "0 代表主螢幕寬度" },
    { "height", "高度",   RPA_TYPE_INT64, 0, 0, {0,0}, MakeIntValue(0), "{\"min\":0}", "0 代表主螢幕高度" }
};

const RpaModuleDescriptor kDescriptor = {
    sizeof(RpaModuleDescriptor),
    "core.screen.capture",
    "螢幕截圖",
    "視覺/擷取",
    { 1, 0, 0, 0 },
    "擷取指定螢幕矩形區域為 BGRA8 影像，支援參考計數零拷貝共享",
    RPA_NODE_ACTION,
    RPA_CAP_STATELESS,
    nullptr,
    kExecIn,  1,
    kExecOut, 1,
    kInputs,  2,
    kOutputs, 2,
    kParams,  4,
    nullptr
};

/* 跨 DLL 零拷貝影像參考計數控制塊 */
struct CaptureImageBlock {
    std::atomic<int32_t> ref_count{1};
    std::vector<uint8_t> pixels;
    uint32_t             width  = 0;
    uint32_t             height = 0;
    uint32_t             stride = 0;
};

void RPA_CALL Capture_ImageAddRef(void* ref_ctx) {
    try {
        if (!ref_ctx) return;
        static_cast<CaptureImageBlock*>(ref_ctx)->ref_count.fetch_add(1, std::memory_order_relaxed);
    } catch (...) {
    }
}

void RPA_CALL Capture_ImageRelease(void* ref_ctx) {
    try {
        if (!ref_ctx) return;
        auto* blk = static_cast<CaptureImageBlock*>(ref_ctx);
        if (blk->ref_count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            delete blk;
        }
    } catch (...) {
    }
}

struct CaptureModuleCtx {
    RpaHostContext host{};
};

struct CaptureInstance {
    int32_t x      = 0;
    int32_t y      = 0;
    int32_t width  = 0;
    int32_t height = 0;
};

struct CaptureOutputBlock {
    RpaPortValue       items[2]{};
    CaptureImageBlock* img_block = nullptr;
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

RpaStatus RPA_CALL Cap_GetDescriptor(const RpaModuleDescriptor** out_desc) {
    try {
        if (!out_desc) return RPA_ERR_INVALID_ARG;
        *out_desc = &kDescriptor;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Cap_ModuleInit(const RpaHostContext* host_ctx, RpaModuleHandle* out_mod) {
    try {
        if (!out_mod) return RPA_ERR_INVALID_ARG;
        auto* mod = new (std::nothrow) CaptureModuleCtx();
        if (!mod) return RPA_ERR_OUT_OF_MEMORY;
        if (host_ctx) mod->host = *host_ctx;
        *out_mod = static_cast<RpaModuleHandle>(mod);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Cap_ModuleShutdown(RpaModuleHandle mod) {
    try {
        delete static_cast<CaptureModuleCtx*>(mod);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Cap_InstanceCreate(RpaModuleHandle mod, RpaInstanceHandle* out_inst) {
    try {
        if (!mod || !out_inst) return RPA_ERR_INVALID_ARG;
        auto* inst = new (std::nothrow) CaptureInstance();
        if (!inst) return RPA_ERR_OUT_OF_MEMORY;
        *out_inst = static_cast<RpaInstanceHandle>(inst);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Cap_InstanceConfigure(RpaInstanceHandle inst_handle, const char* config_utf8, size_t config_len) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<CaptureInstance*>(inst_handle);
        if (!config_utf8 || config_len == 0) return RPA_OK;

        rpa::JsonValue root;
        rpa::JsonError jerr;
        if (!rpa::ParseJson(std::string_view(config_utf8, config_len), root, jerr) || !root.IsObject()) {
            return RPA_ERR_INVALID_ARG;
        }
        if (const auto* v = root.Find("x"))      { if (!v->IsInt64()) return RPA_ERR_TYPE_MISMATCH; inst->x      = static_cast<int32_t>(v->AsInt64()); }
        if (const auto* v = root.Find("y"))      { if (!v->IsInt64()) return RPA_ERR_TYPE_MISMATCH; inst->y      = static_cast<int32_t>(v->AsInt64()); }
        if (const auto* v = root.Find("width"))  { if (!v->IsInt64()) return RPA_ERR_TYPE_MISMATCH; inst->width  = static_cast<int32_t>(v->AsInt64()); }
        if (const auto* v = root.Find("height")) { if (!v->IsInt64()) return RPA_ERR_TYPE_MISMATCH; inst->height = static_cast<int32_t>(v->AsInt64()); }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Cap_InstanceValidate(RpaInstanceHandle inst_handle, RpaErrorInfo* out_err) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const CaptureInstance*>(inst_handle);
        if (inst->width < 0 || inst->height < 0) {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "width 與 height 不得為負數");
            return RPA_ERR_VALIDATION_FAILED;
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Cap_InstanceDestroy(RpaInstanceHandle inst_handle) {
    try {
        delete static_cast<CaptureInstance*>(inst_handle);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Cap_InstanceExecute(
    RpaInstanceHandle          inst_handle,
    const RpaExecutionContext* /*exec_ctx*/,
    const RpaPortValueList*    inputs,
    RpaPortValueList*          outputs,
    RpaExecResult*             exec_result
) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const CaptureInstance*>(inst_handle);

        int32_t rx = inst->x;
        int32_t ry = inst->y;
        int32_t rw = inst->width;
        int32_t rh = inst->height;

        if (const RpaPortValue* reg = FindInput(inputs, "region")) {
            if (reg->value.type_id == RPA_TYPE_RECT) {
                rx = reg->value.data.as_rect.x;
                ry = reg->value.data.as_rect.y;
                rw = reg->value.data.as_rect.width;
                rh = reg->value.data.as_rect.height;
            } else if (reg->value.type_id != RPA_TYPE_NULL) {
                FillExecError(exec_result, RPA_ERR_TYPE_MISMATCH, "region 型態必須為 Rect");
                return RPA_ERR_TYPE_MISMATCH;
            }
        }

        HWND target_hwnd = nullptr;
        if (const RpaPortValue* win = FindInput(inputs, "target_window")) {
            if (win->value.type_id == RPA_TYPE_WINDOW_HANDLE) {
                target_hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(win->value.data.as_handle));
            } else if (win->value.type_id != RPA_TYPE_NULL) {
                FillExecError(exec_result, RPA_ERR_TYPE_MISMATCH, "target_window 型態必須為 WindowHandle");
                return RPA_ERR_TYPE_MISMATCH;
            }
        }

        if (target_hwnd != nullptr) {
            if (!::IsWindow(target_hwnd)) {
                FillExecError(exec_result, RPA_ERR_INVALID_ARG, "target_window 不是有效的視窗控制代碼");
                return RPA_ERR_INVALID_ARG;
            }
            RECT wrect{};
            if (!::GetWindowRect(target_hwnd, &wrect)) {
                FillExecError(exec_result, RPA_ERR_INTERNAL, "無法取得目標視窗尺寸");
                return RPA_ERR_INTERNAL;
            }
            if (rw <= 0) rw = wrect.right - wrect.left;
            if (rh <= 0) rh = wrect.bottom - wrect.top;
            rx = wrect.left;
            ry = wrect.top;
        } else {
            // 未指定視窗且寬高 <= 0 時，預設擷取完整虛擬桌面（支援多螢幕）
            if (rw <= 0 || rh <= 0) {
                rx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
                ry = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
                rw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
                rh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
            }
        }

        if (rw <= 0 || rh <= 0) {
            FillExecError(exec_result, RPA_ERR_INTERNAL, "無法取得有效的擷取尺寸");
            return RPA_ERR_INTERNAL;
        }

        HDC hScreen = ::GetDC(target_hwnd);
        if (!hScreen) {
            FillExecError(exec_result, RPA_ERR_INTERNAL, "GetDC 失敗");
            return RPA_ERR_INTERNAL;
        }
        HDC hMem = ::CreateCompatibleDC(hScreen);
        if (!hMem) {
            ::ReleaseDC(target_hwnd, hScreen);
            FillExecError(exec_result, RPA_ERR_INTERNAL, "CreateCompatibleDC 失敗");
            return RPA_ERR_INTERNAL;
        }

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = rw;
        bmi.bmiHeader.biHeight      = -rh; /* Top-Down DIB */
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* dib_bits = nullptr;
        HBITMAP hBmp = ::CreateDIBSection(hScreen, &bmi, DIB_RGB_COLORS, &dib_bits, nullptr, 0);
        if (!hBmp || !dib_bits) {
            if (hBmp) ::DeleteObject(hBmp);
            ::DeleteDC(hMem);
            ::ReleaseDC(target_hwnd, hScreen);
            return RPA_ERR_OUT_OF_MEMORY;
        }

        HGDIOBJ old_obj = ::SelectObject(hMem, hBmp);
        BOOL blt_ok = FALSE;
        if (target_hwnd != nullptr) {
#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif
            blt_ok = ::PrintWindow(target_hwnd, hMem, PW_RENDERFULLCONTENT);
            if (!blt_ok) {
                blt_ok = ::PrintWindow(target_hwnd, hMem, 0);
            }
        } else {
            blt_ok = ::BitBlt(hMem, 0, 0, rw, rh, hScreen, rx, ry, SRCCOPY | CAPTUREBLT);
            if (!blt_ok) {
                blt_ok = ::BitBlt(hMem, 0, 0, rw, rh, hScreen, rx, ry, SRCCOPY);
            }
        }
        DWORD blt_err = blt_ok ? 0 : ::GetLastError();

        const uint32_t stride = static_cast<uint32_t>(rw) * 4u;
        const size_t total_bytes = static_cast<size_t>(stride) * static_cast<size_t>(rh);

        auto* img_block = new (std::nothrow) CaptureImageBlock();
        if (!img_block) {
            ::SelectObject(hMem, old_obj);
            ::DeleteObject(hBmp);
            ::DeleteDC(hMem);
            ::ReleaseDC(target_hwnd, hScreen);
            return RPA_ERR_OUT_OF_MEMORY;
        }

        if (blt_ok) {
            img_block->width  = static_cast<uint32_t>(rw);
            img_block->height = static_cast<uint32_t>(rh);
            img_block->stride = stride;
            img_block->pixels.resize(total_bytes);
            std::memcpy(img_block->pixels.data(), dib_bits, total_bytes);
        }

        ::SelectObject(hMem, old_obj);
        ::DeleteObject(hBmp);
        ::DeleteDC(hMem);
        ::ReleaseDC(target_hwnd, hScreen);

        if (!blt_ok) {
            delete img_block;
            char msg_buf[128];
            std::snprintf(msg_buf, sizeof(msg_buf),
                target_hwnd ? "PrintWindow 視窗截圖失敗 (GetLastError=%lu)" : "GDI BitBlt 截圖失敗 (GetLastError=%lu)",
                static_cast<unsigned long>(blt_err));
            FillExecError(exec_result, RPA_ERR_INTERNAL, msg_buf);
            return RPA_ERR_INTERNAL;
        }

        if (outputs) {
            auto* out_block = new (std::nothrow) CaptureOutputBlock();
            if (!out_block) {
                Capture_ImageRelease(img_block);
                return RPA_ERR_OUT_OF_MEMORY;
            }
            out_block->img_block = img_block;

            out_block->items[0].port_id = "image";
            out_block->items[0].value.type_id = RPA_TYPE_IMAGE;
            out_block->items[0].value.flags   = RPA_VALUE_FLAG_READONLY;
            out_block->items[0].value.data.as_image.width        = img_block->width;
            out_block->items[0].value.data.as_image.height       = img_block->height;
            out_block->items[0].value.data.as_image.stride       = img_block->stride;
            out_block->items[0].value.data.as_image.pixel_format = RPA_PIXEL_BGRA8;
            out_block->items[0].value.data.as_image.data         = img_block->pixels.data();
            out_block->items[0].value.data.as_image.data_size    = img_block->pixels.size();
            out_block->items[0].value.data.as_image.ref_ctx      = img_block;
            out_block->items[0].value.data.as_image.add_ref      = &Capture_ImageAddRef;
            out_block->items[0].value.data.as_image.release      = &Capture_ImageRelease;

            out_block->items[1].port_id = "captured_rect";
            out_block->items[1].value   = MakeRectValue(rx, ry, rw, rh);

            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, items))        outputs->items = out_block->items;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, count))        outputs->count = 2;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, internal_ctx)) outputs->internal_ctx = out_block;
        } else {
            Capture_ImageRelease(img_block);
        }

        if (exec_result && RPA_STRUCT_CAN_WRITE(exec_result->struct_size, RpaExecResult, next_exec_port_id)) {
            exec_result->next_exec_port_id = "next";
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Cap_InstanceCancel(RpaInstanceHandle inst_handle) {
    return inst_handle ? RPA_OK : RPA_ERR_INVALID_ARG;
}

void RPA_CALL Cap_ReleaseOutputs(RpaInstanceHandle /*inst*/, RpaPortValueList* outputs) {
    try {
        if (!outputs) return;
        auto* out_block = static_cast<CaptureOutputBlock*>(outputs->internal_ctx);
        if (out_block) {
            /* 歸還 outputs 容器持有的 1 份初始參考；若外部已 add_ref 則影像繼續存活 */
            if (out_block->img_block) {
                Capture_ImageRelease(out_block->img_block);
                out_block->img_block = nullptr;
            }
            delete out_block;
        }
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, get_descriptor))     out_vtable->get_descriptor     = &Cap_GetDescriptor;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_init))        out_vtable->module_init        = &Cap_ModuleInit;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_shutdown))    out_vtable->module_shutdown    = &Cap_ModuleShutdown;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_create))    out_vtable->instance_create    = &Cap_InstanceCreate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_configure)) out_vtable->instance_configure = &Cap_InstanceConfigure;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_validate))  out_vtable->instance_validate  = &Cap_InstanceValidate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_destroy))   out_vtable->instance_destroy   = &Cap_InstanceDestroy;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_execute))   out_vtable->instance_execute   = &Cap_InstanceExecute;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_cancel))    out_vtable->instance_cancel    = &Cap_InstanceCancel;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, release_outputs))    out_vtable->release_outputs    = &Cap_ReleaseOutputs;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
