/*
 * core_image_match.cpp — 影像模板比對功能模塊 DLL (core.image_match.dll)
 *
 * module_id: "core.vision.template_match"
 * 功能：純 C++ 實作 BGRA8 灰階正規化絕對差相似度比對 (Zero Third-Party Dependencies)，
 *       支援協作式中止與雙控制流出口 ("found" / "not_found")。
 */

#include "rpa_module_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#include <atomic>
#include <cmath>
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
        std::snprintf(err->source, sizeof(err->source), "%s", "core.vision.template_match");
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

RpaValue MakeFloatValue(double d) {
    RpaValue v{};
    v.type_id = RPA_TYPE_FLOAT64;
    v.data.as_float = d;
    return v;
}

RpaValue MakeIntValue(int64_t i) {
    RpaValue v{};
    v.type_id = RPA_TYPE_INT64;
    v.data.as_int = i;
    return v;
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
    { "found",     "比對成功", 1, {0,0,0}, "最高相似度 >= threshold 時進入" },
    { "not_found", "未找到",   1, {0,0,0}, "最高相似度 < threshold 時進入" }
};

const RpaInputPortDescriptor kInputs[] = {
    { "source_image",   "來源影像",   RPA_TYPE_IMAGE,   nullptr, 0, 1, {0,0,0}, MakeNullValue(),     "待搜尋的大圖 (BGRA8)" },
    { "template_image", "模板影像",   RPA_TYPE_IMAGE,   nullptr, 0, 0, {0,0,0}, MakeNullValue(),     "目標小圖模板 (BGRA8，未連線時可使用設定之 template_path)" },
    { "threshold",      "相似度門檻", RPA_TYPE_FLOAT64, nullptr, 0, 0, {0,0,0}, MakeNullValue(),     "覆寫比對成功最低分數 (0.0 ~ 1.0，未連線則用節點設定)" }
};

const RpaOutputPortDescriptor kOutputs[] = {
    { "found",        "是否找到",   RPA_TYPE_BOOL,    nullptr, 0, 1, {0,0,0}, "布林比對結果" },
    { "center_point", "中心座標",   RPA_TYPE_POINT,   nullptr, 0, 1, {0,0,0}, "最佳匹配區域中心點" },
    { "match_rect",   "匹配區域",   RPA_TYPE_RECT,    nullptr, 0, 0, {0,0,0}, "最佳匹配矩形區域" },
    { "score",        "相似度分數", RPA_TYPE_FLOAT64, nullptr, 0, 0, {0,0,0}, "最高相似度 (0.0 ~ 1.0)" }
};

const RpaConfigParamDescriptor kParams[] = {
    { "template_path", "模板圖片路徑 (.bmp)", RPA_TYPE_STRING,  0, 0, {0,0}, MakeStrValue(""),     nullptr,                  "未連線 template_image 時載入的 BMP 模板" },
    { "threshold",     "預設門檻",            RPA_TYPE_FLOAT64, 0, 1, {0,0}, MakeFloatValue(0.90), "{\"min\":0.0,\"max\":1.0}", "預設相似度門檻" },
    { "step",          "搜尋步長",            RPA_TYPE_INT64,   0, 0, {0,0}, MakeIntValue(1),      "{\"min\":1,\"max\":16}",  "像素滑動步長" },
    { "roi_x",         "搜尋區域 X",          RPA_TYPE_INT64,   0, 0, {0,0}, MakeIntValue(0),      nullptr,                  "ROI 左上角 X" },
    { "roi_y",         "搜尋區域 Y",          RPA_TYPE_INT64,   0, 0, {0,0}, MakeIntValue(0),      nullptr,                  "ROI 左上角 Y" },
    { "roi_width",     "搜尋區域寬度",        RPA_TYPE_INT64,   0, 0, {0,0}, MakeIntValue(0),      "{\"min\":0}",              "0 代表全圖搜尋" },
    { "roi_height",    "搜尋區域高度",        RPA_TYPE_INT64,   0, 0, {0,0}, MakeIntValue(0),      "{\"min\":0}",              "0 代表全圖搜尋" }
};

const RpaModuleDescriptor kDescriptor = {
    sizeof(RpaModuleDescriptor),
    "core.vision.template_match",
    "影像模板比對",
    "視覺/比對",
    { 1, 0, 0, 0 },
    "在來源影像中搜尋最相似的模板位置，輸出中心座標與相似度",
    RPA_NODE_ACTION,
    RPA_CAP_SUPPORTS_CANCEL | RPA_CAP_STATELESS,
    nullptr,
    kExecIn,  1,
    kExecOut, 2,
    kInputs,  3,
    kOutputs, 4,
    kParams,  7,
    nullptr
};

struct MatchModuleCtx {
    RpaHostContext host{};
};

struct MatchInstance {
    std::string       template_path;
    double            threshold  = 0.90;
    int64_t           step       = 1;
    int32_t           roi_x      = 0;
    int32_t           roi_y      = 0;
    int32_t           roi_width  = 0;
    int32_t           roi_height = 0;
    std::atomic<bool> cancelled{false};
};

struct MatchOutputBlock {
    RpaPortValue items[4]{};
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

#pragma pack(push, 1)
struct MatchBmpFileHdr {
    uint16_t bfType;
    uint32_t bfSize;
    uint16_t bfReserved1;
    uint16_t bfReserved2;
    uint32_t bfOffBits;
};
struct MatchBmpInfoHdr {
    uint32_t biSize;
    int32_t  biWidth;
    int32_t  biHeight;
    uint16_t biPlanes;
    uint16_t biBitCount;
    uint32_t biCompression;
    uint32_t biSizeImage;
    int32_t  biXPelsPerMeter;
    int32_t  biYPelsPerMeter;
    uint32_t biClrUsed;
    uint32_t biClrImportant;
};
#pragma pack(pop)

bool LoadBmpAsBgra(const std::string& path_utf8, std::vector<uint8_t>& out_px, uint32_t& out_w, uint32_t& out_h) {
    std::string raw;
    if (!rpa::ReadFileUtf8(path_utf8, raw)) return false;
    if (raw.size() < sizeof(MatchBmpFileHdr) + sizeof(MatchBmpInfoHdr)) return false;
    MatchBmpFileHdr fh{};
    MatchBmpInfoHdr ih{};
    std::memcpy(&fh, raw.data(), sizeof(fh));
    std::memcpy(&ih, raw.data() + sizeof(fh), sizeof(ih));
    if (fh.bfType != 0x4D42 || ih.biWidth <= 0 || ih.biHeight == 0 ||
        (ih.biBitCount != 24 && ih.biBitCount != 32) || ih.biCompression != 0) {
        return false;
    }
    const bool top_down = (ih.biHeight < 0);
    out_w = static_cast<uint32_t>(ih.biWidth);
    out_h = static_cast<uint32_t>(top_down ? -ih.biHeight : ih.biHeight);
    const uint32_t bpp = ih.biBitCount / 8;
    const uint32_t stride = ((out_w * bpp + 3u) & ~3u);
    if (raw.size() < static_cast<size_t>(fh.bfOffBits) + static_cast<size_t>(stride) * out_h) return false;

    out_px.resize(static_cast<size_t>(out_w) * out_h * 4);
    const uint8_t* pixels = reinterpret_cast<const uint8_t*>(raw.data() + fh.bfOffBits);
    for (uint32_t y = 0; y < out_h; ++y) {
        uint32_t sy = top_down ? y : (out_h - 1 - y);
        const uint8_t* srow = pixels + static_cast<size_t>(sy) * stride;
        uint8_t* drow = out_px.data() + static_cast<size_t>(y) * out_w * 4;
        if (bpp == 4) {
            std::memcpy(drow, srow, static_cast<size_t>(out_w) * 4);
        } else {
            for (uint32_t x = 0; x < out_w; ++x) {
                drow[x * 4 + 0] = srow[x * 3 + 0];
                drow[x * 4 + 1] = srow[x * 3 + 1];
                drow[x * 4 + 2] = srow[x * 3 + 2];
                drow[x * 4 + 3] = 255;
            }
        }
    }
    return true;
}

std::vector<uint8_t> ToGrayBuffer(const RpaImageView& img) {
    std::vector<uint8_t> gray(static_cast<size_t>(img.width) * static_cast<size_t>(img.height));
    for (uint32_t y = 0; y < img.height; ++y) {
        const uint8_t* row = img.data + static_cast<size_t>(y) * img.stride;
        uint8_t* dst = gray.data() + static_cast<size_t>(y) * img.width;
        for (uint32_t x = 0; x < img.width; ++x) {
            const uint8_t* px = row + x * 4;
            /* BGRA8 -> 整數加權灰階 */
            dst[x] = static_cast<uint8_t>((px[0] * 11u + px[1] * 59u + px[2] * 30u) / 100u);
        }
    }
    return gray;
}

RpaStatus RPA_CALL Match_GetDescriptor(const RpaModuleDescriptor** out_desc) {
    try {
        if (!out_desc) return RPA_ERR_INVALID_ARG;
        *out_desc = &kDescriptor;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Match_ModuleInit(const RpaHostContext* host_ctx, RpaModuleHandle* out_mod) {
    try {
        if (!out_mod) return RPA_ERR_INVALID_ARG;
        auto* mod = new (std::nothrow) MatchModuleCtx();
        if (!mod) return RPA_ERR_OUT_OF_MEMORY;
        if (host_ctx) mod->host = *host_ctx;
        *out_mod = static_cast<RpaModuleHandle>(mod);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Match_ModuleShutdown(RpaModuleHandle mod) {
    try {
        delete static_cast<MatchModuleCtx*>(mod);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Match_InstanceCreate(RpaModuleHandle mod, RpaInstanceHandle* out_inst) {
    try {
        if (!mod || !out_inst) return RPA_ERR_INVALID_ARG;
        auto* inst = new (std::nothrow) MatchInstance();
        if (!inst) return RPA_ERR_OUT_OF_MEMORY;
        *out_inst = static_cast<RpaInstanceHandle>(inst);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Match_InstanceConfigure(RpaInstanceHandle inst_handle, const char* config_utf8, size_t config_len) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<MatchInstance*>(inst_handle);
        if (!config_utf8 || config_len == 0) return RPA_OK;

        rpa::JsonValue root;
        rpa::JsonError jerr;
        if (!rpa::ParseJson(std::string_view(config_utf8, config_len), root, jerr) || !root.IsObject()) {
            return RPA_ERR_INVALID_ARG;
        }
        if (const auto* tv = root.Find("template_path")) {
            if (!tv->IsString()) return RPA_ERR_TYPE_MISMATCH;
            inst->template_path = tv->AsString();
        }
        if (const auto* tv = root.Find("threshold")) {
            if (!tv->IsDouble()) return RPA_ERR_TYPE_MISMATCH;
            inst->threshold = tv->AsDouble();
        }
        if (const auto* sv = root.Find("step")) {
            if (!sv->IsInt64()) return RPA_ERR_TYPE_MISMATCH;
            inst->step = sv->AsInt64();
        }
        if (const auto* v = root.Find("roi_x"))      { if (!v->IsInt64()) return RPA_ERR_TYPE_MISMATCH; inst->roi_x      = static_cast<int32_t>(v->AsInt64()); }
        if (const auto* v = root.Find("roi_y"))      { if (!v->IsInt64()) return RPA_ERR_TYPE_MISMATCH; inst->roi_y      = static_cast<int32_t>(v->AsInt64()); }
        if (const auto* v = root.Find("roi_width"))  { if (!v->IsInt64()) return RPA_ERR_TYPE_MISMATCH; inst->roi_width  = static_cast<int32_t>(v->AsInt64()); }
        if (const auto* v = root.Find("roi_height")) { if (!v->IsInt64()) return RPA_ERR_TYPE_MISMATCH; inst->roi_height = static_cast<int32_t>(v->AsInt64()); }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Match_InstanceValidate(RpaInstanceHandle inst_handle, RpaErrorInfo* out_err) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        const auto* inst = static_cast<const MatchInstance*>(inst_handle);
        if (inst->threshold < 0.0 || inst->threshold > 1.0) {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "threshold 必須介於 0.0 與 1.0 之間");
            return RPA_ERR_VALIDATION_FAILED;
        }
        if (inst->step < 1 || inst->step > 16) {
            FillErrorInfo(out_err, RPA_ERR_VALIDATION_FAILED, "step 必須介於 1 與 16 之間");
            return RPA_ERR_VALIDATION_FAILED;
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Match_InstanceDestroy(RpaInstanceHandle inst_handle) {
    try {
        delete static_cast<MatchInstance*>(inst_handle);
    } catch (...) {
    }
}

RpaStatus RPA_CALL Match_InstanceExecute(
    RpaInstanceHandle          inst_handle,
    const RpaExecutionContext* exec_ctx,
    const RpaPortValueList*    inputs,
    RpaPortValueList*          outputs,
    RpaExecResult*             exec_result
) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        auto* inst = static_cast<MatchInstance*>(inst_handle);
        inst->cancelled.store(false, std::memory_order_release);

        const RpaPortValue* src_pv = FindInput(inputs, "source_image");
        const RpaPortValue* tpl_pv = FindInput(inputs, "template_image");
        if (!src_pv || src_pv->value.type_id != RPA_TYPE_IMAGE) {
            FillExecError(exec_result, RPA_ERR_TYPE_MISMATCH, "source_image 必須為 Image");
            return RPA_ERR_TYPE_MISMATCH;
        }

        const RpaImageView& src = src_pv->value.data.as_image;
        std::vector<uint8_t> loaded_tpl_px;
        RpaImageView tpl{};
        if (tpl_pv && tpl_pv->value.type_id == RPA_TYPE_IMAGE) {
            tpl = tpl_pv->value.data.as_image;
        } else if (!inst->template_path.empty()) {
            uint32_t tw = 0, th = 0;
            if (!LoadBmpAsBgra(inst->template_path, loaded_tpl_px, tw, th)) {
                FillExecError(exec_result, RPA_ERR_IO, "無法讀取設定的模板 BMP 檔案");
                return RPA_ERR_IO;
            }
            tpl.width        = tw;
            tpl.height       = th;
            tpl.stride       = tw * 4;
            tpl.pixel_format = RPA_PIXEL_BGRA8;
            tpl.data         = loaded_tpl_px.data();
            tpl.data_size    = loaded_tpl_px.size();
        } else {
            FillExecError(exec_result, RPA_ERR_VALIDATION_FAILED, "未提供 template_image 端口或 template_path");
            return RPA_ERR_VALIDATION_FAILED;
        }

        if (!src.data || !tpl.data || src.width == 0 || src.height == 0 || tpl.width == 0 || tpl.height == 0 ||
            src.pixel_format != RPA_PIXEL_BGRA8 || tpl.pixel_format != RPA_PIXEL_BGRA8) {
            FillExecError(exec_result, RPA_ERR_VALIDATION_FAILED, "來源或模板影像無效（僅支援非空 BGRA8 影像）");
            return RPA_ERR_VALIDATION_FAILED;
        }

        double threshold = inst->threshold;
        if (const RpaPortValue* th_pv = FindInput(inputs, "threshold")) {
            if (th_pv->value.type_id == RPA_TYPE_FLOAT64) {
                threshold = th_pv->value.data.as_float;
            } else if (th_pv->value.type_id != RPA_TYPE_NULL) {
                FillExecError(exec_result, RPA_ERR_TYPE_MISMATCH, "threshold 型態必須為 Float64");
                return RPA_ERR_TYPE_MISMATCH;
            }
        }

        bool found = false;
        double best_score = 0.0;
        int32_t best_x = 0;
        int32_t best_y = 0;

        if (tpl.width <= src.width && tpl.height <= src.height) {
            std::vector<uint8_t> src_gray = ToGrayBuffer(src);
            std::vector<uint8_t> tpl_gray = ToGrayBuffer(tpl);

            const uint32_t roi_x0 = (inst->roi_width > 0 && inst->roi_height > 0 && inst->roi_x > 0)
                ? static_cast<uint32_t>(inst->roi_x) : 0u;
            const uint32_t roi_y0 = (inst->roi_width > 0 && inst->roi_height > 0 && inst->roi_y > 0)
                ? static_cast<uint32_t>(inst->roi_y) : 0u;
            const uint32_t roi_x1 = (inst->roi_width > 0 && inst->roi_height > 0)
                ? ((roi_x0 + static_cast<uint32_t>(inst->roi_width) < src.width) ? (roi_x0 + static_cast<uint32_t>(inst->roi_width)) : src.width)
                : src.width;
            const uint32_t roi_y1 = (inst->roi_width > 0 && inst->roi_height > 0)
                ? ((roi_y0 + static_cast<uint32_t>(inst->roi_height) < src.height) ? (roi_y0 + static_cast<uint32_t>(inst->roi_height)) : src.height)
                : src.height;

            const uint32_t max_x = (roi_x1 >= tpl.width)  ? (roi_x1 - tpl.width)  : 0u;
            const uint32_t max_y = (roi_y1 >= tpl.height) ? (roi_y1 - tpl.height) : 0u;
            const uint32_t step  = static_cast<uint32_t>(inst->step);
            const double   denom = static_cast<double>(tpl.width) * static_cast<double>(tpl.height) * 255.0;

            uint64_t best_sad = UINT64_MAX;
            if (roi_x0 <= max_x && roi_y0 <= max_y && roi_x1 >= roi_x0 + tpl.width && roi_y1 >= roi_y0 + tpl.height) {
                for (uint32_t y = roi_y0; y <= max_y; y += step) {
                    if (inst->cancelled.load(std::memory_order_acquire) ||
                        (exec_ctx && exec_ctx->is_cancelled && exec_ctx->is_cancelled(exec_ctx->ctx))) {
                        return RPA_ERR_CANCELLED;
                    }
                    for (uint32_t x = roi_x0; x <= max_x; x += step) {
                        uint64_t sad = 0;
                        for (uint32_t ty = 0; ty < tpl.height; ++ty) {
                            const uint8_t* srow = src_gray.data() + static_cast<size_t>(y + ty) * src.width + x;
                            const uint8_t* trow = tpl_gray.data() + static_cast<size_t>(ty) * tpl.width;
                            for (uint32_t tx = 0; tx < tpl.width; ++tx) {
                                int diff = static_cast<int>(srow[tx]) - static_cast<int>(trow[tx]);
                                sad += static_cast<uint64_t>(diff < 0 ? -diff : diff);
                            }
                            if (sad >= best_sad) break;
                        }
                        if (sad < best_sad) {
                            best_sad = sad;
                            best_x   = static_cast<int32_t>(x);
                            best_y   = static_cast<int32_t>(y);
                        }
                    }
                }
            }
            if (best_sad != UINT64_MAX) {
                best_score = 1.0 - (static_cast<double>(best_sad) / denom);
                found = (best_score >= threshold);
            }
        }

        if (outputs) {
            auto* blk = new (std::nothrow) MatchOutputBlock();
            if (!blk) return RPA_ERR_OUT_OF_MEMORY;

            blk->items[0].port_id = "found";
            blk->items[0].value.type_id = RPA_TYPE_BOOL;
            blk->items[0].value.data.as_bool = found ? 1 : 0;

            blk->items[1].port_id = "center_point";
            blk->items[1].value.type_id = RPA_TYPE_POINT;
            blk->items[1].value.data.as_point.x = found ? (best_x + static_cast<int32_t>(tpl.width / 2)) : 0;
            blk->items[1].value.data.as_point.y = found ? (best_y + static_cast<int32_t>(tpl.height / 2)) : 0;

            blk->items[2].port_id = "match_rect";
            blk->items[2].value.type_id = RPA_TYPE_RECT;
            blk->items[2].value.data.as_rect.x      = found ? best_x : 0;
            blk->items[2].value.data.as_rect.y      = found ? best_y : 0;
            blk->items[2].value.data.as_rect.width  = found ? static_cast<int32_t>(tpl.width)  : 0;
            blk->items[2].value.data.as_rect.height = found ? static_cast<int32_t>(tpl.height) : 0;

            blk->items[3].port_id = "score";
            blk->items[3].value   = MakeFloatValue(best_score);

            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, items))        outputs->items = blk->items;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, count))        outputs->count = 4;
            if (RPA_STRUCT_CAN_WRITE(outputs->struct_size, RpaPortValueList, internal_ctx)) outputs->internal_ctx = blk;
        }

        if (exec_result && RPA_STRUCT_CAN_WRITE(exec_result->struct_size, RpaExecResult, next_exec_port_id)) {
            exec_result->next_exec_port_id = found ? "found" : "not_found";
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RpaStatus RPA_CALL Match_InstanceCancel(RpaInstanceHandle inst_handle) {
    try {
        if (!inst_handle) return RPA_ERR_INVALID_ARG;
        static_cast<MatchInstance*>(inst_handle)->cancelled.store(true, std::memory_order_release);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

void RPA_CALL Match_ReleaseOutputs(RpaInstanceHandle /*inst*/, RpaPortValueList* outputs) {
    try {
        if (!outputs) return;
        delete static_cast<MatchOutputBlock*>(outputs->internal_ctx);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, get_descriptor))     out_vtable->get_descriptor     = &Match_GetDescriptor;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_init))        out_vtable->module_init        = &Match_ModuleInit;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, module_shutdown))    out_vtable->module_shutdown    = &Match_ModuleShutdown;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_create))    out_vtable->instance_create    = &Match_InstanceCreate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_configure)) out_vtable->instance_configure = &Match_InstanceConfigure;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_validate))  out_vtable->instance_validate  = &Match_InstanceValidate;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_destroy))   out_vtable->instance_destroy   = &Match_InstanceDestroy;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_execute))   out_vtable->instance_execute   = &Match_InstanceExecute;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, instance_cancel))    out_vtable->instance_cancel    = &Match_InstanceCancel;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleVTable, release_outputs))    out_vtable->release_outputs    = &Match_ReleaseOutputs;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
