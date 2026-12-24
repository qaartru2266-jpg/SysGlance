#include "config.h"
#include "diagnostics.h"
#include "ui.h"

#include <windows.h>

using namespace sysglance;

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int) {
    const bool loginLaunch = IsAutoStartLaunch(commandLine);
    const bool recoveredLaunch = commandLine && wcscmp(commandLine, L"--sysglance-recovered") == 0;
    DiagnosticService diagnostics;
    diagnostics.Log(loginLaunch ? L"Launch v" SYSGLANCE_VERSION L" source=autostart"
                    : recoveredLaunch ? L"Launch v" SYSGLANCE_VERSION L" source=recovery"
                                      : L"Launch v" SYSGLANCE_VERSION L" source=direct");
    HANDLE instanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\SysGlance.SingleInstance");
    const DWORD mutexError = GetLastError();
    if (!instanceMutex) {
        diagnostics.Log((L"Single-instance check failed; Win32 error=" +
                         std::to_wstring(mutexError)).c_str());
        return 1;
    }
    if (mutexError == ERROR_ALREADY_EXISTS) {
        diagnostics.Log(L"Launch skipped: instance already running.");
        CloseHandle(instanceMutex);
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT comInitialization = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    ConfigService configService;
    AppConfig config = configService.Load();
    const RuntimeDiagnostic previousRuntime = diagnostics.BeginSession(recoveredLaunch);
    InstallDiagnosticExceptionHandler(&diagnostics);
    // A portable copy must not silently take ownership of another copy's Run entry.
    const auto registration = QueryAutoStart();
    if (registration.state == AutoStartState::Error) {
        diagnostics.Log((L"Login registration check failed; Win32 error=" +
                         std::to_wstring(registration.error)).c_str());
    } else if (config.autoStart && registration.state == AutoStartState::Missing) {
        diagnostics.Log(L"Login registration missing. Apply settings to repair.");
    } else if (registration.state == AutoStartState::Different) {
        diagnostics.Log(L"Login command differs. Apply settings to update.");
    } else if (!config.autoStart && registration.state == AutoStartState::Current) {
        diagnostics.Log(L"Login registration present with preference off.");
    }

    int result = 1;
    {
        AppUi app(instance, config, configService, diagnostics, previousRuntime);
        const bool initialized = app.Initialize();
        // Do not allow a broken initialization path to create a restart loop. Once
        // the UI and sampling service are ready, Windows can safely relaunch the
        // process after a later unexpected termination.
        ConfigureApplicationRecovery(initialized && config.autoRecover);
        result = initialized ? app.Run() : 1;
        if (!initialized) {
            diagnostics.RecordExit(ExitReason::InitializationFailed);
        } else if (app.ExitReasonOnClose() != ExitReason::SystemSessionEnd) {
            // The end-session handler has already written its exit record.
            diagnostics.RecordExit(app.ExitReasonOnClose());
        }
    }

    CloseHandle(instanceMutex);
    if (SUCCEEDED(comInitialization)) {
        CoUninitialize();
    }
    return result;
}
