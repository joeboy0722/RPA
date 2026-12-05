/*
 * test_os_utils.cpp — Win32 UTF-8/UTF-16 轉換、檔案讀寫與目錄列舉測試
 */

#include "../test_framework.h"
#include "rpa_os_utils.h"

#include <cstdio>
#include <string>

RPA_TEST_CASE(utf8_wide_roundtrip) {
    const std::string original = "繁體中文路徑_測試_🚀";
    std::wstring wide = rpa::Utf8ToWide(original);
    RPA_EXPECT_TRUE(!wide.empty());
    std::string roundtrip = rpa::WideToUtf8(wide);
    RPA_EXPECT_EQ(roundtrip, original);
}

RPA_TEST_CASE(file_read_write_unicode_path) {
    const std::string path = "test_臨時檔案_中文.txt";
    const std::string content = "{\"hello\":\"世界\"}\n";
    std::string err;

    RPA_EXPECT_TRUE(rpa::WriteFileUtf8(path, content, &err));

    std::string loaded;
    RPA_EXPECT_TRUE(rpa::ReadFileUtf8(path, loaded, &err));
    RPA_EXPECT_EQ(loaded, content);

    auto files = rpa::ListFilesWithSuffixUtf8(".", "_中文.txt");
    RPA_EXPECT_TRUE(!files.empty());

    std::wstring wpath = rpa::Utf8ToWide(path);
    ::_wremove(wpath.c_str());
}

int main() {
    RPA_RUN_TEST(utf8_wide_roundtrip);
    RPA_RUN_TEST(file_read_write_unicode_path);
    RPA_TEST_SUMMARY();
}
