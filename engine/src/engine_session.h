#ifndef RPA_ENGINE_SESSION_H
#define RPA_ENGINE_SESSION_H

/*
 * engine_session.h — 工作流執行工作階段 (Per-Node Instance + 雙流排程器)
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 9、10、11、12 節
 */

#include "rpa_engine_api.h"
#include "workflow_model.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace rpa::engine {

class EngineSession {
public:
    EngineSession(
        ModuleRegistry*      registry,
        const WorkflowModel* workflow,
        const RpaRunOptions* options,
        bool                 strict_version_check,
        bool                 enable_seh_guard
    );
    ~EngineSession();

    EngineSession(const EngineSession&) = delete;
    EngineSession& operator=(const EngineSession&) = delete;

    RpaStatus Start(RpaErrorInfo* out_err);
    RpaStatus Wait(uint32_t timeout_ms);
    RpaStatus Cancel();
    int32_t   GetState() const noexcept;
    void      GetLastError(RpaErrorInfo* out_err) const;

private:
    struct NodeRuntime {
        RpaInstanceHandle                        inst = nullptr;
        LoadedModule*                            mod  = nullptr;
        bool                                     has_output = false;
        std::unordered_map<std::string, OwnedValue> outputs;
    };

    struct LoopFrame {
        size_t  for_node_idx = 0;
        int64_t remaining    = 0;
        int64_t current_idx  = 0;
        int64_t step         = 1;
        std::vector<size_t> body_nodes;
    };

    void RunLoop();
    void CleanupRuntimeResources();

    RpaStatus ExecuteControlNode(
        size_t                                            node_idx,
        std::string&                                      out_next_exec_port,
        std::unordered_map<size_t, std::unordered_map<std::string, OwnedValue>>& step_pure_cache
    );

    RpaStatus EvaluatePureNode(
        size_t                                            node_idx,
        std::unordered_map<size_t, std::unordered_map<std::string, OwnedValue>>& step_pure_cache
    );

    RpaStatus ResolveNodeInput(
        size_t                                            node_idx,
        const char*                                       port_id,
        OwnedValue&                                       out_val,
        std::unordered_map<size_t, std::unordered_map<std::string, OwnedValue>>& step_pure_cache
    );

    RpaStatus ExecuteExternalNodeRaw(
        size_t                                   node_idx,
        const std::vector<RpaPortValue>&         in_ports,
        std::unordered_map<std::string, OwnedValue>& out_map,
        std::string&                             out_next_exec_port
    );

    void EmitEvent(int32_t type, int32_t state, RpaStatus st, const char* node_id, const char* msg);
    void SetError(RpaStatus code, const char* source, const std::string& msg);
    size_t FindNextFlowNode(size_t from_idx, const std::string& exec_port_id) const;
    std::vector<size_t> CollectLoopBodyNodes(size_t for_idx) const;

    static uint8_t RPA_CALL CtxIsCancelled(void* ctx);
    static void*   RPA_CALL CtxGetCancelEvent(void* ctx);
    static void    RPA_CALL CtxLog(void* log_ctx, int32_t level, const char* source, const char* message_utf8);

    ModuleRegistry*      registry_ = nullptr;
    const WorkflowModel* wf_       = nullptr;
    RpaRunOptions        options_{};
    bool                 strict_version_check_ = false;
    bool                 enable_seh_guard_     = false;

    std::atomic<int32_t> state_{RPA_SESSION_CREATED};
    std::atomic<bool>    cancelled_{false};
    void*                cancel_event_ = nullptr; /* Win32 HANDLE */
    void*                done_event_   = nullptr; /* Win32 HANDLE */

    std::thread          worker_;
    std::vector<std::string> session_acquired_modules_;
    std::vector<NodeRuntime> runtimes_;
    std::unordered_map<std::string, OwnedValue> variables_;

    std::mutex           active_mutex_;
    LoadedModule*        active_mod_  = nullptr;
    RpaInstanceHandle    active_inst_ = nullptr;
    std::string          active_node_id_;

    mutable std::mutex   err_mutex_;
    RpaErrorInfo         last_error_{};
};

} /* namespace rpa::engine */

#endif /* RPA_ENGINE_SESSION_H */
