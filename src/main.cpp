// UndercoverHangout.asi - Allow hangouts/meet-ups with Lucia and Muscle Sands gym access
// during the Chapter 4 VCIA Takedown / Undercover arc without modifying story flow or saves.

#include "undercover_hangout.h"
#include "main.h"

#include <cstdio>

namespace {

HMODULE g_module = nullptr;
int g_menuPage = 0;
bool g_syncingMenu = false;

int g_itemEnabled = -1;
int g_itemForceAll = -1;
int g_itemUnlockGym = -1;

void SyncMenuValues() {
    g_syncingMenu = true;
    if (g_menuPage > 0) {
        menuItemSet(g_menuPage, g_itemEnabled,   uh::g_settings.enabled.load(std::memory_order_relaxed) ? 1 : 0);
        menuItemSet(g_menuPage, g_itemForceAll,  uh::g_settings.forceAllFreeRoamLocks.load(std::memory_order_relaxed) ? 1 : 0);
        menuItemSet(g_menuPage, g_itemUnlockGym, uh::g_settings.unlockMuscleSandsGym.load(std::memory_order_relaxed) ? 1 : 0);
    }
    g_syncingMenu = false;
}

void OnToggleBool(int, int, int value, void* ctx) {
    if (g_syncingMenu || !ctx) return;
    auto* target = static_cast<std::atomic<bool>*>(ctx);
    target->store(value != 0, std::memory_order_relaxed);
    uh::SaveConfig();
    uh::OnSettingsChanged();
}

void OnActionDumpState(int, int, int, void*) {
    uh::DumpLiveStateToLog(true);
}

void OnActionShowStatus(int, int, int, void*) {
    char status[160] = {};
    uh::FormatStatusLine(status, sizeof(status));
    showNotification(status);
}

void OnActionResetDefaults(int, int, int, void*) {
    uh::ResetDefaults();
    SyncMenuValues();
    showNotification("UndercoverHangout: Reset to defaults");
}

int AddToggle(int page, const char* label, std::atomic<bool>* target) {
    VhMenuItem it = {};
    it.size = sizeof(VhMenuItem);
    it.kind = VH_ITEM_TOGGLE;
    it.label = label;
    it.value = target->load(std::memory_order_relaxed) ? 1 : 0;
    it.callback = &OnToggleBool;
    it.ctx = target;
    return menuItemAdd(page, &it);
}

int AddAction(int page, const char* label, VhMenuCallback cb) {
    VhMenuItem it = {};
    it.size = sizeof(VhMenuItem);
    it.kind = VH_ITEM_ACTION;
    it.label = label;
    it.callback = cb;
    return menuItemAdd(page, &it);
}

void BuildViceMenu() {
    g_menuPage = menuPageAdd(g_module, "Undercover Hangout");
    if (g_menuPage <= 0) {
        uh::LogInfo("WARNING: menuPageAdd failed");
        return;
    }

    g_itemEnabled   = AddToggle(g_menuPage, "Enable Undercover Hangouts & Meet-Ups", &uh::g_settings.enabled);
    g_itemForceAll  = AddToggle(g_menuPage, "Force Override Engine/Busy Locks (Free Roam)", &uh::g_settings.forceAllFreeRoamLocks);
    g_itemUnlockGym = AddToggle(g_menuPage, "Unlock Muscle Sands Gym as Jason", &uh::g_settings.unlockMuscleSandsGym);
    AddAction(g_menuPage, "Show Current Status", &OnActionShowStatus);
    AddAction(g_menuPage, "Dump Live Lock State to Log", &OnActionDumpState);
    AddAction(g_menuPage, "Reset Defaults", &OnActionResetDefaults);
}

void OnMissionStarted(const char*, const char*, void*) {
    uh::OnMissionEvent(true);
}

void OnMissionEnded(const char*, const char*, void*) {
    uh::OnMissionEvent(false);
}

void OnUnload() {
    uh::OnUnload();
}

void ScriptMain() {
    uh::OnScriptStart(g_module);
    BuildViceMenu();
    eventSubscribe(g_module, "mission_started", &OnMissionStarted, nullptr);
    eventSubscribe(g_module, "mission_ended", &OnMissionEnded, nullptr);

    while (true) {
        uh::OnScriptTick(GetTickCount());
        WAIT(0);
    }
}

} // namespace

extern "C" __declspec(dllexport) void ViceHookOnLoad() {
    uh::InitPaths(g_module);
    uh::LoadConfig();
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = hModule;
        DisableThreadLibraryCalls(hModule);
        uh::InitPaths(hModule);
        uh::LoadConfig();
        unloadHandlerRegister(hModule, &OnUnload);
        scriptRegister(hModule, &ScriptMain);
    } else if (reason == DLL_PROCESS_DETACH) {
        scriptUnregister(hModule);
    }
    return TRUE;
}
