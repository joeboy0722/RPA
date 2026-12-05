#include "engine_session.h"
#include "builtin_nodes.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <queue>
#include <unordered_set>

namespace rpa::engine {

uint8_t RPA_CALL EngineSession::CtxIsCancelled(void* ctx) {
    auto* self = static_cast<EngineSession*>(ctx);
    return (self && self->cancelled_.load(std::memory_order_acquire)) ? 1 : 0;
}

void* RPA_CALL EngineSession::CtxGetCancelEvent(void* ctx) {
    auto* self = static_cast<EngineSession*>(ctx);
    return self ? self->cancel_event_ : nullptr;
}

void RPA_CALL EngineSession::CtxLog(void* log_ctx, int32_t level, const char* source, const char* message_utf8) {
    auto* self = static_cast<EngineSession*>(log_ctx);
    if (!self || !message_utf8) return;
    std::string nid;
    {
        std::lock_guard<std::mutex> lock(self->active_mutex_);
        nid = self->active_node_id_;
    }
    const char* src = !nid.empty() ? nid.c_str() : source;
    self->EmitEvent(RPA_EVENT_LOG, level, RPA_OK, src, message_utf8);
}

EngineSession::EngineSession(
    ModuleRegistry*      registry,
    const WorkflowModel* workflow,
    const RpaRunOptions* options,
    bool                 strict_version_check,
    bool                 enable_seh_guard
)
    : registry_(registry),
      wf_(workflow),
      strict_version_check_(strict_version_check),
      enable_seh_guard_(enable_seh_guard) {
    if (options) {
        options_ = *options;
    }
    last_error_.struct_size = sizeof(RpaErrorInfo);
    cancel_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    done_event_   = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

EngineSession::~EngineSession() {
    Cancel();
    if (worker_.joinable()) {
        worker_.join();
    }
    CleanupRuntimeResources();
    if (cancel_event_) {
        ::CloseHandle(static_cast<HANDLE>(cancel_event_));
        cancel_event_ = nullptr;
    }
    if (done_event_) {
        ::CloseHandle(static_cast<HANDLE>(done_event_));
        done_event_ = nullptr;
    }
}

void EngineSession::EmitEvent(int32_t type, int32_t state, RpaStatus st, const char* node_id, const char* msg) {
    if (!options_.event_cb) return;
    RpaEngineEvent ev{};
    ev.struct_size = sizeof(RpaEngineEvent);
    ev.event_type  = type;
    ev.state       = state;
    ev.status      = st;
    ev.node_id     = node_id;
    ev.message     = msg;
    options_.event_cb(options_.event_user_data, &ev);
}

void EngineSession::SetError(RpaStatus code, const char* source, const std::string& msg) {
    std::lock_guard<std::mutex> lock(err_mutex_);
    last_error_.struct_size = sizeof(RpaErrorInfo);
    last_error_.code        = code;
    std::snprintf(last_error_.source, sizeof(last_error_.source), "%s", source ? source : "engine");
    std::snprintf(last_error_.message, sizeof(last_error_.message), "%s", msg.c_str());
}

void EngineSession::GetLastError(RpaErrorInfo* out_err) const {
    if (!out_err) return;
    std::lock_guard<std::mutex> lock(err_mutex_);
    const uint32_t caller_size = out_err->struct_size;
    if (RPA_STRUCT_CAN_WRITE(caller_size, RpaErrorInfo, code)) {
        out_err->code = last_error_.code;
    }
    if (RPA_STRUCT_CAN_WRITE(caller_size, RpaErrorInfo, message)) {
        std::snprintf(out_err->message, sizeof(out_err->message), "%s", last_error_.message);
    }
    if (RPA_STRUCT_CAN_WRITE(caller_size, RpaErrorInfo, source)) {
        std::snprintf(out_err->source, sizeof(out_err->source), "%s", last_error_.source);
    }
}

int32_t EngineSession::GetState() const noexcept {
    return state_.load(std::memory_order_acquire);
}

void EngineSession::CleanupRuntimeResources() {
    for (auto& rt : runtimes_) {
        rt.outputs.clear();
        rt.has_output = false;
        if (rt.inst && rt.mod && rt.mod->vtable.instance_destroy) {
            rt.mod->vtable.instance_destroy(rt.inst);
            rt.inst = nullptr;
        }
    }
    runtimes_.clear();
    variables_.clear();

    if (registry_) {
        for (const auto& mid : session_acquired_modules_) {
            registry_->ReleaseModule(mid);
        }
        session_acquired_modules_.clear();
    }
}

RpaStatus EngineSession::Start(RpaErrorInfo* out_err) {
    if (!wf_ || !registry_) {
        SetError(RPA_ERR_INVALID_ARG, "engine", "無效的工作流或註冊表");
        GetLastError(out_err);
        return RPA_ERR_INVALID_ARG;
    }
    if (!cancel_event_ || !done_event_) {
        SetError(RPA_ERR_INTERNAL, "engine", "無法建立同步事件");
        GetLastError(out_err);
        return RPA_ERR_INTERNAL;
    }

    /* 初始化變數表 */
    for (const auto& v : wf_->variables) {
        variables_[v.name] = v.default_value;
    }

    /* Per-Node Instance 初始化並獨立持有外部模塊 Lease */
    runtimes_.resize(wf_->nodes.size());
    for (size_t i = 0; i < wf_->nodes.size(); ++i) {
        const auto& node = wf_->nodes[i];
        if (node.is_builtin) continue;

        LoadedModule* mod = nullptr;
        std::string acq_err;
        RpaStatus st = registry_->AcquireModule(
            node.module_id,
            node.has_required_version ? &node.required_version : nullptr,
            strict_version_check_,
            &mod,
            &acq_err
        );
        if (st != RPA_OK || !mod) {
            SetError(st, node.node_id.c_str(), acq_err);
            CleanupRuntimeResources();
            GetLastError(out_err);
            return st;
        }
        session_acquired_modules_.push_back(node.module_id);
        runtimes_[i].mod = mod;

        st = mod->vtable.instance_create(mod->mod_handle, &runtimes_[i].inst);
        if (st != RPA_OK || !runtimes_[i].inst) {
            SetError(st != RPA_OK ? st : RPA_ERR_INTERNAL, node.node_id.c_str(), "建立節點實例失敗");
            CleanupRuntimeResources();
            GetLastError(out_err);
            return RPA_ERR_INTERNAL;
        }

        if (mod->vtable.instance_configure && !node.config_json.empty()) {
            st = mod->vtable.instance_configure(
                runtimes_[i].inst,
                node.config_json.data(),
                node.config_json.size()
            );
            if (st != RPA_OK) {
                SetError(st, node.node_id.c_str(), "節點組態設定失敗");
                CleanupRuntimeResources();
                GetLastError(out_err);
                return st;
            }
        }

        if (mod->vtable.instance_validate) {
            RpaErrorInfo val_err{};
            val_err.struct_size = sizeof(RpaErrorInfo);
            st = mod->vtable.instance_validate(runtimes_[i].inst, &val_err);
            if (st != RPA_OK) {
                SetError(st, node.node_id.c_str(),
                    val_err.message[0] ? val_err.message : "節點參數驗證失敗");
                CleanupRuntimeResources();
                GetLastError(out_err);
                return st;
            }
        }
    }

    state_.store(RPA_SESSION_RUNNING, std::memory_order_release);

    if (options_.run_async) {
        worker_ = std::thread(&EngineSession::RunLoop, this);
        return RPA_OK;
    } else {
        RunLoop();
        int32_t final_st = GetState();
        if (final_st == RPA_SESSION_SUCCEEDED) return RPA_OK;
        GetLastError(out_err);
        return (last_error_.code != RPA_OK) ? last_error_.code : RPA_ERR_INTERNAL;
    }
}

RpaStatus EngineSession::Wait(uint32_t timeout_ms) {
    if (!done_event_) return RPA_ERR_STATE_INVALID;
    DWORD wr = ::WaitForSingleObject(static_cast<HANDLE>(done_event_), timeout_ms);
    if (wr == WAIT_TIMEOUT) {
        return RPA_ERR_TIMEOUT;
    }
    if (wr != WAIT_OBJECT_0) {
        return RPA_ERR_INTERNAL;
    }
    int32_t st = GetState();
    if (st == RPA_SESSION_SUCCEEDED) return RPA_OK;
    if (st == RPA_SESSION_CANCELLED) return RPA_ERR_CANCELLED;
    return (last_error_.code != RPA_OK) ? last_error_.code : RPA_ERR_INTERNAL;
}

RpaStatus EngineSession::Cancel() {
    cancelled_.store(true, std::memory_order_release);
    int32_t expected = RPA_SESSION_RUNNING;
    state_.compare_exchange_strong(expected, RPA_SESSION_CANCELLING, std::memory_order_acq_rel);

    if (cancel_event_) {
        ::SetEvent(static_cast<HANDLE>(cancel_event_));
    }

    std::lock_guard<std::mutex> lock(active_mutex_);
    if (active_mod_ && active_inst_ && active_mod_->vtable.instance_cancel) {
        active_mod_->vtable.instance_cancel(active_inst_);
    }
    return RPA_OK;
}

size_t EngineSession::FindNextFlowNode(size_t from_idx, const std::string& exec_port_id) const {
    const std::string& from_id = wf_->nodes[from_idx].node_id;
    for (const auto& e : wf_->flow_edges) {
        if (e.from_node == from_id && e.from_exec_port == exec_port_id) {
            auto it = wf_->node_index_by_id.find(e.to_node);
            if (it != wf_->node_index_by_id.end()) {
                return it->second;
            }
        }
    }
    return static_cast<size_t>(-1);
}

std::vector<size_t> EngineSession::CollectLoopBodyNodes(size_t for_idx) const {
    std::vector<size_t> result;
    std::unordered_set<size_t> visited;
    std::queue<size_t> q;

    size_t body_start = FindNextFlowNode(for_idx, "body");
    if (body_start == static_cast<size_t>(-1) || body_start == for_idx) {
        return result;
    }
    q.push(body_start);
    visited.insert(body_start);

    while (!q.empty()) {
        size_t u = q.front();
        q.pop();
        result.push_back(u);
        const std::string& uid = wf_->nodes[u].node_id;
        for (const auto& e : wf_->flow_edges) {
            if (e.from_node == uid) {
                auto it = wf_->node_index_by_id.find(e.to_node);
                if (it != wf_->node_index_by_id.end()) {
                    size_t v = it->second;
                    if (v != for_idx && !visited.count(v)) {
                        visited.insert(v);
                        q.push(v);
                    }
                }
            }
        }
    }
    return result;
}

RpaStatus EngineSession::ExecuteExternalNodeRaw(
    size_t                                       node_idx,
    const std::vector<RpaPortValue>&             in_ports,
    std::unordered_map<std::string, OwnedValue>& out_map,
    std::string&                                 out_next_exec_port
) {
    auto& rt = runtimes_[node_idx];
    if (!rt.mod || !rt.inst) return RPA_ERR_STATE_INVALID;

    RpaExecutionContext exec_ctx{};
    exec_ctx.struct_size      = sizeof(RpaExecutionContext);
    exec_ctx.ctx              = this;
    exec_ctx.is_cancelled     = &EngineSession::CtxIsCancelled;
    exec_ctx.get_cancel_event = &EngineSession::CtxGetCancelEvent;
    exec_ctx.log_fn           = &EngineSession::CtxLog;
    exec_ctx.log_ctx          = this;

    RpaPortValueList in_list{};
    in_list.struct_size = sizeof(RpaPortValueList);
    in_list.items       = const_cast<RpaPortValue*>(in_ports.data());
    in_list.count       = in_ports.size();

    RpaPortValueList out_list{};
    out_list.struct_size = sizeof(RpaPortValueList);

    RpaExecResult exec_res{};
    exec_res.struct_size            = sizeof(RpaExecResult);
    exec_res.error_info.struct_size = sizeof(RpaErrorInfo);

    {
        std::lock_guard<std::mutex> lock(active_mutex_);
        active_mod_     = rt.mod;
        active_inst_    = rt.inst;
        active_node_id_ = wf_->nodes[node_idx].node_id;
    }

    RpaStatus st = rt.mod->vtable.instance_execute(
        rt.inst,
        &exec_ctx,
        &in_list,
        &out_list,
        &exec_res
    );

    {
        std::lock_guard<std::mutex> lock(active_mutex_);
        active_mod_  = nullptr;
        active_inst_ = nullptr;
    }

    if (st == RPA_OK) {
        if (exec_res.next_exec_port_id) {
            out_next_exec_port = exec_res.next_exec_port_id;
        }
        /* 先透過 OwnedValue 保存輸出（自動對 Image/Custom 執行 add_ref），再歸還模塊 outputs 容器 */
        out_map.clear();
        for (size_t i = 0; i < out_list.count && out_list.items; ++i) {
            if (out_list.items[i].port_id) {
                OwnedValue ov;
                ov.AssignFromView(out_list.items[i].value);
                out_map.emplace(out_list.items[i].port_id, std::move(ov));
            }
        }
    } else {
        if (exec_res.error_info.message[0] != '\0') {
            SetError(st, wf_->nodes[node_idx].node_id.c_str(), exec_res.error_info.message);
        } else {
            SetError(st, wf_->nodes[node_idx].node_id.c_str(), "節點執行失敗");
        }
    }

    if (rt.mod->vtable.release_outputs && (out_list.items || out_list.internal_ctx)) {
        rt.mod->vtable.release_outputs(rt.inst, &out_list);
    }

    return st;
}

RpaStatus EngineSession::EvaluatePureNode(
    size_t                                                                   node_idx,
    std::unordered_map<size_t, std::unordered_map<std::string, OwnedValue>>& step_pure_cache
) {
    if (step_pure_cache.count(node_idx)) {
        return RPA_OK;
    }

    const auto& node = wf_->nodes[node_idx];
    std::unordered_map<std::string, OwnedValue> out_map;

    if (node.is_builtin) {
        if (node.module_id == "core.flow.get_var") {
            JsonValue cfg;
            JsonError jerr;
            std::string var_name;
            if (!node.config_json.empty() && ParseJson(node.config_json, cfg, jerr) && cfg.IsObject()) {
                if (const auto* nv = cfg.Find("name"); nv && nv->IsString()) {
                    var_name = nv->AsString();
                }
            }
            if (var_name.empty()) {
                SetError(RPA_ERR_VALIDATION_FAILED, node.node_id.c_str(), "get_var 缺少 name 設定");
                return RPA_ERR_VALIDATION_FAILED;
            }
            auto vit = variables_.find(var_name);
            if (vit != variables_.end()) {
                out_map["value"] = vit->second;
            } else {
                out_map["value"] = OwnedValue{};
            }
        } else if (node.module_id == "core.flow.compare") {
            JsonValue cfg;
            JsonError jerr;
            std::string op = "==";
            if (!node.config_json.empty() && ParseJson(node.config_json, cfg, jerr) && cfg.IsObject()) {
                if (const auto* ov = cfg.Find("op"); ov && ov->IsString()) {
                    op = ov->AsString();
                }
            }
            OwnedValue va, vb;
            RpaStatus st = ResolveNodeInput(node_idx, "a", va, step_pure_cache);
            if (st != RPA_OK) return st;
            st = ResolveNodeInput(node_idx, "b", vb, step_pure_cache);
            if (st != RPA_OK) return st;

            RpaValue ra = va.AsRpaValue();
            RpaValue rb = vb.AsRpaValue();
            if (ra.type_id != RPA_TYPE_INT64 || rb.type_id != RPA_TYPE_INT64) {
                SetError(RPA_ERR_TYPE_MISMATCH, node.node_id.c_str(), "compare 輸入必須為 Int64");
                return RPA_ERR_TYPE_MISMATCH;
            }
            int64_t a = ra.data.as_int;
            int64_t b = rb.data.as_int;
            bool res = false;
            if      (op == "==") res = (a == b);
            else if (op == "!=") res = (a != b);
            else if (op == "<")  res = (a < b);
            else if (op == "<=") res = (a <= b);
            else if (op == ">")  res = (a > b);
            else if (op == ">=") res = (a >= b);
            else {
                SetError(RPA_ERR_VALIDATION_FAILED, node.node_id.c_str(), "無效的 compare 運算子");
                return RPA_ERR_VALIDATION_FAILED;
            }
            RpaValue rv{};
            rv.type_id = RPA_TYPE_BOOL;
            rv.data.as_bool = res ? 1 : 0;
            OwnedValue ov;
            ov.AssignFromView(rv);
            out_map["result"] = std::move(ov);
        }
    } else {
        std::vector<OwnedValue> resolved_storage;
        std::vector<RpaPortValue> in_ports;
        if (node.descriptor && node.descriptor->input_ports) {
            resolved_storage.resize(node.descriptor->input_count);
            for (size_t i = 0; i < node.descriptor->input_count; ++i) {
                const auto& pdesc = node.descriptor->input_ports[i];
                RpaStatus st = ResolveNodeInput(node_idx, pdesc.port_id, resolved_storage[i], step_pure_cache);
                if (st != RPA_OK) return st;
                RpaPortValue pv{};
                pv.port_id = pdesc.port_id;
                pv.value   = resolved_storage[i].AsRpaValue();
                in_ports.push_back(pv);
            }
        }
        std::string unused_next;
        RpaStatus st = ExecuteExternalNodeRaw(node_idx, in_ports, out_map, unused_next);
        if (st != RPA_OK) return st;
    }

    step_pure_cache.emplace(node_idx, std::move(out_map));
    return RPA_OK;
}

RpaStatus EngineSession::ResolveNodeInput(
    size_t                                                                   node_idx,
    const char*                                                              port_id,
    OwnedValue&                                                              out_val,
    std::unordered_map<size_t, std::unordered_map<std::string, OwnedValue>>& step_pure_cache
) {
    out_val.Clear();
    const auto& node = wf_->nodes[node_idx];

    /* 1. 優先權最高：檢查是否有 data_edges 連線 */
    for (const auto& edge : wf_->data_edges) {
        if (edge.to_node == node.node_id && edge.to_port == port_id) {
            size_t src_idx = wf_->node_index_by_id.at(edge.from_node);
            const auto& src_node = wf_->nodes[src_idx];
            if (src_node.descriptor && src_node.descriptor->node_kind == RPA_NODE_PURE) {
                RpaStatus st = EvaluatePureNode(src_idx, step_pure_cache);
                if (st != RPA_OK) return st;
                const auto& pmap = step_pure_cache.at(src_idx);
                if (auto it = pmap.find(edge.from_port); it != pmap.end()) {
                    out_val = it->second;
                }
                return RPA_OK;
            } else {
                const auto& rt = runtimes_[src_idx];
                if (!rt.has_output) {
                    /* 尚未執行或未進入之分支輸出為 Unset */
                    out_val.Clear();
                    return RPA_OK;
                }
                if (auto it = rt.outputs.find(edge.from_port); it != rt.outputs.end()) {
                    out_val = it->second;
                }
                return RPA_OK;
            }
        }
    }

    /* 2. 節點層級覆寫預設值 (input_defaults) */
    if (auto dit = node.input_defaults.find(port_id); dit != node.input_defaults.end()) {
        out_val = dit->second;
        return RPA_OK;
    }

    /* 3. 模塊宣告預設值 (Descriptor default_value) */
    if (node.descriptor && node.descriptor->input_ports) {
        for (size_t i = 0; i < node.descriptor->input_count; ++i) {
            const auto& p = node.descriptor->input_ports[i];
            if (p.port_id && std::strcmp(p.port_id, port_id) == 0) {
                out_val.AssignFromView(p.default_value);
                return RPA_OK;
            }
        }
    }

    return RPA_OK;
}

RpaStatus EngineSession::ExecuteControlNode(
    size_t                                                                   node_idx,
    std::string&                                                             out_next_exec_port,
    std::unordered_map<size_t, std::unordered_map<std::string, OwnedValue>>& step_pure_cache
) {
    const auto& node = wf_->nodes[node_idx];
    out_next_exec_port.clear();

    if (node.is_builtin) {
        if (node.module_id == "core.flow.start") {
            out_next_exec_port = "next";
            return RPA_OK;
        }
        if (node.module_id == "core.flow.end") {
            return RPA_OK;
        }
        if (node.module_id == "core.flow.if") {
            OwnedValue cond;
            RpaStatus st = ResolveNodeInput(node_idx, "condition", cond, step_pure_cache);
            if (st != RPA_OK) return st;
            RpaValue rv = cond.AsRpaValue();
            if (rv.type_id != RPA_TYPE_BOOL) {
                SetError(RPA_ERR_TYPE_MISMATCH, node.node_id.c_str(), "If condition 必須為 Bool");
                return RPA_ERR_TYPE_MISMATCH;
            }
            out_next_exec_port = (rv.data.as_bool != 0) ? "true" : "false";
            return RPA_OK;
        }
        if (node.module_id == "core.flow.set_var") {
            JsonValue cfg;
            JsonError jerr;
            std::string var_name;
            if (!node.config_json.empty() && ParseJson(node.config_json, cfg, jerr) && cfg.IsObject()) {
                if (const auto* nv = cfg.Find("name"); nv && nv->IsString()) {
                    var_name = nv->AsString();
                }
            }
            if (var_name.empty()) {
                SetError(RPA_ERR_VALIDATION_FAILED, node.node_id.c_str(), "set_var 缺少 name 設定");
                return RPA_ERR_VALIDATION_FAILED;
            }
            OwnedValue val;
            RpaStatus st = ResolveNodeInput(node_idx, "value", val, step_pure_cache);
            if (st != RPA_OK) return st;
            variables_[var_name] = std::move(val);
            out_next_exec_port = "next";
            return RPA_OK;
        }
        return RPA_ERR_NOT_SUPPORTED;
    }

    /* 外部功能模塊節點 */
    std::vector<OwnedValue> resolved_storage;
    std::vector<RpaPortValue> in_ports;
    if (node.descriptor && node.descriptor->input_ports) {
        resolved_storage.resize(node.descriptor->input_count);
        for (size_t i = 0; i < node.descriptor->input_count; ++i) {
            const auto& pdesc = node.descriptor->input_ports[i];
            RpaStatus st = ResolveNodeInput(node_idx, pdesc.port_id, resolved_storage[i], step_pure_cache);
            if (st != RPA_OK) return st;
            if (pdesc.is_required && resolved_storage[i].IsUnset()) {
                SetError(RPA_ERR_VALIDATION_FAILED, node.node_id.c_str(),
                    std::string("必須輸入端口未賦值: ") + pdesc.port_id);
                return RPA_ERR_VALIDATION_FAILED;
            }
            RpaPortValue pv{};
            pv.port_id = pdesc.port_id;
            pv.value   = resolved_storage[i].AsRpaValue();
            in_ports.push_back(pv);
        }
    }

    std::unordered_map<std::string, OwnedValue> new_outputs;
    RpaStatus st = ExecuteExternalNodeRaw(node_idx, in_ports, new_outputs, out_next_exec_port);
    if (st == RPA_OK) {
        /* 更新該節點的 OutputCache（OwnedValue 確保仍被其他地方 add_ref 的資源不會被錯誤釋放） */
        runtimes_[node_idx].outputs    = std::move(new_outputs);
        runtimes_[node_idx].has_output = true;
        if (out_next_exec_port.empty() && node.descriptor && node.descriptor->exec_out_count > 0) {
            out_next_exec_port = node.descriptor->exec_out_ports[0].exec_port_id;
        }
    }
    return st;
}

void EngineSession::RunLoop() {
    EmitEvent(RPA_EVENT_SESSION_STARTED, RPA_SESSION_RUNNING, RPA_OK, nullptr, "工作流開始執行");

    std::vector<LoopFrame> loop_stack;
    size_t current_idx = wf_->start_node_index;
    RpaStatus final_status = RPA_OK;

    while (current_idx != static_cast<size_t>(-1)) {
        if (cancelled_.load(std::memory_order_acquire)) {
            final_status = RPA_ERR_CANCELLED;
            break;
        }

        const auto& node = wf_->nodes[current_idx];
        EmitEvent(RPA_EVENT_NODE_STARTED, RPA_SESSION_RUNNING, RPA_OK, node.node_id.c_str(), nullptr);

        /* 每個控制流步驟擁有獨立的 Pure Node 求值暫存，步驟結束後立即釋放 */
        std::unordered_map<size_t, std::unordered_map<std::string, OwnedValue>> step_pure_cache;
        std::string next_exec_port;
        RpaStatus step_st = RPA_OK;

        if (node.module_id == "core.flow.for") {
            if (loop_stack.empty() || loop_stack.back().for_node_idx != current_idx) {
                OwnedValue v_count, v_start, v_step;
                step_st = ResolveNodeInput(current_idx, "count", v_count, step_pure_cache);
                if (step_st == RPA_OK) step_st = ResolveNodeInput(current_idx, "start", v_start, step_pure_cache);
                if (step_st == RPA_OK) step_st = ResolveNodeInput(current_idx, "step",  v_step,  step_pure_cache);

                if (step_st == RPA_OK) {
                    int64_t cnt = v_count.AsRpaValue().data.as_int;
                    int64_t beg = v_start.AsRpaValue().data.as_int;
                    int64_t stp = v_step.AsRpaValue().data.as_int;
                    if (cnt < 0) {
                        SetError(RPA_ERR_VALIDATION_FAILED, node.node_id.c_str(), "For count 不得為負數");
                        step_st = RPA_ERR_VALIDATION_FAILED;
                    } else if (cnt > 0) {
                        LoopFrame frame;
                        frame.for_node_idx = current_idx;
                        frame.remaining    = cnt - 1;
                        frame.current_idx  = beg;
                        frame.step         = stp;
                        frame.body_nodes   = CollectLoopBodyNodes(current_idx);
                        loop_stack.push_back(std::move(frame));

                        RpaValue idx_val{};
                        idx_val.type_id     = RPA_TYPE_INT64;
                        idx_val.data.as_int = beg;
                        OwnedValue ov;
                        ov.AssignFromView(idx_val);
                        runtimes_[current_idx].outputs["index"] = std::move(ov);
                        runtimes_[current_idx].has_output       = true;
                        next_exec_port = "body";
                    } else {
                        next_exec_port = "completed";
                    }
                }
            } else {
                auto& frame = loop_stack.back();
                /* 進入新一輪前清理迴圈體內節點的上一輪 OutputCache */
                for (size_t bidx : frame.body_nodes) {
                    runtimes_[bidx].outputs.clear();
                    runtimes_[bidx].has_output = false;
                }
                if (frame.remaining > 0) {
                    frame.remaining -= 1;
                    frame.current_idx += frame.step;

                    RpaValue idx_val{};
                    idx_val.type_id     = RPA_TYPE_INT64;
                    idx_val.data.as_int = frame.current_idx;
                    OwnedValue ov;
                    ov.AssignFromView(idx_val);
                    runtimes_[current_idx].outputs["index"] = std::move(ov);
                    runtimes_[current_idx].has_output       = true;
                    next_exec_port = "body";
                } else {
                    loop_stack.pop_back();
                    next_exec_port = "completed";
                }
            }
        } else {
            step_st = ExecuteControlNode(current_idx, next_exec_port, step_pure_cache);
        }

        step_pure_cache.clear();
        std::string fin_err_msg;
        if (step_st != RPA_OK) {
            std::lock_guard<std::mutex> lock(err_mutex_);
            fin_err_msg = last_error_.message;
        }
        EmitEvent(RPA_EVENT_NODE_FINISHED, RPA_SESSION_RUNNING, step_st, node.node_id.c_str(),
                  fin_err_msg.empty() ? nullptr : fin_err_msg.c_str());

        if (step_st == RPA_ERR_CANCELLED || cancelled_.load(std::memory_order_acquire)) {
            final_status = RPA_ERR_CANCELLED;
            break;
        }

        if (step_st != RPA_OK) {
            /* 若節點接有 on_error 控制流出口則轉入錯誤分支 */
            size_t err_next = FindNextFlowNode(current_idx, "on_error");
            if (err_next != static_cast<size_t>(-1)) {
                current_idx = err_next;
                continue;
            }
            final_status = step_st;
            break;
        }

        if (node.module_id == "core.flow.end") {
            break;
        }

        size_t next_idx = next_exec_port.empty()
            ? static_cast<size_t>(-1)
            : FindNextFlowNode(current_idx, next_exec_port);

        if (next_idx == static_cast<size_t>(-1) && !loop_stack.empty()) {
            /* 迴圈體分支走到末端，自動回到目前最內層 For 節點繼續下一輪 */
            next_idx = loop_stack.back().for_node_idx;
        }

        current_idx = next_idx;
    }

    if (final_status == RPA_ERR_CANCELLED) {
        state_.store(RPA_SESSION_CANCELLED, std::memory_order_release);
        EmitEvent(RPA_EVENT_SESSION_FINISHED, RPA_SESSION_CANCELLED, RPA_ERR_CANCELLED, nullptr, "工作流已中止");
    } else if (final_status == RPA_OK) {
        state_.store(RPA_SESSION_SUCCEEDED, std::memory_order_release);
        EmitEvent(RPA_EVENT_SESSION_FINISHED, RPA_SESSION_SUCCEEDED, RPA_OK, nullptr, "工作流執行完成");
    } else {
        state_.store(RPA_SESSION_FAILED, std::memory_order_release);
        EmitEvent(RPA_EVENT_SESSION_FINISHED, RPA_SESSION_FAILED, final_status, nullptr, last_error_.message);
    }

    if (done_event_) {
        ::SetEvent(static_cast<HANDLE>(done_event_));
    }
}

} /* namespace rpa::engine */
