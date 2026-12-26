"""fix_jumptables.py [--check] - acha tabelas de desvio (switch do jogo) com destinos que o codigo gerado nao conhece e gera
copias corrigidas das rotinas.

O recompilador corta uma funcao no `jr $reg` quando nao percebe a tabela. O resto vira outra funcao, que so aceita entrada
pelo comeco: todo destino da tabela cai no primeiro caso, sem aviso (foi assim que formatar, salvar e carregar o memory card
viraram "consultar"). A copia ganha um rotulo por destino perdido e e registrada nesses enderecos; a original continua
valendo para os outros. O arquivo gerado e codigo do jogo: fica em generated_fixes/, fora do repositorio.

Custo: O(instrucoes do ELF + tamanho das rotinas afetadas).
"""
import argparse
import bisect
import collections
import glob
import os
import re
import struct
import sys

WS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(WS, "generated_fixes", "jumptable_fixes.inl")
GAME = WS
MAX_CASES = 600


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


class Elf:
    def __init__(self, path):
        b = open(path, "rb").read()
        at, n = struct.unpack_from("<I", b, 0x1C)[0], struct.unpack_from("<H", b, 0x2C)[0]
        self.b = b
        self.segs = [(va, off, size) for t, off, va, _, size, *_r in (struct.unpack_from("<8I", b, at + 32 * i) for i in range(n)) if t == 1]

    def word(self, a):
        for va, off, size in self.segs:
            if va <= a and a + 4 <= va + size:
                return struct.unpack_from("<I", self.b, off + a - va)[0]
        return None


class Generated:
    def __init__(self, folder):
        self.files = {}
        for f in glob.glob(os.path.join(glob.escape(folder), "*.cpp")):
            m = re.search(r"_0x([0-9a-f]+)\.cpp$", os.path.basename(f))
            if m:
                self.files[int(m[1], 16)] = f
        self.starts = sorted(self.files)
        self.cache = {}

    def owner(self, a):
        return self.starts[bisect.bisect_right(self.starts, a) - 1]

    def text(self, start):
        if start not in self.cache:
            self.cache[start] = open(self.files[start], encoding="utf-8", errors="replace").read().replace("\r\n", "\n")
        return self.cache[start]

    def enters(self, a):
        """O codigo gerado aceita entrada exatamente neste endereco?"""
        start = self.owner(a)
        return a == start or f"case 0x{a:x}u:" in self.text(start)


def tables(elf, gen):
    """(endereco do jr, tabela, casos) de cada `jr $reg` com o formato: sltiu limite; lui+addiu tabela; lw destino."""
    lo, hi = gen.starts[0], gen.starts[-1] + 0x4000
    for a in range(lo, hi, 4):
        w = elf.word(a)
        if w is None or w >> 26 or (w & 0x3F) != 8 or ((w >> 21) & 31) == 31:
            continue
        rs, n, adds, highs, off = (w >> 21) & 31, None, {}, {}, None
        for p in range(a - 4, max(lo, a - 100), -4):
            x = elf.word(p)
            op, r1, r2, imm = x >> 26, (x >> 21) & 31, (x >> 16) & 31, x & 0xFFFF
            if op == 0x23 and r2 == rs and off is None:
                off = s16(imm)
            elif op == 0x0B and n is None:
                n = imm
            elif op == 9:
                adds.setdefault(r2, (r1, s16(imm)))
            elif op == 0x0F:
                highs.setdefault(r2, imm << 16)
        if off is None:
            yield a, None, []
            continue
        bases = {highs[r1] + v + off for r1, v in adds.values() if r1 in highs} | {h + off for h in highs.values()}
        for base in sorted(bases):
            size = n
            if not size or size > MAX_CASES:  # limite conferido longe do jr: vale enquanto os destinos ficam por perto
                size = 0
                while size < MAX_CASES and (elf.word(base + 4 * size) or 1) % 4 == 0 and abs(elf.word(base + 4 * size) - a) < 0x3000:
                    size += 1
            cases = [elf.word(base + 4 * i) for i in range(size)]
            if cases and all(c is not None and c % 4 == 0 and lo <= c < hi for c in cases):
                yield a, base, cases
                break
        else:
            yield a, None, []


def patched(gen, start, targets):
    """Copia da rotina com uma entrada por destino; devolve (nome, codigo) ou None se ela nao foi traduzida (e nativa)."""
    text = gen.text(start)
    head = re.search(r"^void (\w+)\(uint8_t\s*\*\s*rdram, R5900Context\s*\*\s*ctx, PS2Runtime\s*\*\s*runtime\) \{\n", text, re.M)
    if not head or not all(re.search(rf"^    // 0x{t:x}: ", text, re.M) for t in targets):
        return None
    name, body = f"jumptable_{start:x}", text[head.end():]
    for t in targets:
        if f"\nlabel_{t:x}:" in body:
            continue
        spots = [m for m in re.finditer(rf"^    // 0x{t:x}: .*$", body, re.M) if "(Delay Slot)" not in m[0]]
        if len(spots) != 1:
            raise SystemExit(f"{t:x}: {len(spots)} pontos de entrada possiveis em {gen.files[start]}")
        at = spots[0].start()
        depth = body[:at].count("{") - body[:at].count("}")
        if depth != 0:
            raise SystemExit(f"{t:x}: ponto de entrada dentro de um bloco (nivel {depth})")
        body = body[:at] + f"label_{t:x}:\n" + body[at:]
    cases = "".join(f"        case 0x{t:x}u: goto label_{t:x};\n" for t in targets)
    if "    switch (ctx->pc) {\n" in body:
        body = body.replace("    switch (ctx->pc) {\n", "    switch (ctx->pc) {\n" + cases, 1)
    else:
        first = f"    ctx->pc = 0x{start:x}u;\n"
        if body.count(first) < 1:
            raise SystemExit(f"{start:x}: comeco da rotina nao reconhecido")
        body = body.replace(first, "    switch (ctx->pc) {\n" + cases + "        default: break;\n    }\n\n" + first, 1)
    return name, f"static void {name}(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {{\n{body.rstrip()}\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--generated", default=os.path.join(GAME, "generated"))
    ap.add_argument("--elf", default=os.path.join(GAME, "game", "SLUS_213.06"))
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--check", action="store_true", help="so mostra; nao grava")
    a = ap.parse_args()
    elf, gen = Elf(a.elf), Generated(a.generated)
    found, unknown, lost = 0, [], collections.defaultdict(set)
    for jr, base, cases in tables(elf, gen):
        if base is None:
            unknown.append(jr)
            continue
        found += 1
        miss = {c for c in cases if not gen.enters(c)}
        if miss:
            print(f"jr {jr:x} tabela {base:x}: {len(cases)} casos, {len(miss)} destinos perdidos de {len(set(cases))}")
        for c in miss:
            lost[gen.owner(c)].add(c)
    print(f"{found} tabelas conferidas; {len(unknown)} desvios sem tabela reconhecida: {[f'{u:x}' for u in unknown]}")
    parts, register, native = [], [], []
    for start, targets in sorted(lost.items()):
        r = patched(gen, start, sorted(targets))
        if r is None:
            native.append(f"{start:x}")
            continue
        parts.append(r[1])
        register += [f"    runtime.registerFunction(0x{t:08X}u, {r[0]});" for t in sorted(targets)]
    if native:
        print("sem conserto necessario (rotina substituida por codigo nativo):", native)
    print(f"{len(register)} entradas corrigidas em {len(parts)} rotinas")
    if a.check or not parts:
        return 0
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    text = ("// Written by tools/fix_jumptables.py from the generated sources. Game code: keep it out of the repository.\n"
            '#include "ps2_mmi_exact.h"\n#include "ps2_runtime.h"\n#include "ps2_runtime_macros.h"\n#include "ps2_stubs.h"\n'
            '#include "ps2_syscalls.h"\n#include <ps2_recompiled_functions.h>\n#include <ps2_recompiled_stubs.h>\n#include <stdexcept>\n\n'
            + "\n".join(parts) + "\nstatic void registerJumpTableFixes(PS2Runtime &runtime)\n{\n" + "\n".join(register) + "\n}\n")
    with open(a.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("gravado:", a.out, f"({len(text) // 1024} KB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
