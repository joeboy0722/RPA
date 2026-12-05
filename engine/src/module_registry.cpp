#include "module_registry.h"
#include "rpa_json.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rpa::engine {

bool ModuleRegistry::ParseSemVer(const std::string& str, RpaSemVer& out_ver) {
    unsigned int maj = 0, min = 0, pat = 0;
    if (std::sscanf(str.c_str(), "%u.%u.%u", &maj, &min, &pat) != 3) {
        return false;
    }
    out_ver.major    = static_cast<uint16_t>(maj);
    out_ver.minor    = static_cast<uint16_t>(min);
    out_ver.patch    = static_cast<uint16_t>(pat);
    out_ver.reserved = 0;
    return true;
}

int ModuleRegistry::CompareSemVer(const RpaSemVer& a, const RpaSemVer& b) {
    if (a.major != b.major) return (a.major < b.major) ? -1 : 1;
    if (a.minor != b.minor) return (a.minor < b.minor) ? -1 : 1;
    if (a.patch != b.patch) return (a.patch < b.patch) ? -1 : 1;
    return 0;
}

ModuleRegistry::ModuleRegistry(RpaLogCallback log_fn, void* log_ctx)
    : log_fn_(log_fn), log_ctx_(log_ctx) {}

ModuleRegistry::~ModuleRegistry() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& kv : loaded_) {
        auto& mod = kv.second;
        if (mod.mod_handle && mod.vtable.module_shutdown) {
            mod.vtable.module_shutdown(mod.mod_handle);
            mod.mod_handle = nullptr;
        }
        mod.library.Unload();
    }
    loaded_.clear();
}

RpaStatus ModuleRegistry::ScanManifests(const std::string& modules_dir_utf8) {
    std::lock_guard<std::mutex> lock(mutex_);
    manifests_.clear();
    if (modules_dir_utf8.empty()) {
        return RPA_OK;
    }

    auto files = ListFilesWithSuffixUtf8(modules_dir_utf8, ".manifest.json");
    for (const auto& mpath : files) {
        std::string content;
        std::string err;
        if (!ReadFileUtf8(mpath, content, &err)) {
            continue;
        }

        JsonValue root;
        JsonError jerr;
        if (!ParseJson(content, root, jerr) || !root.IsObject()) {
            continue;
        }

        const auto* kind_v = root.Find("kind");
        if (!kind_v || !kind_v->IsString() || kind_v->AsString() != "module") {
            continue;
        }

        const auto* id_v  = root.Find("module_id");
        const auto* dll_v = root.Find("dll_file");
        const auto* ver_v = root.Find("version");
        if (!id_v || !id_v->IsString() || !dll_v || !dll_v->IsString() || !ver_v || !ver_v->IsString()) {
            continue;
        }

        ManifestRecord rec;
        rec.module_id = id_v->AsString();
        if (!ParseSemVer(ver_v->AsString(), rec.version)) {
            continue;
        }
        if (const auto* abi_v = root.Find("abi_version"); abi_v && abi_v->IsInt64()) {
            rec.abi_version = static_cast<uint32_t>(abi_v->AsInt64());
        }

        /* 組合出與 manifest 同目錄的 DLL 完整路徑 */
        size_t slash = mpath.find_last_of("\\/");
        std::string dir = (slash == std::string::npos) ? "" : mpath.substr(0, slash + 1);
        rec.dll_path = dir + dll_v->AsString();

        manifests_[rec.module_id] = std::move(rec);
    }
    return RPA_OK;
}

RpaStatus ModuleRegistry::AcquireModule(
    const std::string& module_id,
    const RpaSemVer*   required_version,
    bool               strict_version_check,
    LoadedModule**     out_module,
    std::string*       out_err
) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!out_module) return RPA_ERR_INVALID_ARG;
    *out_module = nullptr;

    auto check_compat = [&](const RpaSemVer& installed) -> bool {
        if (!required_version) return true;
        if (strict_version_check) {
            return CompareSemVer(installed, *required_version) == 0;
        }
        return installed.major == required_version->major &&
               CompareSemVer(installed, *required_version) >= 0;
    };

    /* 若已載入，檢查版本並遞增 ref_count */
    if (auto it = loaded_.find(module_id); it != loaded_.end()) {
        if (!check_compat(it->second.descriptor->version)) {
            if (out_err) *out_err = "已載入模塊版本與工作流要求不相容: " + module_id;
            return RPA_ERR_ABI_MISMATCH;
        }
        ++it->second.ref_count;
        *out_module = &it->second;
        return RPA_OK;
    }

    auto mit = manifests_.find(module_id);
    if (mit == manifests_.end()) {
        if (out_err) *out_err = "找不到模塊 Manifest: " + module_id;
        return RPA_ERR_NOT_FOUND;
    }

    const ManifestRecord& rec = mit->second;
    if (!check_compat(rec.version)) {
        if (out_err) *out_err = "模塊版本不相容: " + module_id;
        return RPA_ERR_ABI_MISMATCH;
    }

    LoadedModule mod;
    mod.module_id = module_id;
    std::string load_err;
    if (!mod.library.Load(rec.dll_path, &load_err)) {
        if (out_err) *out_err = "無法載入模塊 DLL (" + rec.dll_path + "): " + load_err;
        return RPA_ERR_IO;
    }

    auto query_fn = mod.library.GetSymbol<PFN_RpaModule_QueryInterface>(RPA_MODULE_QUERY_INTERFACE_SYMBOL);
    if (!query_fn) {
        if (out_err) *out_err = "模塊 DLL 未匯出 RpaModule_QueryInterface: " + rec.dll_path;
        return RPA_ERR_ABI_MISMATCH;
    }

    std::memset(&mod.vtable, 0, sizeof(mod.vtable));
    mod.vtable.struct_size = sizeof(RpaModuleVTable);
    RpaStatus st = query_fn(RPA_ABI_VERSION_CURRENT, &mod.vtable);
    if (st != RPA_OK || !mod.vtable.get_descriptor || !mod.vtable.module_init ||
        !mod.vtable.instance_create || !mod.vtable.instance_execute ||
        !mod.vtable.instance_destroy || !mod.vtable.release_outputs) {
        if (out_err) *out_err = "模塊 ABI 介面不完整或版本不相容: " + module_id;
        return (st != RPA_OK) ? st : RPA_ERR_ABI_MISMATCH;
    }

    const RpaModuleDescriptor* desc = nullptr;
    st = mod.vtable.get_descriptor(&desc);
    if (st != RPA_OK || !desc || !desc->module_id) {
        if (out_err) *out_err = "模塊 get_descriptor 失敗: " + module_id;
        return (st != RPA_OK) ? st : RPA_ERR_INTERNAL;
    }

    if (module_id != desc->module_id) {
        if (out_err) *out_err = "DLL 回報的 module_id 與 Manifest 不一致";
        return RPA_ERR_VALIDATION_FAILED;
    }
    if (!check_compat(desc->version)) {
        if (out_err) *out_err = "DLL 實際版本與工作流要求不相容: " + module_id;
        return RPA_ERR_ABI_MISMATCH;
    }

    RpaHostContext host{};
    host.struct_size      = sizeof(RpaHostContext);
    host.host_abi_version = RPA_ABI_VERSION_CURRENT;
    host.log_fn           = log_fn_;
    host.log_ctx          = log_ctx_;

    st = mod.vtable.module_init(&host, &mod.mod_handle);
    if (st != RPA_OK || !mod.mod_handle) {
        if (out_err) *out_err = "模塊 module_init 失敗: " + module_id;
        return (st != RPA_OK) ? st : RPA_ERR_INTERNAL;
    }

    mod.descriptor = desc;
    mod.ref_count  = 1;

    auto [inserted_it, _] = loaded_.emplace(module_id, std::move(mod));
    *out_module = &inserted_it->second;
    return RPA_OK;
}

void ModuleRegistry::ReleaseModule(const std::string& module_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = loaded_.find(module_id);
    if (it == loaded_.end()) return;

    if (it->second.ref_count > 0) {
        --it->second.ref_count;
    }
    if (it->second.ref_count == 0) {
        if (it->second.mod_handle && it->second.vtable.module_shutdown) {
            it->second.vtable.module_shutdown(it->second.mod_handle);
            it->second.mod_handle = nullptr;
        }
        it->second.library.Unload();
        loaded_.erase(it);
    }
}

} /* namespace rpa::engine */
