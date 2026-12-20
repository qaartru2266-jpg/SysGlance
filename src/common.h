#pragma once

#include <winsock2.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace sysglance {

enum class DisplayMode : int {
    Tray = 0,
    Taskbar = 1,
    Hud = 2,
};

struct MetricSnapshot {
    std::uint64_t timestampMs = 0;

    double cpuPercent = 0.0;

    std::uint64_t memoryUsedBytes = 0;
    std::uint64_t memoryTotalBytes = 0;
    double memoryPercent = 0.0;

    double gpuUtilPercent = 0.0;
    std::uint64_t gpuMemoryUsedBytes = 0;
    std::uint64_t gpuMemoryTotalBytes = 0;

    double networkDownloadBytesPerSecond = 0.0;
    double networkUploadBytesPerSecond = 0.0;

    bool gpuAvailable = false;
    bool gpuMemoryAvailable = false;
    bool networkAvailable = false;
    // False during a baseline/reset interval. Renderers should show N/A instead of a spike.
    bool networkReady = false;
};

struct NetworkInterfaceInfo {
    std::uint64_t luid = 0;
    std::wstring name;
    std::wstring description;
    bool connected = false;
    bool physical = false;
    bool included = false;
};

// A selected interface can remain in the Windows inventory after it disconnects.
// Do not fall back until an inventory is available, otherwise the first sampling
// cycle could erase a valid user selection before enumeration completes.
inline bool ShouldFallbackToAggregateNetwork(
    std::uint64_t selectedLuid, const std::vector<NetworkInterfaceInfo>& interfaces) {
    if (selectedLuid == 0 || interfaces.empty()) {
        return false;
    }
    const auto selected = std::find_if(interfaces.begin(), interfaces.end(),
                                       [selectedLuid](const NetworkInterfaceInfo& item) {
                                           return item.luid == selectedLuid;
                                       });
    return selected == interfaces.end() || !selected->connected;
}

// Aggregate network rates are only meaningful while the same interfaces are
// present on both sides of a sampling interval. A Wi-Fi/VPN/ethernet change
// must establish a fresh baseline instead of mixing counter deltas.
inline bool HasSameNetworkMembers(std::vector<std::uint64_t> previous,
                                  std::vector<std::uint64_t> current) {
    if (previous.size() != current.size()) return false;
    std::sort(previous.begin(), previous.end());
    std::sort(current.begin(), current.end());
    return previous == current;
}

struct GpuAdapterInfo {
    std::uint64_t luid = 0;
    std::wstring name;
    std::uint64_t memoryCapacityBytes = 0;
};

struct AppConfig {
    DisplayMode displayMode = DisplayMode::Tray;
    int refreshIntervalMs = 1000;
    int fontSize = 12;

    bool showCpu = true;
    bool showMemory = true;
    bool memoryShowPercent = false;
    bool gpuMemoryShowPercent = false;
    // Keep the first-run HUD focused on CPU, memory, and network. GPU remains
    // available from Settings for users who need it.
    bool showGpu = false;
    bool showNetwork = true;
    bool showPercentDecimal = false;
    bool showNetworkArrows = false;
    bool includeVirtualNetworkInterfaces = false;

    // Zero means aggregate all eligible devices.
    std::uint64_t selectedNetworkLuid = 0;
    std::uint64_t selectedGpuLuid = 0;

    bool darkTheme = true;
    bool hudLocked = false;
    bool hudClickThrough = false;
    bool hudNetworkOnly = false;
    bool autoStart = false;
    // Windows Application Restart is opt-in. It asks Windows to relaunch this
    // same process only after an unexpected termination; normal exit remains
    // final and does not create a second resident process.
    bool autoRecover = false;
    // Background opacity is independent from the existing text/border opacity.
    // Keep the user's percentage separate from the Win32 hit-test alpha.
    int hudBackgroundOpacity = 0;
    int hudOpacity = 90;
    int hudWidthDip = 360;
    int hudHeightDip = 34;
    COLORREF hudBorderColor = RGB(255, 96, 0);
    COLORREF hudTextColor = RGB(255, 255, 255);
    COLORREF hudBackgroundColor = RGB(10, 13, 18);
    int hudBorderThicknessTenths = 5;
    int hudColorPreset = 0;

    RECT hudRect{0, 0, 0, 0};
};

inline bool HudAcceptsDrag(const AppConfig& config) {
    return !config.hudLocked && !config.hudClickThrough;
}

inline BYTE HudBackgroundAlpha(const AppConfig& config) {
    // An alpha-zero layered pixel never receives WM_NCHITTEST. Only the
    // draggable background needs the smallest nonzero alpha (1/255).
    if (config.hudBackgroundOpacity == 0 && HudAcceptsDrag(config)) return 1;
    return static_cast<BYTE>(MulDiv(config.hudBackgroundOpacity, 255, 100));
}

inline std::uint64_t SaturatingDelta(std::uint64_t current, std::uint64_t previous) {
    return current >= previous ? current - previous : 0;
}

inline std::uint64_t BytesPerSecond(std::uint64_t current,
                                     std::uint64_t previous,
                                     std::uint64_t elapsedMs) {
    if (elapsedMs == 0) {
        return 0;
    }
    const auto delta = SaturatingDelta(current, previous);
    return static_cast<std::uint64_t>(
        (static_cast<long double>(delta) * 1000.0L) / static_cast<long double>(elapsedMs));
}

inline double PreciseBytesPerSecond(std::uint64_t current,
                                    std::uint64_t previous,
                                    std::uint64_t elapsedMs) {
    if (elapsedMs == 0) {
        return 0.0;
    }
    const auto delta = SaturatingDelta(current, previous);
    return static_cast<double>(static_cast<long double>(delta) * 1000.0L /
                               static_cast<long double>(elapsedMs));
}

inline bool IsKnownRefreshInterval(int value) {
    return value == 500 || value == 1000 || value == 2000;
}

// Compact network rate for HUD/tray. Never uses raw bytes or the B suffix.
// Below 100 KiB/s keeps one-decimal K (0.0K .. 99.9K); at/above that threshold
// switches to M so ~100 KiB/s reads as 0.1M. The full HUD field is always five
// characters: four for the right-aligned number and one for its K/M magnitude.
inline constexpr std::size_t kHudNetworkRateSlotWidth = 5;

inline std::wstring FormatNetworkRate(double bytesPerSecond) {
    constexpr double kKiB = 1024.0;
    constexpr double kMiB = kKiB * kKiB;
    constexpr double kSwitchToMiBBytes = 100.0 * kKiB;

    bytesPerSecond = std::max(0.0, bytesPerSecond);
    const bool useMib = bytesPerSecond >= kSwitchToMiBBytes;
    const double value = useMib ? bytesPerSecond / kMiB : bytesPerSecond / kKiB;

    std::wstringstream stream;
    stream << std::fixed << std::setprecision(value >= 1000.0 ? 0 : 1) << value;
    std::wstring number = stream.str();
    if (number.size() > 4) {
        number = L"999+";
    } else if (number.size() < 4) {
        number.insert(0, 4 - number.size(), L' ');
    }
    return number + (useMib ? L"M" : L"K");
}

inline std::wstring FormatUnavailableNetworkRate() {
    // Keep an unavailable first sample in the same slot as a real rate. Without
    // this, the HUD would visibly grow when a network baseline becomes ready.
    return L"  N/A";
}

}  // namespace sysglance
