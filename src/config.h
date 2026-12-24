#pragma once

#include "common.h"
#include <utility>

namespace sysglance {

class ConfigService {
public:
    ConfigService() = default;
    explicit ConfigService(std::wstring directory) : directory_(std::move(directory)) {}
    AppConfig Load() const;
    bool Save(const AppConfig& config) const;
    void Normalize(AppConfig& config) const;
    AppConfig RecommendedHud(const AppConfig& base) const;
    bool LoadLastGoodHud(AppConfig& config) const;
    bool SaveLastGoodHud(const AppConfig& config) const;
    std::wstring Path() const;

private:
    std::wstring directory_;
    std::wstring ConfigDirectory() const;
    static int ReadInt(const std::wstring& path, const wchar_t* section,
                       const wchar_t* key, int fallback);
    static bool ReadBool(const std::wstring& path, const wchar_t* section,
                         const wchar_t* key, bool fallback);
    static std::uint64_t ReadUInt64(const std::wstring& path, const wchar_t* section,
                                    const wchar_t* key, std::uint64_t fallback);
};

// Registration only. Windows can delay or disable a registered startup app.
enum class AutoStartState { Missing, Current, Different, Error };

struct AutoStartStatus {
    AutoStartState state;
    LSTATUS error = ERROR_SUCCESS;
};

std::wstring AutoStartCommand(const std::wstring& executable);
bool IsAutoStartLaunch(const wchar_t* arguments);
AutoStartStatus QueryAutoStart();
AutoStartStatus SetAutoStart(bool enabled);

}  // namespace sysglance
