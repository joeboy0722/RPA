#ifndef RPA_OS_UTILS_H
#define RPA_OS_UTILS_H

/*
 * rpa_os_utils.h — Win32 原生基礎工具（UTF-8/UTF-16 轉換、安全檔案 I/O、安全 DLL 載入）
 *
 * 本模組為內部共用靜態庫 (common/)，僅依賴 C++ 標準庫與 Windows 原生 API。
 */

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rpa {

/* UTF-8 與 UTF-16 (Win32 Wide) 雙向轉換 */
std::wstring Utf8ToWide(std::string_view utf8);
std::string  WideToUtf8(std::wstring_view wide);

/* 檔案讀寫（透過 CreateFileW 安全支援中文與 Unicode 路徑） */
bool ReadFileUtf8(std::string_view path_utf8, std::string& out_content, std::string* out_err = nullptr);
bool WriteFileUtf8(std::string_view path_utf8, std::string_view content, std::string* out_err = nullptr);

/* 路徑與目錄列舉工具 */
std::string              GetFullPathUtf8(std::string_view path_utf8);
std::string              GetFileNameUtf8(std::string_view path_utf8);
std::vector<std::string> ListFilesWithSuffixUtf8(std::string_view dir_utf8, std::string_view suffix_utf8);

/*
 * 安全 DLL 載入 RAII 包裝類別
 * - 載入前自動轉換為絕對路徑，並使用 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
 *   LOAD_LIBRARY_SEARCH_DEFAULT_DIRS，避免相對路徑失敗與 DLL Hijacking。
 */
class SafeLibrary {
public:
    SafeLibrary() = default;
    ~SafeLibrary();

    SafeLibrary(const SafeLibrary&) = delete;
    SafeLibrary& operator=(const SafeLibrary&) = delete;
    SafeLibrary(SafeLibrary&& other) noexcept;
    SafeLibrary& operator=(SafeLibrary&& other) noexcept;

    bool Load(std::string_view dll_path_utf8, std::string* out_err = nullptr);
    void Unload() noexcept;

    bool IsLoaded() const noexcept { return handle_ != nullptr; }
    const std::string& LoadedPath() const noexcept { return loaded_path_; }

    void* GetRawSymbol(const char* symbol_name) const noexcept;

    template <typename FnPtr>
    FnPtr GetSymbol(const char* symbol_name) const noexcept {
        return reinterpret_cast<FnPtr>(GetRawSymbol(symbol_name));
    }

private:
    void*       handle_ = nullptr;
    std::string loaded_path_;
};

} /* namespace rpa */

#endif /* RPA_OS_UTILS_H */
