#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace rpa {
namespace {

std::string FormatWin32Error(DWORD err_code) {
    if (err_code == 0) return {};
    LPWSTR buf = nullptr;
    DWORD len = ::FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        err_code,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&buf),
        0,
        nullptr
    );
    std::string msg;
    if (len > 0 && buf != nullptr) {
        msg = WideToUtf8(std::wstring_view(buf, len));
        while (!msg.empty() && (msg.back() == '\r' || msg.back() == '\n')) {
            msg.pop_back();
        }
    }
    if (buf != nullptr) {
        ::LocalFree(buf);
    }
    return msg;
}

} /* namespace */

std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0
    );
    if (needed <= 0) return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed
    );
    return wide;
}

std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr
    );
    if (needed <= 0) return {};
    std::string utf8(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), needed, nullptr, nullptr
    );
    return utf8;
}

bool ReadFileUtf8(std::string_view path_utf8, std::string& out_content, std::string* out_err) {
    out_content.clear();
    std::wstring wpath = Utf8ToWide(path_utf8);
    if (wpath.empty()) {
        if (out_err) *out_err = "無效的檔案路徑";
        return false;
    }

    HANDLE hFile = ::CreateFileW(
        wpath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (hFile == INVALID_HANDLE_VALUE) {
        if (out_err) *out_err = FormatWin32Error(::GetLastError());
        return false;
    }

    LARGE_INTEGER file_size{};
    if (!::GetFileSizeEx(hFile, &file_size)) {
        if (out_err) *out_err = FormatWin32Error(::GetLastError());
        ::CloseHandle(hFile);
        return false;
    }

    if (file_size.QuadPart > 0) {
        size_t total = static_cast<size_t>(file_size.QuadPart);
        out_content.resize(total);
        size_t offset = 0;
        while (offset < total) {
            DWORD to_read = static_cast<DWORD>(
                (total - offset) > 0x10000000ULL ? 0x10000000ULL : (total - offset)
            );
            DWORD bytes_read = 0;
            if (!::ReadFile(hFile, out_content.data() + offset, to_read, &bytes_read, nullptr)) {
                if (out_err) *out_err = FormatWin32Error(::GetLastError());
                ::CloseHandle(hFile);
                out_content.clear();
                return false;
            }
            if (bytes_read == 0) break;
            offset += bytes_read;
        }
        out_content.resize(offset);
    }

    ::CloseHandle(hFile);
    return true;
}

bool WriteFileUtf8(std::string_view path_utf8, std::string_view content, std::string* out_err) {
    std::wstring wpath = Utf8ToWide(path_utf8);
    if (wpath.empty()) {
        if (out_err) *out_err = "無效的檔案路徑";
        return false;
    }

    HANDLE hFile = ::CreateFileW(
        wpath.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (hFile == INVALID_HANDLE_VALUE) {
        if (out_err) *out_err = FormatWin32Error(::GetLastError());
        return false;
    }

    size_t offset = 0;
    while (offset < content.size()) {
        DWORD to_write = static_cast<DWORD>(
            (content.size() - offset) > 0x10000000ULL ? 0x10000000ULL : (content.size() - offset)
        );
        DWORD written = 0;
        if (!::WriteFile(hFile, content.data() + offset, to_write, &written, nullptr)) {
            if (out_err) *out_err = FormatWin32Error(::GetLastError());
            ::CloseHandle(hFile);
            return false;
        }
        offset += written;
    }

    ::CloseHandle(hFile);
    return true;
}

std::string GetFullPathUtf8(std::string_view path_utf8) {
    std::wstring wpath = Utf8ToWide(path_utf8);
    if (wpath.empty()) return {};

    DWORD needed = ::GetFullPathNameW(wpath.c_str(), 0, nullptr, nullptr);
    if (needed == 0) return std::string(path_utf8);

    std::wstring full(static_cast<size_t>(needed), L'\0');
    DWORD written = ::GetFullPathNameW(wpath.c_str(), needed, full.data(), nullptr);
    if (written == 0) return std::string(path_utf8);
    full.resize(written);
    return WideToUtf8(full);
}

std::string GetFileNameUtf8(std::string_view path_utf8) {
    size_t pos = path_utf8.find_last_of("\\/");
    if (pos == std::string_view::npos) return std::string(path_utf8);
    return std::string(path_utf8.substr(pos + 1));
}

std::vector<std::string> ListFilesWithSuffixUtf8(std::string_view dir_utf8, std::string_view suffix_utf8) {
    std::vector<std::string> result;
    if (dir_utf8.empty()) return result;

    std::string dir_str(dir_utf8);
    if (dir_str.back() != '\\' && dir_str.back() != '/') {
        dir_str.push_back('\\');
    }

    std::wstring pattern = Utf8ToWide(dir_str + "*");
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) {
        return result;
    }

    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        std::string name = WideToUtf8(fd.cFileName);
        if (suffix_utf8.empty() ||
            (name.size() >= suffix_utf8.size() &&
             name.compare(name.size() - suffix_utf8.size(), suffix_utf8.size(), suffix_utf8) == 0)) {
            result.push_back(dir_str + name);
        }
    } while (::FindNextFileW(hFind, &fd));

    ::FindClose(hFind);
    return result;
}

SafeLibrary::~SafeLibrary() {
    Unload();
}

SafeLibrary::SafeLibrary(SafeLibrary&& other) noexcept
    : handle_(other.handle_), loaded_path_(std::move(other.loaded_path_)) {
    other.handle_ = nullptr;
}

SafeLibrary& SafeLibrary::operator=(SafeLibrary&& other) noexcept {
    if (this != &other) {
        Unload();
        handle_      = other.handle_;
        loaded_path_ = std::move(other.loaded_path_);
        other.handle_ = nullptr;
    }
    return *this;
}

bool SafeLibrary::Load(std::string_view dll_path_utf8, std::string* out_err) {
    Unload();
    std::string full_path = GetFullPathUtf8(dll_path_utf8);
    if (full_path.empty()) {
        if (out_err) *out_err = "DLL 路徑為空";
        return false;
    }

    std::wstring wpath = Utf8ToWide(full_path);
    HMODULE mod = ::LoadLibraryExW(
        wpath.c_str(),
        nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
    );
    if (mod == nullptr) {
        if (out_err) *out_err = FormatWin32Error(::GetLastError());
        return false;
    }

    handle_      = static_cast<void*>(mod);
    loaded_path_ = std::move(full_path);
    return true;
}

void SafeLibrary::Unload() noexcept {
    if (handle_ != nullptr) {
        ::FreeLibrary(static_cast<HMODULE>(handle_));
        handle_ = nullptr;
    }
    loaded_path_.clear();
}

void* SafeLibrary::GetRawSymbol(const char* symbol_name) const noexcept {
    if (handle_ == nullptr || symbol_name == nullptr) return nullptr;
    return reinterpret_cast<void*>(
        ::GetProcAddress(static_cast<HMODULE>(handle_), symbol_name)
    );
}

} /* namespace rpa */
