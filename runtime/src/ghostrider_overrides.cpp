#if defined(_WIN32)
#include <windows.h>
#include <tlhelp32.h>
#include <dbghelp.h>
#endif
#include "game_overrides.h"
#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#endif
#include "ps2_runtime.h"
#include "ps2_host_presentation.h"
#include "runtime/ps2_host_sound.h"
#include "ghostrider_wide_logos.h"
#include "ps2_stubs.h"
#include "ps2_syscalls.h"
#include "ps2_recompiled_functions.h"
#include "ps2_recompiled_stubs.h"
#include "runtime/ee_scheduler.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_vu1.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <array>
#include <sstream>
#include <thread>
#include <iostream>
#include <ctime>
#include <mutex>
#include <deque>
#include <memory>
#include <vector>

// Entries of the game's jump tables that the recompiler missed: copies of the affected functions with the lost labels, written
// by tools/fix_jumptables.py. Without them every operation of the memory card library but the query ran as a query.
#if __has_include("../../generated_fixes/jumptable_fixes.inl")
#include "../../generated_fixes/jumptable_fixes.inl"
#define ZR_JUMPTABLE_FIXES 1
#endif

std::string ps2FormatDispatchHistoryForDebug(); // ps2_runtime.cpp (debug)
extern float g_ps2GsDebugMinXMax;           // gs_frontend.cpp (debug)
extern float g_ps2GsDebugMinXMin;
extern int g_ps2GsDebugPrimOnly;
extern int g_ps2PixelWatchX, g_ps2PixelWatchY, g_ps2PixelWatchBudget, g_ps2PixelWatchFbp; // gs_cpu_backend.cpp (debug)
extern std::atomic<uint64_t> g_ps2GsRasterNs, g_ps2GsRasterPrims;   // gs_cpu_backend.cpp (perf)
extern std::atomic<uint64_t> g_ps2Vu1RunNs;                          // ps2_vu1_core.cpp (perf)

extern "C" void ps2x_vu1_rec_flush();
void zrSetNativeInflate(PS2Runtime &runtime, bool on); // native_inflate.cpp
void zrNoteDiscRead(); // loading_overlay.cpp
void zrMovieAsk(bool sound, uint32_t track); // movie_sound.cpp
void zrMovieFile(const std::filesystem::path &file);
void zrMovieVolume(uint32_t volume);
void zrMovieFrame(uint32_t frame);
void zrMovieClose();
void zrMovieMix(int16_t *samples, size_t frames);
bool zrLoadingOverlay(const ps2_host_presentation::Fit &picture, bool newPicture);

namespace ps2_gs_worker
{
    void shutdown();
}

namespace
{
    std::string dumpDispatchRing(size_t last);
    // 1. Heap isolation:
    // Ghost Rider's guest C++ allocator allocates upward from _end (0x00604F70).
    // Relocate ps2xRuntime's host-side guestMalloc pool to high RDRAM so stubs
    // (sceGsResetGraph, ps2xIOP) never overwrite Ghost Rider's STL/engine heap.
    constexpr uint32_t kHostSideGuestHeapBase = 0x01D00000u;
    constexpr uint32_t kHostSideGuestHeapLimit = 0x01E80000u;

    // 1b. Interrupt/callback invocation stacks:
    // ps2xRuntime carves 16 KB invocation stacks (INTC/DMAC handlers, alarms, callbacks) down from
    // 0x02000000, but Ghost Rider's main thread stack also starts at 0x01FFFFF0. Every interrupt
    // clobbered the outer main() frames (saved $ra), so leaving the frontend loop to start a new
    // game returned to garbage (pc=0 / 0x3A8). Give invocations a private 512 KB window instead.
    constexpr uint32_t kInvocationStackFloor = 0x01E80000u;
    constexpr uint32_t kInvocationStackTop = 0x01F00000u;

    std::atomic<uint32_t> g_rwaCoreStructAddr{0u};
    std::atomic<uint32_t> g_pendingRwaWakeupTid{0u};
    std::atomic<uint32_t> g_mainFrame{0};
    std::atomic<uint64_t> g_progress{0}; // frames + loading/IO activity, used by the watchdog
    int g_pixelWatchPendingBudget = 0;

    void writeGuestU32(uint8_t *rdram, uint32_t addr, uint32_t value)
    {
        if (!rdram || addr + 4u > 32u * 1024u * 1024u)
        {
            return;
        }
        std::memcpy(rdram + addr, &value, sizeof(value));
    }

    bool isValidGuestDataPtr(uint32_t addr)
    {
        return addr >= 0x00100000u && addr + 4u <= 0x02000000u && (addr & 3u) == 0u;
    }

    uint32_t getGprU32(const R5900Context *ctx, int reg)
    {
        return static_cast<uint32_t>(_mm_cvtsi128_si32(ctx->r[reg]));
    }

    void setGprS32(R5900Context *ctx, int reg, int32_t value)
    {
        ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(value));
    }

    void ensureIsolatedRuntimeHeap(PS2Runtime *runtime)
    {
        static std::atomic<bool> s_relocated{false};
        if (runtime && !s_relocated.exchange(true))
        {
            runtime->configureGuestHeap(kHostSideGuestHeapBase, kHostSideGuestHeapLimit);
            std::cout << "[ZarathosRecomp] Isolated ps2xRuntime host guestMalloc pool to [0x"
                      << std::hex << kHostSideGuestHeapBase << "..0x" << kHostSideGuestHeapLimit
                      << std::dec << "]." << std::endl;
        }
    }

    // Hooks that call a stub directly must go back to the caller themselves, as the generated wrappers do.
    // dispatchGuestBranch hides the omission, but when an interrupt lands on the call the scheduler runs the
    // hook on its own and, with pc still at the entry, would run it again forever (game frozen with the DMA
    // counter climbing). Checked by tools/test_forced_yield.py.
    void returnToCaller(R5900Context *ctx)
    {
        ctx->pc = getGprU32(ctx, 31);
    }

    void hook_sceGsResetGraph(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ensureIsolatedRuntimeHeap(runtime);
        returnToCaller(ctx);
        ps2_stubs::sceGsResetGraph(rdram, ctx, runtime);
    }

    void hook_sceSifInitRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ensureIsolatedRuntimeHeap(runtime);
        returnToCaller(ctx);
        ps2_stubs::sceSifInitRpc(rdram, ctx, runtime);
    }

    std::string readGuestCString(const uint8_t *rdram, uint32_t addr, size_t maxLen = 128)
    {
        if (!rdram || addr == 0u || addr >= 32u * 1024u * 1024u)
        {
            return "<null>";
        }
        std::string out;
        out.reserve(64);
        for (size_t i = 0; i < maxLen && (addr + i) < 32u * 1024u * 1024u; ++i)
        {
            const char c = static_cast<char>(rdram[addr + i]);
            if (c == '\0')
                break;
            out.push_back((c >= 32 && c < 127) ? c : '?');
        }
        return out;
    }

    uint32_t readGuestU32(const uint8_t *rdram, uint32_t addr)
    {
        if (!rdram || addr + 4u > 32u * 1024u * 1024u)
            return 0u;
        uint32_t v = 0u;
        std::memcpy(&v, rdram + addr, sizeof(v));
        return v;
    }

    void hook_sceOpen_39e3f8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const std::string path = readGuestCString(rdram, getGprU32(ctx, 4));
        const uint32_t flags = getGprU32(ctx, 5);
        const uint32_t ra = getGprU32(ctx, 31);
        returnToCaller(ctx);
        ps2_stubs::sceOpen(rdram, ctx, runtime);
        static std::atomic<uint32_t> s_cnt{0};
        if (++s_cnt <= 40u)
        {
            std::cout << "\n[ZarathosRecomp][FIO] sceOpen(\"" << path << "\", 0x" << std::hex << flags
                      << ") -> " << std::dec << static_cast<int32_t>(getGprU32(ctx, 2))
                      << " ra=0x" << std::hex << ra << std::dec << std::endl;
        }
    }

    void hook_sceSifBindRpc_39d5f8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t cd = getGprU32(ctx, 4);
        const uint32_t sid = getGprU32(ctx, 5);
        const uint32_t mode = getGprU32(ctx, 6);
        const uint32_t ra = getGprU32(ctx, 31);
        sceSifBindRpc_0x39d5f8(rdram, ctx, runtime);
        std::cout << "\n[ZarathosRecomp][RPC] sceSifBindRpc(cd=0x" << std::hex << cd
                  << ", sid=0x" << sid << ", mode=0x" << mode << ") -> "
                  << std::dec << static_cast<int32_t>(getGprU32(ctx, 2))
                  << " server=0x" << std::hex << readGuestU32(rdram, cd + 0x24u)
                  << " ra=0x" << ra << std::dec << std::endl;
    }

    void hook_sceSifCallRpc_39d7d8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t cd = getGprU32(ctx, 4);
        const uint32_t rpcNum = getGprU32(ctx, 5);
        const uint32_t mode = getGprU32(ctx, 6);
        const uint32_t sendBuf = getGprU32(ctx, 7);
        const uint32_t ra = getGprU32(ctx, 31);
        const uint32_t server = readGuestU32(rdram, cd + 0x24u);
        const uint32_t sendW0 = readGuestU32(rdram, sendBuf);
        const uint32_t sendW1 = readGuestU32(rdram, sendBuf + 4u);
        sceSifCallRpc_0x39d7d8(rdram, ctx, runtime);
        ++g_progress;

        // RTFSSIOP open (fn=3): the send buffer starts with the file name
        if (cd == 0x005d47c8u && rpcNum == 3u)
        {
            static std::atomic<uint32_t> s_opens{0};
            if (++s_opens <= 200u)
                std::cout << "\n[ZarathosRecomp][RTF-OPEN] \"" << readGuestCString(rdram, sendBuf, 96)
                          << "\" -> " << static_cast<int32_t>(getGprU32(ctx, 2)) << std::endl;
        }
        // Summarize frequent RTFSSIOP (cd=0x5d47c8) read/seek RPCs (fn=5/6), log everything else
        if (cd == 0x005d47c8u && (rpcNum == 5u || rpcNum == 6u))
        {
            zrNoteDiscRead();
            static std::atomic<uint32_t> s_rtfCount{0};
            const uint32_t n = ++s_rtfCount;
            if (n <= 5u || (n % 200u) == 0u)
            {
                std::cout << "\n[ZarathosRecomp][RTF] count=" << n << " fn=0x" << std::hex << rpcNum
                          << " w0=0x" << sendW0 << " w1=0x" << sendW1 << std::dec << std::endl;
            }
            return;
        }
        static std::atomic<uint32_t> s_otherCount{0};
        if (++s_otherCount <= 120u)
        {
            std::cout << "\n[ZarathosRecomp][RPC] sceSifCallRpc(cd=0x" << std::hex << cd
                      << ", srv=0x" << server << ", fn=0x" << rpcNum << ", mode=0x" << mode
                      << ", w0=0x" << sendW0 << ", w1=0x" << sendW1 << ") -> "
                      << std::dec << static_cast<int32_t>(getGprU32(ctx, 2))
                      << " ra=0x" << std::hex << ra << std::dec << std::endl;
        }
    }

    float readGuestF32(const uint8_t *rdram, uint32_t addr)
    {
        uint32_t bits = readGuestU32(rdram, addr);
        float f = 0.0f;
        std::memcpy(&f, &bits, sizeof(f));
        return f;
    }

    void dumpGsFramePpm(PS2Runtime *runtime, const char *path)
    {
        if (!runtime)
            return;
        std::vector<uint8_t> pixels;
        uint32_t w = 0u, h = 0u;
        runtime->gs().latchHostPresentationFrame();
        if (!runtime->gs().copyLatchedHostPresentationFrame(pixels, w, h) || w == 0u || h == 0u || pixels.size() < static_cast<size_t>(w) * h * 4u)
            return;
        std::ofstream f(path, std::ios::binary);
        if (!f)
            return;
        f << "P6\n" << w << " " << h << "\n255\n";
        for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i)
        {
            const uint8_t rgb[3] = {pixels[i * 4u + 0u], pixels[i * 4u + 1u], pixels[i * 4u + 2u]};
            f.write(reinterpret_cast<const char *>(rgb), 3);
        }
        std::cout << "\n[ZarathosRecomp][SNAP] Saved " << w << "x" << h << " to " << path << std::endl;
    }

    // ---- Automated bring-up harness (env-driven; all optional) ----
    //  ZR_SNAP_EVERY=N   dump the presented GS frame every N main-loop frames to build/snaps/
    //  ZR_MAX_FRAMES=N   exit the process after N main-loop frames (unattended test runs)
    //  ZR_PAD_SCRIPT=... scripted pad presses "frame:button[:hold],..." (e.g. "400:start:6,700:cross")
    //  ZR_TICK_LOG=N     print the [TICK] status line every N frames (default 30)
    uint32_t envU32(const char *name, uint32_t def)
    {
        const char *v = std::getenv(name);
        if (!v || !*v)
            return def;
        return static_cast<uint32_t>(std::strtoul(v, nullptr, 0));
    }

    struct PadScriptEvent
    {
        uint32_t frame;
        uint32_t hold;
        uint16_t mask; // PS2 button bits, active-high (bit0=SELECT ... bit15=SQUARE)
        int16_t axes[4] = {-1, -1, -1, -1}; // pad data bytes 4..7 = RX, RY, LX, LY (-1 = untouched)
    };

    // Analog stick names: l*/r* + up/down/left/right -> {byte index 4..7, value}
    bool padAxisFromName(const std::string &n, int &idx, uint8_t &val)
    {
        static const struct { const char *name; int idx; uint8_t val; } kAxes[] = {
            {"lup", 7, 0x00}, {"ldown", 7, 0xFF}, {"lleft", 6, 0x00}, {"lright", 6, 0xFF},
            {"rup", 5, 0x00}, {"rdown", 5, 0xFF}, {"rleft", 4, 0x00}, {"rright", 4, 0xFF},
        };
        for (const auto &e : kAxes)
            if (n == e.name)
            {
                idx = e.idx;
                val = e.val;
                return true;
            }
        return false;
    }

    uint16_t padButtonFromName(const std::string &n)
    {
        static const struct { const char *name; uint16_t bit; } kMap[] = {
            {"select", 0x0001}, {"l3", 0x0002}, {"r3", 0x0004}, {"start", 0x0008},
            {"up", 0x0010}, {"right", 0x0020}, {"down", 0x0040}, {"left", 0x0080},
            {"l2", 0x0100}, {"r2", 0x0200}, {"l1", 0x0400}, {"r1", 0x0800},
            {"triangle", 0x1000}, {"circle", 0x2000}, {"cross", 0x4000}, {"square", 0x8000},
        };
        for (const auto &e : kMap)
            if (n == e.name)
                return e.bit;
        return 0u;
    }

    const std::vector<PadScriptEvent> &padScript()
    {
        static const std::vector<PadScriptEvent> s_events = []
        {
            std::vector<PadScriptEvent> out;
            const char *v = std::getenv("ZR_PAD_SCRIPT");
            if (!v)
                return out;
            std::string all(v);
            size_t pos = 0;
            while (pos < all.size())
            {
                size_t end = all.find(',', pos);
                if (end == std::string::npos)
                    end = all.size();
                const std::string item = all.substr(pos, end - pos);
                pos = end + 1;
                const size_t c1 = item.find(':');
                if (c1 == std::string::npos)
                    continue;
                const size_t c2 = item.find(':', c1 + 1);
                PadScriptEvent ev{};
                ev.frame = static_cast<uint32_t>(std::strtoul(item.substr(0, c1).c_str(), nullptr, 0));
                const std::string btn = item.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1);
                ev.hold = (c2 == std::string::npos) ? 4u : static_cast<uint32_t>(std::strtoul(item.substr(c2 + 1).c_str(), nullptr, 0));
                // allow "start+cross" combos
                size_t bp = 0;
                while (bp <= btn.size())
                {
                    size_t be = btn.find('+', bp);
                    if (be == std::string::npos)
                        be = btn.size();
                    const std::string name = btn.substr(bp, be - bp);
                    int axisIdx = 0;
                    uint8_t axisVal = 0;
                    if (padAxisFromName(name, axisIdx, axisVal))
                        ev.axes[axisIdx - 4] = axisVal;
                    else
                        ev.mask |= padButtonFromName(name);
                    bp = be + 1;
                }
                if (ev.mask != 0u || ev.axes[0] >= 0 || ev.axes[1] >= 0 || ev.axes[2] >= 0 || ev.axes[3] >= 0)
                    out.push_back(ev);
            }
            std::cout << "[ZarathosRecomp][HARNESS] pad script events=" << out.size() << std::endl;
            return out;
        }();
        return s_events;
    }


    // Events expire after `hold` main-loop frames OR 2*hold pad reads, whichever comes first: inner
    // game loops that poll the pad (e.g. "wait until the stick is released") run without advancing the
    // main-loop frame counter, and a held scripted input would otherwise never be released.
    std::vector<uint32_t> &padScriptReads()
    {
        static std::vector<uint32_t> s_reads(padScript().size(), 0u);
        return s_reads;
    }

    bool padEventActive(size_t i, uint32_t frame)
    {
        const PadScriptEvent &ev = padScript()[i];
        return frame >= ev.frame && frame < ev.frame + ev.hold && padScriptReads()[i] < ev.hold * 2u;
    }

    uint16_t scriptedPadMask(uint32_t frame)
    {
        uint16_t mask = 0u;
        for (size_t i = 0; i < padScript().size(); ++i)
            if (padEventActive(i, frame))
                mask |= padScript()[i].mask;
        return mask;
    }

    void countScriptedPadRead(uint32_t frame)
    {
        for (size_t i = 0; i < padScript().size(); ++i)
            if (padEventActive(i, frame))
                ++padScriptReads()[i];
    }

    void hook_scePadRead_316f90(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t dataAddr = getGprU32(ctx, 6);
        returnToCaller(ctx);
        ps2_stubs::scePadRead(rdram, ctx, runtime);
        static std::atomic<uint32_t> s_calls{0};
        if (++s_calls == 1u)
            std::cout << "\n[ZarathosRecomp][PAD] first scePadRead port=" << getGprU32(ctx, 4)
                      << " data=0x" << std::hex << dataAddr << std::dec << std::endl;
        static const bool s_noHostPad = envU32("ZR_NO_HOST_PAD", 0u) != 0u;
        if (s_noHostPad && getGprU32(ctx, 4) == 0u && dataAddr + 8u < 32u * 1024u * 1024u)
        {
            // Unattended runs: neutral digital buttons + centered sticks, independent of host devices.
            rdram[dataAddr + 2u] = 0xFFu;
            rdram[dataAddr + 3u] = 0xFFu;
            rdram[dataAddr + 4u] = 0x80u;
            rdram[dataAddr + 5u] = 0x80u;
            rdram[dataAddr + 6u] = 0x80u;
            rdram[dataAddr + 7u] = 0x80u;
        }
        if (getGprU32(ctx, 4) == 0u && dataAddr + 8u < 32u * 1024u * 1024u)
        {
            const uint32_t frameNow = g_mainFrame.load();
            for (size_t i = 0; i < padScript().size(); ++i)
                if (padEventActive(i, frameNow))
                    for (int a = 0; a < 4; ++a)
                        if (padScript()[i].axes[a] >= 0)
                            rdram[dataAddr + 4u + static_cast<uint32_t>(a)] = static_cast<uint8_t>(padScript()[i].axes[a]);
            static uint8_t s_lastMode = 0u;
            if (rdram[dataAddr + 1u] != s_lastMode)
            {
                s_lastMode = rdram[dataAddr + 1u];
                std::cout << "\n[ZarathosRecomp][PAD] mode byte=0x" << std::hex << static_cast<int>(s_lastMode)
                          << std::dec << " frame=" << frameNow << std::endl;
            }
        }
        const uint16_t mask = scriptedPadMask(g_mainFrame.load());
        if (getGprU32(ctx, 4) == 0u)
            countScriptedPadRead(g_mainFrame.load());
        if (mask != 0u && getGprU32(ctx, 4) == 0u && dataAddr + 4u < 32u * 1024u * 1024u)
        {
            // PS2 pad data: [2]/[3] are active-low button bytes
            rdram[dataAddr + 2u] &= static_cast<uint8_t>(~(mask & 0xFFu));
            rdram[dataAddr + 3u] &= static_cast<uint8_t>(~(mask >> 8));
            static std::atomic<uint32_t> s_inj{0};
            if (++s_inj <= 64u)
                std::cout << "\n[ZarathosRecomp][PAD] inject frame=" << g_mainFrame.load()
                          << " mask=0x" << std::hex << mask << std::dec << std::endl;
        }
    }

    // Crude guest backtrace for hang/exit diagnostics: stack words that look like return addresses (inside the ELF image
    // and preceded two instructions earlier by jal/jalr). Heuristic - it can list stale frames - but it names the callers.
    std::string guestBacktrace(PS2Runtime *runtime, uint32_t sp, size_t maxDepth = 16u, uint32_t scanBytes = 0x1000u)
    {
        const uint8_t *rdram = runtime->memory().getRDRAM();
        std::ostringstream oss;
        size_t found = 0;
        for (uint32_t a = sp; a + 4u <= sp + scanBytes && a + 4u <= 0x02000000u && found < maxDepth; a += 4u)
        {
            const uint32_t v = readGuestU32(rdram, a);
            if (v < 0x00100008u || v >= 0x005B2000u || (v & 3u) != 0u)
                continue;
            const uint32_t prev = readGuestU32(rdram, v - 8u);
            const bool isJal = (prev >> 26) == 0x03u;
            const bool isJalr = (prev >> 26) == 0u && (prev & 0x3Fu) == 0x09u;
            if (!isJal && !isJalr)
                continue;
            oss << " 0x" << std::hex << v << "(+0x" << (a - sp) << ")";
            ++found;
        }
        return oss.str();
    }

    void dumpEeThreads(PS2Runtime *runtime, uint32_t f, const char *reason)
    {
        static const char *kStatus[] = {"Run", "Ready", "Wait", "WaitSusp", "Susp", "Dormant"};
        static const char *kWait[] = {"-", "Sleep", "Sema", "EvFlag", "VSync", "Ext", "Mpeg"};
        const EeKernelSnapshot snap = runtime->eeScheduler().snapshot();
        const bool deep = std::strcmp(reason, "watchdog") == 0 || std::strcmp(reason, "exit") == 0;
        std::cout << "\n[ZarathosRecomp][THR] frame=" << f << " reason=" << reason << " running=" << snap.runningThreadId << std::endl;
        for (const auto &t : snap.threads)
        {
            std::cout << "[ZarathosRecomp][THR]  id=" << t.id
                      << " st=" << kStatus[static_cast<int>(t.status) % 6]
                      << " wait=" << kWait[static_cast<int>(t.waitReason) % 7] << ":" << t.waitId
                      << " pc=0x" << std::hex << t.pc << " ra=0x" << t.ra << " entry=0x" << t.entry
                      << std::dec << " prio=" << t.currentPriority << " wake=" << t.wakeupCount << std::endl;
            if (deep && t.sp != 0u)
            {
                std::cout << "[ZarathosRecomp][THR]    sp=0x" << std::hex << t.sp << " bt:" << guestBacktrace(runtime, t.sp) << std::dec << std::endl;
                if (t.ra == 0x002A3B08u) // blocked in FUN_002a3ad8 (async-request wait): find the request object (sema id at +0x60, state 3 at +0x38)
                {
                    const uint8_t *rdram = runtime->memory().getRDRAM();
                    uint32_t shown = 0u;
                    for (uint32_t a = 0x00100000u; a + 0x90u <= 0x02000000u && shown < 3u; a += 4u)
                    {
                        if (readGuestU32(rdram, a + 0x60u) != static_cast<uint32_t>(t.waitId) || readGuestU32(rdram, a + 0x38u) != 3u)
                            continue;
                        ++shown;
                        std::cout << "[ZarathosRecomp][THR]    wait-object candidate 0x" << std::hex << a << std::endl;
                        for (uint32_t o = 0; o < 0x90u; o += 16u)
                            std::cout << "[ZarathosRecomp][THR]      +0x" << o << ": " << readGuestU32(rdram, a + o) << " "
                                      << readGuestU32(rdram, a + o + 4u) << " " << readGuestU32(rdram, a + o + 8u) << " "
                                      << readGuestU32(rdram, a + o + 12u) << std::endl;
                        std::cout << std::dec;
                    }
                    if (shown == 0u)
                        std::cout << "[ZarathosRecomp][THR]    wait-object: no candidate (+0x60==" << t.waitId << ", +0x38==3)" << std::endl;
                }
            }
        }
        for (const auto &sm : snap.semaphores)
            if (sm.waiters != 0u)
                std::cout << "[ZarathosRecomp][THR]  sema id=" << sm.id << " count=" << sm.count << "/" << sm.maxCount
                          << " waiters=" << sm.waiters << std::endl;
        for (const auto &ev : snap.eventFlags)
            if (ev.waiters != 0u)
                std::cout << "[ZarathosRecomp][THR]  evf id=" << ev.id << " bits=0x" << std::hex << ev.bits << std::dec
                          << " waiters=" << ev.waiters << std::endl;
    }

#if defined(_WIN32)
    // ---- Sampling profiler for the EE executor thread (ZR_PROFILE_FRAME=N, ZR_PROFILE_SEC=S) ----
    // Suspends the guest-executing host thread ~1000x/s, records RIP, then resolves symbols via DbgHelp.
    void startEeProfilerOnce()
    {
        static std::atomic<bool> s_started{false};
        if (s_started.exchange(true))
            return;
        HANDLE target = nullptr;
        if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &target,
                             THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0))
            return;
        const uint32_t seconds = std::max<uint32_t>(1u, envU32("ZR_PROFILE_SEC", 30u));
        std::thread([target, seconds]()
                    {
                        std::unordered_map<uint64_t, uint32_t> hist;
                        uint32_t samples = 0;
                        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
                        while (std::chrono::steady_clock::now() < end)
                        {
                            if (SuspendThread(target) != static_cast<DWORD>(-1))
                            {
                                CONTEXT c{};
                                c.ContextFlags = CONTEXT_CONTROL;
                                if (GetThreadContext(target, &c))
                                {
                                    ++hist[c.Rip];
                                    ++samples;
                                }
                                ResumeThread(target);
                            }
                            std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        }
                        HANDLE proc = GetCurrentProcess();
                        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
                        SymInitialize(proc, nullptr, TRUE);
                        std::unordered_map<std::string, uint32_t> byFn;
                        std::unordered_map<std::string, uint32_t> byLine;
                        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 512];
                        for (const auto &[rip, n] : hist)
                        {
                            auto *sym = reinterpret_cast<SYMBOL_INFO *>(buf);
                            std::memset(buf, 0, sizeof(buf));
                            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
                            sym->MaxNameLen = 511;
                            DWORD64 disp = 0;
                            std::string name = SymFromAddr(proc, rip, &disp, sym) ? std::string(sym->Name) : std::string("?");
                            byFn[name] += n;
                            if (name.rfind("Vu1Gen::", 0) == 0)
                            {
                                IMAGEHLP_LINE64 ln{};
                                ln.SizeOfStruct = sizeof(ln);
                                DWORD d32 = 0;
                                if (SymGetLineFromAddr64(proc, rip, &d32, &ln) && ln.FileName)
                                    byLine[std::string(ln.FileName) + ":" + std::to_string(ln.LineNumber)] += n;
                            }
                        }
                        std::vector<std::pair<uint32_t, std::string>> top;
                        for (const auto &[name, n] : byFn)
                            top.emplace_back(n, name);
                        std::sort(top.rbegin(), top.rend());
                        {
                            std::vector<std::pair<uint32_t, std::string>> lines;
                            for (const auto &[k, n] : byLine)
                                lines.emplace_back(n, k);
                            std::sort(lines.rbegin(), lines.rend());
                            for (size_t i = 0; i < lines.size() && i < 4000; ++i)
                                std::cout << "[LINEPROF] " << lines[i].first << " " << lines[i].second << std::endl;
                        }
                        std::cout << "\n[ZarathosRecomp][PROFILE] EE thread samples=" << samples << " over " << seconds << "s" << std::endl;
                        for (size_t i = 0; i < top.size() && i < 700; ++i)
                            std::cout << "[PROFILE] " << (100.0 * top[i].first / std::max<uint32_t>(1u, samples)) << "% "
                                      << top[i].first << " " << top[i].second << std::endl;
                    })
            .detach();
    }
#endif

#if defined(_WIN32)
    // On a stall: the host call stack of every thread of this process (symbols + lines), to see where the host is stuck.
    void dumpAllHostStacks()
    {
        HANDLE proc = GetCurrentProcess();
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
        SymInitialize(proc, nullptr, TRUE);
        const DWORD pid = GetCurrentProcessId(), self = GetCurrentThreadId();
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE)
            return;
        THREADENTRY32 te{};
        te.dwSize = sizeof(te);
        std::cout << "\n[HOSTSTACK] begin" << std::endl;
        for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
        {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == self)
                continue;
            HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
            if (!th)
                continue;
            if (SuspendThread(th) != static_cast<DWORD>(-1))
            {
                CONTEXT c{};
                c.ContextFlags = CONTEXT_FULL;
                if (GetThreadContext(th, &c))
                {
                    STACKFRAME64 f{};
                    f.AddrPC.Offset = c.Rip;
                    f.AddrFrame.Offset = c.Rbp;
                    f.AddrStack.Offset = c.Rsp;
                    f.AddrPC.Mode = f.AddrFrame.Mode = f.AddrStack.Mode = AddrModeFlat;
                    std::cout << "[HOSTSTACK] thread " << te.th32ThreadID << std::endl;
                    for (int depth = 0; depth < 24; ++depth)
                    {
                        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, th, &f, &c, nullptr, SymFunctionTableAccess64,
                                         SymGetModuleBase64, nullptr) || f.AddrPC.Offset == 0)
                            break;
                        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 512];
                        std::memset(buf, 0, sizeof(buf));
                        auto *sym = reinterpret_cast<SYMBOL_INFO *>(buf);
                        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
                        sym->MaxNameLen = 511;
                        DWORD64 disp = 0;
                        std::string name = SymFromAddr(proc, f.AddrPC.Offset, &disp, sym) ? std::string(sym->Name) : std::string("?");
                        IMAGEHLP_LINE64 ln{};
                        ln.SizeOfStruct = sizeof(ln);
                        DWORD d32 = 0;
                        std::string where;
                        if (SymGetLineFromAddr64(proc, f.AddrPC.Offset, &d32, &ln) && ln.FileName)
                            where = std::string(" ") + ln.FileName + ":" + std::to_string(ln.LineNumber);
                        std::cout << "[HOSTSTACK]   #" << depth << " " << name << "+0x" << std::hex << disp << std::dec << where << std::endl;
                    }
                }
                ResumeThread(th);
            }
            CloseHandle(th);
        }
        CloseHandle(snap);
        std::cout << "[HOSTSTACK] end" << std::endl;
    }
#endif

    // Watchdog: if the main loop stops ticking for ZR_WATCHDOG_SEC seconds, dump EE threads and exit(3).
    void startWatchdogOnce(PS2Runtime *runtime)
    {
        static std::atomic<bool> s_started{false};
        const uint32_t secs = envU32("ZR_WATCHDOG_SEC", 0u);
        if (secs == 0u || s_started.exchange(true))
            return;
        std::thread([runtime, secs]()
                    {
                        uint64_t last = g_progress.load();
                        auto lastChange = std::chrono::steady_clock::now();
                        for (;;)
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds(500));
                            const uint64_t cur = g_progress.load();
                            const auto now = std::chrono::steady_clock::now();
                            if (cur != last)
                            {
                                last = cur;
                                lastChange = now;
                                continue;
                            }
                            if (std::chrono::duration_cast<std::chrono::seconds>(now - lastChange).count() >= secs)
                            {
                                std::cout << "\n[ZarathosRecomp][WATCHDOG] main loop stalled at frame " << g_mainFrame.load()
                                          << " for " << secs << "s" << std::endl;
                                dumpEeThreads(runtime, g_mainFrame.load(), "watchdog");
                                {
                                    // IOP side of the stall (diagnostic, racy by design): cycles, instructions and every IOP
                                    // thread with its state / wait id (ready, sema, evflag, delay, ...).
                                    const ps2x::iop::DebugSnapshot io = runtime->iopDebugSnapshot();
                                    std::cout << "[ZarathosRecomp][WATCHDOG] IOP cycles=" << io.emulatorCycles
                                              << " instr=" << io.emulatorInstructions << " modules=" << io.emulatorLoadedModules
                                              << " threads=" << io.emulatorThreads << " rpcServers=" << io.emulatorRpcServers
                                              << std::endl;
                                    if (!io.diagnostics.empty())
                                        std::cout << io.diagnostics.back() << std::endl;
                                }
#if defined(_WIN32)
                                dumpAllHostStacks();
#endif
                                std::cout << "[ZarathosRecomp][WATCHDOG] last scheduler dispatches:\n" << dumpDispatchRing(120) << std::endl;
                                std::cout.flush();
                                std::cerr.flush();
                                ps2x_vu1_rec_flush();
                                std::_Exit(3);
                            }
                        }
                    })
            .detach();
    }

    // CRC-scoped, set once on the host before starting the guest EE executor.
    bool g_forceNativeWidescreen = false;
    bool g_preserveSharedLogoAspect = false;
    ghostrider_wide_logos::Playback g_sharedLogo; // RAD open/close run on the EE executor

    void ensureNativeWidescreen(uint8_t *rdram)
    {
        if (!g_forceNativeWidescreen || !rdram)
            return;

        // 0x118AA4 publishes the settings object. The constructor at 0x117368 and
        // native setter at 0x1B7604 store a 32-bit WideScreenON at +0x1A0.
        constexpr uint32_t kSettingsPointer = 0x003A5668u;
        constexpr uint32_t kWideOffset = 0x1A0u;
        const uint32_t settings = readGuestU32(rdram, kSettingsPointer);
        if (settings < 0x00100000u || settings > PS2_RAM_SIZE - kWideOffset - sizeof(uint32_t) || (settings & 3u) != 0u)
            return;

        const uint32_t field = settings + kWideOffset;
        if (readGuestU32(rdram, field) == 0u)
        {
            writeGuestU32(rdram, field, 1u);
            static bool reported = false; // only the EE executor calls this helper
            if (!reported)
            {
                std::cout << "[ZarathosRecomp][WIDE] native WideScreenON=1" << std::endl;
                reported = true;
            }
        }
    }

    void hook_constructWideSettings_118a80(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t returnPc = getGprU32(ctx, 31);
        FUN_00118a80_0x118a80(rdram, ctx, runtime);
        if (ctx->pc == returnPc)
            ensureNativeWidescreen(rdram);
    }

    void hook_mainFrameTick_244788(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ensureNativeWidescreen(rdram); // loading settings can restore the original flag
        static const uint32_t s_snapEvery = envU32("ZR_SNAP_EVERY", 0u);
        static const uint32_t s_maxFrames = envU32("ZR_MAX_FRAMES", 0u);
        static const uint32_t s_tickLog = envU32("ZR_TICK_LOG", 30u);
        const uint32_t f = ++g_mainFrame;
        ++g_progress;
        if (s_tickLog != 0u && (f <= 3u || (f % s_tickLog) == 0u))
        {
            const uint32_t mgr = readGuestU32(rdram, 0x003A5668u);
            const uint32_t mgrState = mgr ? readGuestU32(rdram, mgr + 0x0Cu) : 0u;
            std::cout << "\n[ZarathosRecomp][TICK] frame=" << f
                      << " loadActive=" << readGuestU32(rdram, 0x00604DA0u)
                      << " alpha=" << readGuestF32(rdram, 0x00604CE8u)
                      << " mgr=0x" << std::hex << mgr
                      << " mgr+C=0x" << mgrState << std::dec
                      << std::endl;
            {
                // Perf: wall time per frame vs. time spent in the CPU rasterizer since the last [TICK]
                static auto s_lastT = std::chrono::steady_clock::now();
                static uint32_t s_lastF = 0u;
                static uint64_t s_lastNs = 0u, s_lastPrims = 0u, s_lastVu1 = 0u;
                const auto now = std::chrono::steady_clock::now();
                const uint64_t ns = g_ps2GsRasterNs.load(), prims = g_ps2GsRasterPrims.load(), vu1 = g_ps2Vu1RunNs.load();
                const uint32_t df = f - s_lastF;
                if (df != 0u)
                {
                    const double wallMs = std::chrono::duration<double, std::milli>(now - s_lastT).count() / df;
                    const double rasterMs = static_cast<double>(ns - s_lastNs) / 1e6 / df;
                    std::cout << "[ZarathosRecomp][PERF] frames=" << df << " wall=" << wallMs << " ms/frame raster="
                              << rasterMs << " ms/frame vu1(incl. xgkick raster)=" << static_cast<double>(vu1 - s_lastVu1) / 1e6 / df
                              << " ms/frame prims/frame=" << (prims - s_lastPrims) / df << std::endl;
                }
                s_lastT = now;
                s_lastF = f;
                s_lastNs = ns;
                s_lastPrims = prims;
                s_lastVu1 = vu1;
            }
            const GSRegisters &gsr = runtime->memory().gs();
            std::cout << "[ZarathosRecomp][PCRTC] pmode=0x" << std::hex << gsr.pmode << " smode2=0x" << gsr.smode2
                      << " dispfb1=0x" << gsr.dispfb1 << " display1=0x" << gsr.display1
                      << " dispfb2=0x" << gsr.dispfb2 << " display2=0x" << gsr.display2
                      << " bgcolor=0x" << gsr.bgcolor << std::dec << std::endl;
        }
        static const uint32_t s_thrLog = envU32("ZR_THREAD_LOG", 300u);
        if (s_thrLog != 0u && (f % s_thrLog) == 0u)
            dumpEeThreads(runtime, f, "periodic");
        startWatchdogOnce(runtime);
#if defined(_WIN32)
        static const uint32_t s_profileFrame = envU32("ZR_PROFILE_FRAME", 0u);
        if (s_profileFrame != 0u && f == s_profileFrame)
            startEeProfilerOnce();
#endif
        static const uint32_t s_pixelWatchFrame = envU32("ZR_PIXEL_WATCH_FRAME", 0u);
        if (s_pixelWatchFrame != 0u && f == s_pixelWatchFrame)
            g_ps2PixelWatchBudget = g_pixelWatchPendingBudget;
        static const uint32_t s_vu1TraceFrame = envU32("ZR_VU1_TRACE_FRAME", 0u);
        if (s_vu1TraceFrame != 0u && f == s_vu1TraceFrame + 1u && g_ps2Vu1TraceFile)
        {
            std::fclose(static_cast<std::FILE *>(g_ps2Vu1TraceFile));
            g_ps2Vu1TraceFile = nullptr;
            std::ofstream code("build/vu1_code.bin", std::ios::binary);
            code.write(reinterpret_cast<const char *>(runtime->memory().getVU1Code()), PS2_VU1_CODE_SIZE);
            std::cout << "\n[ZarathosRecomp][HARNESS] VU1 trace closed (build/vu1_trace.txt, build/vu1_code.bin)" << std::endl;
        }
        if (s_vu1TraceFrame != 0u && f == s_vu1TraceFrame)
            g_ps2Vu1TraceFile = std::fopen("build/vu1_trace.txt", "w");
        static const uint32_t s_vtxLogFrame = envU32("ZR_VTX_LOG_FRAME", 0u);
        if (s_vtxLogFrame != 0u && f == s_vtxLogFrame)
            g_ps2GsVertexLogBudget.store(static_cast<int32_t>(envU32("ZR_VTX_LOG_COUNT", 48u)));
        static const uint32_t s_gsDumpFrame = envU32("ZR_GS_DUMP_FRAME", 0u);
        if (s_gsDumpFrame != 0u && f == s_gsDumpFrame + 1u)
        {
            runtime->gs().setDebugHistoryPaused(true);
            const auto hist = runtime->gs().getDebugHistory();
            std::cout << "\n[ZarathosRecomp][GSDUMP] frame=" << f << " events=" << hist.size() << std::endl;
            uint32_t shown = 0;
            for (const auto &e : hist)
            {
                if (e.kind == GSDebugEventKind::Draw)
                {
                    if (++shown > 400u)
                        continue;
                    std::cout << "[GSDUMP] draw prim=" << static_cast<int>(e.prim.type)
                              << " tme=" << static_cast<int>(e.prim.tme) << " abe=" << static_cast<int>(e.prim.abe)
                              << " fst=" << static_cast<int>(e.prim.fst) << " vtx=" << e.vertexCount
                              << " xy=(" << e.xMin << "," << e.yMin << ")-(" << e.xMax << "," << e.yMax << ")"
                              << " a=" << static_cast<int>(e.aMin) << "-" << static_cast<int>(e.aMax)
                              << " tbp0=" << e.tex0.tbp0 << " tbw=" << static_cast<int>(e.tex0.tbw) << " psm=0x" << std::hex << static_cast<int>(e.tex0.psm)
                              << " cbp=" << std::dec << e.tex0.cbp << " tw=" << static_cast<int>(e.tex0.tw) << " th=" << static_cast<int>(e.tex0.th)
                              << " fbp=" << e.frame.fbp << " test=0x" << std::hex << e.test << " alpha=0x" << e.alpha << std::dec
                              << std::endl;
                }
                else if (e.kind == GSDebugEventKind::Transfer)
                {
                    std::cout << "[GSDUMP] xfer dbp=" << e.bitbltbuf.dbp << " dbw=" << e.bitbltbuf.dbw
                              << " dpsm=0x" << std::hex << static_cast<int>(e.bitbltbuf.dpsm) << std::dec
                              << " rr=" << e.trxreg.rrw << "x" << e.trxreg.rrh << " dir=" << e.trxdir
                              << " px=" << e.transferPixels << std::endl;
                }
                else if (e.kind == GSDebugEventKind::GifTag)
                {
                    std::cout << "[GSDUMP] gif size=" << e.gifSizeBytes << " nloop=" << e.gifNloop
                              << " flg=" << static_cast<int>(e.gifFlg) << " nreg=" << static_cast<int>(e.gifNreg) << std::endl;
                }
            }
            // VRAM presence check for every distinct texture/CLUT pair referenced by textured draws
            const uint8_t *vram = runtime->memory().getGSVRAM();
            std::vector<std::pair<uint32_t, uint32_t>> seen;
            for (const auto &e : hist)
            {
                if (e.kind != GSDebugEventKind::Draw || !e.prim.tme)
                    continue;
                const auto key = std::make_pair(e.tex0.tbp0, e.tex0.cbp);
                if (std::find(seen.begin(), seen.end(), key) != seen.end())
                    continue;
                seen.push_back(key);
                auto countNz = [&](uint32_t base, uint32_t len, uint32_t &alphaNz)
                {
                    uint32_t nz = 0;
                    alphaNz = 0;
                    for (uint32_t i = 0; i < len && base + i < PS2_GS_VRAM_SIZE; ++i)
                    {
                        if (vram[base + i] != 0u)
                        {
                            ++nz;
                            if ((i & 3u) == 3u)
                                ++alphaNz;
                        }
                    }
                    return nz;
                };
                const uint32_t texBytes = std::min<uint32_t>(1u << (e.tex0.tw + e.tex0.th), 0x40000u);
                uint32_t tA = 0, cA = 0;
                const uint32_t tNz = countNz(e.tex0.tbp0 * 256u, texBytes, tA);
                const uint32_t cNz = countNz(e.tex0.cbp * 256u, 1024u, cA);
                std::cout << "[GSDUMP] vram tbp0=" << e.tex0.tbp0 << " psm=0x" << std::hex << static_cast<int>(e.tex0.psm)
                          << std::dec << " texNz=" << tNz << "/" << texBytes
                          << " cbp=" << e.tex0.cbp << " cpsm=0x" << std::hex << static_cast<int>(e.tex0.cpsm) << std::dec
                          << " clutNz=" << cNz << "/1024 clutAlphaNz=" << cA
                          << " tcc=" << static_cast<int>(e.tex0.tcc) << " tfx=" << static_cast<int>(e.tex0.tfx)
                          << " csm=" << static_cast<int>(e.tex0.csm) << " csa=" << static_cast<int>(e.tex0.csa) << std::endl;
            }
            runtime->gs().setDebugHistoryPaused(false);
        }
        if (s_gsDumpFrame != 0u && f == s_gsDumpFrame)
        {
            runtime->gs().clearDebugHistory();
            runtime->gs().setDebugHistoryPaused(false);
        }
        FUN_00244788_0x244788(rdram, ctx, runtime);
        if (s_snapEvery != 0u && (f % s_snapEvery) == 0u)
        {
            static bool s_dirMade = false;
            if (!s_dirMade)
            {
                std::error_code ec;
                std::filesystem::create_directories(std::getenv("ZR_SNAP_DIR") ? std::getenv("ZR_SNAP_DIR") : "build/snaps", ec);
                s_dirMade = true;
            }
            char path[512];
            std::snprintf(path, sizeof(path), "%s/f%05u.ppm", std::getenv("ZR_SNAP_DIR") ? std::getenv("ZR_SNAP_DIR") : "build/snaps", f);
            dumpGsFramePpm(runtime, path);
        }
        if (s_maxFrames != 0u && f >= s_maxFrames)
        {
            std::cout << "\n[ZarathosRecomp][HARNESS] ZR_MAX_FRAMES=" << s_maxFrames << " reached, exiting." << std::endl;
            std::cout.flush();
            std::cerr.flush();
            ps2_gs_worker::shutdown(); // the VU1 recording belongs to the render worker while it runs
            ps2x_vu1_rec_flush();
            std::_Exit(0);
        }
    }

    void hook_loadScreenMsg_243390(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t self = getGprU32(ctx, 4);
        const uint32_t msgPtr = getGprU32(ctx, 5);
        const uint32_t msgId = msgPtr ? readGuestU32(rdram, msgPtr) : 0u;
        const uint32_t streamRedrawMsgId = readGuestU32(rdram, 0x005D3EB0u);

        // During asset streaming (FUN_00264410), Ghost Rider sends streamRedrawMsgId on every
        // chunk header read. Under CPU GS rasterization each full-screen 640x448 loading redraw
        // takes ~120ms, making hundreds of small chunks take >60s. Wait at least 50ms AFTER
        // each completed redraw so chunks stream at full speed between loading-screen frames.
        const bool isStreamRedraw = (msgId != 0u && msgId == streamRedrawMsgId);
        static auto s_lastDrawDone = std::chrono::steady_clock::now() - std::chrono::milliseconds(200);
        if (isStreamRedraw)
        {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - s_lastDrawDone).count() < 50)
            {
                ctx->pc = getGprU32(ctx, 31);
                return;
            }
        }

        static std::atomic<uint32_t> s_calls{0};
        const uint32_t c = ++s_calls;
        if (c <= 5u || (c % 50u) == 0u)
        {
            std::cout << "\n[ZarathosRecomp][LOAD] call=" << c
                      << " self=0x" << std::hex << self
                      << " msgId=0x" << msgId
                      << " ra=0x" << getGprU32(ctx, 31)
                      << std::dec
                      << " active=" << readGuestU32(rdram, self + 0xC0u)
                      << " alpha=" << readGuestF32(rdram, self + 0x08u)
                      << " prog0=" << readGuestF32(rdram, self + 0x54u)
                      << " prog1=" << readGuestF32(rdram, self + 0x58u)
                      << std::endl;
        }
        FUN_00243390_0x243390(rdram, ctx, runtime);
        if (isStreamRedraw)
        {
            s_lastDrawDone = std::chrono::steady_clock::now();
        }
    }

    void hook_readChunkHdr_2dfdc8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t stream = getGprU32(ctx, 4);
        const uint32_t hdr = getGprU32(ctx, 5);
        FUN_002dfdc8_0x2dfdc8(rdram, ctx, runtime);
        ++g_progress;
        static std::atomic<uint32_t> s_chunks{0};
        const uint32_t c = ++s_chunks;
        if (c <= 5u || (c % 200u) == 0u)
        {
            const uint32_t stype = readGuestU32(rdram, stream);
            const uint32_t spos = readGuestU32(rdram, stream + 0x0Cu);
            const uint32_t ssize = readGuestU32(rdram, stream + 0x10u);
            const uint32_t cid = readGuestU32(rdram, hdr);
            const uint32_t clen = readGuestU32(rdram, hdr + 4u);
            std::cout << "\n[ZarathosRecomp][CHUNK] #" << c
                      << " ret=" << static_cast<int32_t>(getGprU32(ctx, 2))
                      << " type=" << stype
                      << " pos=" << spos << "/" << ssize
                      << " cid=0x" << std::hex << cid << " len=0x" << clen << std::dec << std::endl;
        }
    }

    void hook_sceDmaSend_319708(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t ch = getGprU32(ctx, 4);
        const uint32_t tag = getGprU32(ctx, 5);
        const uint32_t ra = getGprU32(ctx, 31);
        static std::atomic<uint32_t> s_cnt{0};
        const uint32_t idx = ++s_cnt;
        if (idx <= 60u)
        {
            std::cout << "\n[ZarathosRecomp][DMA] #" << idx << " sceDmaSend(ch=0x" << std::hex << ch
                      << ", tag=0x" << tag << ", ra=0x" << ra << ")" << std::dec << std::endl;
        }
        returnToCaller(ctx);
        ps2_stubs::sceDmaSend(rdram, ctx, runtime);
    }

    // 2. RenderWare Audio (RWA.IRX) SIF command HLE:
    // ps2xRuntime's sceSifSendCmd currently does not deliver cid=0x0 command packets to
    // RWA.IRX running inside ps2xIOP, causing RwaCoreInit (0x36B870) and RwaOsInitialize
    // (0x36D710) to spin waiting for IOP handshake replies. Capture the RWA core pointer
    // on entry to 0x36B870 and synthesize the handshake flags on RwaIopSendCommand (0x36BC20).
    void hook_rwaCoreInit_36b870(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t rwaCorePtr = getGprU32(ctx, 5); // $a1 = RWA core state ($s1 in 0x36D710)
        if (rwaCorePtr != 0u)
        {
            g_rwaCoreStructAddr.store(rwaCorePtr);
        }
        FUN_0036b870_0x36b870(rdram, ctx, runtime);
    }

    // Game language. The USA disc carries texts and voices in five languages, but its boot code asks for English no matter what
    // (0x2464D8: setLanguage(0, 0)). ZR_LANGUAGE picks another: 0 English, 1 French, 2 Italian, 3 German, 4 Spanish (the
    // order of the game's own table, 0x4A8340).
    void hook_setLanguage_25a6c0(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static const uint32_t s_language = envU32("ZR_LANGUAGE", 0u);
        if (s_language <= 4u && getGprU32(ctx, 31) == 0x002464E0u)
            setGprS32(ctx, 4, static_cast<int32_t>(s_language));
        FUN_0025a6c0_0x25a6c0(rdram, ctx, runtime);
    }

    // ZR_RWA_LOG=1: every command the game sends to the sound driver, on stderr, with the first words of its data.
    void hook_rwaSendCmdLog_36bc20(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t data = getGprU32(ctx, 5), bytes = getGprU32(ctx, 6);
        std::fprintf(stderr, "[RWA] frame=%u cmd=%02x a0=%x data=%x size=%x t0=%x t2=%x t3=%x ra=%x:", static_cast<unsigned>(g_mainFrame.load()),
                     getGprU32(ctx, 7), getGprU32(ctx, 4), data, bytes, getGprU32(ctx, 8), getGprU32(ctx, 10), getGprU32(ctx, 11), getGprU32(ctx, 31));
        for (uint32_t i = 0u; i < 24u && i * 4u < bytes && ((data + i * 4u) & 0x1FFFFFFFu) < PS2_RAM_SIZE - 4u; ++i)
            std::fprintf(stderr, " %x", readGuestU32(rdram, data + i * 4u));
        std::fputc('\n', stderr);
        FUN_0036bc20_0x36bc20(rdram, ctx, runtime);
    }

    void hook_rwaSendCmd_36bc20(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t a0 = getGprU32(ctx, 4);
        const uint32_t a1 = getGprU32(ctx, 5);
        const uint32_t a2 = getGprU32(ctx, 6);
        const uint32_t cmd = getGprU32(ctx, 7); // $a3 = RWA SIF command ID
        const uint32_t t0 = getGprU32(ctx, 8);
        const uint32_t t1 = getGprU32(ctx, 9);  // $t1 = EE threadId to wake on synchronous cmds
        const uint32_t t2 = getGprU32(ctx, 10); // $t2 = optional resultOutPtr or param
        const uint32_t t3 = getGprU32(ctx, 11);
        const uint32_t gp = getGprU32(ctx, 28); // $gp = 0x005B7E70
        const uint32_t ra = getGprU32(ctx, 31);

        static std::atomic<uint32_t> s_logCount{0};
        if (++s_logCount <= 40u)
        {
            std::cout << "\n[ZarathosRecomp][RWA-HLE] cmd=0x" << std::hex << cmd
                      << " a0=0x" << a0 << " a1=0x" << a1 << " a2=0x" << a2
                      << " t0=0x" << t0 << " t1=0x" << t1 << " t2=0x" << t2 << " t3=0x" << t3
                      << " ra=0x" << ra << std::dec << std::endl;
        }

        // Always clear RWA DMA busy flag BEFORE entering 0x36BC20/0x36BCB0 so back-to-back
        // DMA uploads never queue behind a previous un-acknowledged transfer.
        writeGuestU32(rdram, gp - 0x6E58u, 0u);

        // Complete the EE-side SIF send normally first
        FUN_0036bc20_0x36bc20(rdram, ctx, runtime);

        // Synthesize the expected RWA.IRX reply flags so boot progresses past audio init
        switch (cmd)
        {
            case 0x01u: // Version query -> expects 0x116 (RWA 1.16) at gp - 0x6E4C
                writeGuestU32(rdram, gp - 0x6E4Cu, 0x00000116u);
                break;
            case 0x02u: // Init handshake -> expects non-zero at gp - 0x6E50
                writeGuestU32(rdram, gp - 0x6E50u, 1u);
                break;
            case 0x03u:
            case 0x04u:
            case 0x05u:
            case 0x06u:
            case 0x07u: // SPU2 wave / bank DMA upload -> clear busy flag (gp - 0x6E58)
            case 0x08u:
            case 0x09u:
            case 0x0Au:
            case 0x0Bu:
            case 0x0Cu:
                writeGuestU32(rdram, gp - 0x6E58u, 0u);
                break;
            case 0x11u: // Core open -> expects non-zero at gp - 0x6E20
                writeGuestU32(rdram, gp - 0x6E20u, 1u);
                break;
            case 0x13u: // SPU2 / IOP heap query -> expects gp - 0x6E28 != -1
                writeGuestU32(rdram, gp - 0x6E28u, 0x00080000u);
                writeGuestU32(rdram, gp - 0x6E24u, 0x00000000u);
                break;
            case 0x15u: // Audio core ready -> expects non-zero at rwaCore + 0x13A4
            {
                const uint32_t core = g_rwaCoreStructAddr.load();
                if (core != 0u)
                {
                    writeGuestU32(rdram, core + 0x13A4u, 1u);
                }
                break;
            }
            case 0x2Au: // Query/enable audio status -> writes non-zero to *t2 (gp - 0x6E10)
                if (isValidGuestDataPtr(t2))
                {
                    writeGuestU32(rdram, t2, 1u);
                }
                break;
            case 0x30u: // Sync config command (no return pointer checked)
                break;
            default:
                // For other synchronous RWA commands that pass a result output pointer in $t2
                // or $t3, we'll inspect the logged commands and specialize as needed.
                break;
        }

        // Synchronous RWA wrappers pass GetThreadId() in $t1 and immediately call SleepThread().
        // Arm a one-shot wakeup for that thread so SleepThread() returns immediately with KE_OK.
        if (t1 != 0u && t1 < 0x1000u)
        {
            g_pendingRwaWakeupTid.store(t1);
        }
    }

    // 0x0036BFB0: RwaDmaIsBusy() -> reads gp - 0x6E58.
    // Because 0x36BC20 tail-jumps to 0x36BCB0 (which sets gp - 0x6E58 = 1 after our
    // 0x36BC20 hook returns), report DMA completion here and clear gp - 0x6E58.
    void hook_rwaDmaIsBusy_36bfb0(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t gp = getGprU32(ctx, 28);
        writeGuestU32(rdram, gp - 0x6E58u, 0u);
        setGprS32(ctx, 2, 0);
        ctx->pc = getGprU32(ctx, 31);
    }

    // 2a. Memory card: libmc2 over libdbc (MC2_D.IRX) HLE.
    // Ghost Rider links libmc2, which runs the whole PS2 memory-card filesystem (superblock, FAT,
    // directory entries) on the EE and only sends raw *page* commands to MC2_D.IRX through a DBC
    // socket ("MC2SOCKET"). ps2xIOP does not implement DBCMAN/MC2_D, so the socket never reports a
    // connection and the game shows "No memory card". We emulate the device below the EE filesystem:
    //   0x37B0B0 sceDbcCreateSocket(info*, recvHdr, recvData)  info[1]==2 -> MC2 socket
    //   0x37B1E0 sceDbcDeleteSocket(sock)
    //   0x37B2A8 sceDbcGetConnection(sock) -> 1 connected / 3 not connected
    //   0x37B3C0 sceDbcSendData(sock, cmd, &size, req, callback)   callback = 0x379E40 (iSignalSema)
    // Request block (req = 0x5F6380): +0 page, +4 page count, +8 page size, +0xC pages/block,
    // +0x10 card pages, +0x20 block (erase), +0x28 write payload. Reply (recvHdr = 0x5F8400):
    // +0 sequence (>0 and newer than recvData[0]), +8 result (0 = failure), +0xC payload; page
    // reads land in recvData (0x5F8480). Commands, from the libmc2 callers (0x37A1B8..0x37AA10):
    //   1 read pages  2 write pages  3 card spec (u16 page size, u16 pages/block, u32 pages)
    //   4 card status (0 none, 1 same card, 2 new card)  6 set FS params  9 erase block
    //   0xA RTC (sceCdCLOCK, BCD)  0xC check  0xD acknowledge card change
    // The card is a raw 8 MiB page image (16384 x 512 B, no ECC) at <mcRoot>/zr_mc2_slot1.bin (or
    // ZR_MC_IMAGE); a missing image reads as an erased (unformatted) card and is created on the
    // first write, which the game's own libmc2 format code performs. ZR_MC=0 removes the card.
    namespace mc2
    {
        constexpr uint32_t kPageSize = 0x200u;
        constexpr uint32_t kPagesPerBlock = 0x10u;
        constexpr uint32_t kCardPages = 0x4000u;
        constexpr uint32_t kCardBytes = kPageSize * kCardPages;
        constexpr uint32_t kSockBase = 8u; // DBC socket ids index a 16-entry status array
        constexpr uint32_t kMaxSockets = 2u;
        constexpr uint32_t kSemaAddr = 0x005F6300u; // libmc2 "sceMc2_sema_subs" id (signalled by 0x379E40)

        struct Socket
        {
            bool used = false;
            bool connected = false;
            bool changeReported = false;
            uint32_t recvHdr = 0u;
            uint32_t recvData = 0u;
        };

        std::mutex g_lock;
        std::array<Socket, kMaxSockets> g_sockets{};
        std::vector<uint8_t> g_card; // lazily loaded image
        bool g_loaded = false;

        bool cardEnabled()
        {
            static const bool s_enabled = envU32("ZR_MC", 1u) != 0u;
            return s_enabled;
        }

        std::filesystem::path imagePath()
        {
            if (const char *p = std::getenv("ZR_MC_IMAGE"); p && *p)
                return std::filesystem::path(p);
            std::filesystem::path root = PS2Runtime::getIoPaths().mcRoot;
            if (root.empty())
                root = "mc0";
            return root / "zr_mc2_slot1.bin";
        }

        void ensureLoaded()
        {
            if (g_loaded)
                return;
            g_loaded = true;
            g_card.assign(kCardBytes, 0xFFu);
            std::ifstream in(imagePath(), std::ios::binary);
            if (in)
            {
                in.read(reinterpret_cast<char *>(g_card.data()), kCardBytes);
                std::cout << "[ZarathosRecomp][MC2] loaded card image " << imagePath().string()
                          << " (" << in.gcount() << " bytes)" << std::endl;
            }
            else
            {
                std::cout << "[ZarathosRecomp][MC2] no card image at " << imagePath().string()
                          << " -> blank (unformatted) card" << std::endl;
            }
        }

        // Write-through of the touched byte range only (PERF: never rewrite the whole 8 MiB image).
        void persist(uint32_t offset, uint32_t length)
        {
            const std::filesystem::path path = imagePath();
            std::error_code ec;
            if (!std::filesystem::exists(path, ec))
            {
                if (path.has_parent_path())
                    std::filesystem::create_directories(path.parent_path(), ec);
                std::ofstream create(path, std::ios::binary);
                create.write(reinterpret_cast<const char *>(g_card.data()), kCardBytes);
                return;
            }
            std::fstream f(path, std::ios::binary | std::ios::in | std::ios::out);
            if (!f)
            {
                std::cerr << "[ZarathosRecomp][MC2] cannot write " << path.string() << std::endl;
                return;
            }
            f.seekp(offset);
            f.write(reinterpret_cast<const char *>(g_card.data() + offset), length);
        }

        Socket *socketFor(uint32_t sock)
        {
            if (sock < kSockBase || sock >= kSockBase + kMaxSockets)
                return nullptr;
            Socket &s = g_sockets[sock - kSockBase];
            return s.used ? &s : nullptr;
        }

        bool guestRange(uint32_t addr, uint32_t len)
        {
            return addr >= 0x00100000u && len <= 0x02000000u && addr <= 0x02000000u - len;
        }

        uint32_t readU32(const uint8_t *rdram, uint32_t addr)
        {
            uint32_t v = 0u;
            std::memcpy(&v, rdram + addr, sizeof(v));
            return v;
        }

        // Security #14: page/count/block come from guest memory -> bounds-check before touching g_card.
        bool pageSpan(uint32_t page, uint32_t count, uint32_t &offset, uint32_t &length)
        {
            if (count == 0u || count > 0x2000u / kPageSize || page >= kCardPages || count > kCardPages - page)
                return false;
            offset = page * kPageSize;
            length = count * kPageSize;
            return true;
        }

        uint8_t toBcd(int v) { return static_cast<uint8_t>(((v / 10) % 10) << 4 | (v % 10)); }

        // Executes one device command; returns the reply result word (0 = failure).
        uint32_t execute(uint8_t *rdram, Socket &s, uint32_t cmd, uint32_t req)
        {
            const uint32_t page = readU32(rdram, req + 0x00u);
            const uint32_t count = readU32(rdram, req + 0x04u);
            const uint32_t hdr = s.recvHdr;
            uint32_t offset = 0u, length = 0u;
            switch (cmd)
            {
            case 1u: // read pages -> recvData
                if (!pageSpan(page, count, offset, length) || !guestRange(s.recvData, length))
                    return 0u;
                ensureLoaded();
                std::memcpy(rdram + s.recvData, g_card.data() + offset, length);
                return 1u;
            case 2u: // write pages <- req + 0x28
                if (!pageSpan(page, count, offset, length) || !guestRange(req + 0x28u, length))
                    return 0u;
                ensureLoaded();
                std::memcpy(g_card.data() + offset, rdram + req + 0x28u, length);
                persist(offset, length);
                return 1u;
            case 3u: // card spec
            {
                const uint16_t pageSize = kPageSize, perBlock = kPagesPerBlock;
                std::memcpy(rdram + hdr + 0x0Cu, &pageSize, 2);
                std::memcpy(rdram + hdr + 0x0Eu, &perBlock, 2);
                writeGuestU32(rdram, hdr + 0x10u, kCardPages);
                return 1u;
            }
            case 4u: // card status: report "new card" once so libmc2 re-reads the superblock
                if (!s.changeReported)
                {
                    s.changeReported = true;
                    return 2u;
                }
                return 1u;
            case 9u: // erase block
            {
                const uint32_t block = readU32(rdram, req + 0x20u);
                if (block >= kCardPages / kPagesPerBlock || !pageSpan(block * kPagesPerBlock, kPagesPerBlock, offset, length))
                    return 0u;
                ensureLoaded();
                std::memset(g_card.data() + offset, 0xFF, length);
                persist(offset, length);
                return 1u;
            }
            case 0x0Au: // RTC (sceCdCLOCK: stat, sec, min, hour, pad, day, month, year) in BCD, JST
            {
                const std::time_t now = std::time(nullptr) + 9 * 3600;
                std::tm t{};
#if defined(_WIN32)
                gmtime_s(&t, &now);
#else
                gmtime_r(&now, &t);
#endif
                const uint8_t clk[8] = {0u, toBcd(t.tm_sec), toBcd(t.tm_min), toBcd(t.tm_hour), 0u,
                                        toBcd(t.tm_mday), toBcd(t.tm_mon + 1), toBcd(t.tm_year % 100)};
                std::memcpy(rdram + hdr + 0x0Cu, clk, sizeof(clk));
                return 1u;
            }
            case 6u:    // set filesystem params (from the superblock)
            case 0x0Cu: // check
            case 0x0Du: // acknowledge card change
                return 1u;
            default:
                std::cout << "[ZarathosRecomp][MC2] unhandled device cmd=0x" << std::hex << cmd << std::dec << std::endl;
                return 0u;
            }
        }

        void signalCompletion(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            R5900Context scratch = *ctx;
            setGprS32(&scratch, 4, static_cast<int32_t>(readU32(rdram, kSemaAddr)));
            ps2_syscalls::iSignalSema(rdram, &scratch, runtime);
        }
    }

    void hook_sceDbcCreateSocket_37b0b0(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t info = getGprU32(ctx, 4);
        if (isValidGuestDataPtr(info) && mc2::readU32(rdram, info + 4u) == 2u)
        {
            std::lock_guard<std::mutex> lock(mc2::g_lock);
            for (uint32_t i = 0; i < mc2::kMaxSockets; ++i)
            {
                mc2::Socket &s = mc2::g_sockets[i];
                if (s.used)
                    continue;
                s = mc2::Socket{};
                s.used = true;
                s.connected = mc2::cardEnabled() && i == 0u; // one card, in the first MC2 socket (slot 1)
                s.recvHdr = getGprU32(ctx, 5);
                s.recvData = getGprU32(ctx, 6);
                std::cout << "[ZarathosRecomp][MC2] socket " << (mc2::kSockBase + i) << " info0=0x" << std::hex
                          << mc2::readU32(rdram, info) << " recv=0x" << s.recvHdr << "/0x" << s.recvData << std::dec
                          << (s.connected ? " card inserted" : " empty") << std::endl;
                setGprS32(ctx, 2, static_cast<int32_t>(mc2::kSockBase + i));
                ctx->pc = getGprU32(ctx, 31);
                return;
            }
        }
        FUN_0037b0b0_0x37b0b0(rdram, ctx, runtime);
    }

    void hook_sceDbcDeleteSocket_37b1e0(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        {
            std::lock_guard<std::mutex> lock(mc2::g_lock);
            if (mc2::Socket *s = mc2::socketFor(getGprU32(ctx, 4)))
            {
                *s = mc2::Socket{};
                setGprS32(ctx, 2, 1);
                ctx->pc = getGprU32(ctx, 31);
                return;
            }
        }
        FUN_0037b1e0_0x37b1e0(rdram, ctx, runtime);
    }

    void hook_sceDbcGetConnection_37b2a8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        {
            std::lock_guard<std::mutex> lock(mc2::g_lock);
            if (const mc2::Socket *s = mc2::socketFor(getGprU32(ctx, 4)))
            {
                setGprS32(ctx, 2, s->connected ? 1 : 3);
                ctx->pc = getGprU32(ctx, 31);
                return;
            }
        }
        sceDbcGetConnection_0x37b2a8(rdram, ctx, runtime);
    }

    void hook_sceDbcSendData_37b3c0(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        {
            std::lock_guard<std::mutex> lock(mc2::g_lock);
            mc2::Socket *s = mc2::socketFor(getGprU32(ctx, 4));
            if (!s)
            {
                // not ours: fall through to the real libdbc RPC below (outside the lock)
            }
            else
            {
                const uint32_t cmd = getGprU32(ctx, 5);
                const uint32_t req = getGprU32(ctx, 7);
                if (!mc2::guestRange(s->recvHdr, 0x100u) || !mc2::guestRange(req, 0x2080u))
                {
                    setGprS32(ctx, 2, 0);
                    ctx->pc = getGprU32(ctx, 31);
                    return;
                }
                // The caller already cleared recvHdr[0..0x100) (which also zeroes recvData[0]).
                const uint32_t result = s->connected ? mc2::execute(rdram, *s, cmd, req) : 0u;
                writeGuestU32(rdram, s->recvHdr + 8u, result);
                writeGuestU32(rdram, s->recvHdr, 1u); // sequence: newer than recvData[0]
                if (cmd != 1u && mc2::guestRange(s->recvData, 4u))
                    writeGuestU32(rdram, s->recvData, 0u);
                static std::atomic<uint32_t> s_logged{0};
                if (cmd != 1u && cmd != 2u && ++s_logged <= 64u)
                    std::cout << "[ZarathosRecomp][MC2] cmd=0x" << std::hex << cmd << " page=0x" << mc2::readU32(rdram, req)
                              << " -> " << result << std::dec << std::endl;
                g_progress.fetch_add(1u);
                mc2::signalCompletion(rdram, ctx, runtime);
                setGprS32(ctx, 2, 1);
                ctx->pc = getGprU32(ctx, 31);
                return;
            }
        }
        FUN_0037b3c0_0x37b3c0(rdram, ctx, runtime);
    }

    // 2c. Bink movies: RAD async IO (the IOP half) HLE.
    // The statically linked Bink SDK reads movies through RAD's PS2 IO layer, whose IOP half is an IRX
    // embedded in the ELF (0x5A4580, 0x1C08 bytes) that 0x2915C0 SIF-DMAs to IOP RAM and starts with
    // sceSifLoadModuleBuffer. ps2xIOP cannot run that module, so the init fails, every BinkOpen()
    // returns 0 and the game silently skips all movies (logos, FMVs, animated menu backgrounds).
    // We keep the EE-side Bink code and replace the request queue entry points with host file IO:
    //   0x2915C0 init(count, chan, iopAddr, flags)  -> list sentinels only, no IRX
    //   0x291FD8 open(req)   req: +0 status (1 queued .. 4 error / 5 done), +4 handle, +8 size, +0xC name
    //   0x292068 read(req)   req: +0 status, +4 bytes done, +8 file offset, +0xC size, +0x10 dest,
    //                        +0x14 owner, +0x18 handle, +0x1C completion callback (0 = caller polls)
    //   0x291990 cancel(handle)   0x291B10 close(handle)
    // Reads without a callback complete synchronously. Reads with a callback (Bink background
    // buffering, callback 0x2936A0 which chains the next read) are queued on the host and completed
    // by an interrupt-style guest invocation of a host stub that tail-jumps into the callback, which is
    // how the IOP completion handler (0x291258) delivered them - no nested guest calls.
    // Handles are 0x80xxxxxx: RAD treats negative handles as direct-LSN files (close sends no IOP cmd).
    // Bink audio needs the IOP timer service (0x291C40) and stays disabled (movies play silent).
    namespace radio
    {
        constexpr uint32_t kInitCount = 0x004AAE60u;
        constexpr uint32_t kStubAddr = 0x003A1200u; // empty function-table slot (no generated code in 0x3A1120..0x3A1810)
        constexpr uint32_t kHandleBase = 0x80000000u;

        struct File
        {
            std::ifstream stream;
            uint32_t size = 0u;
        };

        std::vector<std::unique_ptr<File>> g_files; // index = (handle - kHandleBase) >> 12, minus 1
        std::deque<uint32_t> g_pending;              // queued callback reads (guest req addresses)

        uint32_t &u32(uint8_t *rdram, uint32_t addr) { return *reinterpret_cast<uint32_t *>(rdram + addr); }

        File *fileFor(uint32_t handle)
        {
            if ((handle & 0xFF000000u) != kHandleBase || (handle & 0xFFFu) != 0u)
                return nullptr;
            const uint32_t idx = ((handle - kHandleBase) >> 12) - 1u;
            return idx < g_files.size() ? g_files[idx].get() : nullptr;
        }

        // "data\movies\N\MC01N.BIK;1" -> <cdRoot>/DATA/MOVIES/N/MC01N.BIK (Windows FS is case-insensitive).
        bool resolve(const std::string &guestName, std::filesystem::path &out)
        {
            std::string name = guestName;
            if (const size_t colon = name.find(':'); colon != std::string::npos)
                name.erase(0, colon + 1);
            if (const size_t semi = name.find(';'); semi != std::string::npos)
                name.erase(semi);
            std::replace(name.begin(), name.end(), '\\', '/');
            while (!name.empty() && name.front() == '/')
                name.erase(0, 1);
            if (name.empty() || name.find("..") != std::string::npos) // Security #14: no path traversal
                return false;
            const PS2Runtime::IoPaths &paths = PS2Runtime::getIoPaths();
            const std::filesystem::path root = !paths.cdRoot.empty() ? paths.cdRoot : paths.elfDirectory;
            out = root / std::filesystem::path(name);
            std::error_code ec;
            return std::filesystem::is_regular_file(out, ec);
        }

        // Reads req's remaining bytes from the host file; returns the RAD status (4 error / 5 done).
        uint32_t performRead(uint8_t *rdram, uint32_t req)
        {
            File *f = fileFor(u32(rdram, req + 0x18u));
            const uint32_t done = u32(rdram, req + 0x04u);
            const uint32_t offset = u32(rdram, req + 0x08u) + done;
            const uint32_t size = u32(rdram, req + 0x0Cu);
            const uint32_t dest = u32(rdram, req + 0x10u) + done;
            if (!f || done > size || !mc2::guestRange(dest, size - done))
                return 4u;
            uint32_t want = size - done;
            if (offset >= f->size)
                want = 0u;
            else if (want > f->size - offset)
                want = f->size - offset;
            if (want != 0u)
            {
                f->stream.clear();
                f->stream.seekg(offset);
                f->stream.read(reinterpret_cast<char *>(rdram + dest), want);
                want = static_cast<uint32_t>(f->stream.gcount());
            }
            u32(rdram, req + 0x04u) = done + want;
            g_progress.fetch_add(1u);
            return 5u;
        }

        void queueStub(R5900Context *ctx, PS2Runtime *runtime)
        {
            GuestInvocation inv{};
            inv.kind = GuestInvocationKind::HleCall;
            inv.tag = kStubAddr;
            inv.context = *ctx;
            inv.context.pc = kStubAddr;
            setGprS32(&inv.context, 4, 0);
            setGprS32(&inv.context, 29, 0); // scheduler assigns an invocation stack
            setGprS32(&inv.context, 31, 0);
            runtime->eeScheduler().queueInvocation(std::move(inv));
        }

        int cancel(uint8_t *rdram, uint32_t handle)
        {
            int count = 0;
            for (auto it = g_pending.begin(); it != g_pending.end();)
            {
                if (u32(rdram, *it + 0x18u) != handle)
                {
                    ++it;
                    continue;
                }
                ++count;
                u32(rdram, *it + 0x00u) = 3u;
                // Like the IOP side, a cancelled request still gets its callback (status 3) - unless the
                // owner already detached it (BinkIO close clears +0x1C before cancelling).
                it = u32(rdram, *it + 0x1Cu) == 0u ? g_pending.erase(it) : std::next(it);
            }
            return count;
        }

        void ret(R5900Context *ctx, int32_t v)
        {
            setGprS32(ctx, 2, v);
            ctx->pc = getGprU32(ctx, 31);
        }
    }

    // 2d. COP0 Count. The recompiler turns `mfc0 Count` into a plain read of ctx->cop0_count, which
    // ps2xRuntime never advances, so guest time sources built on it are frozen. Only three functions
    // read it: RAD's millisecond timer 0x292160 (Count / 0x48000; Bink frame pacing waits on it forever,
    // so movies never show a frame), 0x326648 and 0x366388. Refresh the register from the host monotonic
    // clock at their entry, at the EE clock rate (294.912 MHz, i.e. 0x48000 counts per ms).
    uint32_t hostCop0Count()
    {
        static const auto s_start = std::chrono::steady_clock::now();
        const uint64_t ns = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - s_start).count());
        return static_cast<uint32_t>(static_cast<double>(ns) * 0.294912);
    }

    template <void (*Original)(uint8_t *, R5900Context *, PS2Runtime *)>
    void hook_cop0CountReader(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ctx->cop0_count = hostCop0Count();
        Original(rdram, ctx, runtime);
    }

    // Diagnostics: movie component play request (0x1BC510) and BinkOpen (0x286C98).
    void hook_moviePlay_1bc510(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ensureNativeWidescreen(rdram); // original code chooses N/W Bink variants at 0x1BC664
        const uint32_t self = getGprU32(ctx, 4);
        std::string name;
        for (uint32_t p = self + 0x14u; mc2::guestRange(p, 1u) && rdram[p] && name.size() < 64u; ++p)
            name.push_back(static_cast<char>(rdram[p]));
        std::cout << "[ZarathosRecomp][BINK] movie play request \"" << name << "\" frame=" << g_mainFrame.load() << std::endl;
        FUN_001bc510_0x1bc510(rdram, ctx, runtime);
    }

    void hook_binkOpen_286c98(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        std::string name;
        for (uint32_t p = getGprU32(ctx, 4); mc2::guestRange(p, 1u) && rdram[p] && name.size() < 128u; ++p)
            name.push_back(static_cast<char>(rdram[p]));
        // BinkSetSoundTrack left here how many tracks to play and which; the flag tells BinkOpen to look at it.
        const bool sound = (getGprU32(ctx, 5) & 0x4000u) != 0u && readGuestU32(rdram, 0x004A9CA0u) != 0u;
        zrMovieAsk(sound, readGuestU32(rdram, 0x004A9CA8u));
        std::cout << "[ZarathosRecomp][BINK] BinkOpen(\"" << name << "\", 0x" << std::hex << getGprU32(ctx, 5) << std::dec << ")" << std::endl;
        FUN_00286c98_0x286c98(rdram, ctx, runtime);
    }

    // Diagnostics (ZR_BINK_DUMP_FRAME=N): dump the first BinkCopyToBuffer destination of main frame N
    // when its raster is unlocked (0x2ED280), as raw bytes, to build/bink_copy.bin.
    uint32_t g_binkDumpDest = 0u, g_binkDumpPitch = 0u, g_binkDumpHeight = 0u;
    void hook_binkSetVolume_289bf8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        zrMovieVolume(getGprU32(ctx, 6));
        FUN_00289bf8_0x289bf8(rdram, ctx, runtime);
    }
    void hook_binkClose_289460(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        zrMovieClose();
        FUN_00289460_0x289460(rdram, ctx, runtime);
    }
    void hook_binkCopyToBuffer_287f68(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (const uint32_t movie = getGprU32(ctx, 4); mc2::guestRange(movie, 0x20u))
            zrMovieFrame(readGuestU32(rdram, movie + 0x0Cu)); // HBINK: width, height, frames, current frame
        static const uint32_t s_frame = envU32("ZR_BINK_DUMP_FRAME", 0u);
        if (s_frame != 0u && g_mainFrame.load() >= s_frame && g_binkDumpDest == 0u)
        {
            g_binkDumpDest = getGprU32(ctx, 5);
            g_binkDumpPitch = getGprU32(ctx, 6);
            g_binkDumpHeight = getGprU32(ctx, 7);
            std::cout << "[ZarathosRecomp][BINK] copy dest=0x" << std::hex << g_binkDumpDest << " pitch=0x" << g_binkDumpPitch
                      << " height=0x" << g_binkDumpHeight << " t0=0x" << getGprU32(ctx, 8) << " t1=0x" << getGprU32(ctx, 9)
                      << " t2=0x" << getGprU32(ctx, 10) << " t3=0x" << getGprU32(ctx, 11) << std::dec << std::endl;
        }
        FUN_00287f68_0x287f68(rdram, ctx, runtime);
    }

    void hook_rasterUnlock_2ed280(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static bool s_done = false;
        if (!s_done && g_binkDumpDest != 0u)
        {
            s_done = true;
            const uint32_t len = std::min<uint32_t>(g_binkDumpPitch * g_binkDumpHeight, 0x100000u);
            if (mc2::guestRange(g_binkDumpDest, len))
            {
                std::ofstream out("build/bink_copy.bin", std::ios::binary);
                out.write(reinterpret_cast<const char *>(rdram + g_binkDumpDest), len);
                std::cout << "[ZarathosRecomp][BINK] dumped " << len << " bytes to build/bink_copy.bin; converter=0x" << std::hex
                          << mc2::readU32(rdram, 0x5D40F0u) << " 40f4=0x" << mc2::readU32(rdram, 0x5D40F4u) << " 40d8=0x"
                          << mc2::readU32(rdram, 0x5D40D8u) << " 40dc=0x" << mc2::readU32(rdram, 0x5D40DCu) << " 40e8=0x"
                          << mc2::readU32(rdram, 0x5D40E8u) << std::dec << std::endl;
                std::ofstream tables("build/bink_tables.bin", std::ios::binary);
                tables.write(reinterpret_cast<const char *>(rdram + 0x4A9D60u), 0x1080u);
            }
        }
        FUN_002ed280_0x2ed280(rdram, ctx, runtime);
    }

    void hook_radIoInit_2915c0(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        uint32_t &count = radio::u32(rdram, radio::kInitCount);
        if (++count == 1u)
        {
            // Same queue sentinels as the original init (0x2915C0); the IRX upload is skipped.
            for (const auto &[addr, value] : std::initializer_list<std::pair<uint32_t, uint32_t>>{
                     {0x5D42E8u, 0u}, {0x5D42E4u, 0u}, {0x5D4408u, 0u}, {0x5D440Cu, 0u},
                     {0x5D4314u, 0x5D4318u}, {0x5D4330u, 0x5D42F8u}, {0x5D435Cu, 0x5D4360u},
                     {0x5D4380u, 0x5D4338u}, {0x5D4424u, 0x5D4428u}, {0x5D4438u, 0x5D4410u},
                     {0x5D43A4u, 0x5D43C8u}, {0x5D43E0u, 0x5D4388u}, {0x5D43C4u, 0x5D43E8u},
                     {0x5D4400u, 0x5D43A8u}, {0x5D42D8u, 0xFFFFFFFFu}, {0x5D4444u, 0u}})
                radio::u32(rdram, addr) = value;
            std::cout << "[ZarathosRecomp][BINK] RAD IO initialised (host file IO, IRX skipped)" << std::endl;
        }
        radio::ret(ctx, 1);
    }

    void hook_radIoOpen_291fd8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t req = getGprU32(ctx, 4);
        if (radio::u32(rdram, radio::kInitCount) == 0u || !mc2::guestRange(req, 0x20u))
            return radio::ret(ctx, 0);
        std::string name;
        for (uint32_t p = radio::u32(rdram, req + 0x0Cu); mc2::guestRange(p, 1u) && rdram[p] != 0u && name.size() < 256u; ++p)
            name.push_back(static_cast<char>(rdram[p]));
        std::filesystem::path path;
        auto file = std::make_unique<radio::File>();
        if (radio::resolve(name, path))
        {
            file->stream.open(path, std::ios::binary);
            std::error_code ec;
            file->size = static_cast<uint32_t>(std::filesystem::file_size(path, ec));
        }
        if (file->stream.is_open() && radio::g_files.size() < 0xFFEu)
        {
            radio::g_files.push_back(std::move(file));
            const uint32_t handle = radio::kHandleBase + (static_cast<uint32_t>(radio::g_files.size()) << 12);
            radio::u32(rdram, req + 0x04u) = handle;
            radio::u32(rdram, req + 0x08u) = radio::g_files.back()->size;
            radio::u32(rdram, req + 0x00u) = 5u;
            zrMovieFile(path);
            std::cout << "[ZarathosRecomp][BINK] open \"" << name << "\" -> 0x" << std::hex << handle << std::dec
                      << " (" << radio::g_files.back()->size << " bytes)" << std::endl;
            if (g_preserveSharedLogoAspect && g_sharedLogo.opened(name, handle))
            {
                ps2_host_presentation::setPreserveSourceAspect(true);
                std::cout << "[ZarathosRecomp][WIDE-LOGO] begin handle=" << handle
                          << " frame=" << g_mainFrame.load() << std::endl;
            }
        }
        else
        {
            radio::u32(rdram, req + 0x04u) = 0xFFFFFFFFu;
            radio::u32(rdram, req + 0x00u) = 4u;
            std::cout << "[ZarathosRecomp][BINK] open \"" << name << "\" -> not found" << std::endl;
        }
        radio::ret(ctx, 1);
    }

    void hook_radIoRead_292068(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t req = getGprU32(ctx, 4);
        if (radio::u32(rdram, radio::kInitCount) == 0u || !mc2::guestRange(req, 0x28u))
            return radio::ret(ctx, 0);
        radio::u32(rdram, req + 0x04u) = 0u;
        static uint32_t s_logged = 0u;
        if (++s_logged <= 12u)
            std::cout << "[ZarathosRecomp][BINK] read req=0x" << std::hex << req << " off=0x" << radio::u32(rdram, req + 8u)
                      << " size=0x" << radio::u32(rdram, req + 0xCu) << " cb=0x" << radio::u32(rdram, req + 0x1Cu) << std::dec << std::endl;
        if (radio::u32(rdram, req + 0x1Cu) == 0u)
        {
            radio::u32(rdram, req + 0x00u) = radio::performRead(rdram, req);
        }
        else
        {
            radio::u32(rdram, req + 0x00u) = 1u;
            radio::g_pending.push_back(req);
            radio::queueStub(ctx, runtime);
        }
        radio::ret(ctx, 1);
    }

    // Interrupt-style completion of one queued callback read (see 2c); tail-jumps into the callback.
    void radIoCompletionStub(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        if (radio::g_pending.empty())
        {
            ctx->pc = getGprU32(ctx, 31);
            return;
        }
        const uint32_t req = radio::g_pending.front();
        radio::g_pending.pop_front();
        static uint32_t s_logged = 0u;
        if (++s_logged <= 6u)
            std::cout << "[ZarathosRecomp][BINK] completion stub req=0x" << std::hex << req << std::dec << std::endl;
        if (radio::u32(rdram, req + 0x00u) != 3u)
            radio::u32(rdram, req + 0x00u) = radio::performRead(rdram, req);
        const uint32_t callback = radio::u32(rdram, req + 0x1Cu);
        if (callback == 0u)
        {
            ctx->pc = getGprU32(ctx, 31);
            return;
        }
        setGprS32(ctx, 4, static_cast<int32_t>(req));
        ctx->pc = callback; // $ra stays the invocation's return sentinel
    }

    void hook_radIoCancel_291990(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        radio::ret(ctx, radio::cancel(rdram, getGprU32(ctx, 4)));
    }

    void hook_radIoClose_291b10(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t handle = getGprU32(ctx, 4);
        const int cancelled = radio::cancel(rdram, handle);
        if (radio::File *f = radio::fileFor(handle))
        {
            f->stream.close();
            radio::g_files[((handle - radio::kHandleBase) >> 12) - 1u].reset();
            if (g_preserveSharedLogoAspect && g_sharedLogo.closed(handle))
            {
                ps2_host_presentation::setPreserveSourceAspect(false);
                std::cout << "[ZarathosRecomp][WIDE-LOGO] end handle=" << handle
                          << " frame=" << g_mainFrame.load() << std::endl;
            }
        }
        radio::ret(ctx, cancelled);
    }

    // 2b. Orphan one-instruction entry points referenced from data (vtables/callbacks):
    // the function map split these functions one instruction too late, so the real entry
    // (e.g. a C++ this-adjust thunk at 0x1FB930: `addiu a2, a0, 0x60` falling into 0x1FB934)
    // had no recompiled code and the main thread died with a missing JALR target. Execute the
    // single instruction here and fall through to the recompiled body (the scheduler dispatches it).
    // Proper fix for regenerations: re/scripts/fill_csv_gaps.py now emits these 4-byte entries.
    void setGprLow64(R5900Context *ctx, int reg, uint64_t value)
    {
        if (reg != 0)
            ctx->r[reg] = _mm_castpd_si128(_mm_move_sd(_mm_castsi128_pd(ctx->r[reg]),
                                                        _mm_castsi128_pd(_mm_cvtsi64_si128(static_cast<int64_t>(value)))));
    }

    uint64_t getGprLow64(const R5900Context *ctx, int reg)
    {
        return reg == 0 ? 0u : static_cast<uint64_t>(_mm_cvtsi128_si64(ctx->r[reg]));
    }

    template <uint32_t Addr>
    void thunkFallthrough(R5900Context *ctx)
    {
        ctx->pc = Addr + 4u;
    }

    void thunk_1fb930(uint8_t *, R5900Context *ctx, PS2Runtime *) // addiu a2, a0, 0x60
    {
        setGprLow64(ctx, 6, static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(getGprU32(ctx, 4) + 0x60u))));
        thunkFallthrough<0x1FB930u>(ctx);
    }
    void thunk_21ec90(uint8_t *, R5900Context *ctx, PS2Runtime *) // mtc1 zero, f0
    {
        ctx->f[0] = 0.0f;
        thunkFallthrough<0x21EC90u>(ctx);
    }
    void thunk_21ece8(uint8_t *, R5900Context *ctx, PS2Runtime *) // mtc1 zero, f0
    {
        ctx->f[0] = 0.0f;
        thunkFallthrough<0x21ECE8u>(ctx);
    }
    void thunk_25d588(uint8_t *, R5900Context *ctx, PS2Runtime *) // lui v1, 0x4B
    {
        setGprLow64(ctx, 3, 0x004B0000u);
        thunkFallthrough<0x25D588u>(ctx);
    }
    template <uint32_t Addr>
    void thunk_daddu_t0_sp(uint8_t *, R5900Context *ctx, PS2Runtime *) // daddu t0, sp, zero
    {
        setGprLow64(ctx, 8, getGprLow64(ctx, 29));
        thunkFallthrough<Addr>(ctx);
    }
    template <uint32_t Addr>
    void thunk_li_v0_3(uint8_t *, R5900Context *ctx, PS2Runtime *) // addiu v0, zero, 3
    {
        setGprLow64(ctx, 2, 3u);
        thunkFallthrough<Addr>(ctx);
    }
    void thunk_31de28(uint8_t *, R5900Context *ctx, PS2Runtime *) // daddu v0, a0, zero
    {
        setGprLow64(ctx, 2, getGprLow64(ctx, 4));
        thunkFallthrough<0x31DE28u>(ctx);
    }

    void registerOrphanEntryThunks(PS2Runtime &runtime)
    {
        runtime.registerFunction(0x001FB930u, thunk_1fb930);
        runtime.registerFunction(0x0021EC90u, thunk_21ec90);
        runtime.registerFunction(0x0021ECE8u, thunk_21ece8);
        runtime.registerFunction(0x0025D588u, thunk_25d588);
        runtime.registerFunction(0x002943A0u, thunk_daddu_t0_sp<0x2943A0u>);
        runtime.registerFunction(0x00294710u, thunk_daddu_t0_sp<0x294710u>);
        runtime.registerFunction(0x00294B40u, thunk_daddu_t0_sp<0x294B40u>);
        runtime.registerFunction(0x0030AC80u, thunk_li_v0_3<0x30AC80u>);
        runtime.registerFunction(0x0030BBA0u, thunk_li_v0_3<0x30BBA0u>);
        runtime.registerFunction(0x0031DE28u, thunk_31de28);
    }

    // 3. Guest heap ceiling:
    // newlib sbrk (0x39A6D8) refuses growth past EndOfHeap() (0x399FC0). ps2xRuntime answers
    // EndOfHeap with its own guestHeapLimit, which ensureIsolatedRuntimeHeap() moved to 0x01EF0000,
    // so the game heap could grow straight into the host-side guestMalloc pool (0x01D00000+) and
    // corrupt it/be corrupted (malloc lock spin / jump to pc=0 when starting a new game).
    void hook_EndOfHeap_399fc0(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        setGprS32(ctx, 2, static_cast<int32_t>(kHostSideGuestHeapBase));
        ctx->pc = getGprU32(ctx, 31);
    }

    void hook_sbrk_39a6d8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const int32_t incr = static_cast<int32_t>(getGprU32(ctx, 4));
        sbrk_0x39a6d8(rdram, ctx, runtime);
        const uint32_t ret = getGprU32(ctx, 2);
        static uint32_t s_maxEnd = 0u;
        const uint32_t newEnd = ret + static_cast<uint32_t>(incr);
        if (ret == 0xFFFFFFFFu || newEnd > s_maxEnd + 0x100000u)
        {
            if (ret != 0xFFFFFFFFu)
                s_maxEnd = newEnd;
            std::cout << "\n[ZarathosRecomp][HEAP] sbrk(" << incr << ") -> 0x" << std::hex << ret
                      << " end=0x" << newEnd << std::dec << (ret == 0xFFFFFFFFu ? " (OUT OF MEMORY)" : "") << std::endl;
        }
    }

    void hook_SleepThread_399f00(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t expectedTid = g_pendingRwaWakeupTid.load();
        if (expectedTid != 0u)
        {
            R5900Context probe = *ctx;
            ps2_syscalls::GetThreadId(rdram, &probe, runtime);
            const uint32_t curTid = getGprU32(&probe, 2);
            if (curTid == expectedTid &&
                g_pendingRwaWakeupTid.compare_exchange_strong(expectedTid, 0u))
            {
                setGprS32(ctx, 2, 0); // KE_OK
                ctx->pc = getGprU32(ctx, 31);
                return;
            }
        }
        SleepThread_0x399f00(rdram, ctx, runtime);
    }

    // ---- Boot-failure diagnostics (ZR_EXIT_DIAG=1; inert otherwise) ----
    // ~3% of boots end right after "TICK frame=1": the thread whose entry is 0x272750 ("obj->vtbl[2](); cleanup;
    // exit(1)") finishes and exit() (0x25BA10 -> PS2Runtime::requestStop) stops the runtime. These hooks log who
    // reaches exit() and what every EE thread was doing, so a failing boot leaves evidence.
    std::string dumpDispatchRing(size_t last); // defined below, next to the resume validator
    void resumeValidator(uint32_t pc, int threadId, const R5900Context *ctx);

    void hook_exit_25ba10(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        std::cout << "\n[ZarathosRecomp][EXIT] guest exit(" << static_cast<int32_t>(getGprU32(ctx, 4)) << ") pc=0x" << std::hex
                  << ctx->pc << " ra=0x" << getGprU32(ctx, 31) << " sp=0x" << getGprU32(ctx, 29) << std::dec
                  << " mainFrame=" << g_mainFrame.load() << std::endl;
        dumpEeThreads(runtime, g_mainFrame.load(), "exit");
        std::cout << "[ZarathosRecomp][EXIT] last scheduler dispatches:\n" << dumpDispatchRing(200) << std::endl;
        std::cout.flush();
        exit_0x25ba10(rdram, ctx, runtime);
    }

    void hook_threadEntry_272750(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // 0x272750 is libjpeg's error_exit (jpeg_std_error fills {error_exit=0x272750, emit_message=0x2727C0,
        // output_message=0x272780, format_message=0x272838, reset_error_mgr=0x272950}); the first decode runs in frame 1.
        if (ctx->pc == 0x272750u) // entry only: the scheduler also resumes this function at its inner labels
        {
            const uint32_t cinfo = getGprU32(ctx, 4);
            const uint32_t err = readGuestU32(rdram, cinfo);
            std::cout << "\n[ZarathosRecomp][JPEG-ERR] error_exit cinfo=0x" << std::hex << cinfo << " err=0x" << err
                      << " msg_code=" << std::dec << static_cast<int32_t>(readGuestU32(rdram, err + 0x14u))
                      << " ra=0x" << std::hex << getGprU32(ctx, 31) << std::dec << " mainFrame=" << g_mainFrame.load()
                      << std::endl;
        }
        FUN_00272750_0x272750(rdram, ctx, runtime);
    }

    // newlib fiprintf(FILE*, fmt, ...) - the only formatted print in the ELF; libjpeg's output_message uses it ("%s\n", text).
    void hook_fiprintf_38c3c8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static std::atomic<uint32_t> s_n{0};
        if (++s_n <= 64u)
        {
            const uint32_t fmtAddr = getGprU32(ctx, 5);
            const uint32_t a2 = getGprU32(ctx, 6);
            std::cout << "\n[ZarathosRecomp][FIPRINTF] fp=0x" << std::hex << getGprU32(ctx, 4) << " fmt=\""
                      << readGuestCString(rdram, fmtAddr, 120) << "\" a2=0x" << a2 << " a2str=\""
                      << (a2 != 0u && a2 < 0x02000000u ? readGuestCString(rdram, a2, 200) : std::string()) << "\" ra=0x"
                      << getGprU32(ctx, 31) << std::dec << " mainFrame=" << g_mainFrame.load() << std::endl;
        }
        fiprintf_0x38c3c8(rdram, ctx, runtime);
    }

    // ---- Resume-point validator (ZR_RESUME_CHECK=<file from re/scripts/emit_resume_points.py>) ----
    // Flags any scheduler (re)dispatch to a PC inside a generated function that is neither its entry
    // nor one of its switch case labels: such a resume silently restarts the function from its
    // prologue (double stack adjust -> corrupted saved $ra).
    std::vector<std::pair<uint32_t, uint32_t>> g_resumeRanges;
    std::vector<uint32_t> g_resumeLabels;

    struct DispatchSample
    {
        uint32_t pc, sp, ra;
        int tid;
    };
    std::array<DispatchSample, 512> g_dispatchRing{};
    std::atomic<uint64_t> g_dispatchCount{0};

    std::string dumpDispatchRing(size_t last)
    {
        std::ostringstream oss;
        const uint64_t n = g_dispatchCount.load();
        const uint64_t count = std::min<uint64_t>(n, std::min<uint64_t>(last, g_dispatchRing.size()));
        for (uint64_t i = n - count; i < n; ++i)
        {
            const DispatchSample &d = g_dispatchRing[i % g_dispatchRing.size()];
            oss << "  t" << d.tid << " pc=0x" << std::hex << d.pc << " sp=0x" << d.sp << " ra=0x" << d.ra << std::dec << "\n";
        }
        return oss.str();
    }

    void resumeValidator(uint32_t pc, int threadId, const R5900Context *ctx)
    {
        if (threadId > 0)
        {
            const uint64_t i = g_dispatchCount.fetch_add(1);
            g_dispatchRing[i % g_dispatchRing.size()] = DispatchSample{pc, getGprU32(ctx, 29), getGprU32(ctx, 31), threadId};
        }
        auto it = std::upper_bound(g_resumeRanges.begin(), g_resumeRanges.end(), std::make_pair(pc, 0xFFFFFFFFu));
        if (it == g_resumeRanges.begin())
            return;
        --it;
        if (pc < it->first || pc >= it->second)
            return;
        if (std::binary_search(g_resumeLabels.begin(), g_resumeLabels.end(), pc))
            return;
        static std::atomic<uint32_t> s_reports{0};
        if (++s_reports > 40u)
            return;
        std::cerr << "[ZarathosRecomp][RESUME-BAD] thread=" << threadId << " pc=0x" << std::hex << pc
                  << " fn=[0x" << it->first << ",0x" << it->second << ") ra=0x" << getGprU32(ctx, 31)
                  << " sp=0x" << getGprU32(ctx, 29) << std::dec << " history: " << ps2FormatDispatchHistoryForDebug()
                  << std::endl;
    }

    void loadResumeValidator()
    {
        const char *path = std::getenv("ZR_RESUME_CHECK");
        if (!path)
            return;
        std::ifstream in(path);
        std::string kind;
        while (in >> kind)
        {
            if (kind == "F")
            {
                std::string lo, hi;
                in >> lo >> hi;
                g_resumeRanges.emplace_back(static_cast<uint32_t>(std::stoul(lo, nullptr, 16)),
                                            static_cast<uint32_t>(std::stoul(hi, nullptr, 16)));
            }
            else
            {
                std::string a;
                in >> a;
                g_resumeLabels.push_back(static_cast<uint32_t>(std::stoul(a, nullptr, 16)));
            }
        }
        std::sort(g_resumeRanges.begin(), g_resumeRanges.end());
        std::sort(g_resumeLabels.begin(), g_resumeLabels.end());
        g_ps2DispatchValidator = &resumeValidator;
        std::cout << "[ZarathosRecomp][HARNESS] resume validator: " << g_resumeRanges.size() << " functions, "
                  << g_resumeLabels.size() << " labels" << std::endl;
    }

    void applyGhostRiderNtscUWidescreen(PS2Runtime &runtime)
    {
#if !defined(PLATFORM_VITA)
        const char *mode = std::getenv("ZR_WIDESCREEN");
        if (!mode || !ps2_host_presentation::widescreenRequested(mode))
            return;

        if (!runtime.replaceFunction(0x00118A80u, hook_constructWideSettings_118a80))
        {
            std::cerr << "[ZarathosRecomp][WIDE] settings constructor unavailable; keeping default aspect" << std::endl;
            return;
        }
        g_forceNativeWidescreen = true;
        const char *logoMode = std::getenv("ZR_WIDE_LOGOS");
        g_preserveSharedLogoAspect = logoMode && std::string_view(logoMode) == "1";
        ps2_host_presentation::enableAnamorphic16x9();
        std::cout << "[ZarathosRecomp][WIDE] requested 16:9 presenter for verified SLUS_213.06" << std::endl;
#endif
    }

    void applyGhostRiderNtscUOverrides(PS2Runtime &runtime)
    {
        loadResumeValidator();
        g_ps2CheckCallSp = envU32("ZR_CHECK_SP", 0u) != 0u;
        if (const char *mx = std::getenv("ZR_GS_DUMP_MINX"))
            g_ps2GsDebugMinXMax = static_cast<float>(std::atof(mx)); // only record draws reaching x >= this (GS coords)
        if (const char *mn = std::getenv("ZR_GS_DUMP_MINXMIN"))
            g_ps2GsDebugMinXMax = 0.0f, g_ps2GsDebugMinXMin = static_cast<float>(std::atof(mn));
        if (const char *pw = std::getenv("ZR_PIXEL_WATCH")) // "x,y[,budget]"
        {
            int px = -1, py = -1, pb = 400, pf = -1;
            if (std::sscanf(pw, "%d,%d,%d,%d", &px, &py, &pb, &pf) >= 2)
            {
                g_ps2PixelWatchFbp = pf;
                g_ps2PixelWatchX = px;
                g_ps2PixelWatchY = py;
                // armed immediately, or at ZR_PIXEL_WATCH_FRAME by the frame tick
                g_ps2PixelWatchBudget = envU32("ZR_PIXEL_WATCH_FRAME", 0u) == 0u ? pb : 0;
                g_pixelWatchPendingBudget = pb;
            }
        }
        if (const char *pr = std::getenv("ZR_GS_DUMP_PRIM"))
            g_ps2GsDebugPrimOnly = std::atoi(pr);
        std::cout << "[ZarathosRecomp] Applied Ghost Rider (NTSC-U SLUS_213.06) game override hook." << std::endl;
        runtime.configureAsyncCallbackStacks(kInvocationStackFloor, kInvocationStackTop);
        if (const char *w = std::getenv("ZR_WATCH"))
        {
            // ZR_WATCH=0xADDR[:len] -> record guest stores into [ADDR, ADDR+len) (dumped when a thread hits pc=0)
            const std::string spec(w);
            const size_t colon = spec.find(':');
            const uint32_t lo = static_cast<uint32_t>(std::strtoul(spec.substr(0, colon).c_str(), nullptr, 0)) & 0x01FFFFFFu;
            const uint32_t len = colon == std::string::npos ? 8u : static_cast<uint32_t>(std::strtoul(spec.substr(colon + 1).c_str(), nullptr, 0));
            g_ps2WatchLo = lo;
            g_ps2WatchHi = lo + len;
            std::cout << "[ZarathosRecomp][HARNESS] write watch [0x" << std::hex << lo << ", 0x" << (lo + len) << ")" << std::dec << std::endl;
        }
        runtime.registerFunction(0x00243390u, hook_loadScreenMsg_243390);
        runtime.registerFunction(0x00244788u, hook_mainFrameTick_244788);
        runtime.registerFunction(0x002DFDC8u, hook_readChunkHdr_2dfdc8);
        runtime.registerFunction(0x00316F90u, hook_scePadRead_316f90);
        runtime.registerFunction(0x003175C8u, hook_sceGsResetGraph);
        runtime.registerFunction(0x00319708u, hook_sceDmaSend_319708);
        runtime.registerFunction(0x0039CFB0u, hook_sceSifInitRpc);
        runtime.registerFunction(0x0039D5F8u, hook_sceSifBindRpc_39d5f8);
        runtime.registerFunction(0x0039D7D8u, hook_sceSifCallRpc_39d7d8);
        runtime.registerFunction(0x0039E3F8u, hook_sceOpen_39e3f8);
        // RWA.IRX now receives the commands and answers them itself, so the synthetic replies are off by
        // default. They also cleared the "upload busy" flag, which is the driver's flow control: the EE
        // overran the IOP command queue, one voice packet (cmd 0x14) was lost, its sequence number was never
        // acknowledged and no sound started or finished again. ZR_RWA_HLE=1 restores the old behaviour.
        if (envU32("ZR_RWA_HLE", 0u) != 0u)
        {
            runtime.registerFunction(0x0036B870u, hook_rwaCoreInit_36b870);
            runtime.registerFunction(0x0036BC20u, hook_rwaSendCmd_36bc20);
            runtime.registerFunction(0x0036BFB0u, hook_rwaDmaIsBusy_36bfb0);
        }
        else if (envU32("ZR_RWA_LOG", 0u) != 0u)
            runtime.registerFunction(0x0036BC20u, hook_rwaSendCmdLog_36bc20);
        runtime.registerFunction(0x0025A6C0u, hook_setLanguage_25a6c0);
        runtime.registerFunction(0x0037B0B0u, hook_sceDbcCreateSocket_37b0b0);
        runtime.registerFunction(0x0037B1E0u, hook_sceDbcDeleteSocket_37b1e0);
        runtime.registerFunction(0x0037B2A8u, hook_sceDbcGetConnection_37b2a8);
        runtime.registerFunction(0x0037B3C0u, hook_sceDbcSendData_37b3c0);
        runtime.registerFunction(0x00292160u, hook_cop0CountReader<FUN_00292160_0x292160>);
        runtime.registerFunction(0x00326648u, hook_cop0CountReader<FUN_00326648_0x326648>);
        runtime.registerFunction(0x00366388u, hook_cop0CountReader<FUN_00366388_0x366388>);
        if (envU32("ZR_BINK", 1u) != 0u)
        {
            runtime.registerFunction(0x002915C0u, hook_radIoInit_2915c0);
            runtime.registerFunction(0x00291FD8u, hook_radIoOpen_291fd8);
            runtime.registerFunction(0x00292068u, hook_radIoRead_292068);
            runtime.registerFunction(0x00291990u, hook_radIoCancel_291990);
            runtime.registerFunction(0x00291B10u, hook_radIoClose_291b10);
            if (runtime.hasFunction(radio::kStubAddr) || !runtime.registerFunction(radio::kStubAddr, radIoCompletionStub))
                std::cerr << "[ZarathosRecomp][BINK] completion stub slot 0x" << std::hex << radio::kStubAddr << std::dec
                          << " unavailable - background reads will stall" << std::endl;
            runtime.registerFunction(0x001BC510u, hook_moviePlay_1bc510);
            runtime.registerFunction(0x00286C98u, hook_binkOpen_286c98);
            runtime.registerFunction(0x00287F68u, hook_binkCopyToBuffer_287f68);
            runtime.registerFunction(0x00289BF8u, hook_binkSetVolume_289bf8);
            runtime.registerFunction(0x00289460u, hook_binkClose_289460);
            ps2_host_sound::setMixer(envU32("ZR_MOVIE_SOUND", 1u) != 0u ? zrMovieMix : nullptr);
            if (envU32("ZR_BINK_DUMP_FRAME", 0u) != 0u)
            {
                runtime.registerFunction(0x002ED280u, hook_rasterUnlock_2ed280);
            }
        }
        runtime.registerFunction(0x00399F00u, hook_SleepThread_399f00);
        if (envU32("ZR_EXIT_DIAG", 0u) != 0u)
        {
            if (g_ps2DispatchValidator == nullptr)
                g_ps2DispatchValidator = &resumeValidator; // fills the dispatch ring (no resume ranges loaded => records only)
            runtime.registerFunction(0x0025BA10u, hook_exit_25ba10);
            runtime.registerFunction(0x00272750u, hook_threadEntry_272750);
            runtime.registerFunction(0x0038C3C8u, hook_fiprintf_38c3c8);
            startWatchdogOnce(&runtime); // boot-phase watchdog too (the first main tick used to be the only trigger)
            std::cout << "[ZarathosRecomp][HARNESS] ZR_EXIT_DIAG: exit()/thread-0x272750 hooks + boot watchdog armed" << std::endl;
        }
        runtime.registerFunction(0x00399FC0u, hook_EndOfHeap_399fc0);
        registerOrphanEntryThunks(runtime);
        zrSetNativeInflate(runtime, envU32("ZR_NATIVE_INFLATE", 1u) != 0u);
        ps2_host_presentation::setOverlay(envU32("ZR_LOAD_WHEEL", 1u) != 0u ? zrLoadingOverlay : nullptr);
#ifdef ZR_JUMPTABLE_FIXES
        registerJumpTableFixes(runtime);
#endif
        runtime.registerFunction(0x0039A6D8u, hook_sbrk_39a6d8);
    }
}

// Entry point 0x0025B718 matches SLUS_213.06 (NTSC-U v1.01); crc32=0 matches any build with that name/entry.
PS2_REGISTER_GAME_OVERRIDE("GhostRider_NTSC_U", "SLUS_213.06", 0x0025B718u, 0u, applyGhostRiderNtscUOverrides)
// Full-file CRC32 (computed by PS2Runtime::loadELF); do not reuse guest offsets on another revision.
PS2_REGISTER_GAME_OVERRIDE("GhostRider_NTSC_U_Wide", "SLUS_213.06", 0x0025B718u, 0xF943DBA7u, applyGhostRiderNtscUWidescreen)
