#ifndef RPA_ARCHIVE_H
#define RPA_ARCHIVE_H

/*
 * rpa_archive.h — 自研輕量單檔封裝與自解壓工具
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 13.4 節 (D12 模式二)
 * 不使用高風險的記憶體反射載入 DLL，而是將最小化執行目錄附加於
 * rpa_bundle_stub.exe 尾端，執行時解壓至受控暫存目錄並搭配雜湊快取復用。
 */

#include <string>
#include <string_view>

namespace rpa {

/* 將 source_dir 內所有檔案打包並附加於 stub_exe_path 之後，輸出為單一自解壓 exe */
bool PackDirectoryToSelfExtractingExe(
    std::string_view stub_exe_path_utf8,
    std::string_view source_dir_utf8,
    std::string_view output_exe_path_utf8,
    std::string*     out_err = nullptr
);

/* 從自身執行檔尾端讀取並解壓至暫存快取目錄，回傳解壓後目錄路徑 */
bool ExtractSelfBundle(
    std::string_view self_exe_path_utf8,
    std::string&     out_extract_dir_utf8,
    std::string*     out_err = nullptr
);

} /* namespace rpa */

#endif /* RPA_ARCHIVE_H */
