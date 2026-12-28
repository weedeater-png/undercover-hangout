# UndercoverHangout

A [ViceHook](https://github.com/0x000NULL/vicehook) ASI plugin for **Grand Theft Auto VI (1.0.2.1)** that lets you hang out and meet up with Lucia — and access the Muscle Sands gym as Jason — during the **Chapter 4 VCIA Takedown / Undercover** story arc, without touching story flow nodes or corrupting saves.

---

## Features

- **Unlock Undercover Hangouts & Meet-Ups:** Clears the Chapter 4 story-flow hangout lock bit at runtime so you can call and invite your partner anywhere in free roam during the undercover arc.
- **Unlock Muscle Sands Gym as Jason:** Unlocks all 12 Muscle Sands gym doors locked during the undercover arc (toggleable).
- **Mission-Safe & Save-Safe:** Never modifies story flow or save data. Automatically pauses and restores the vanilla lock bits and door states when:
  - A mission starts (`mission_started`),
  - The story flow runner pauses or becomes busy,
  - You disable the toggle in ViceMenu, or
  - The plugin is unloaded / hot-reloaded.
- **Optional Free-Roam Lock Override:** Includes an off-by-default toggle to also override engine restriction (`0x01`) and partner-busy (`0x02`) lock bits in free roam.
- **ViceMenu Integration & Diagnostics:** Live toggles, status notifications, persistent INI configuration, and a one-click live state dump to `ViceHook.log`.

---

## Requirements

- **Game Build:** GTA VI Xbox Series `1.0.2.1`
- **Mod Loader:** [ViceHook](https://github.com/0x000NULL/vicehook) `0.31.0+` (requires `flowRun`, `getFlowState`, `scriptFunctionCall`, and ViceMenu)

---

## Installation

1. Copy `UndercoverHangout.asi` into your ViceHook `mods\` directory.
2. Launch the game (or **Hot Reload** plugins in ViceMenu).
3. Open ViceMenu (`F4` or `RB + D-pad Right`) → **Undercover Hangout**.

---

## Configuration

Settings are saved automatically next to the plugin in `UndercoverHangout.ini`:

```ini
[Settings]
Enabled=1
ForceAllFreeRoamLocks=0
UnlockMuscleSandsGym=1
```

### ViceMenu Options

| Option | Default | Description |
| :--- | :--- | :--- |
| **Enable Undercover Hangouts & Meet-Ups** | `On` | Clears the Chapter 4 undercover story-flow hangout lock (`0x08`) in free roam. |
| **Force Override Engine/Busy Locks (Free Roam)** | `Off` | Also clears the engine restriction (`0x01`) and partner-busy (`0x02`) lock bits in free roam. |
| **Unlock Muscle Sands Gym as Jason** | `On` | Unlocks the 12 Muscle Sands gym doors while in free roam and re-locks them when paused/disabled if the undercover lock was active. |
| **Show Current Status** | Action | Displays a notification showing whether the mod is `Waiting for Story`, `Paused (Mission/Busy)`, `Armed`, or `Unlocked (raw -> written)`. |
| **Dump Live Lock State to Log** | Action | Logs resolved story object pointers, raw `T1859` bitmasks, and lead hangout permissions (`T18335`) to `ViceHook.log`. |
| **Reset Defaults** | Action | Restores all settings to their defaults and saves `UndercoverHangout.ini`. |

---

## How It Works

Instead of advancing or mutating story flow nodes, `UndercoverHangout` patches only the runtime hangout lock state in memory and keeps it cleanly reversible:

1. **Dynamic Story Resolution:** Uses `flowRun("ctl")` to locate the live Flow Controller (`T17881`) and walks its validated ZScript reference chain (`T17881 → T3830 → T24837 → T2045 → Delegate → T45`) to resolve:
   - `T1859` — Partner Hangout Controller (`T45 + 0x260` / `0x208`)
   - `T4592` — Door Manager (`T45 + 0x1f0`)
   - `T18335` — Lead Activity Evaluator (`T45 + 0x10`)
2. **Hangout Lock Clearing:** Clears `LOCK_BIT_STORY_FLOW` (`0x08`, and optionally `0x01 | 0x02`) in `T1859.f_4c`, remembers the cleared bits, and invokes `T1859::f_78f58` via `scriptFunctionCall` (with a direct field-sync fallback) so the phone/partner UI updates immediately.
3. **Muscle Sands Gym Doors:** Calls `T4592::f_227633` to unlock the 12 gym door hashes and restores them via `T4592::f_2274d4` on mission start, disable, or unload.
4. **Save-Reload Resilience:** Continuously validates cached heap pointers and re-resolves cleanly across save reloads or GC relocation.

---

## Building from Source

### Prerequisites

- Windows x64
- Visual Studio 2022 (MSVC x64 C++17 toolset)
- CMake `3.21+`
- ViceHook SDK (`inc/` and `lib/ViceHook.lib`)

### Build Commands

```powershell
cmake -S . -B build -A x64 `
  -DVICEHOOK_INC="C:/path/to/ViceHook/SDK/inc" `
  -DVICEHOOK_LIB="C:/path/to/ViceHook/SDK/lib/ViceHook.lib"

cmake --build build --config Release
```

The compiled plugin will be output to `build\Release\UndercoverHangout.asi`.
