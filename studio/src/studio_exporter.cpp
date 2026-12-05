#include "studio_exporter.h"
#include "rpa_archive.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <filesystem>
#include <set>

namespace rpa::studio {
namespace {

namespace fs = std::filesystem;

std::string ManifestPathForDll(const std::string& dll_path) {
    fs::path p(rpa::Utf8ToWide(dll_path));
    fs::path mp = p.parent_path() / (p.stem().wstring() + L".manifest.json");
    return rpa::WideToUtf8(mp.wstring());
}

} /* namespace */

std::vector<std::string> CollectUsedExternalModules(const StudioDocument& doc, const NodeCatalog& catalog) {
    std::set<std::string> uniq;
    for (const auto& n : doc.nodes) {
        const NodeSpec* sp = catalog.Find(n.module_id);
        if (sp && !sp->is_builtin) {
            uniq.insert(sp->module_id);
        }
    }
    return std::vector<std::string>(uniq.begin(), uniq.end());
}

bool ExportToDirectory(
    const StudioDocument&      doc,
    const NodeCatalog&         catalog,
    const ExportRuntimeConfig& cfg,
    const std::string&         out_dir_utf8,
    std::string*               out_err
) {
    if (doc.nodes.empty()) {
        if (out_err) *out_err = "工作流沒有任何節點，無法匯出";
        return false;
    }

    std::error_code ec;
    fs::path engine_src(rpa::Utf8ToWide(cfg.engine_dll_path));
    if (!fs::exists(engine_src, ec)) {
        if (out_err) *out_err = "找不到 WorkflowEngine.dll";
        return false;
    }

    auto used_modules = CollectUsedExternalModules(doc, catalog);
    for (const auto& mid : used_modules) {
        const NodeSpec* sp = catalog.Find(mid);
        if (!sp || sp->dll_path.empty() || !fs::exists(fs::path(rpa::Utf8ToWide(sp->dll_path)), ec)) {
            if (out_err) *out_err = "找不到工作流所需模塊 DLL: " + mid;
            return false;
        }
    }

    fs::path out_root(rpa::Utf8ToWide(out_dir_utf8));
    fs::path out_mods = out_root / L"modules";
    fs::create_directories(out_mods, ec);
    if (ec) {
        if (out_err) *out_err = "無法建立匯出目錄";
        return false;
    }

    /* 1. 複製 WorkflowEngine.dll 與選配 rpa_runner.exe */
    fs::copy_file(engine_src, out_root / L"WorkflowEngine.dll", fs::copy_options::overwrite_existing, ec);
    if (ec) {
        if (out_err) *out_err = "複製 WorkflowEngine.dll 失敗";
        return false;
    }
    if (cfg.include_runner && !cfg.runner_exe_path.empty()) {
        fs::path runner_src(rpa::Utf8ToWide(cfg.runner_exe_path));
        if (fs::exists(runner_src, ec)) {
            fs::copy_file(runner_src, out_root / L"rpa_runner.exe", fs::copy_options::overwrite_existing, ec);
        }
    }

    /* 2. 僅複製實際使用到的功能模塊 DLL 與 .manifest.json */
    for (const auto& mid : used_modules) {
        const NodeSpec* sp = catalog.Find(mid);
        fs::path dll_src(rpa::Utf8ToWide(sp->dll_path));
        fs::copy_file(dll_src, out_mods / dll_src.filename(), fs::copy_options::overwrite_existing, ec);
        if (ec) {
            if (out_err) *out_err = "複製模塊 DLL 失敗: " + mid;
            return false;
        }
        fs::path man_src(rpa::Utf8ToWide(ManifestPathForDll(sp->dll_path)));
        if (fs::exists(man_src, ec)) {
            fs::copy_file(man_src, out_mods / man_src.filename(), fs::copy_options::overwrite_existing, ec);
        }
    }

    /* 3. 輸出精簡工作流 JSON（移除 editor_layout） */
    std::string clean_wf = doc.SerializeToJson(false);
    std::string wf_out_path = rpa::WideToUtf8((out_root / L"workflow.json").wstring());
    if (!rpa::WriteFileUtf8(wf_out_path, clean_wf, out_err)) {
        return false;
    }

    return true;
}

bool ExportToSingleFile(
    const StudioDocument&      doc,
    const NodeCatalog&         catalog,
    const ExportRuntimeConfig& cfg,
    const std::string&         out_exe_path_utf8,
    std::string*               out_err
) {
    std::error_code ec;
    if (cfg.bundle_stub_exe_path.empty() || !fs::exists(fs::path(rpa::Utf8ToWide(cfg.bundle_stub_exe_path)), ec)) {
        if (out_err) *out_err = "找不到 rpa_bundle_stub.exe";
        return false;
    }

    wchar_t tmp_buf[MAX_PATH]{};
    DWORD n = ::GetTempPathW(MAX_PATH, tmp_buf);
    if (n == 0) {
        if (out_err) *out_err = "無法取得系統暫存目錄";
        return false;
    }

    fs::path staging_dir = fs::path(std::wstring_view(tmp_buf, n)) /
                           (L"rpa_export_stage_" + std::to_wstring(::GetCurrentProcessId()));
    fs::remove_all(staging_dir, ec);

    ExportRuntimeConfig stage_cfg = cfg;
    stage_cfg.include_runner = true;

    std::string stage_utf8 = rpa::WideToUtf8(staging_dir.wstring());
    if (!ExportToDirectory(doc, catalog, stage_cfg, stage_utf8, out_err)) {
        fs::remove_all(staging_dir, ec);
        return false;
    }

    bool packed = rpa::PackDirectoryToSelfExtractingExe(
        cfg.bundle_stub_exe_path, stage_utf8, out_exe_path_utf8, out_err
    );
    fs::remove_all(staging_dir, ec);
    return packed;
}

} /* namespace rpa::studio */
