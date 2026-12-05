#ifndef RPA_ENGINE_BUILTIN_NODES_H
#define RPA_ENGINE_BUILTIN_NODES_H

/*
 * builtin_nodes.h — Workflow Engine 內建流程控制與純計算節點之統一自描述
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 9.2 節
 * 內建流程控制節點透過統一的 RpaModuleDescriptor 提供給 Studio 與 Engine 驗證器共用，
 * 避免 Studio 硬編碼任何節點定義。
 */

#include "rpa_module_api.h"
#include <cstddef>

namespace rpa::engine {

const RpaModuleDescriptor* const* GetBuiltinNodeDescriptors(size_t* out_count);
const RpaModuleDescriptor*        FindBuiltinNodeDescriptor(const char* module_id);

} /* namespace rpa::engine */

#endif /* RPA_ENGINE_BUILTIN_NODES_H */
