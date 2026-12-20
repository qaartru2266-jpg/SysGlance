#include "config.h"

#include <iostream>
#include <filesystem>

using namespace sysglance;

namespace {
constexpr wchar_t runPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

// Never touch real startup items. Override only this process's HKCU with
// a private volatile key and remove just that newly-created subtree.
class TestHive {
    std::wstring path = L"Software\\SysGlanceTest-" + std::to_wstring(GetCurrentProcessId()) +
                        L"-" + std::to_wstring(GetTickCount64());
    HKEY key{};
    bool created = false;
    bool mapped = false;
public:
    bool Open() {
        DWORD disposition{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, REG_OPTION_VOLATILE,
                            KEY_ALL_ACCESS, nullptr, &key, &disposition) != ERROR_SUCCESS)
            return false;
        created = disposition == REG_CREATED_NEW_KEY;
        if (!created) return false;
        mapped = RegOverridePredefKey(HKEY_CURRENT_USER, key) == ERROR_SUCCESS;
        return mapped;
    }
    ~TestHive() {
        if (mapped) RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        if (key) RegCloseKey(key);
        if (created) RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
    }
};

#define CHECK(expr) do { if (!(expr)) { std::cerr << "Failed: " #expr "\n"; return 1; } } while (false)

std::wstring ReadCommand() {
    wchar_t value[512]{};
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, runPath, L"SysGlance", RRF_RT_REG_SZ,
                     nullptr, value, &bytes) != ERROR_SUCCESS) return {};
    return value;
}
}  // namespace

int main() {
    TestHive hive;
    CHECK(hive.Open());
    HKEY run{};
    CHECK(RegCreateKeyExW(HKEY_CURRENT_USER, runPath, 0, nullptr, REG_OPTION_VOLATILE,
                          KEY_ALL_ACCESS, nullptr, &run, nullptr) == ERROR_SUCCESS);
    constexpr wchar_t old[] = L"\"C:\\Old build\\SysGlance.exe\"";
    CHECK(RegSetValueExW(run, L"SysGlance", 0, REG_SZ, reinterpret_cast<const BYTE*>(old),
                         sizeof(old)) == ERROR_SUCCESS);
    RegCloseKey(run);
    wchar_t exe[MAX_PATH]{};
    CHECK(GetModuleFileNameW(nullptr, exe, MAX_PATH) > 0);
    const auto expected = std::wstring(L"\"") + exe + L"\" --autostart";
    CHECK(ReadCommand() == old);
    CHECK(QueryAutoStart().state == AutoStartState::Different);
    CHECK(ReadCommand() == old);
    CHECK(SetAutoStart(true).state == AutoStartState::Current);
    CHECK(ReadCommand() == expected);
    CHECK(QueryAutoStart().state == AutoStartState::Current);
    CHECK(SetAutoStart(true).state == AutoStartState::Current);
    CHECK(SetAutoStart(false).state == AutoStartState::Missing);
    CHECK(ReadCommand().empty());
    CHECK(QueryAutoStart().state == AutoStartState::Missing);
    CHECK(SetAutoStart(false).state == AutoStartState::Missing);
    CHECK(SetAutoStart(true).state == AutoStartState::Current);
    CHECK(ReadCommand() == expected);

    // A damaged value must not be reported as a successful registration.
    DWORD bad = 42;
    CHECK(RegSetKeyValueW(HKEY_CURRENT_USER, runPath, L"SysGlance", REG_DWORD,
                          &bad, sizeof(bad)) == ERROR_SUCCESS);
    CHECK(QueryAutoStart().state == AutoStartState::Error);
    CHECK(SetAutoStart(true).error != ERROR_SUCCESS);
    DWORD read = 0, size = sizeof(read);
    CHECK(RegGetValueW(HKEY_CURRENT_USER, runPath, L"SysGlance", RRF_RT_REG_DWORD,
                       nullptr, &read, &size) == ERROR_SUCCESS && read == bad);

    CHECK(AutoStartCommand(L"C:\\工具 目录\\SysGlance.exe") ==
          L"\"C:\\工具 目录\\SysGlance.exe\" --autostart");
    CHECK(AutoStartCommand(std::wstring(246, L'a')).size() == 260);
    CHECK(AutoStartCommand(std::wstring(247, L'a')).empty());
    CHECK(AutoStartCommand(L"").empty());
    CHECK(IsAutoStartLaunch(L"--autostart"));
    CHECK(!IsAutoStartLaunch(L"--autostart-other"));
    CHECK(!IsAutoStartLaunch(L""));

    const auto folder = std::filesystem::temp_directory_path() /
        (L"SysGlance-Startup-" + std::to_wstring(GetCurrentProcessId()) +
         L"-" + std::to_wstring(GetTickCount64()));
    CHECK(std::filesystem::create_directory(folder));
    ConfigService service(folder.wstring());
    AppConfig draft;
    draft.autoStart = true;
    const bool enabled = service.Save(draft);
    const bool readEnabled = service.Load().autoStart;
    draft.autoStart = false;
    const bool disabled = service.Save(draft);
    const bool readDisabled = !service.Load().autoStart;
    // A regular file cannot contain a config directory. Real I/O failures
    // must still be reported even though flush alone is not a success flag.
    const bool badPathSaved = ConfigService(service.Path()).Save(draft);
    std::filesystem::remove(service.Path());
    std::filesystem::remove(folder);
    CHECK(enabled && readEnabled);
    CHECK(disabled && readDisabled);
    CHECK(!badPathSaved);
    return 0;
}
