/*
 * engine_api.cpp — WorkflowEngine.dll 對外純 C ABI 匯出實作
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 2、6、9、10、11、13 節
 */

#include "rpa_engine_api.h"
#include "builtin_nodes.h"
#include "engine_session.h"
#include "module_registry.h"
#include "workflow_model.h"
#include "rpa_os_utils.h"

#include <cstdio>
#include <memory>
#include <new>
#include <string>

namespace {

struct EngineInstance {
    std::unique_ptr<rpa::engine::ModuleRegistry> registry;
    bool strict_version_check = false;
    bool enable_seh_guard     = false;
};

void WriteOutError(RpaErrorInfo* err, RpaStatus code, const char* source, const std::string& msg) {
    if (!err) return;
    const uint32_t sz = err->struct_size;
    if (RPA_STRUCT_CAN_WRITE(sz, RpaErrorInfo, code)) {
        err->code = code;
    }
    if (RPA_STRUCT_CAN_WRITE(sz, RpaErrorInfo, message)) {
        std::snprintf(err->message, sizeof(err->message), "%s", msg.c_str());
    }
    if (RPA_STRUCT_CAN_WRITE(sz, RpaErrorInfo, source)) {
        std::snprintf(err->source, sizeof(err->source), "%s", source ? source : "engine");
    }
}

} /* namespace */

extern "C" {

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_Create(
    const RpaEngineConfig* config,
    RpaEngineHandle*       out_engine
) {
    try {
        if (!out_engine) return RPA_ERR_INVALID_ARG;
        *out_engine = nullptr;

        std::string modules_dir;
        bool strict = false;
        bool seh    = false;
        RpaLogCallback log_fn = nullptr;
        void* log_ctx = nullptr;

        if (config) {
            if (config->struct_size < sizeof(uint32_t)) {
                return RPA_ERR_INVALID_ARG;
            }
            if (RPA_STRUCT_CAN_WRITE(config->struct_size, RpaEngineConfig, modules_dir_utf8) && config->modules_dir_utf8) {
                modules_dir = config->modules_dir_utf8;
            }
            if (RPA_STRUCT_CAN_WRITE(config->struct_size, RpaEngineConfig, strict_version_check)) {
                strict = (config->strict_version_check != 0);
            }
            if (RPA_STRUCT_CAN_WRITE(config->struct_size, RpaEngineConfig, enable_seh_guard)) {
                seh = (config->enable_seh_guard != 0);
            }
            if (RPA_STRUCT_CAN_WRITE(config->struct_size, RpaEngineConfig, log_fn)) {
                log_fn = config->log_fn;
            }
            if (RPA_STRUCT_CAN_WRITE(config->struct_size, RpaEngineConfig, log_ctx)) {
                log_ctx = config->log_ctx;
            }
        }

        auto eng = std::make_unique<EngineInstance>();
        eng->strict_version_check = strict;
        eng->enable_seh_guard     = seh;
        eng->registry = std::make_unique<rpa::engine::ModuleRegistry>(log_fn, log_ctx);
        if (!modules_dir.empty()) {
            eng->registry->ScanManifests(modules_dir);
        }

        *out_engine = static_cast<RpaEngineHandle>(eng.release());
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RPA_EXPORT void RPA_CALL RpaEngine_Destroy(RpaEngineHandle engine) {
    try {
        delete static_cast<EngineInstance*>(engine);
    } catch (...) {
    }
}

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_GetBuiltinDescriptors(
    const RpaModuleDescriptor* const** out_descriptors,
    size_t*                            out_count
) {
    try {
        if (!out_descriptors || !out_count) return RPA_ERR_INVALID_ARG;
        *out_descriptors = rpa::engine::GetBuiltinNodeDescriptors(out_count);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_LoadWorkflowFile(
    RpaEngineHandle    engine,
    const char*        workflow_path_utf8,
    RpaWorkflowHandle* out_workflow,
    RpaErrorInfo*      out_err
) {
    try {
        if (!engine || !workflow_path_utf8 || !out_workflow) return RPA_ERR_INVALID_ARG;
        std::string content;
        std::string io_err;
        if (!rpa::ReadFileUtf8(workflow_path_utf8, content, &io_err)) {
            WriteOutError(out_err, RPA_ERR_IO, "engine", "讀取工作流檔案失敗: " + io_err);
            return RPA_ERR_IO;
        }
        return RpaEngine_LoadWorkflowJson(engine, content.data(), content.size(), out_workflow, out_err);
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_LoadWorkflowJson(
    RpaEngineHandle    engine,
    const char*        workflow_json_utf8,
    size_t             json_len,
    RpaWorkflowHandle* out_workflow,
    RpaErrorInfo*      out_err
) {
    try {
        if (!engine || !workflow_json_utf8 || !out_workflow) return RPA_ERR_INVALID_ARG;
        auto* eng = static_cast<EngineInstance*>(engine);

        rpa::engine::WorkflowModel* model = nullptr;
        std::string err_msg;
        RpaStatus st = rpa::engine::ParseAndValidateWorkflow(
            std::string(workflow_json_utf8, json_len),
            eng->registry.get(),
            eng->strict_version_check,
            &model,
            &err_msg
        );
        if (st != RPA_OK) {
            WriteOutError(out_err, st, "engine.parser", err_msg);
            return st;
        }
        *out_workflow = static_cast<RpaWorkflowHandle>(model);
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RPA_EXPORT void RPA_CALL RpaEngine_UnloadWorkflow(RpaWorkflowHandle workflow) {
    try {
        delete static_cast<rpa::engine::WorkflowModel*>(workflow);
    } catch (...) {
    }
}

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_Start(
    RpaEngineHandle      engine,
    RpaWorkflowHandle    workflow,
    const RpaRunOptions* options,
    RpaSessionHandle*    out_session,
    RpaErrorInfo*        out_err
) {
    try {
        if (!engine || !workflow || !out_session) return RPA_ERR_INVALID_ARG;
        *out_session = nullptr;
        auto* eng = static_cast<EngineInstance*>(engine);
        auto* wf  = static_cast<const rpa::engine::WorkflowModel*>(workflow);

        auto session = std::make_unique<rpa::engine::EngineSession>(
            eng->registry.get(),
            wf,
            options,
            eng->strict_version_check,
            eng->enable_seh_guard
        );

        RpaStatus st = session->Start(out_err);
        if (st != RPA_OK && (!options || !options->run_async)) {
            /* 同步執行失敗時仍回傳 Session 或直接回傳錯誤，並由呼叫端取得狀態 */
            *out_session = static_cast<RpaSessionHandle>(session.release());
            return st;
        }
        if (st != RPA_OK) {
            return st;
        }
        *out_session = static_cast<RpaSessionHandle>(session.release());
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_Wait(
    RpaSessionHandle session,
    uint32_t         timeout_ms
) {
    try {
        if (!session) return RPA_ERR_INVALID_ARG;
        return static_cast<rpa::engine::EngineSession*>(session)->Wait(timeout_ms);
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_Cancel(RpaSessionHandle session) {
    try {
        if (!session) return RPA_ERR_INVALID_ARG;
        return static_cast<rpa::engine::EngineSession*>(session)->Cancel();
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_GetSessionState(
    RpaSessionHandle session,
    int32_t*         out_state,
    RpaErrorInfo*    out_err
) {
    try {
        if (!session || !out_state) return RPA_ERR_INVALID_ARG;
        auto* s = static_cast<rpa::engine::EngineSession*>(session);
        *out_state = s->GetState();
        if (out_err) {
            s->GetLastError(out_err);
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

RPA_EXPORT void RPA_CALL RpaEngine_DestroySession(RpaSessionHandle session) {
    try {
        delete static_cast<rpa::engine::EngineSession*>(session);
    } catch (...) {
    }
}

} /* extern "C" */
