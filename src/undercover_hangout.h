#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>

namespace uh {

struct Settings {
    std::atomic<bool> enabled{true};
    std::atomic<bool> forceAllFreeRoamLocks{false};
    std::atomic<bool> unlockMuscleSandsGym{true};
};

extern Settings g_settings;

void InitPaths(HMODULE mod);
void LoadConfig();
void SaveConfig();
void ResetDefaults();

void LogInfo(const char* fmt, ...);

// Script-thread lifecycle & tick
void OnScriptStart(HMODULE mod);
void OnScriptTick(DWORD now);
void OnMissionEvent(bool started);
void OnSettingsChanged();
void OnUnload();

// Diagnostics (script thread)
void DumpLiveStateToLog(bool showToast);

// Short human-readable status string for ViceMenu INFO item
void FormatStatusLine(char* out, size_t cap);

} // namespace uh
