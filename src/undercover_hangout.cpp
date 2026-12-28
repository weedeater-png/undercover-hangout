#include "undercover_hangout.h"
#include "main.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace uh {

Settings g_settings;

namespace {

// ---- Verified GTA VI 1.0.2.1 Story Script Program Hashes ------------------
constexpr uint32_t PROG_HANG = 0x0E8E47D1u; // d2601e252151e04b.zscript (T1859, T5168, T18335)
constexpr uint32_t PROG_947D = 0x17CA1D94u; // 947d998bd81f7ac1.zscript (T4592 / T16580 Door Manager)

// ---- Verified Script Function Offsets -------------------------------------
constexpr uint32_t FN_T1859_SYNC_LOCK        = 0x78f58u;  // d2601e252151e04b: void f_78f58(T1859)
constexpr uint32_t FN_T18335_CAN_DO_ACTIVITY = 0x1dac5fu; // d2601e252151e04b: bool f_1dac5f(T18335, int32 lead, int32 tag)
constexpr uint32_t FN_T4592_LOCK_DOOR        = 0x2274d4u; // 947d998bd81f7ac1: void f_2274d4(T4592, int32 hash, int32 flags, float ratio, int32 lockFlag)
constexpr uint32_t FN_T4592_UNLOCK_DOOR      = 0x227633u; // 947d998bd81f7ac1: void f_227633(T4592, int32 hash)
constexpr uint32_t FN_T4592_IS_DOOR_PENDING  = 0x130b87u; // 947d998bd81f7ac1: bool f_130b87(T4592, int32 hash)

// ---- Story Constants ------------------------------------------------------
constexpr int32_t HASH_PLAYER_JASON       = 120274932;   // 0x072B3FF4
constexpr int32_t HASH_PLAYER_LUCIA       = -799506017;  // 0xD058819F
constexpr int32_t TAG_PARTNER_HANGOUT     = 145797226;   // 0x08B0B06A

// T1859.f_4c bitmask
constexpr uint32_t LOCK_BIT_RESTRICTION   = 0x01u; // Engine restriction -616376146
constexpr uint32_t LOCK_BIT_PARTNER_BUSY  = 0x02u; // Partner state < 15 (f_58 HashSet non-empty)
constexpr uint32_t LOCK_BIT_STORY_FLOW    = 0x08u; // Story Flow undercover / hangout lock (T5727)

// T4592 (T16580 Door Manager) fingerprint constants at f_68 / f_6c
constexpr uint32_t T4592_F68_MAGIC        = 0x3F99999Au; // 1.2f
constexpr uint32_t T4592_F6C_MAGIC        = 0x40000000u; // 1073741824

// ---- 12 Muscle Sands Gym Doors (from 047e6e6147fa3186.f_26188) ------------
struct GymDoorSpec {
    int32_t hash;
    int32_t flags;
    float openRatio;
    int32_t lockFlag;
};

constexpr GymDoorSpec kMuscleSandsDoors[12] = {
    { -1577556214, 1, -2.47f, 0 },
    { -1173905968, 1,  2.48f, 0 },
    {  -246235662, 1,  3.14f, 0 },
    {  -569110672, 1, -3.14f, 0 },
    { -1181809595, 1,  0.00f, 0 },
    { -1994906792, 1,  0.00f, 0 },
    { -1697528117, 1,  0.00f, 0 },
    { -1669133638, 1,  0.00f, 0 },
    {  -245727978, 9,  3.14f, 0 },
    {   701427226, 9,  3.14f, 0 },
    {   970709108, 9,  0.00f, 1 },
    {   262824036, 9,  0.00f, 1 },
};

// ---- Paths & Config -------------------------------------------------------
wchar_t g_iniPath[MAX_PATH] = {};

// ---- Runtime Resolved Objects ---------------------------------------------
struct ResolvedStory {
    bool valid = false;
    size_t hdrSize = 0x10;
    uint64_t runnerPtr = 0;
    uint64_t ctlPtr = 0;
    uint64_t t45Ptr = 0;
    uint64_t t1859Ptr = 0;   // T45.f_208 (Partner Hangout Controller)
    uint64_t t4592Ptr = 0;   // T45.f_1f0 (T16580 Door Manager)
    uint64_t t18335Ptr = 0;  // T45.f_10  (Lead Manager / Blocker Evaluator)
    uint32_t t1859FieldOff = 0x208;
};

ResolvedStory g_story;

// ---- Live State & Reversibility Tracking ----------------------------------
bool g_eventInMission = false;
bool g_flowAvailable = false;
VhFlow g_lastFlow = {};
bool g_scriptCallDisabled = false;
bool g_loggedFirstDump = false;
bool g_loggedResolveFail = false;

// Hangout override tracking (for clean restore)
uint32_t g_savedClearedBits = 0;
uint32_t g_lastRawF4c = 0;
uint32_t g_lastWrittenF4c = 0;
bool g_overrideActive = false;

// Gym unlock tracking (only re-lock doors if we unlocked them while undercover lock was present)
bool g_gymUnlockedByUs = false;
bool g_gymEverSawUndercoverLock = false;
DWORD g_lastGymApplyTick = 0;

// Throttling
DWORD g_lastResolveAttemptTick = 0;
DWORD g_lastFlowPollTick = 0;
DWORD g_lastApplyTick = 0;

// ---- Safe Memory Helpers --------------------------------------------------
bool IsPlausiblePtr(uint64_t p) {
    return p >= 0x0000000100000000ull && p <= 0x00007FFFFFFFFFFFull && (p & 0x7ull) == 0;
}

bool ReadU64(uint64_t addr, uint64_t* out) {
    if (!IsPlausiblePtr(addr)) return false;
    return memRead(reinterpret_cast<const void*>(addr), out, sizeof(uint64_t)) != FALSE;
}

bool ReadU32(uint64_t addr, uint32_t* out) {
    if (!IsPlausiblePtr(addr & ~0x7ull)) return false;
    return memRead(reinterpret_cast<const void*>(addr), out, sizeof(uint32_t)) != FALSE;
}

bool ReadU8(uint64_t addr, uint8_t* out) {
    if (!IsPlausiblePtr(addr & ~0x7ull)) return false;
    return memRead(reinterpret_cast<const void*>(addr), out, sizeof(uint8_t)) != FALSE;
}

bool WriteU32(uint64_t addr, uint32_t val) {
    if (!IsPlausiblePtr(addr & ~0x7ull)) return false;
    return memWrite(reinterpret_cast<void*>(addr), &val, sizeof(uint32_t)) != FALSE;
}

bool WriteU8(uint64_t addr, uint8_t val) {
    if (!IsPlausiblePtr(addr & ~0x7ull)) return false;
    return memWrite(reinterpret_cast<void*>(addr), &val, sizeof(uint8_t)) != FALSE;
}

uint64_t FloatToCell(float f) {
    uint32_t bits = 0;
    static_assert(sizeof(bits) == sizeof(f), "float size");
    std::memcpy(&bits, &f, sizeof(bits));
    return static_cast<uint64_t>(bits);
}

uint64_t I32ToCell(int32_t v) {
    return static_cast<uint64_t>(static_cast<int64_t>(v));
}

// ---- Structural Validators ------------------------------------------------
bool ValidateT1859(uint64_t ptr, size_t hdr) {
    if (!IsPlausiblePtr(ptr)) return false;

    // Proven layout from d2601e252151e04b::f_78e8d (ctor) & f_78f58:
    //   f_10..f_40: 7 object references (arg1..arg7)
    //   f_48: int32 (0 in ctor), f_4c: uint32 lock bitmask, f_50: uint32 synced bitmask
    //   f_58: T7134 HashSet (whose f_10 is static_1f58 comparer pointer)
    uint64_t f10 = 0, f18 = 0, f20 = 0, f28 = 0, f30 = 0, f38 = 0, f40 = 0, f58 = 0;
    uint32_t f4c = 0, f50 = 0;
    if (!ReadU64(ptr + hdr + 0x10, &f10) || !IsPlausiblePtr(f10)) return false;
    if (!ReadU64(ptr + hdr + 0x18, &f18) || !IsPlausiblePtr(f18)) return false;
    if (!ReadU64(ptr + hdr + 0x20, &f20) || !IsPlausiblePtr(f20)) return false;
    if (!ReadU64(ptr + hdr + 0x28, &f28) || !IsPlausiblePtr(f28)) return false;
    if (!ReadU64(ptr + hdr + 0x30, &f30) || !IsPlausiblePtr(f30)) return false;
    if (!ReadU64(ptr + hdr + 0x38, &f38) || !IsPlausiblePtr(f38)) return false;
    if (!ReadU64(ptr + hdr + 0x40, &f40) || !IsPlausiblePtr(f40)) return false;
    if (!ReadU64(ptr + hdr + 0x58, &f58) || !IsPlausiblePtr(f58)) return false;
    if (!ReadU32(ptr + hdr + 0x4c, &f4c)) return false;
    if (!ReadU32(ptr + hdr + 0x50, &f50)) return false;

    // f_4c and f_50 are small lock bitmasks (bits 0..3)
    if ((f4c & ~0xFFu) != 0 || (f50 & ~0xFFu) != 0) return false;

    // f_18.f_8 is a bool (0 or 1); f_58.f_10 is the comparer pointer
    uint8_t f18_8 = 0;
    uint64_t f58_10 = 0;
    if (!ReadU8(f18 + hdr + 0x08, &f18_8) || f18_8 > 1u) return false;
    if (!ReadU64(f58 + hdr + 0x10, &f58_10) || !IsPlausiblePtr(f58_10)) return false;
    return true;
}

bool ValidateT4592(uint64_t ptr, size_t hdr) {
    if (!IsPlausiblePtr(ptr)) return false;
    uint32_t f68 = 0, f6c = 0;
    uint64_t f58 = 0, f60 = 0;
    if (!ReadU64(ptr + hdr + 0x58, &f58) || !IsPlausiblePtr(f58)) return false;
    if (!ReadU64(ptr + hdr + 0x60, &f60) || !IsPlausiblePtr(f60)) return false;
    if (!ReadU32(ptr + hdr + 0x68, &f68)) return false;
    if (!ReadU32(ptr + hdr + 0x6c, &f6c)) return false;
    return f68 == T4592_F68_MAGIC && f6c == T4592_F6C_MAGIC;
}

bool ValidateT18335(uint64_t ptr, size_t hdr) {
    if (!IsPlausiblePtr(ptr)) return false;
    uint64_t f20 = 0, f70 = 0, fb8 = 0;
    if (!ReadU64(ptr + hdr + 0x20, &f20) || !IsPlausiblePtr(f20)) return false;
    if (!ReadU64(ptr + hdr + 0x70, &f70) || !IsPlausiblePtr(f70)) return false;
    if (!ReadU64(ptr + hdr + 0xb8, &fb8) || !IsPlausiblePtr(fb8)) return false;
    return true;
}

bool ValidateCachedStory() {
    if (!g_story.valid) return false;
    if (!ValidateT1859(g_story.t1859Ptr, g_story.hdrSize)) return false;
    if (g_story.t4592Ptr != 0 && !ValidateT4592(g_story.t4592Ptr, g_story.hdrSize)) return false;
    return true;
}

// Parse a labeled hex pointer like "controller 0x2998A4B30" from flowRun output
uint64_t ExtractLabeledPtr(const char* text, const char* label) {
    const char* p = std::strstr(text, label);
    if (!p) return 0;
    p += std::strlen(label);
    while (*p == ' ' || *p == '\t' || *p == ':' || *p == '=') ++p;
    if (p[0] != '0' || (p[1] != 'x' && p[1] != 'X')) return 0;
    char* end = nullptr;
    uint64_t val = std::strtoull(p + 2, &end, 16);
    size_t digits = static_cast<size_t>(end - (p + 2));
    return (digits >= 8 && digits <= 16 && IsPlausiblePtr(val)) ? val : 0;
}

void DumpObjectQwords(const char* tag, uint64_t addr, int count) {
    if (!IsPlausiblePtr(addr)) {
        LogInfo("  %s: invalid ptr 0x%llX", tag, static_cast<unsigned long long>(addr));
        return;
    }
    char line[512] = {};
    int pos = std::snprintf(line, sizeof(line), "  %s @ 0x%llX:", tag, static_cast<unsigned long long>(addr));
    for (int i = 0; i < count && pos < static_cast<int>(sizeof(line)) - 24; ++i) {
        uint64_t q = 0;
        if (!ReadU64(addr + static_cast<uint64_t>(i) * 8u, &q)) break;
        pos += std::snprintf(line + pos, sizeof(line) - static_cast<size_t>(pos),
                             " +%02X=%llX", i * 8, static_cast<unsigned long long>(q));
    }
    LogInfo("%s", line);
}

bool TryResolveFromT45(uint64_t t45, size_t hdr, ResolvedStory* out, bool logDiag) {
    if (!IsPlausiblePtr(t45)) return false;

    // Check T45.f_208 first (proven by 047e6e6147fa3186.f_2a2ec), then fallback f_260
    const uint32_t t1859Offsets[] = { 0x208u, 0x260u };
    uint64_t t1859 = 0;
    uint32_t matchedOff = 0;
    for (uint32_t off : t1859Offsets) {
        uint64_t cand = 0;
        if (ReadU64(t45 + hdr + off, &cand) && ValidateT1859(cand, hdr)) {
            t1859 = cand;
            matchedOff = off;
            break;
        }
    }
    if (!t1859) {
        if (logDiag) {
            uint64_t c208 = 0, c260 = 0, c1f0 = 0, c10 = 0;
            ReadU64(t45 + hdr + 0x208u, &c208);
            ReadU64(t45 + hdr + 0x260u, &c260);
            ReadU64(t45 + hdr + 0x1f0u, &c1f0);
            ReadU64(t45 + hdr + 0x10u, &c10);
            LogInfo("  TryResolveFromT45(0x%llX, hdr=0x%zX) failed ValidateT1859: f_208=0x%llX f_260=0x%llX f_1f0=0x%llX f_10=0x%llX",
                    static_cast<unsigned long long>(t45), hdr,
                    static_cast<unsigned long long>(c208), static_cast<unsigned long long>(c260),
                    static_cast<unsigned long long>(c1f0), static_cast<unsigned long long>(c10));
            if (IsPlausiblePtr(c208)) DumpObjectQwords("T45.f_208", c208, 14);
            if (IsPlausiblePtr(c1f0)) DumpObjectQwords("T45.f_1f0", c1f0, 16);
        }
        return false;
    }

    uint64_t t4592 = 0;
    if (ReadU64(t45 + hdr + 0x1f0, &t4592) && !ValidateT4592(t4592, hdr)) {
        if (logDiag) {
            LogInfo("  NOTE: T45.f_1f0=0x%llX failed ValidateT4592 (hdr=0x%zX)",
                    static_cast<unsigned long long>(t4592), hdr);
            if (IsPlausiblePtr(t4592)) DumpObjectQwords("T45.f_1f0", t4592, 16);
        }
        t4592 = 0;
    }

    uint64_t t18335 = 0;
    if (ReadU64(t45 + hdr + 0x10, &t18335) && !ValidateT18335(t18335, hdr)) {
        t18335 = 0;
    }

    out->valid = true;
    out->hdrSize = hdr;
    out->t45Ptr = t45;
    out->t1859Ptr = t1859;
    out->t1859FieldOff = matchedOff;
    out->t4592Ptr = t4592;
    out->t18335Ptr = t18335;
    return true;
}

bool TryResolveT45FromDict(uint64_t dictPtr, size_t hdr, uint64_t ctl, uint64_t runner, uint64_t t3830, uint64_t t24837, bool logDetails) {
    if (!IsPlausiblePtr(dictPtr)) return false;

    // T2045 (e8bbb61c255327b4) Dictionary layout (verified live on 1.0.2.1):
    //   dictPtr + 0x10 (f_8) -> Entry[] array:
    //     +0x08: uint32 count/len
    //     +0x10: uint64 stride (0x18 = 24 bytes per entry)
    //     +0x28 + i*0x18 + 0x10: Delegate* value
    //   Delegate object layout (verified live on 1.0.2.1):
    //     +0x18: uint32 function offset (e.g. 0x2ACAF in 047e6e6147fa3186)
    //     +0x20: program pointer
    //     +0x28: bound `this` target object pointer (T45!)
    uint64_t entriesPtr = 0;
    if (!ReadU64(dictPtr + hdr + 0x08, &entriesPtr) || !IsPlausiblePtr(entriesPtr)) return false;

    uint32_t entryLen = 0;
    uint64_t stride = 0;
    if (!ReadU32(entriesPtr + 0x08, &entryLen) || !ReadU64(entriesPtr + 0x10, &stride)) return false;
    if (stride < 0x10 || stride > 0x40) stride = 0x18;
    const uint32_t maxEntries = (entryLen > 0 && entryLen < 512u) ? entryLen : 256u;

    uint64_t seenCand[32] = {};
    int nCand = 0;

    auto addUnique = [](uint64_t* arr, int& n, int cap, uint64_t v) -> bool {
        if (!IsPlausiblePtr(v)) return false;
        for (int i = 0; i < n; ++i) {
            if (arr[i] == v) return false;
        }
        if (n >= cap) return false;
        arr[n++] = v;
        return true;
    };

    for (uint32_t i = 0; i < maxEntries && nCand < 32; ++i) {
        uint64_t delPtr = 0;
        const uint64_t entryBase = entriesPtr + 0x28u + static_cast<uint64_t>(i) * stride;
        if (!ReadU64(entryBase + 0x10u, &delPtr) || !IsPlausiblePtr(delPtr)) continue;

        uint64_t target = 0;
        if (!ReadU64(delPtr + 0x28u, &target) || !IsPlausiblePtr(target)) continue;
        if (!addUnique(seenCand, nCand, 32, target)) continue;

        ResolvedStory res = {};
        if (TryResolveFromT45(target, hdr, &res, logDetails)) {
            res.ctlPtr = ctl;
            res.runnerPtr = runner;
            g_story = res;
            g_loggedResolveFail = false;
            LogInfo("Resolved story via T24837=0x%llX -> T2045=0x%llX[%u] -> Delegate=0x%llX(+0x28) (hdr=0x%zX): T3830=0x%llX T45=0x%llX T1859=0x%llX(+0x%X) T4592=0x%llX T18335=0x%llX",
                    static_cast<unsigned long long>(t24837),
                    static_cast<unsigned long long>(dictPtr), i,
                    static_cast<unsigned long long>(delPtr),
                    hdr,
                    static_cast<unsigned long long>(t3830),
                    static_cast<unsigned long long>(res.t45Ptr),
                    static_cast<unsigned long long>(res.t1859Ptr), res.t1859FieldOff,
                    static_cast<unsigned long long>(res.t4592Ptr),
                    static_cast<unsigned long long>(res.t18335Ptr));
            return true;
        }
    }

    if (logDetails) {
        LogInfo("  Dict 0x%llX -> entries=0x%llX (len=%u stride=0x%llX): checked %d unique delegate targets, none matched T45",
                static_cast<unsigned long long>(dictPtr),
                static_cast<unsigned long long>(entriesPtr),
                entryLen, static_cast<unsigned long long>(stride), nCand);
        for (int i = 0; i < nCand && i < 4; ++i) {
            char tag[32] = {};
            std::snprintf(tag, sizeof(tag), "target[%d]", i);
            DumpObjectQwords(tag, seenCand[i], 8);
        }
    }
    return false;
}

bool ResolveStoryObjects(bool logDetails) {
    if (!gameStoryKnown()) return false;

    // Single flowRun("ctl") call returns both runner and controller lines
    char ctlBuf[2048] = {};
    const int cOk = flowRun("ctl", ctlBuf, static_cast<int>(sizeof(ctlBuf)));
    if (logDetails) {
        LogInfo("flowRun(\"ctl\") ok=%d: %s", cOk, ctlBuf[0] ? ctlBuf : "<empty>");
    }
    if (!cOk) return false;

    const uint64_t ctl = ExtractLabeledPtr(ctlBuf, "controller");
    const uint64_t runner = ExtractLabeledPtr(ctlBuf, "runner");
    if (!ctl) {
        if (!g_loggedResolveFail || logDetails) {
            g_loggedResolveFail = true;
            LogInfo("ResolveStoryObjects pending (no controller ptr yet): '%s'", ctlBuf);
        }
        return false;
    }

    // Verified chain on 1.0.2.1 (hdr = 0x08):
    //   controller (T17881) + 0x08 -> T3830
    //   T3830 + 0x08 -> T7219 (f_0 == f_8 == T24837), and T3830 + 0x40 -> T24837
    //   T24837 (returned by f_3eccf -> f_f2204):
    //     f_8  (+0x10) = T2045 dictionary of delegates bound to T45!
    //     f_18 (+0x20) = T2045 dictionary of delegates bound to T45!
    constexpr size_t hdr = 0x08;
    uint64_t t3830 = 0;
    if (!ReadU64(ctl + hdr + 0x00, &t3830) || !IsPlausiblePtr(t3830)) {
        if (!g_loggedResolveFail || logDetails) {
            g_loggedResolveFail = true;
            LogInfo("ResolveStoryObjects: invalid T3830 from ctl=0x%llX", static_cast<unsigned long long>(ctl));
        }
        return false;
    }

    // Obtain T24837 via T7219 (self-checked f_0 == f_8) or T3830.f_38
    uint64_t t24837 = 0;
    uint64_t t7219 = 0, a = 0, b = 0;
    if (ReadU64(t3830 + hdr + 0x00, &t7219) &&
        ReadU64(t7219 + hdr + 0x00, &a) &&
        ReadU64(t7219 + hdr + 0x08, &b) &&
        a == b && IsPlausiblePtr(a)) {
        t24837 = a;
    } else {
        ReadU64(t3830 + hdr + 0x38, &t24837);
    }

    if (IsPlausiblePtr(t24837)) {
        // Check T24837.f_8 (+0x10) and T24837.f_18 (+0x20) first, then f_0 (+0x08) and f_10 (+0x18)
        for (uint32_t dictOff : { 0x08u, 0x18u, 0x00u, 0x10u }) {
            uint64_t dictPtr = 0;
            if (ReadU64(t24837 + hdr + dictOff, &dictPtr) && IsPlausiblePtr(dictPtr)) {
                if (TryResolveT45FromDict(dictPtr, hdr, ctl, runner, t3830, t24837, false)) {
                    return true;
                }
            }
        }
    }

    if (!g_loggedResolveFail || logDetails) {
        g_loggedResolveFail = true;
        LogInfo("ResolveStoryObjects FAILED for ctl=0x%llX T3830=0x%llX T24837=0x%llX — dumping T24837 & dicts:",
                static_cast<unsigned long long>(ctl),
                static_cast<unsigned long long>(t3830),
                static_cast<unsigned long long>(t24837));
        if (IsPlausiblePtr(t24837)) {
            DumpObjectQwords("T24837", t24837, 8);
            uint64_t d8 = 0, d18 = 0;
            if (ReadU64(t24837 + hdr + 0x08, &d8) && IsPlausiblePtr(d8)) {
                TryResolveT45FromDict(d8, hdr, ctl, runner, t3830, t24837, true);
            }
            if (ReadU64(t24837 + hdr + 0x18, &d18) && IsPlausiblePtr(d18)) {
                TryResolveT45FromDict(d18, hdr, ctl, runner, t3830, t24837, true);
            }
        }
    }
    return false;
}

// ---- Safe Script Function Wrapper -----------------------------------------
bool SafeScriptCall(uint32_t prog, uint32_t offset, const uint64_t* args, int argc, uint64_t* ret, int retc, const char* tag) {
    if (g_scriptCallDisabled) return false;
    const BOOL ok = scriptFunctionCall(prog, offset, args, argc, ret, retc);
    if (!ok) {
        g_scriptCallDisabled = true;
        LogInfo("WARNING: scriptFunctionCall(%s: 0x%08X +0x%X) returned FALSE; disabling further script calls until reload",
                tag, prog, offset);
        return false;
    }
    return true;
}

bool SyncT1859() {
    if (!ValidateCachedStory()) return false;
    const uint64_t arg0 = g_story.t1859Ptr;
    if (SafeScriptCall(PROG_HANG, FN_T1859_SYNC_LOCK, &arg0, 1, nullptr, 0, "T1859::f_78f58")) {
        return true;
    }

    // Fallback if scriptFunctionCall is unavailable on this thread:
    // Mirror the core field mutations of f_78f58 directly in memory.
    const size_t hdr = g_story.hdrSize;
    uint32_t f4c = 0;
    if (!ReadU32(g_story.t1859Ptr + hdr + 0x4c, &f4c)) return false;

    const bool flowAllows = (f4c & LOCK_BIT_STORY_FLOW) == 0;
    const bool localAllows = (f4c & (LOCK_BIT_RESTRICTION | LOCK_BIT_PARTNER_BUSY)) == 0;

    uint64_t f18 = 0, f30 = 0;
    if (ReadU64(g_story.t1859Ptr + hdr + 0x18, &f18) && IsPlausiblePtr(f18)) {
        WriteU8(f18 + hdr + 0x08, flowAllows ? 1u : 0u);
    }
    if (ReadU64(g_story.t1859Ptr + hdr + 0x30, &f30) && IsPlausiblePtr(f30)) {
        uint32_t m = 0;
        if (ReadU32(f30 + hdr + 0x00, &m)) {
            if (flowAllows && localAllows) m &= ~2u;
            else m |= 2u;
            WriteU32(f30 + hdr + 0x00, m);
        }
    }
    return true;
}

bool IsFreeRoamSafe() {
    if (g_eventInMission) return false;
    if (!g_flowAvailable) return false;
    return g_lastFlow.running && g_lastFlow.ticking && !g_lastFlow.busy;
}

// ---- Hangout Override Apply / Restore -------------------------------------
void RestoreHangoutOverride(const char* reason) {
    if (!g_overrideActive && g_savedClearedBits == 0) return;

    if (ValidateCachedStory() && g_savedClearedBits != 0) {
        const size_t hdr = g_story.hdrSize;
        uint32_t cur = 0;
        if (ReadU32(g_story.t1859Ptr + hdr + 0x4c, &cur)) {
            const uint32_t restored = cur | g_savedClearedBits;
            if (restored != cur) {
                WriteU32(g_story.t1859Ptr + hdr + 0x4c, restored);
                SyncT1859();
                LogInfo("Restored T1859.f_4c: 0x%X -> 0x%X (reason: %s)", cur, restored, reason);
            }
        }
    }
    g_savedClearedBits = 0;
    g_overrideActive = false;
}

void ApplyHangoutOverride() {
    if (!ValidateCachedStory()) return;

    const size_t hdr = g_story.hdrSize;
    uint32_t cur = 0;
    if (!ReadU32(g_story.t1859Ptr + hdr + 0x4c, &cur)) return;

    // Determine which bits we want cleared
    uint32_t clearMask = LOCK_BIT_STORY_FLOW;
    if (g_settings.forceAllFreeRoamLocks.load(std::memory_order_relaxed)) {
        clearMask |= (LOCK_BIT_RESTRICTION | LOCK_BIT_PARTNER_BUSY);
    }

    // Track whether the game originally had the undercover story-flow lock active
    if ((cur & LOCK_BIT_STORY_FLOW) != 0) {
        g_gymEverSawUndercoverLock = true;
    }

    // If user turned off Force All Locks while we had cleared bits 1/2, restore those bits first
    const uint32_t bitsNoLongerCleared = g_savedClearedBits & ~clearMask;
    if (bitsNoLongerCleared != 0) {
        cur |= bitsNoLongerCleared;
        g_savedClearedBits &= clearMask;
        WriteU32(g_story.t1859Ptr + hdr + 0x4c, cur);
        SyncT1859();
    }

    g_lastRawF4c = cur | g_savedClearedBits;

    const uint32_t newlyCleared = cur & clearMask;
    if (newlyCleared != 0) {
        g_savedClearedBits |= newlyCleared;
        const uint32_t next = cur & ~clearMask;
        if (WriteU32(g_story.t1859Ptr + hdr + 0x4c, next)) {
            g_lastWrittenF4c = next;
            g_overrideActive = true;
            SyncT1859();
            LogInfo("Cleared T1859.f_4c lock bits: 0x%X -> 0x%X (savedBits=0x%X)", cur, next, g_savedClearedBits);
        }
    } else if (g_savedClearedBits != 0) {
        g_overrideActive = true;
        g_lastWrittenF4c = cur;
    }
}

// ---- Muscle Sands Gym Unlock / Restore ------------------------------------
void RestoreMuscleSandsGym(const char* reason) {
    if (!g_gymUnlockedByUs) return;

    if (ValidateCachedStory() && g_story.t4592Ptr != 0 && !g_scriptCallDisabled) {
        // Only re-lock if we actually observed the undercover arc lock on this session
        if (g_gymEverSawUndercoverLock) {
            int relocked = 0;
            for (const auto& d : kMuscleSandsDoors) {
                uint64_t args[5] = {
                    g_story.t4592Ptr,
                    I32ToCell(d.hash),
                    I32ToCell(d.flags),
                    FloatToCell(d.openRatio),
                    I32ToCell(d.lockFlag)
                };
                if (!SafeScriptCall(PROG_947D, FN_T4592_LOCK_DOOR, args, 5, nullptr, 0, "T4592::f_2274d4")) {
                    break;
                }
                ++relocked;
            }
            LogInfo("Re-locked %d/12 Muscle Sands gym doors (reason: %s)", relocked, reason);
        }
    }
    g_gymUnlockedByUs = false;
}

void ApplyMuscleSandsGymUnlock(DWORD now, bool forceNow) {
    if (!ValidateCachedStory() || g_story.t4592Ptr == 0 || g_scriptCallDisabled) return;
    if (!forceNow && g_gymUnlockedByUs && (now - g_lastGymApplyTick) < 3000u) return;

    // Check if any of the 12 gym doors is pending or if we haven't unlocked yet
    bool anyPending = false;
    for (const auto& d : kMuscleSandsDoors) {
        uint64_t args[2] = { g_story.t4592Ptr, I32ToCell(d.hash) };
        uint64_t ret = 0;
        if (!SafeScriptCall(PROG_947D, FN_T4592_IS_DOOR_PENDING, args, 2, &ret, 1, "T4592::f_130b87")) {
            return;
        }
        if ((ret & 1ull) != 0) {
            anyPending = true;
            break;
        }
    }

    if (!forceNow && g_gymUnlockedByUs && !anyPending) {
        g_lastGymApplyTick = now;
        return;
    }

    int unlocked = 0;
    for (const auto& d : kMuscleSandsDoors) {
        uint64_t args[2] = { g_story.t4592Ptr, I32ToCell(d.hash) };
        if (!SafeScriptCall(PROG_947D, FN_T4592_UNLOCK_DOOR, args, 2, nullptr, 0, "T4592::f_227633")) {
            break;
        }
        ++unlocked;
    }

    g_lastGymApplyTick = now;
    if (unlocked == 12) {
        if (!g_gymUnlockedByUs || anyPending) {
            LogInfo("Unlocked all 12 Muscle Sands gym doors via T4592::f_227633 (anyPending=%d)", anyPending ? 1 : 0);
        }
        g_gymUnlockedByUs = true;
    }
}

int QueryLeadActivityAllowed(int32_t leadHash, int32_t activityTag) {
    if (!ValidateCachedStory() || g_story.t18335Ptr == 0 || g_scriptCallDisabled) return -1;
    uint64_t args[3] = { g_story.t18335Ptr, I32ToCell(leadHash), I32ToCell(activityTag) };
    uint64_t ret = 0;
    if (!SafeScriptCall(PROG_HANG, FN_T18335_CAN_DO_ACTIVITY, args, 3, &ret, 1, "T18335::f_1dac5f")) {
        return -1;
    }
    return (ret & 1ull) ? 1 : 0;
}

} // namespace

// ---- Public API -----------------------------------------------------------
void LogInfo(const char* fmt, ...) {
    char msg[1024] = {};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    char line[1152] = {};
    std::snprintf(line, sizeof(line), "[UndercoverHangout] %s", msg);
    logLine(line);
}

void InitPaths(HMODULE mod) {
    wchar_t dllPath[MAX_PATH] = {};
    if (GetModuleFileNameW(mod, dllPath, MAX_PATH) == 0) return;

    wchar_t* slash = std::wcsrchr(dllPath, L'\\');
    if (slash) {
        *(slash + 1) = L'\0';
        std::swprintf(g_iniPath, MAX_PATH, L"%sUndercoverHangout.ini", dllPath);
    }
}

void LoadConfig() {
    if (!g_iniPath[0]) return;
    g_settings.enabled.store(
        GetPrivateProfileIntW(L"Settings", L"Enabled", 1, g_iniPath) != 0,
        std::memory_order_relaxed);
    g_settings.forceAllFreeRoamLocks.store(
        GetPrivateProfileIntW(L"Settings", L"ForceAllFreeRoamLocks", 0, g_iniPath) != 0,
        std::memory_order_relaxed);
    g_settings.unlockMuscleSandsGym.store(
        GetPrivateProfileIntW(L"Settings", L"UnlockMuscleSandsGym", 1, g_iniPath) != 0,
        std::memory_order_relaxed);
}

void SaveConfig() {
    if (!g_iniPath[0]) return;
    WritePrivateProfileStringW(L"Settings", L"Enabled",
        g_settings.enabled.load(std::memory_order_relaxed) ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"ForceAllFreeRoamLocks",
        g_settings.forceAllFreeRoamLocks.load(std::memory_order_relaxed) ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"UnlockMuscleSandsGym",
        g_settings.unlockMuscleSandsGym.load(std::memory_order_relaxed) ? L"1" : L"0", g_iniPath);
}

void ResetDefaults() {
    g_settings.enabled.store(true, std::memory_order_relaxed);
    g_settings.forceAllFreeRoamLocks.store(false, std::memory_order_relaxed);
    g_settings.unlockMuscleSandsGym.store(true, std::memory_order_relaxed);
    SaveConfig();
    OnSettingsChanged();
}

void OnScriptStart(HMODULE /*mod*/) {
    char buildName[64] = {};
    getGameBuildName(buildName, static_cast<int>(sizeof(buildName)));
    LogInfo("Started on build '%s' (ver=%u, storyKnown=%d, scriptCallFeature=%d)",
            buildName, getGameVersion(), gameStoryKnown() ? 1 : 0,
            getHookFeature("scriptFunctionCall"));
}

void OnMissionEvent(bool started) {
    g_eventInMission = started;
    if (started) {
        LogInfo("mission_started received -> pausing overrides and restoring vanilla lock state");
        RestoreHangoutOverride("mission_started");
        RestoreMuscleSandsGym("mission_started");
    } else {
        LogInfo("mission_ended received -> resuming free-roam overrides");
        g_lastApplyTick = 0;
        g_lastGymApplyTick = 0;
    }
}

void OnSettingsChanged() {
    if (!g_settings.enabled.load(std::memory_order_relaxed)) {
        RestoreHangoutOverride("disabled_in_menu");
    }
    if (!g_settings.unlockMuscleSandsGym.load(std::memory_order_relaxed)) {
        RestoreMuscleSandsGym("disabled_in_menu");
    }
    g_lastApplyTick = 0;
    g_lastGymApplyTick = 0;
}

void OnUnload() {
    LogInfo("Unloading -> restoring vanilla hangout & gym lock state");
    RestoreHangoutOverride("plugin_unload");
    RestoreMuscleSandsGym("plugin_unload");
}

void DumpLiveStateToLog(bool showToast) {
    if (!ValidateCachedStory()) {
        ResolveStoryObjects(true);
    }

    VhFlow f = {};
    const BOOL fOk = getFlowState(&f);
    LogInfo("=== Live Lock State Dump ===");
    LogInfo("Flow: ok=%d running=%d ticking=%d busy=%d activeNodes=%d eventInMission=%d",
            fOk ? 1 : 0, f.running ? 1 : 0, f.ticking ? 1 : 0, f.busy ? 1 : 0,
            f.activeNodes, g_eventInMission ? 1 : 0);

    if (!ValidateCachedStory()) {
        LogInfo("Story objects NOT resolved yet (T45/T1859 unavailable)");
        if (showToast) showNotification("UndercoverHangout: Story not loaded yet (see ViceHook.log)");
        return;
    }

    const size_t hdr = g_story.hdrSize;
    uint32_t f4c = 0, f50 = 0, f30_0 = 0;
    uint8_t f18_8 = 0;
    uint64_t f18 = 0, f30 = 0;
    ReadU32(g_story.t1859Ptr + hdr + 0x4c, &f4c);
    ReadU32(g_story.t1859Ptr + hdr + 0x50, &f50);
    if (ReadU64(g_story.t1859Ptr + hdr + 0x18, &f18) && IsPlausiblePtr(f18)) {
        ReadU8(f18 + hdr + 0x08, &f18_8);
    }
    if (ReadU64(g_story.t1859Ptr + hdr + 0x30, &f30) && IsPlausiblePtr(f30)) {
        ReadU32(f30 + hdr + 0x00, &f30_0);
    }

    const int jasonHang = QueryLeadActivityAllowed(HASH_PLAYER_JASON, TAG_PARTNER_HANGOUT);
    const int luciaHang = QueryLeadActivityAllowed(HASH_PLAYER_LUCIA, TAG_PARTNER_HANGOUT);

    LogInfo("Pointers (hdr=0x%zX): T45=0x%llX T1859=0x%llX(+0x%X) T4592=0x%llX T18335=0x%llX",
            hdr,
            static_cast<unsigned long long>(g_story.t45Ptr),
            static_cast<unsigned long long>(g_story.t1859Ptr), g_story.t1859FieldOff,
            static_cast<unsigned long long>(g_story.t4592Ptr),
            static_cast<unsigned long long>(g_story.t18335Ptr));
    LogInfo("T1859: f_4c=0x%X (bit1_restr=%d bit2_busy=%d bit8_story=%d) f_50=0x%X | f_18.f_8=%u f_30.f_0=0x%X",
            f4c, (f4c & 1) ? 1 : 0, (f4c & 2) ? 1 : 0, (f4c & 8) ? 1 : 0,
            f50, static_cast<unsigned>(f18_8), f30_0);
    LogInfo("Override: active=%d savedClearedBits=0x%X gymUnlockedByUs=%d sawUndercoverLock=%d scriptCallDisabled=%d",
            g_overrideActive ? 1 : 0, g_savedClearedBits,
            g_gymUnlockedByUs ? 1 : 0, g_gymEverSawUndercoverLock ? 1 : 0,
            g_scriptCallDisabled ? 1 : 0);
    LogInfo("T18335(145797226 Hangout Tag): Jason=%d Lucia=%d (-1=unavailable, 0=blocked, 1=allowed)",
            jasonHang, luciaHang);

    if (showToast) {
        char toast[200] = {};
        std::snprintf(toast, sizeof(toast),
            "UndercoverHangout: f_4c=0x%X (saved=0x%X) | LuciaHang=%d | Gym=%s (logged)",
            f4c, g_savedClearedBits, luciaHang, g_gymUnlockedByUs ? "Unlocked" : "Default");
        showNotification(toast);
    }
}

void FormatStatusLine(char* out, size_t cap) {
    if (!g_story.valid) {
        std::snprintf(out, cap, "Status: Waiting for Story");
        return;
    }
    if (!IsFreeRoamSafe()) {
        std::snprintf(out, cap, "Status: Paused (Mission/Busy)");
        return;
    }
    const bool en = g_settings.enabled.load(std::memory_order_relaxed);
    if (!en) {
        std::snprintf(out, cap, "Status: Disabled (f_4c=0x%X)", g_lastRawF4c);
        return;
    }
    if (g_overrideActive) {
        std::snprintf(out, cap, "Status: Unlocked (raw=0x%X -> 0x%X)", g_lastRawF4c, g_lastWrittenF4c);
    } else {
        std::snprintf(out, cap, "Status: Armed (no undercover lock, f_4c=0x%X)", g_lastRawF4c);
    }
}

void OnScriptTick(DWORD now) {
    // Poll flow state ~2x/sec (per ViceHook SDK: getFlowState scans script heaps)
    if (g_lastFlowPollTick == 0 || (now - g_lastFlowPollTick) >= 500u) {
        g_lastFlowPollTick = now;
        VhFlow f = {};
        if (getFlowState(&f)) {
            const bool wasSafe = IsFreeRoamSafe();
            g_flowAvailable = true;
            g_lastFlow = f;
            const bool nowSafe = IsFreeRoamSafe();
            if (wasSafe && !nowSafe) {
                RestoreHangoutOverride("flow_paused_or_busy");
                RestoreMuscleSandsGym("flow_paused_or_busy");
            }
        } else {
            g_flowAvailable = false;
        }
    }

    // Re-validate cached pointers (guards against save reloads or GC relocation)
    if (g_story.valid && !ValidateCachedStory()) {
        LogInfo("Cached story pointers invalidated (save reload or GC move) -> re-resolving");
        g_story = {};
        g_savedClearedBits = 0;
        g_overrideActive = false;
        g_gymUnlockedByUs = false;
        g_gymEverSawUndercoverLock = false;
        g_loggedFirstDump = false;
    }

    // Resolve story objects if not yet valid (3s initially, 10s after a failed attempt to avoid flowRun overhead)
    if (!g_story.valid) {
        if (!g_flowAvailable || !g_lastFlow.running) return;
        const DWORD retryMs = g_loggedResolveFail ? 10000u : 3000u;
        if (g_lastResolveAttemptTick != 0 && (now - g_lastResolveAttemptTick) < retryMs) return;
        g_lastResolveAttemptTick = now;
        if (!ResolveStoryObjects(!g_loggedResolveFail)) return;
    }

    if (!IsFreeRoamSafe()) return;

    // One-shot diagnostic dump BEFORE we clear locks so ViceHook.log shows raw Chapter 4 state!
    if (!g_loggedFirstDump) {
        g_loggedFirstDump = true;
        DumpLiveStateToLog(false);
    }

    // Apply overrides every 250ms (fast enough to catch any script refresh, <0.01ms overhead)
    if (g_lastApplyTick != 0 && (now - g_lastApplyTick) < 250u) return;
    g_lastApplyTick = now;

    if (g_settings.enabled.load(std::memory_order_relaxed)) {
        ApplyHangoutOverride();
    } else if (g_overrideActive) {
        RestoreHangoutOverride("disabled");
    }

    if (g_settings.unlockMuscleSandsGym.load(std::memory_order_relaxed)) {
        ApplyMuscleSandsGymUnlock(now, false);
    } else if (g_gymUnlockedByUs) {
        RestoreMuscleSandsGym("disabled");
    }
}

} // namespace uh
