#include "ui.h"

#include <dwmapi.h>
#include <wtsapi32.h>
#include <iostream>

using namespace sysglance;

// Keep the window test out of the user's config, login items and diagnostic log.
// Only the test executable links these stand-ins instead of config/diagnostics.cpp.
namespace sysglance {
bool ConfigService::Save(const AppConfig&) const { return true; }
bool ConfigService::SaveLastGoodHud(const AppConfig&) const { return true; }
bool ConfigService::LoadLastGoodHud(AppConfig&) const { return false; }
AppConfig ConfigService::RecommendedHud(const AppConfig& c) const { return c; }
void ConfigService::Normalize(AppConfig&) const {}
AutoStartStatus QueryAutoStart() { return {AutoStartState::Missing}; }
AutoStartStatus SetAutoStart(bool) { return {AutoStartState::Error, ERROR_ACCESS_DENIED}; }
bool ConfigureApplicationRecovery(bool) { return false; }
void DiagnosticService::Log(const wchar_t*) const {}
void DiagnosticService::RecordExit(ExitReason, DWORD) {}
std::wstring DiagnosticService::DirectoryPath() const { return {}; }
}  // namespace sysglance

namespace {
bool DesktopAvailable() {
    LPWSTR buffer = nullptr;
    DWORD size = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                     WTSSessionInfoEx, &buffer, &size)) return false;
    const auto* info = reinterpret_cast<const WTSINFOEXW*>(buffer);
    const bool available = size >= sizeof(WTSINFOEXW) && info->Level == 1 &&
        info->Data.WTSInfoExLevel1.SessionState == WTSActive &&
        info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_UNLOCK;
    WTSFreeMemory(buffer);
    return available;
}

struct Layers {
    HWND frame{}, text{}, background{};
    bool Contains(HWND window) const {
        return window && (window == frame || window == text || window == background);
    }
};

BOOL CALLBACK FindLayers(HWND window, LPARAM data) {
    auto& layers = *reinterpret_cast<Layers*>(data);
    wchar_t title[64]{};
    GetWindowTextW(window, title, 64);
    if (wcscmp(title, L"SysGlance HUD Frame") == 0) layers.frame = window;
    if (wcscmp(title, L"SysGlance HUD") == 0) layers.text = window;
    if (wcscmp(title, L"SysGlance HUD Background") == 0) layers.background = window;
    return TRUE;
}

bool CheckHud(int opacity, bool locked, bool clickThrough) {
    AppConfig config;
    config.displayMode = DisplayMode::Hud;
    config.hudWidthDip = 200;
    config.hudHeightDip = 30;
    config.hudBackgroundOpacity = opacity;
    config.hudLocked = locked;
    config.hudClickThrough = clickThrough;
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) return false;
    config.hudRect = {work.right - 1, work.bottom - 1, work.right, work.bottom};
    DiagnosticService diagnostics;
    AppUi ui(GetModuleHandleW(nullptr), config, {}, diagnostics, {});
    if (!ui.Initialize()) return false;
    Layers layers;
    EnumThreadWindows(GetCurrentThreadId(), FindLayers, reinterpret_cast<LPARAM>(&layers));
    for (HWND layer : {layers.background, layers.text, layers.frame}) {
        if (!layer || !IsWindowVisible(layer)) return false;
        UpdateWindow(layer);
    }
    DwmFlush();

    RECT frame{}, content{};
    if (!GetWindowRect(layers.frame, &frame) || !GetWindowRect(layers.text, &content)) return false;
    const bool interactive = !locked && !clickThrough;
    const POINT blank{content.left + 2, content.top + 2};
    const POINT border{frame.left, frame.top};
    const POINT middle{(content.left + content.right) / 2, (content.top + content.bottom) / 2};
    const HWND hit = WindowFromPoint(blank);
    const bool blankHit = layers.Contains(hit);
    const bool borderHit = layers.Contains(WindowFromPoint(border));
    const bool middleHit = layers.Contains(WindowFromPoint(middle));
    BYTE alpha = 0;
    if (!GetLayeredWindowAttributes(layers.background, nullptr, &alpha, nullptr)) return false;
    std::cout << "dpi=" << GetDpiForWindow(layers.frame)
              << " frame=" << frame.left << "," << frame.top << "-" << frame.right << "," << frame.bottom
              << " opacity=" << opacity << " locked=" << locked << " through=" << clickThrough
              << " alpha=" << static_cast<int>(alpha) << " blank=" << blankHit
              << " middle=" << middleHit << " border=" << borderHit << '\n';
    if (blankHit != interactive || middleHit != interactive || borderHit != interactive) return false;
    if (!interactive) {
        for (HWND layer : {layers.background, layers.text, layers.frame}) {
            if (!(GetWindowLongPtrW(layer, GWL_EXSTYLE) & WS_EX_TRANSPARENT)) return false;
            SendMessageW(layer, WM_RBUTTONDOWN, MK_RBUTTON, 0);
            if (GetCapture()) return false;
        }
        return true;
    }

    // Only send messages to windows we own. No cursor movement or input injection.
    const LPARAM start = MAKELPARAM(2, 2);
    SendMessageW(hit, WM_LBUTTONDOWN, MK_LBUTTON, start);
    SendMessageW(hit, WM_LBUTTONUP, 0, start);
    if (GetCapture()) return false;
    SendMessageW(hit, WM_RBUTTONDOWN, MK_RBUTTON, start);
    if (GetCapture() != hit) return false;
    SendMessageW(hit, WM_MOUSEMOVE, MK_RBUTTON, MAKELPARAM(-78, -48));
    RECT moved{};
    GetWindowRect(layers.frame, &moved);
    SendMessageW(hit, WM_RBUTTONUP, 0, start);
    std::cout << "drag delta=" << moved.left - frame.left << "," << moved.top - frame.top << '\n';
    if (GetCapture() || moved.left != frame.left - 80 || moved.top != frame.top - 50) return false;

    // CS_DBLCLKS replaces the second down with a double-click. A fast second
    // drag may also receive button-up before a separate move is delivered.
    SendMessageW(layers.frame, WM_RBUTTONDBLCLK, MK_RBUTTON, 0);
    if (GetCapture() != layers.frame) return false;
    SendMessageW(layers.frame, WM_RBUTTONUP, 0, MAKELPARAM(25, 15));
    RECT finalFrame{};
    GetWindowRect(layers.frame, &finalFrame);
    if (GetCapture() || finalFrame.left != moved.left + 25 || finalFrame.top != moved.top + 15)
        return false;
    SendMessageW(layers.text, WM_RBUTTONDOWN, MK_RBUTTON, start);
    if (GetCapture() != layers.text) return false;
    SendMessageW(layers.text, WM_CANCELMODE, 0, 0);
    if (GetCapture()) return false;
    // A missed up must not leave the HUD following an unpressed mouse.
    SendMessageW(layers.background, WM_RBUTTONDOWN, MK_RBUTTON, start);
    SendMessageW(layers.background, WM_MOUSEMOVE, 0, MAKELPARAM(31, 40));
    RECT stopped{};
    GetWindowRect(layers.frame, &stopped);
    return !GetCapture() && EqualRect(&stopped, &finalFrame);
}
}  // namespace

int main() {
    if (!DesktopAvailable()) {
        std::cout << "Skipped: requires an active unlocked Windows desktop.\n";
        return 77;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    bool passed = CheckHud(0, false, false);
    passed &= CheckHud(50, false, false);
    passed &= CheckHud(100, false, false);
    passed &= CheckHud(0, true, false);
    passed &= CheckHud(50, true, true);
    CoUninitialize();
    return passed ? 0 : 1;
}
