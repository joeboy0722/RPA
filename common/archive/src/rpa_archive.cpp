#include "rpa_archive.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace rpa {
namespace {

namespace fs = std::filesystem;

constexpr char kBundleMagic[8] = { 'R', 'P', 'A', 'B', 'N', 'D', 'L', '1' };

#pragma pack(push, 1)
struct BundleFooter {
    uint64_t payload_offset;
    uint64_t entry_count;
    uint64_t fnv1a_hash;
    char     magic[8];
};
#pragma pack(pop)

static_assert(sizeof(BundleFooter) == 32, "BundleFooter 必須為 32 位元組");

uint64_t Fnv1aUpdate(uint64_t hash, const uint8_t* data, size_t len) {
    constexpr uint64_t kPrime = 1099511628211ULL;
    for (size_t i = 0; i < len; ++i) {
        hash ^= static_cast<uint64_t>(data[i]);
        hash *= kPrime;
    }
    return hash;
}

bool IsSafeRelativePath(const std::string& rel) {
    if (rel.empty()) return false;
    if (rel[0] == '/' || rel[0] == '\\') return false;
    if (rel.find(':') != std::string::npos) return false;
    if (rel.find("..") != std::string::npos) return false;
    return true;
}

bool WriteExact(HANDLE hFile, const void* data, size_t size) {
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    size_t off = 0;
    while (off < size) {
        DWORD chunk = static_cast<DWORD>((size - off) > 0x10000000ULL ? 0x10000000ULL : (size - off));
        DWORD written = 0;
        if (!::WriteFile(hFile, ptr + off, chunk, &written, nullptr) || written == 0) {
            return false;
        }
        off += written;
    }
    return true;
}

bool ReadExact(HANDLE hFile, void* data, size_t size) {
    uint8_t* ptr = static_cast<uint8_t*>(data);
    size_t off = 0;
    while (off < size) {
        DWORD chunk = static_cast<DWORD>((size - off) > 0x10000000ULL ? 0x10000000ULL : (size - off));
        DWORD got = 0;
        if (!::ReadFile(hFile, ptr + off, chunk, &got, nullptr) || got == 0) {
            return false;
        }
        off += got;
    }
    return true;
}

} /* namespace */

bool PackDirectoryToSelfExtractingExe(
    std::string_view stub_exe_path_utf8,
    std::string_view source_dir_utf8,
    std::string_view output_exe_path_utf8,
    std::string*     out_err
) {
    std::string stub_bytes;
    if (!ReadFileUtf8(stub_exe_path_utf8, stub_bytes, out_err)) {
        if (out_err && out_err->empty()) *out_err = "無法讀取 stub 執行檔";
        return false;
    }

    fs::path src_root(Utf8ToWide(source_dir_utf8));
    std::error_code ec;
    if (!fs::exists(src_root, ec) || !fs::is_directory(src_root, ec)) {
        if (out_err) *out_err = "來源目錄不存在";
        return false;
    }

    fs::path out_path(Utf8ToWide(output_exe_path_utf8));
    if (out_path.has_parent_path()) {
        fs::create_directories(out_path.parent_path(), ec);
    }

    HANDLE hOut = ::CreateFileW(
        out_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr
    );
    if (hOut == INVALID_HANDLE_VALUE) {
        if (out_err) *out_err = "無法建立輸出封裝檔";
        return false;
    }

    if (!WriteExact(hOut, stub_bytes.data(), stub_bytes.size())) {
        ::CloseHandle(hOut);
        if (out_err) *out_err = "寫入 stub 區段失敗";
        return false;
    }

    const uint64_t payload_offset = static_cast<uint64_t>(stub_bytes.size());
    uint64_t entry_count = 0;
    uint64_t hash = 14695981039346656037ULL;

    for (const auto& entry : fs::recursive_directory_iterator(src_root, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;

        fs::path rel_p = fs::relative(entry.path(), src_root, ec);
        std::string rel_utf8 = WideToUtf8(rel_p.generic_wstring());
        if (!IsSafeRelativePath(rel_utf8)) continue;

        std::string file_bytes;
        if (!ReadFileUtf8(WideToUtf8(entry.path().wstring()), file_bytes, out_err)) {
            ::CloseHandle(hOut);
            return false;
        }

        uint32_t path_len = static_cast<uint32_t>(rel_utf8.size());
        uint64_t data_len = static_cast<uint64_t>(file_bytes.size());

        hash = Fnv1aUpdate(hash, reinterpret_cast<const uint8_t*>(&path_len), sizeof(path_len));
        hash = Fnv1aUpdate(hash, reinterpret_cast<const uint8_t*>(rel_utf8.data()), rel_utf8.size());
        hash = Fnv1aUpdate(hash, reinterpret_cast<const uint8_t*>(&data_len), sizeof(data_len));
        if (!file_bytes.empty()) {
            hash = Fnv1aUpdate(hash, reinterpret_cast<const uint8_t*>(file_bytes.data()), file_bytes.size());
        }

        if (!WriteExact(hOut, &path_len, sizeof(path_len)) ||
            !WriteExact(hOut, rel_utf8.data(), rel_utf8.size()) ||
            !WriteExact(hOut, &data_len, sizeof(data_len)) ||
            (!file_bytes.empty() && !WriteExact(hOut, file_bytes.data(), file_bytes.size()))) {
            ::CloseHandle(hOut);
            if (out_err) *out_err = "寫入封裝內容失敗";
            return false;
        }
        ++entry_count;
    }

    BundleFooter footer{};
    footer.payload_offset = payload_offset;
    footer.entry_count    = entry_count;
    footer.fnv1a_hash     = hash;
    std::memcpy(footer.magic, kBundleMagic, sizeof(kBundleMagic));

    if (!WriteExact(hOut, &footer, sizeof(footer))) {
        ::CloseHandle(hOut);
        if (out_err) *out_err = "寫入封裝表尾失敗";
        return false;
    }

    ::CloseHandle(hOut);
    return true;
}

bool ExtractSelfBundle(
    std::string_view self_exe_path_utf8,
    std::string&     out_extract_dir_utf8,
    std::string*     out_err
) {
    out_extract_dir_utf8.clear();
    std::wstring wself = Utf8ToWide(self_exe_path_utf8);
    HANDLE hFile = ::CreateFileW(
        wself.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr
    );
    if (hFile == INVALID_HANDLE_VALUE) {
        if (out_err) *out_err = "無法開啟自身執行檔";
        return false;
    }

    LARGE_INTEGER file_sz{};
    if (!::GetFileSizeEx(hFile, &file_sz) || file_sz.QuadPart < static_cast<LONGLONG>(sizeof(BundleFooter))) {
        ::CloseHandle(hFile);
        if (out_err) *out_err = "執行檔大小不足，未包含封裝資料";
        return false;
    }

    LARGE_INTEGER seek_pos{};
    seek_pos.QuadPart = file_sz.QuadPart - static_cast<LONGLONG>(sizeof(BundleFooter));
    if (!::SetFilePointerEx(hFile, seek_pos, nullptr, FILE_BEGIN)) {
        ::CloseHandle(hFile);
        return false;
    }

    BundleFooter footer{};
    if (!ReadExact(hFile, &footer, sizeof(footer))) {
        ::CloseHandle(hFile);
        if (out_err) *out_err = "讀取封裝表尾失敗";
        return false;
    }
    if (std::memcmp(footer.magic, kBundleMagic, sizeof(kBundleMagic)) != 0 ||
        footer.payload_offset >= static_cast<uint64_t>(seek_pos.QuadPart)) {
        ::CloseHandle(hFile);
        if (out_err) *out_err = "無效的封裝魔數或位移";
        return false;
    }

    wchar_t temp_buf[MAX_PATH]{};
    DWORD tlen = ::GetTempPathW(MAX_PATH, temp_buf);
    if (tlen == 0) {
        ::CloseHandle(hFile);
        return false;
    }

    char hex_name[64];
    std::snprintf(hex_name, sizeof(hex_name), "rpa_bundle_%016llx", static_cast<unsigned long long>(footer.fnv1a_hash));
    fs::path extract_root = fs::path(std::wstring_view(temp_buf, tlen)) / Utf8ToWide(hex_name);
    fs::path ready_marker = extract_root / L".ready";

    std::error_code ec;
    if (fs::exists(ready_marker, ec)) {
        ::CloseHandle(hFile);
        out_extract_dir_utf8 = WideToUtf8(extract_root.wstring());
        return true;
    }

    fs::create_directories(extract_root, ec);

    seek_pos.QuadPart = static_cast<LONGLONG>(footer.payload_offset);
    if (!::SetFilePointerEx(hFile, seek_pos, nullptr, FILE_BEGIN)) {
        ::CloseHandle(hFile);
        return false;
    }

    uint64_t calc_hash = 14695981039346656037ULL;
    for (uint64_t i = 0; i < footer.entry_count; ++i) {
        uint32_t path_len = 0;
        if (!ReadExact(hFile, &path_len, sizeof(path_len)) || path_len == 0 || path_len > 4096) {
            ::CloseHandle(hFile);
            if (out_err) *out_err = "封裝項目路徑長度無效";
            return false;
        }
        std::string rel_path(path_len, '\0');
        if (!ReadExact(hFile, rel_path.data(), path_len) || !IsSafeRelativePath(rel_path)) {
            ::CloseHandle(hFile);
            if (out_err) *out_err = "偵測到不安全的相對路徑";
            return false;
        }

        uint64_t data_len = 0;
        if (!ReadExact(hFile, &data_len, sizeof(data_len))) {
            ::CloseHandle(hFile);
            return false;
        }

        std::string data_buf(static_cast<size_t>(data_len), '\0');
        if (data_len > 0 && !ReadExact(hFile, data_buf.data(), static_cast<size_t>(data_len))) {
            ::CloseHandle(hFile);
            return false;
        }

        calc_hash = Fnv1aUpdate(calc_hash, reinterpret_cast<const uint8_t*>(&path_len), sizeof(path_len));
        calc_hash = Fnv1aUpdate(calc_hash, reinterpret_cast<const uint8_t*>(rel_path.data()), rel_path.size());
        calc_hash = Fnv1aUpdate(calc_hash, reinterpret_cast<const uint8_t*>(&data_len), sizeof(data_len));
        if (!data_buf.empty()) {
            calc_hash = Fnv1aUpdate(calc_hash, reinterpret_cast<const uint8_t*>(data_buf.data()), data_buf.size());
        }

        fs::path target_file = extract_root / Utf8ToWide(rel_path);
        if (target_file.has_parent_path()) {
            fs::create_directories(target_file.parent_path(), ec);
        }
        if (!WriteFileUtf8(WideToUtf8(target_file.wstring()), data_buf, out_err)) {
            ::CloseHandle(hFile);
            return false;
        }
    }

    ::CloseHandle(hFile);
    if (calc_hash != footer.fnv1a_hash) {
        if (out_err) *out_err = "封裝檔雜湊校驗失敗";
        return false;
    }

    WriteFileUtf8(WideToUtf8(ready_marker.wstring()), "ok", nullptr);
    out_extract_dir_utf8 = WideToUtf8(extract_root.wstring());
    return true;
}

} /* namespace rpa */
