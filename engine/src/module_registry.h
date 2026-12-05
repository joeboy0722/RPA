#ifndef RPA_ENGINE_MODULE_REGISTRY_H
#define RPA_ENGINE_MODULE_REGISTRY_H

/*
 * module_registry.h — Sidecar Manifest 索引與功能模塊按需延遲載入註冊表
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 6、12 節
 * 1. 啟動時僅掃描 *.manifest.json，不預載任何 DLL。
 * 2. 載入工作流時依 module_id 按需載入並檢查版本相容性（同 Major 向下相容或嚴格鎖定）。
 * 3. 維護全域存活引用計數，唯有 ref_count == 0 時才允許 module_shutdown 與 FreeLibrary。
 */

#include "rpa_module_api.h"
#include "rpa_os_utils.h"

#include <mutex>
#include <string>
#include <unordered_map>

namespace rpa::engine {

struct ManifestRecord {
    std::string module_id;
    std::string dll_path;
    RpaSemVer   version{};
    uint32_t    abi_version = 0;
};

struct LoadedModule {
    std::string               module_id;
    SafeLibrary               library;
    RpaModuleVTable           vtable{};
    RpaModuleHandle           mod_handle = nullptr;
    const RpaModuleDescriptor* descriptor = nullptr;
    size_t                    ref_count  = 0;
};

class ModuleRegistry {
public:
    ModuleRegistry(RpaLogCallback log_fn, void* log_ctx);
    ~ModuleRegistry();

    ModuleRegistry(const ModuleRegistry&) = delete;
    ModuleRegistry& operator=(const ModuleRegistry&) = delete;

    RpaStatus ScanManifests(const std::string& modules_dir_utf8);

    RpaStatus AcquireModule(
        const std::string& module_id,
        const RpaSemVer*   required_version,
        bool               strict_version_check,
        LoadedModule**     out_module,
        std::string*       out_err
    );

    void ReleaseModule(const std::string& module_id);

    static bool ParseSemVer(const std::string& str, RpaSemVer& out_ver);
    static int  CompareSemVer(const RpaSemVer& a, const RpaSemVer& b);

private:
    std::mutex                                  mutex_;
    RpaLogCallback                              log_fn_  = nullptr;
    void*                                       log_ctx_ = nullptr;
    std::unordered_map<std::string, ManifestRecord> manifests_;
    std::unordered_map<std::string, LoadedModule>   loaded_;
};

} /* namespace rpa::engine */

#endif /* RPA_ENGINE_MODULE_REGISTRY_H */
