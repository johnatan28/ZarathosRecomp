// Bancada das rotinas do jogo que o port troca por versoes nativas: roda a original (traduzida) e a nativa sobre os mesmos
// dados e compara a memoria. Nao precisa do disco. Uso: ZR_SELFTEST=<arquivo de casos> ZarathosRecomp.exe <ELF>
// Arquivo: por caso, u32 tamanho original, u32 comprimido, u32 quantidade de leituras, u32 tamanho de cada leitura, e os bytes comprimidos.
#include "ps2_runtime.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

void zrSetNativeInflate(PS2Runtime &runtime, bool on);

namespace
{
    constexpr uint32_t kReturn = 0x003A27D0u; // endereco de volta: nenhuma funcao do jogo comeca aqui
    constexpr uint32_t kAlloc = 0x003A27C0u, kFree = 0x003A27C8u;
    constexpr uint32_t kStream = 0x01000000u, kInput = 0x01001000u, kOutput = 0x01010000u, kHeap = 0x01C00000u, kStack = 0x01FF0000u;
    constexpr uint32_t kInputSize = 8192u, kOutputSize = kHeap - kOutput;
    uint32_t g_heap = kHeap;

    void alloc(uint8_t *, R5900Context *ctx, PS2Runtime *) // voidpf (*)(voidpf, uInt items, uInt size)
    {
        const uint32_t bytes = (getRegU32(ctx, 5) * getRegU32(ctx, 6) + 63u) & ~63u;
        setReturnU32(ctx, g_heap);
        g_heap += bytes;
        ctx->pc = getRegU32(ctx, 31);
    }
    void release(uint8_t *, R5900Context *ctx, PS2Runtime *) { ctx->pc = getRegU32(ctx, 31); }

    uint32_t call(PS2Runtime &runtime, uint8_t *rdram, uint32_t function, uint32_t a0, uint32_t a1, uint32_t a2)
    {
        R5900Context ctx{};
        SET_GPR_U32(&ctx, 4, a0);
        SET_GPR_U32(&ctx, 5, a1);
        SET_GPR_U32(&ctx, 6, a2);
        SET_GPR_U32(&ctx, 28, 0x005B7E70u);
        SET_GPR_U32(&ctx, 29, kStack);
        SET_GPR_U32(&ctx, 31, kReturn);
        ctx.pc = function;
        while (ctx.pc != kReturn)
            runtime.lookupFunction(ctx.pc)(rdram, &ctx, &runtime);
        return getRegU32(&ctx, 2);
    }

    template <class T>
    T load(const uint8_t *rdram, uint32_t address)
    {
        T v;
        std::memcpy(&v, rdram + address, sizeof(v));
        return v;
    }
    void store(uint8_t *rdram, uint32_t address, uint32_t v) { std::memcpy(rdram + address, &v, 4u); }

    struct Case
    {
        uint32_t size = 0u;
        std::vector<uint32_t> reads;
        std::vector<uint8_t> packed;
    };

    // Le como 0x26AE58 do jogo: entrada em blocos de ate 8 KB, saida do tamanho pedido. Guarda um resumo do estado a cada leitura.
    struct Run
    {
        std::vector<uint8_t> out;
        uint64_t states = 1469598103934665603ull;
        double seconds = 0.0;
        uint32_t last = 0u, calls = 0u;
    };
    Run inflateCase(PS2Runtime &runtime, uint8_t *rdram, const Case &c, bool hash)
    {
        Run r;
        g_heap = kHeap;
        std::memset(rdram + kHeap, 0, 0x10000u);
        std::memset(rdram + kStream, 0, 72u);
        store(rdram, kStream + 40u, kAlloc);
        store(rdram, kStream + 44u, kFree);
        r.last = call(runtime, rdram, 0x00279048u, kStream, 0x0059D818u, 72u); // inflateInit_(strm, "1.2.3", 72)
        size_t in = 0u;
        size_t next = 0u;
        const auto start = std::chrono::steady_clock::now();
        while (r.out.size() < c.size && r.last == 0u)
        {
            uint32_t want = std::min<uint32_t>(c.reads[next++ % c.reads.size()], static_cast<uint32_t>(c.size - r.out.size()));
            want = std::min(want, kOutputSize);
            store(rdram, kStream + 16u, kOutput);
            store(rdram, kStream + 20u, want);
            while (load<uint32_t>(rdram, kStream + 20u) != 0u && r.last == 0u)
            {
                if (load<uint32_t>(rdram, kStream + 4u) == 0u)
                {
                    const size_t n = std::min<size_t>(kInputSize, c.packed.size() - in);
                    if (n != 0u)
                        std::memcpy(rdram + kInput, c.packed.data() + in, n);
                    in += n;
                    store(rdram, kStream, kInput);
                    store(rdram, kStream + 4u, static_cast<uint32_t>(n));
                }
                r.last = call(runtime, rdram, 0x00277548u, kStream, 0u, 0u); // inflate(strm, Z_NO_FLUSH)
                ++r.calls;
                if (hash)
                    for (const auto &[base, bytes] : {std::pair{kStream, 72u}, std::pair{kHeap, 0x10000u}}) // z_stream, estado e janela
                        for (uint32_t i = 0u; i < bytes; i += 8u)
                            r.states = (r.states ^ load<uint64_t>(rdram, base + i)) * 1099511628211ull;
            }
            r.out.insert(r.out.end(), rdram + kOutput, rdram + load<uint32_t>(rdram, kStream + 16u));
        }
        r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        return r;
    }
}

int zrSelfTest(PS2Runtime &runtime, const std::string &file)
{
    std::ifstream in(file, std::ios::binary);
    const std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    size_t at = 0u;
    const auto word = [&]() -> uint32_t
    {
        uint32_t v = 0u;
        if (at + 4u <= bytes.size())
            std::memcpy(&v, bytes.data() + at, 4u);
        at += 4u;
        return v;
    };
    if (runtime.hasFunction(kAlloc) || runtime.hasFunction(kFree) || !runtime.registerFunction(kAlloc, alloc) || !runtime.registerFunction(kFree, release))
        return std::printf("[selftest] no free address for the allocator\n"), 2;
    uint8_t *rdram = runtime.memory().getRDRAM();
    int bad = 0, cases = 0;
    while (at + 12u < bytes.size())
    {
        Case c;
        c.size = word();
        const uint32_t packed = word(), reads = word();
        if (reads == 0u || at + static_cast<size_t>(reads) * 4u + packed > bytes.size())
            return std::printf("[selftest] broken case file\n"), 2;
        for (uint32_t i = 0u; i < reads; ++i)
            c.reads.push_back(word());
        c.packed.assign(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + packed));
        at += packed;

        Run result[2], timed[2];
        for (const int native : {0, 1})
        {
            zrSetNativeInflate(runtime, native != 0);
            result[native] = inflateCase(runtime, rdram, c, true);
            timed[native] = inflateCase(runtime, rdram, c, false);
        }
        const bool same = result[0].out == result[1].out && result[0].states == result[1].states && result[0].last == result[1].last &&
                          result[0].calls == result[1].calls;
        bad += !same;
        std::printf("[selftest] case %d: %u bytes, %u calls, end %d | game %.1f MB/s, native %.1f MB/s | %s\n", cases++,
                    static_cast<unsigned>(result[0].out.size()), result[0].calls, static_cast<int>(result[0].last),
                    result[0].out.size() / 1e6 / timed[0].seconds, result[1].out.size() / 1e6 / timed[1].seconds, same ? "identical" : "DIFFERENT");
    }
    std::printf("[selftest] %d cases, %d different\n", cases, bad);
    std::fflush(stdout);
    return bad != 0 || cases == 0;
}
