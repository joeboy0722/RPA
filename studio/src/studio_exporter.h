#ifndef RPA_STUDIO_EXPORTER_H
#define RPA_STUDIO_EXPORTER_H

/*
 * studio_exporter.h — 最小化部署與雙模式匯出器
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 13 節 (D12)
 * 1. 嚴格排除 Studio.exe、任何 modules_ui/ 檔案與未使用的功能模塊 DLL。
 * 2. 模式一（預設）：精簡資料夾匯出 (Directory Bundle)。
 * 3. 模式二（選用）：單一封裝檔匯出 (Self-Contained Package .exe)。
 */

#include "studio_document.h"
#include <string>
#include <vector>

namespace rpa::studio {

struct ExportRuntimeConfig {
    std::string engine_dll_path;
    std::string runner_exe_path;
    std::string bundle_stub_exe_path;
    bool        include_runner = true;
};

/* 萃取工作流中實際使用的不重複外部 module_id 清單 */
std::vector<std::string> CollectUsedExternalModules(const StudioDocument& doc, const NodeCatalog& catalog);

/* 模式一：精簡資料夾匯出 */
bool ExportToDirectory(
    const StudioDocument&      doc,
    const NodeCatalog&         catalog,
    const ExportRuntimeConfig& cfg,
    const std::string&         out_dir_utf8,
    std::string*               out_err = nullptr
);

/* 模式二：單一封裝檔匯出 */
bool ExportToSingleFile(
    const StudioDocument&      doc,
    const NodeCatalog&         catalog,
    const ExportRuntimeConfig& cfg,
    const std::string&         out_exe_path_utf8,
    std::string*               out_err = nullptr
);

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_EXPORTER_H */
