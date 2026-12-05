#include "builtin_nodes.h"
#include <cstring>

namespace rpa::engine {
namespace {

RpaValue MakeBoolVal(bool b) {
    RpaValue v{};
    v.type_id = RPA_TYPE_BOOL;
    v.data.as_bool = b ? 1 : 0;
    return v;
}

RpaValue MakeIntVal(int64_t i) {
    RpaValue v{};
    v.type_id = RPA_TYPE_INT64;
    v.data.as_int = i;
    return v;
}

RpaValue MakeStrVal(const char* s) {
    RpaValue v{};
    v.type_id = RPA_TYPE_STRING;
    v.data.as_string.data   = s;
    v.data.as_string.length = s ? std::strlen(s) : 0;
    return v;
}

RpaValue MakeNullVal() {
    RpaValue v{};
    v.type_id = RPA_TYPE_NULL;
    return v;
}

const RpaExecPortDescriptor kExecIn_In[] = {
    { "in", "進入", 1, {0,0,0}, "控制流進入" }
};
const RpaExecPortDescriptor kExecOut_Next[] = {
    { "next", "下一步", 1, {0,0,0}, "控制流繼續" }
};

/* 1. core.flow.start */
const RpaModuleDescriptor kStartDesc = {
    sizeof(RpaModuleDescriptor),
    "core.flow.start",
    "開始",
    "流程控制/基礎",
    { 1, 0, 0, 0 },
    "工作流唯一起始節點",
    RPA_NODE_CONTROL_FLOW,
    RPA_CAP_STATELESS,
    nullptr,
    nullptr, 0,
    kExecOut_Next, 1,
    nullptr, 0,
    nullptr, 0,
    nullptr, 0,
    nullptr
};

/* 2. core.flow.end */
const RpaModuleDescriptor kEndDesc = {
    sizeof(RpaModuleDescriptor),
    "core.flow.end",
    "結束",
    "流程控制/基礎",
    { 1, 0, 0, 0 },
    "明確結束當前工作流分支",
    RPA_NODE_CONTROL_FLOW,
    RPA_CAP_STATELESS,
    nullptr,
    kExecIn_In, 1,
    nullptr, 0,
    nullptr, 0,
    nullptr, 0,
    nullptr, 0,
    nullptr
};

/* 3. core.flow.if */
const RpaExecPortDescriptor kIfExecOut[] = {
    { "true",  "條件為真", 1, {0,0,0}, "condition 為 true 時進入" },
    { "false", "條件為假", 1, {0,0,0}, "condition 為 false 時進入" }
};
const RpaInputPortDescriptor kIfInputs[] = {
    { "condition", "條件", RPA_TYPE_BOOL, nullptr, 0, 1, {0,0,0}, MakeBoolVal(false), "布林判斷條件" }
};
const RpaModuleDescriptor kIfDesc = {
    sizeof(RpaModuleDescriptor),
    "core.flow.if",
    "條件分支 (If)",
    "流程控制/分支",
    { 1, 0, 0, 0 },
    "依布林條件分流至 true 或 false 出口",
    RPA_NODE_CONTROL_FLOW,
    RPA_CAP_STATELESS,
    nullptr,
    kExecIn_In, 1,
    kIfExecOut, 2,
    kIfInputs, 1,
    nullptr, 0,
    nullptr, 0,
    nullptr
};

/* 4. core.flow.for */
const RpaExecPortDescriptor kForExecOut[] = {
    { "body",      "迴圈體", 1, {0,0,0}, "每次迭代執行之分支" },
    { "completed", "完成",   1, {0,0,0}, "所有迭代結束後進入" }
};
const RpaInputPortDescriptor kForInputs[] = {
    { "count", "次數", RPA_TYPE_INT64, nullptr, 0, 1, {0,0,0}, MakeIntVal(1), "總迭代次數 (>= 0)" },
    { "start", "起始", RPA_TYPE_INT64, nullptr, 0, 0, {0,0,0}, MakeIntVal(0), "起始索引值" },
    { "step",  "步進", RPA_TYPE_INT64, nullptr, 0, 0, {0,0,0}, MakeIntVal(1), "每輪遞增值" }
};
const RpaOutputPortDescriptor kForOutputs[] = {
    { "index", "當前索引", RPA_TYPE_INT64, nullptr, 0, 1, {0,0,0}, "本輪迴圈索引值" }
};
const RpaModuleDescriptor kForDesc = {
    sizeof(RpaModuleDescriptor),
    "core.flow.for",
    "計數迴圈 (For)",
    "流程控制/迴圈",
    { 1, 0, 0, 0 },
    "依 count、start、step 重複執行 body 分支，完成後走 completed",
    RPA_NODE_CONTROL_FLOW,
    RPA_CAP_SUPPORTS_CANCEL,
    nullptr,
    kExecIn_In, 1,
    kForExecOut, 2,
    kForInputs, 3,
    kForOutputs, 1,
    nullptr, 0,
    nullptr
};

/* 5. core.flow.set_var */
const RpaInputPortDescriptor kSetVarInputs[] = {
    { "value", "變數值", RPA_TYPE_ANY, nullptr, 0, 1, {0,0,0}, MakeNullVal(), "要寫入工作流變數的數值" }
};
const RpaConfigParamDescriptor kVarNameParams[] = {
    { "name", "變數名稱", RPA_TYPE_STRING, 1, 0, {0,0}, MakeStrVal(""), nullptr, "目標工作流變數名稱" }
};
const RpaModuleDescriptor kSetVarDesc = {
    sizeof(RpaModuleDescriptor),
    "core.flow.set_var",
    "設定變數",
    "流程控制/變數",
    { 1, 0, 0, 0 },
    "將輸入值寫入指定的工作流作用域變數",
    RPA_NODE_CONTROL_FLOW,
    RPA_CAP_HAS_SIDE_EFFECTS,
    nullptr,
    kExecIn_In, 1,
    kExecOut_Next, 1,
    kSetVarInputs, 1,
    nullptr, 0,
    kVarNameParams, 1,
    nullptr
};

/* 6. core.flow.get_var (Pure Node) */
const RpaOutputPortDescriptor kGetVarOutputs[] = {
    { "value", "變數值", RPA_TYPE_ANY, nullptr, 0, 1, {0,0,0}, "讀取到的工作流變數值" }
};
const RpaModuleDescriptor kGetVarDesc = {
    sizeof(RpaModuleDescriptor),
    "core.flow.get_var",
    "讀取變數",
    "流程控制/變數",
    { 1, 0, 0, 0 },
    "讀取指定工作流作用域變數（純讀取節點）",
    RPA_NODE_PURE,
    RPA_CAP_STATELESS,
    nullptr,
    nullptr, 0,
    nullptr, 0,
    nullptr, 0,
    kGetVarOutputs, 1,
    kVarNameParams, 1,
    nullptr
};

/* 7. core.flow.compare (Pure Node) */
const RpaInputPortDescriptor kCompareInputs[] = {
    { "a", "左運算元", RPA_TYPE_INT64, nullptr, 0, 1, {0,0,0}, MakeIntVal(0), "左側整數" },
    { "b", "右運算元", RPA_TYPE_INT64, nullptr, 0, 1, {0,0,0}, MakeIntVal(0), "右側整數" }
};
const RpaOutputPortDescriptor kCompareOutputs[] = {
    { "result", "比較結果", RPA_TYPE_BOOL, nullptr, 0, 1, {0,0,0}, "布林比較結果" }
};
const RpaConfigParamDescriptor kCompareParams[] = {
    { "op", "比較運算子", RPA_TYPE_STRING, 1, 0, {0,0}, MakeStrVal("=="),
      "{\"enum\":[\"==\",\"!=\",\"<\",\"<=\",\">\",\">=\"]}", "整數比較運算子" }
};
const RpaModuleDescriptor kCompareDesc = {
    sizeof(RpaModuleDescriptor),
    "core.flow.compare",
    "整數比較",
    "流程控制/運算",
    { 1, 0, 0, 0 },
    "比較兩個 Int64 數值並輸出 Bool 結果（純計算節點）",
    RPA_NODE_PURE,
    RPA_CAP_STATELESS,
    nullptr,
    nullptr, 0,
    nullptr, 0,
    kCompareInputs, 2,
    kCompareOutputs, 1,
    kCompareParams, 1,
    nullptr
};

const RpaModuleDescriptor* const kBuiltinList[] = {
    &kStartDesc,
    &kEndDesc,
    &kIfDesc,
    &kForDesc,
    &kSetVarDesc,
    &kGetVarDesc,
    &kCompareDesc
};

} /* namespace */

const RpaModuleDescriptor* const* GetBuiltinNodeDescriptors(size_t* out_count) {
    if (out_count) {
        *out_count = sizeof(kBuiltinList) / sizeof(kBuiltinList[0]);
    }
    return kBuiltinList;
}

const RpaModuleDescriptor* FindBuiltinNodeDescriptor(const char* module_id) {
    if (!module_id) return nullptr;
    for (const auto* desc : kBuiltinList) {
        if (desc->module_id && std::strcmp(desc->module_id, module_id) == 0) {
            return desc;
        }
    }
    return nullptr;
}

} /* namespace rpa::engine */
