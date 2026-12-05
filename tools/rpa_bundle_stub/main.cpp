/*
 * rpa_bundle_stub — 單一封裝檔自解壓執行器骨架
 *
 * 執行時從自身執行檔尾端解壓最小化執行環境至受控暫存目錄，
 * 並啟動解壓後的 rpa_runner.exe 執行工作流。
 */

#include "rpa_archive.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <string>

int main() {
    wchar_t self_buf[MAX_PATH]{};
    DWORD n = ::GetModuleFileNameW(nullptr, self_buf, MAX_PATH);
    if (n == 0) {
        std::fprintf(stderr, "[rpa_bundle_stub] 無法取得執行檔路徑\n");
        return 1;
    }

    std::string self_utf8 = rpa::WideToUtf8(std::wstring_view(self_buf, n));
    std::string extract_dir;
    std::string err;
    if (!rpa::ExtractSelfBundle(self_utf8, extract_dir, &err)) {
        std::fprintf(stderr, "[rpa_bundle_stub] 解壓封裝失敗: %s\n", err.c_str());
        return 1;
    }

    std::string runner_exe = extract_dir + "\\rpa_runner.exe";
    std::string wf_json    = extract_dir + "\\workflow.json";
    std::string mod_dir    = extract_dir + "\\modules";
    std::string cmd = "\"" + runner_exe + "\" \"" + wf_json + "\" --modules \"" + mod_dir + "\"";

    std::wstring wcmd = rpa::Utf8ToWide(cmd);
    std::wstring wdir = rpa::Utf8ToWide(extract_dir);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, FALSE, 0, nullptr, wdir.c_str(), &si, &pi)) {
        std::fprintf(stderr, "[rpa_bundle_stub] 無法啟動 rpa_runner.exe (err=%lu)\n",
            static_cast<unsigned long>(::GetLastError()));
        return 1;
    }

    ::WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    ::GetExitCodeProcess(pi.hProcess, &exit_code);
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return static_cast<int>(exit_code);
}
