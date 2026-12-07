// Offline VU1 replay for the Ghost Rider port.
//
// Re-executes the microprogram calls captured with PS2X_VU1_DUMP (code, data memory and register
// state before and after every MSCAL/MSCNT) through the runtime's own VU1 interpreter, without the
// game. It times the interpreter and hashes everything a call produces (VU data memory, register
// state except the cycle counter, PATH1 packets), so an optimized interpreter can be checked to be
// bit-identical to the original one.
//
// usage: vu1replay <dump dir> [--count N] [--repeat R] [--hash out.txt] [--check]
//   --check   also compares every call with the recorded post-execution data/state
//   --hash    writes one line per call: index, data hash, state hash, packet hash, packet bytes
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

// Test harness only: reach PS2Memory's VU code pointer and generation without constructing the
// whole memory subsystem (the interpreter only reads those two fields and calls submitGifPacket).
#define _ALLOW_KEYWORD_MACROS
#define private public
#define protected public
#include "runtime/ps2_memory.h"
#undef private
#undef protected
#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"
#include "ps2_log.h"

namespace
{
    constexpr uint32_t kCodeSize = 0x4000u;
    constexpr uint32_t kDataSize = 0x4000u;

    uint64_t fnv1a(const void *data, size_t size, uint64_t hash = 1469598103934665603ull)
    {
        const auto *bytes = static_cast<const uint8_t *>(data);
        for (size_t i = 0; i < size; ++i)
        {
            hash ^= bytes[i];
            hash *= 1099511628211ull;
        }
        return hash;
    }

    uint64_t g_packetHash = 0;
    uint64_t g_packetBytes = 0;

    bool readFile(const std::filesystem::path &path, void *out, size_t size)
    {
        std::ifstream f(path, std::ios::binary);
        if (!f)
            return false;
        f.read(static_cast<char *>(out), static_cast<std::streamsize>(size));
        return f.gcount() == static_cast<std::streamsize>(size);
    }

    struct Dump
    {
        uint32_t meta[4]{};
        std::vector<uint8_t> code = std::vector<uint8_t>(kCodeSize);
        std::vector<uint8_t> pre = std::vector<uint8_t>(kDataSize);
        std::vector<uint8_t> post = std::vector<uint8_t>(kDataSize);
        VU1State preState{};
        VU1State postState{};
    };

    // Register state that a call produces, without the free-running cycle counter.
    uint64_t stateHash(const VU1State &state)
    {
        VU1State copy = state;
        copy.cycles = 0;
        return fnv1a(&copy, sizeof(copy));
    }
}

// --packets FILE: every PATH1 packet of the first pass, as records
// [u32 call index][u32 start pc (0xFFFFFFFF = MSCNT)][u32 size in bytes][packet bytes].
FILE *g_packetDump = nullptr;
uint32_t g_callIndex = 0;
uint32_t g_callPc = 0;

static void dumpPacket(const uint8_t *data, uint32_t sizeBytes)
{
    if (!g_packetDump)
        return;
    const uint32_t header[3] = {g_callIndex, g_callPc, sizeBytes};
    std::fwrite(header, sizeof(header), 1, g_packetDump);
    std::fwrite(data, 1, sizeBytes, g_packetDump);
}

// Sinks for PATH1 output (the real ones live in ps2_memory.cpp / gs_frontend.cpp).
void PS2Memory::submitGifPacket(GifPathId, const uint8_t *data, uint32_t sizeBytes, bool, bool)
{
    g_packetHash = fnv1a(data, sizeBytes, g_packetHash ^ sizeBytes);
    g_packetBytes += sizeBytes;
    dumpPacket(data, sizeBytes);
}

void GS::processGIFPacket(const uint8_t *data, uint32_t sizeBytes)
{
    g_packetHash = fnv1a(data, sizeBytes, g_packetHash ^ sizeBytes);
    g_packetBytes += sizeBytes;
    dumpPacket(data, sizeBytes);
}

void grportStartHostProfiler();

int main(int argc, char **argv)
{
    grportStartHostProfiler(); // PS2X_HOSTPROF=<s>: sample this process (HostProfiler.cpp)
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: vu1replay <dump dir> [--count N] [--repeat R] [--hash out.txt] [--check]\n");
        return 1;
    }
    const std::filesystem::path dir = argv[1];
    uint32_t maxCount = 0xFFFFFFFFu;
    int repeat = 1;
    const char *hashOut = nullptr;
    bool check = false;
    for (int i = 2; i < argc; ++i)
    {
        if (!std::strcmp(argv[i], "--count") && i + 1 < argc)
            maxCount = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 0));
        else if (!std::strcmp(argv[i], "--repeat") && i + 1 < argc)
            repeat = std::max(1, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--hash") && i + 1 < argc)
            hashOut = argv[++i];
        else if (!std::strcmp(argv[i], "--check"))
            check = true;
        else if (!std::strcmp(argv[i], "--packets") && i + 1 < argc)
            g_packetDump = std::fopen(argv[++i], "wb");
    }

    std::vector<Dump> dumps;
    for (uint32_t index = 0; index < maxCount; ++index)
    {
        char prefix[32];
        std::snprintf(prefix, sizeof(prefix), "vu1_%04u_", index);
        const auto name = [&](const char *tag)
        { return dir / (std::string(prefix) + tag + ".bin"); };
        Dump d;
        if (!readFile(name("meta"), d.meta, sizeof(d.meta)) ||
            !readFile(name("code"), d.code.data(), kCodeSize) ||
            !readFile(name("pre"), d.pre.data(), kDataSize) ||
            !readFile(name("post"), d.post.data(), kDataSize) ||
            !readFile(name("prestate"), &d.preState, sizeof(VU1State)) ||
            !readFile(name("poststate"), &d.postState, sizeof(VU1State)))
            break;
        dumps.push_back(std::move(d));
    }
    if (dumps.empty())
    {
        std::fprintf(stderr, "no dumps in %s\n", dir.string().c_str());
        return 1;
    }

    // Fake memory object: only m_vu1Code and m_vu1CodeGeneration are read by the interpreter.
    alignas(64) static uint8_t memoryStorage[sizeof(PS2Memory)]{};
    PS2Memory *memory = reinterpret_cast<PS2Memory *>(memoryStorage);
    alignas(64) static uint8_t gsStorage[sizeof(GS)]{};
    GS &gs = *reinterpret_cast<GS *>(gsStorage);

    std::vector<uint8_t> code(kCodeSize), data(kDataSize);
    memory->m_vu1Code = code.data();

    struct Result
    {
        uint64_t dataHash, stateHash, packetHash, packetBytes;
    };
    std::vector<Result> results(dumps.size());
    uint32_t dataMismatch = 0, stateMismatch = 0, mscnt = 0;
    double seconds = 0.0;
    uint64_t vuCycles = 0;

    for (int pass = 0; pass < repeat; ++pass)
    {
        VU1Interpreter vu(VU1Interpreter::Unit::VU1);
        uint64_t generation = 1;
        memory->m_vu1CodeGeneration.store(generation);
        bool haveCode = false;
        for (size_t i = 0; i < dumps.size(); ++i)
        {
            const Dump &d = dumps[i];
            if (!haveCode || std::memcmp(code.data(), d.code.data(), kCodeSize) != 0)
            {
                std::memcpy(code.data(), d.code.data(), kCodeSize);
                memory->m_vu1CodeGeneration.store(++generation);
                haveCode = true;
            }
            std::memcpy(data.data(), d.pre.data(), kDataSize);
            const uint64_t keepCycles = vu.state().cycles;
            vu.state() = d.preState;
            vu.state().cycles = keepCycles;
            g_packetHash = 1469598103934665603ull;
            g_packetBytes = 0;
            g_callIndex = static_cast<uint32_t>(i);
            g_callPc = d.meta[0];
            if (pass > 0 && g_packetDump)
            {
                std::fclose(g_packetDump); // only the first pass is recorded
                g_packetDump = nullptr;
            }

            const auto start = std::chrono::steady_clock::now();
            if (d.meta[0] != 0xFFFFFFFFu)
                vu.execute(code.data(), kCodeSize, data.data(), kDataSize, gs, memory,
                           d.meta[0], d.meta[1], d.meta[2], 65536);
            else
                vu.resume(code.data(), kCodeSize, data.data(), kDataSize, gs, memory,
                          d.meta[1], d.meta[2], 65536);
            seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            if (pass == 0)
                vuCycles += vu.state().cycles - keepCycles;

            if (pass == 0)
            {
                results[i] = {fnv1a(data.data(), kDataSize), stateHash(vu.state()), g_packetHash, g_packetBytes};
                if (d.meta[0] == 0xFFFFFFFFu)
                    ++mscnt;
                if (check)
                {
                    if (std::memcmp(data.data(), d.post.data(), kDataSize) != 0)
                        ++dataMismatch;
                    if (stateHash(vu.state()) != stateHash(d.postState))
                        ++stateMismatch;
                }
            }
        }
    }

    if (g_packetDump)
    {
        std::fclose(g_packetDump);
        g_packetDump = nullptr;
    }
    uint64_t total = 1469598103934665603ull, packetBytes = 0;
    for (const Result &r : results)
    {
        total = fnv1a(&r, sizeof(r), total);
        packetBytes += r.packetBytes;
    }
    std::printf("calls=%zu (mscnt=%u) repeat=%d time=%.3f s (%.1f us/call) packets=%llu bytes total=%016llx\n",
                dumps.size(), mscnt, repeat, seconds, seconds * 1e6 / (static_cast<double>(dumps.size()) * repeat),
                static_cast<unsigned long long>(packetBytes), static_cast<unsigned long long>(total));
    std::printf("VU1 cycles=%llu (%.1f per call), host time per VU1 cycle=%.1f ns\n",
                static_cast<unsigned long long>(vuCycles), static_cast<double>(vuCycles) / dumps.size(),
                seconds * 1e9 / (static_cast<double>(vuCycles) * repeat));
    if (check)
        std::printf("vs recorded post: data mismatches=%u state mismatches=%u\n", dataMismatch, stateMismatch);
    if (hashOut)
    {
        if (FILE *f = std::fopen(hashOut, "w"))
        {
            for (size_t i = 0; i < results.size(); ++i)
                std::fprintf(f, "%zu %016llx %016llx %016llx %llu\n", i,
                             static_cast<unsigned long long>(results[i].dataHash),
                             static_cast<unsigned long long>(results[i].stateHash),
                             static_cast<unsigned long long>(results[i].packetHash),
                             static_cast<unsigned long long>(results[i].packetBytes));
            std::fclose(f);
        }
    }
    return 0;
}
