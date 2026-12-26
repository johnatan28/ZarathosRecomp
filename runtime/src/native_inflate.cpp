// As tres rotinas do jogo em que passa quase todo o tempo de descompressao das cargas, em codigo nativo: inflate_fast e
// adler32 da zlib 1.2.3 (0x286270 e 0x285A50) e a copia de memoria (0x244950, usada no jogo inteiro).
// Trabalham sobre as mesmas estruturas na memoria do PS2 e as deixam exatamente como as originais (conferido por
// ZR_SELFTEST, ver selftest.cpp), entao o resto da zlib do jogo continua sendo o dele. ZR_NATIVE_INFLATE=0 desliga.
// Algoritmo: inffast.c da zlib 1.2.3, (C) 1995-2004 Mark Adler, licenca zlib.
#include "ps2_runtime.h"
#include "ps2_recompiled_functions.h"

#include <cstdint>
#include <cstring>

void zrSetNativeInflate(PS2Runtime &runtime, bool on);

namespace
{
    constexpr uint32_t kInflateFast = 0x00286270u, kAdler32 = 0x00285A50u, kCopy = 0x00244950u;
    // Campos de z_stream e inflate_state neste jogo (long de 64 bits).
    constexpr uint32_t kNextIn = 0u, kAvailIn = 4u, kNextOut = 16u, kAvailOut = 20u, kMsg = 32u, kState = 36u;
    constexpr uint32_t kMode = 0u, kWSize = 48u, kWHave = 52u, kWrite = 56u, kWindow = 60u, kHold = 64u, kBits = 72u, kLenCode = 88u,
                       kDistCode = 92u, kLenBits = 96u, kDistBits = 100u;
    constexpr uint32_t kModeType = 11u, kModeBad = 27u;
    constexpr uint32_t kMsgTooFar = 0x005A3F90u, kMsgDistance = 0x005A3FB0u, kMsgLength = 0x005A3FC8u;

    struct Code
    {
        uint8_t op, bits;
        uint16_t val;
    };
    static_assert(sizeof(Code) == 4u);

    // Ponteiro para `bytes` bytes da memoria principal, ou nulo se nao couberem nela.
    uint8_t *span(uint8_t *rdram, uint32_t address, uint64_t bytes)
    {
        const uint32_t physical = address & 0x1FFFFFFFu;
        return physical < PS2_RAM_SIZE && bytes <= PS2_RAM_SIZE - physical ? rdram + physical : nullptr;
    }
    template <class T>
    T load(const uint8_t *p)
    {
        T v;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    template <class T>
    void store(uint8_t *p, T v) { std::memcpy(p, &v, sizeof(v)); }

    void copyForward(uint8_t *&out, const uint8_t *from, uint32_t count)
    {
        if (static_cast<size_t>(out - from) >= count || from >= out)
        {
            std::memmove(out, from, count);
            out += count;
            return;
        }
        while (count-- != 0u) // trechos que se repetem: byte a byte, como a zlib
            *out++ = *from++;
    }

    // Verdadeiro se fez o trabalho; falso (sem mexer em nada) se algum endereco sai da memoria principal.
    bool inflateFast(uint8_t *rdram, uint32_t streamAddress, uint32_t start)
    {
        uint8_t *const strm = span(rdram, streamAddress, 72u);
        uint8_t *const state = strm ? span(rdram, load<uint32_t>(strm + kState), 0x2600u) : nullptr;
        if (!state)
            return false;
        const uint32_t nextIn = load<uint32_t>(strm + kNextIn), availIn = load<uint32_t>(strm + kAvailIn);
        const uint32_t nextOut = load<uint32_t>(strm + kNextOut), availOut = load<uint32_t>(strm + kAvailOut);
        const uint32_t wsize = load<uint32_t>(state + kWSize), whave = load<uint32_t>(state + kWHave), write = load<uint32_t>(state + kWrite);
        const uint32_t lenBits = load<uint32_t>(state + kLenBits), distBits = load<uint32_t>(state + kDistBits);
        if (availIn < 6u || availOut < 258u || start < availOut || lenBits > 15u || distBits > 15u)
            return false;
        const uint8_t *in = span(rdram, nextIn, availIn);
        const uint32_t beginAddress = nextOut - (start - availOut);
        uint8_t *const begin = span(rdram, beginAddress, start);
        // As tabelas ficam dentro do estado; 2048 entradas (ENOUGH) a contar do comeco de qualquer uma.
        const uint8_t *const lenCode = span(rdram, load<uint32_t>(state + kLenCode), 2048u * 4u);
        const uint8_t *const distCode = span(rdram, load<uint32_t>(state + kDistCode), 2048u * 4u);
        const uint8_t *const window = wsize != 0u ? span(rdram, load<uint32_t>(state + kWindow), wsize) : rdram;
        if (!in || !begin || !lenCode || !distCode || !window)
            return false;

        uint8_t *out = begin + (start - availOut);
        const uint8_t *const inFirst = in, *const inLast = in + (availIn - 5u);
        uint8_t *const outFirst = out, *const outEnd = out + (availOut - 257u);
        uint64_t hold = load<uint64_t>(state + kHold);
        uint32_t bits = load<uint32_t>(state + kBits);
        const uint32_t lenMask = (1u << lenBits) - 1u, distMask = (1u << distBits) - 1u;
        uint32_t mode = load<uint32_t>(state + kMode), message = 0u;
        const auto need = [&]() { hold += static_cast<uint64_t>(*in++) << bits; bits += 8u; };
        const auto drop = [&](uint32_t n) { hold >>= n; bits -= n; };

        do
        {
            if (bits < 15u)
            {
                need();
                need();
            }
            Code here = load<Code>(lenCode + (static_cast<uint32_t>(hold) & lenMask) * 4u);
            for (;;)
            {
                drop(here.bits);
                if (here.op == 0u || (here.op & 16u) != 0u || (here.op & 64u) != 0u)
                    break;
                here = load<Code>(lenCode + (here.val + (static_cast<uint32_t>(hold) & ((1u << here.op) - 1u))) * 4u); // segundo nivel
            }
            if (here.op == 0u)
            {
                *out++ = static_cast<uint8_t>(here.val);
                continue;
            }
            if ((here.op & 16u) == 0u)
            {
                if ((here.op & 32u) != 0u)
                    mode = kModeType; // fim do bloco
                else
                {
                    message = kMsgLength;
                    mode = kModeBad;
                }
                break;
            }
            uint32_t length = here.val;
            if (uint32_t extra = here.op & 15u; extra != 0u)
            {
                if (bits < extra)
                    need();
                length += static_cast<uint32_t>(hold) & ((1u << extra) - 1u);
                drop(extra);
            }
            if (bits < 15u)
            {
                need();
                need();
            }
            here = load<Code>(distCode + (static_cast<uint32_t>(hold) & distMask) * 4u);
            for (;;)
            {
                drop(here.bits);
                if ((here.op & 16u) != 0u || (here.op & 64u) != 0u)
                    break;
                here = load<Code>(distCode + (here.val + (static_cast<uint32_t>(hold) & ((1u << here.op) - 1u))) * 4u);
            }
            if ((here.op & 16u) == 0u)
            {
                message = kMsgDistance;
                mode = kModeBad;
                break;
            }
            uint32_t distance = here.val;
            const uint32_t extra = here.op & 15u;
            if (bits < extra)
            {
                need();
                if (bits < extra)
                    need();
            }
            distance += static_cast<uint32_t>(hold) & ((1u << extra) - 1u);
            drop(extra);
            const uint32_t have = static_cast<uint32_t>(out - begin); // ja escrito nesta saida
            if (distance > have)
            {
                uint32_t back = distance - have; // o que esta na janela
                if (back > whave)
                {
                    message = kMsgTooFar;
                    mode = kModeBad;
                    break;
                }
                // A janela e circular: o mais novo termina em `write` (0 = ainda nao deu a volta).
                if (write != 0u && write < back)
                {
                    const uint32_t tail = back - write; // no fim dela
                    const uint8_t *from = window + wsize - tail;
                    if (tail < length)
                    {
                        length -= tail;
                        std::memcpy(out, from, tail);
                        out += tail;
                        back = write;
                        from = window;
                        if (back < length)
                        {
                            length -= back;
                            std::memcpy(out, from, back);
                            out += back;
                            copyForward(out, out - distance, length);
                        }
                        else
                        {
                            std::memcpy(out, from, length);
                            out += length;
                        }
                    }
                    else
                    {
                        std::memcpy(out, from, length);
                        out += length;
                    }
                }
                else
                {
                    const uint8_t *from = window + (write == 0u ? wsize : write) - back;
                    if (back < length)
                    {
                        length -= back;
                        std::memcpy(out, from, back);
                        out += back;
                        copyForward(out, out - distance, length);
                    }
                    else
                    {
                        std::memcpy(out, from, length);
                        out += length;
                    }
                }
            }
            else
                copyForward(out, out - distance, length);
        } while (in < inLast && out < outEnd);

        const uint32_t unused = bits >> 3; // devolve os bytes que sobraram inteiros
        in -= unused;
        bits -= unused << 3;
        hold &= (uint64_t{1} << bits) - 1u;
        const uint32_t usedIn = static_cast<uint32_t>(in - inFirst), made = static_cast<uint32_t>(out - outFirst);
        store<uint32_t>(strm + kNextIn, nextIn + usedIn);
        store<uint32_t>(strm + kAvailIn, availIn - usedIn);
        store<uint32_t>(strm + kNextOut, nextOut + made);
        store<uint32_t>(strm + kAvailOut, availOut - made);
        if (message != 0u)
            store<uint32_t>(strm + kMsg, message);
        store<uint32_t>(state + kMode, mode);
        store<uint64_t>(state + kHold, hold);
        store<uint32_t>(state + kBits, bits);
        return true;
    }

    void hook_inflateFast(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (!inflateFast(rdram, getRegU32(ctx, 4), getRegU32(ctx, 5)))
        {
            FUN_00286270_0x286270(rdram, ctx, runtime);
            return;
        }
        ctx->pc = getRegU32(ctx, 31);
    }

    // uLong adler32(uLong adler, const Bytef *buf, uInt len), long de 64 bits.
    void hook_adler32(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t address = getRegU32(ctx, 5);
        uint32_t left = getRegU32(ctx, 6);
        const uint8_t *p = address != 0u ? span(rdram, address, left) : nullptr;
        uint32_t low = getRegU32(ctx, 4) & 0xFFFFu, high = getRegU32(ctx, 4) >> 16;
        constexpr uint32_t kBase = 65521u, kRun = 5552u; // o maior trecho sem estourar 32 bits
        if (p == nullptr || low >= kBase || high >= kBase)
        {
            FUN_00285a50_0x285a50(rdram, ctx, runtime);
            return;
        }
        while (left != 0u)
        {
            uint32_t n = left < kRun ? left : kRun;
            left -= n;
            for (; n >= 8u; n -= 8u, p += 8)
            {
                high += low * 8u + p[0] * 8u + p[1] * 7u + p[2] * 6u + p[3] * 5u + p[4] * 4u + p[5] * 3u + p[6] * 2u + p[7];
                low += static_cast<uint32_t>(p[0]) + p[1] + p[2] + p[3] + p[4] + p[5] + p[6] + p[7];
            }
            for (; n != 0u; --n)
                high += low += *p++;
            low %= kBase;
            high %= kBase;
        }
        ctx->r[2] = _mm_set_epi64x(0, static_cast<int64_t>((static_cast<uint64_t>(high) << 16) | low));
        ctx->pc = getRegU32(ctx, 31);
    }

    // void *copia(void *para, const void *de, uint32_t bytes): sempre do comeco para o fim.
    void hook_copy(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t to = getRegU32(ctx, 4), from = getRegU32(ctx, 5), bytes = getRegU32(ctx, 6);
        uint8_t *const out = span(rdram, to, bytes);
        const uint8_t *const in = span(rdram, from, bytes);
        if (out == nullptr || in == nullptr || (out > in && out < in + bytes)) // fora da memoria principal, ou repetindo o proprio comeco
        {
            FUN_00244950_0x244950(rdram, ctx, runtime);
            return;
        }
        std::memmove(out, in, bytes);
        ctx->r[2] = ctx->r[4];
        ctx->pc = getRegU32(ctx, 31);
    }
}

void zrSetNativeInflate(PS2Runtime &runtime, bool on)
{
    runtime.registerFunction(kInflateFast, on ? hook_inflateFast : FUN_00286270_0x286270);
    runtime.registerFunction(kAdler32, on ? hook_adler32 : FUN_00285a50_0x285a50);
    runtime.registerFunction(kCopy, on ? hook_copy : FUN_00244950_0x244950);
}
