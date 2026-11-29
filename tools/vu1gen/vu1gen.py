"""VU1 block compiler, code generator (v1).

Reads the block recordings exported by the VU1 interpreter (VU1_RECORD / VU1_RECORD_OUT): for each
(block, entry pipeline signature) variant, the pairs with their static decode, the recorded timing
events (pair issue cycles, queued values, commits with the lanes that actually land) and the exit
pipeline state. Emits C++ where all timing is fixed: the pairs run in order, the commits are plain
assignments at their recorded cycle, and the values that are still pending at the exit are handed
over in the canonical PipeState order.

v1 executes each instruction through the interpreter's own execUpper/execLower in "capture" mode
(queued values land in capture slots instead of the pipeline queues), so the semantics are the
interpreter's by construction; only the scheduling is compiled.

usage: python vu1gen.py <recordings.txt> <out.inl>
"""
import sys
from collections import defaultdict

FLAG, FDIV, EFU, STORE, VF, VI, ACC = range(7)
stats = defaultdict(int)  # emitted lower instructions: inline ('spec') / through execLower ('generic')
LANES = [8, 4, 2, 1]  # x y z w -> lane bit


class Pair:
    def __init__(self, f):
        (self.pc, lower, upper, self.iBit, self.eBit, self.dBit, self.tBit, self.shadow, self.suppressed,
         self.uReg, self.uLanes, self.lReg, self.lLanes, self.acc, self.vi, self.delays, self.branch,
         self.uLatency, self.lLatency, self.viLatency) = f
        self.lower = lower
        self.upper = upper


class Variant:
    pass


def parse(path):
    variants = []
    v = None
    for raw in open(path):
        parts = raw.split()
        if not parts:
            continue
        tag = parts[0]
        if tag == 'V':
            v = Variant()
            v.key = int(parts[1], 16)
            v.codeHash = int(parts[2], 16)
            v.pc = int(parts[3])
            v.endCycle = int(parts[4])
            v.reason = int(parts[5])
            v.entryEfu = int(parts[6])
            v.exitEfu = int(parts[7])
            v.entryBackup = int(parts[8])
            v.exitBackup = int(parts[9])
            v.seen = int(parts[10])
            v.entry, v.entryReady, v.pairs, v.events, v.exit, v.exitReady = [], [], [], [], [], []
        elif tag == 'EI':
            v.entry.append((int(parts[1]), int(parts[2]), int(parts[3]), int(parts[4]), int(parts[5]), int(parts[6]), int(parts[7], 16)))
        elif tag == 'ER':
            v.entryReady.append(int(parts[1], 16))
        elif tag == 'P':
            f = [int(parts[1]), int(parts[2], 16), int(parts[3], 16)] + [int(x) for x in parts[4:]]
            v.pairs.append(Pair(f))
        elif tag == 'E':
            v.events.append((int(parts[1]), int(parts[2]), int(parts[3]), int(parts[4]), int(parts[5], 16), int(parts[6]), int(parts[7]), int(parts[8])))
        elif tag == 'XI':
            v.exit.append((int(parts[1]), int(parts[2]), int(parts[3]), int(parts[4]), int(parts[5]), int(parts[6]), int(parts[7], 16)))
        elif tag == 'XR':
            v.exitReady.append(int(parts[1], 16))
        elif tag == 'END':
            variants.append(v)
            v = None
    return variants



KINDS = {'none': 0, 'add': 1, 'sub': 2, 'muladd': 3, 'mulsub': 4, 'mul': 5, 'opmulsub': 6, 'opmul': 7}
SRCS = {'bc': 0, 'vt': 1, 'q': 2, 'i': 3, 'cross': 4}


def decode_upper(upper):
    """FMAC plan of an upper instruction (same mapping as VU1Interpreter::decodeFmacPlan).
    Returns {'kind': 'nop'} for the upper NOP, a plan dict for FMAC ops, None for anything else."""
    op = upper & 0x3F
    dest = (upper >> 21) & 0xF
    ft = (upper >> 16) & 0x1F
    fs = (upper >> 11) & 0x1F
    special = op >= 0x3C
    sel = ((upper & 3) | ((upper >> 4) & 0x7C)) if special else op
    if special and sel in (0x2F, 0x30):
        return {'kind': 'nop', 'dest': 0}
    if sel <= 0x03:
        kind, src = 'add', 'bc'
    elif sel <= 0x07:
        kind, src = 'sub', 'bc'
    elif sel <= 0x0B:
        kind, src = 'muladd', 'bc'
    elif sel <= 0x0F:
        kind, src = 'mulsub', 'bc'
    elif 0x18 <= sel <= 0x1B:
        kind, src = 'mul', 'bc'
    else:
        table = {0x1C: ('mul', 'q'), 0x1E: ('mul', 'i'), 0x20: ('add', 'q'), 0x21: ('muladd', 'q'), 0x22: ('add', 'i'),
                 0x23: ('muladd', 'i'), 0x24: ('sub', 'q'), 0x25: ('mulsub', 'q'), 0x26: ('sub', 'i'), 0x27: ('mulsub', 'i'),
                 0x28: ('add', 'vt'), 0x29: ('muladd', 'vt'), 0x2A: ('mul', 'vt'), 0x2C: ('sub', 'vt'), 0x2D: ('mulsub', 'vt'),
                 0x2E: ('opmul' if special else 'opmulsub', 'cross')}
        if sel not in table:
            return None
        kind, src = table[sel]
    return {'kind': kind, 'kindId': KINDS[kind], 'srcId': SRCS[src], 'bc': sel & 3, 'fs': fs, 'ft': ft,
            'dest': dest, 'acc': special}


def local_name(tag):
    return f't{tag}'


def _sext(value, bits):
    value &= (1 << bits) - 1
    return value - (1 << bits) if value & (1 << (bits - 1)) else value


def specialize_lower(w, vf, vi, st, fd=None):
    """Inline C++ for a lower instruction, with the same operations as VU1Interpreter::execLower
    in capture mode. vf / vi / st: locals receiving the VF result (lanes merged over the current
    register), the VI result and the queued store (None when the recording has no such event,
    i.e. the interpreter would not produce one). Returns a list of lines, or None when the
    instruction is not handled here (the caller falls back to execLower)."""
    op = (w >> 25) & 0x7F
    dest = (w >> 21) & 0xF
    ft = (w >> 16) & 0x1F
    fs = (w >> 11) & 0x1F
    vit = (w >> 16) & 0xF
    vis = (w >> 11) & 0xF
    vid = (w >> 6) & 0xF
    imm11 = _sext(w, 11)
    lines = []
    L = lines.append

    def addr_imm(base):
        return (f'const uint32_t a = (static_cast<uint32_t>(static_cast<int32_t>(s.vi[{base}] + ({imm11}))) * 16u) '
                f'& (memSize - 1u);')

    def addr_u16(expr):
        return f'const uint32_t a = (static_cast<uint32_t>(static_cast<uint16_t>({expr})) * 16u) & (memSize - 1u);'

    def load_into(reg):
        if vf is None:
            return
        if dest == 15:
            L(f'if (a + 16u <= memSize) std::memcpy({vf}, mem + a, 16); else std::memcpy({vf}, s.vf[{reg}], 16);')
        else:
            L(f'genStore({vf}, a + 16u <= memSize ? genBlend<{dest}u>(genLoad(s.vf[{reg}]), genLoad(mem + a)) : genLoad(s.vf[{reg}]));')

    def store_from(words_expr):
        if st is None:
            return
        L(f'if (a + 16u <= memSize) {{ {st}.valid = true; {st}.readyCycle = vu.m_cycle + 1u; {st}.address = a; '
          f'{st}.laneMask = {dest}u; {words_expr} }}')

    vf_words = f'std::memcpy({st}.words.data(), s.vf[{fs}], 16);' if st else ''

    def branch(cond):
        L(f'if ({cond}) {{ s.branchPending = true; '
          f's.branchTarget = (s.pc + 8u + static_cast<uint32_t>({imm11} * 8)) & vu.microAddressMask(); s.branchDelay = 1; }}')

    if op == 0x00:  # LQ
        L(addr_imm(vis))
        load_into(ft)
    elif op == 0x01:  # SQ
        L(addr_imm(vit))
        store_from(vf_words)
    elif op == 0x04:  # ILW
        comp = 0 if dest & 8 else 1 if dest & 4 else 2 if dest & 2 else 3
        L(addr_imm(vis))
        if vi is not None:
            L(f'{vi} = s.vi[{vit}];')
            L(f'if (a + 16u <= memSize) {{ uint32_t v; std::memcpy(&v, mem + a + {comp * 4}u, 4); '
              f'{vi} = static_cast<int32_t>(static_cast<int16_t>(v & 0xFFFFu)); }}')
    elif op == 0x05:  # ISW
        L(addr_imm(vis))
        if st is not None:
            L(f'const uint32_t val = static_cast<uint32_t>(static_cast<uint16_t>(s.vi[{vit}] & 0xFFFF));')
        store_from(f'{st}.words = {{val, val, val, val}};' if st else '')
    elif op in (0x08, 0x09):  # IADDIU / ISUBIU
        imm15 = (w & 0x7FF) | ((w >> 10) & 0x7800)
        if vi is not None:
            sign = '+' if op == 0x08 else '-'
            L(f'{vi} = static_cast<int16_t>(s.vi[{vis}] {sign} {imm15});')
    elif op == 0x12:  # FCAND
        if vi is not None:
            L(f'{vi} = ((s.clip & 0x{w & 0xFFFFFF:06x}u) != 0u) ? 1 : 0;')
    elif op == 0x10:  # FCEQ
        if vi is not None:
            L(f'{vi} = ((s.clip & 0xFFFFFFu) == 0x{w & 0xFFFFFF:06x}u) ? 1 : 0;')
    elif op == 0x13:  # FCOR
        if vi is not None:
            L(f'{vi} = ((s.clip | 0x{w & 0xFFFFFF:06x}u) == 0xFFFFFFu) ? 1 : 0;')
    elif op == 0x1A:  # FMAND
        if vi is not None:
            L(f'{vi} = static_cast<int32_t>(s.mac & static_cast<uint32_t>(static_cast<uint16_t>(s.vi[{vis}])));')
    elif op == 0x20:  # B
        branch('true')
    elif op == 0x24:  # JR: target from VI (read like a branch operand)
        L(f'{{ s.branchPending = true; s.branchTarget = (static_cast<uint32_t>(static_cast<uint16_t>(vu.readBranchVi({vis}))) * 8u) '
          f'& vu.microAddressMask(); s.branchDelay = 1; }}')
    elif op == 0x1C:  # FCGET
        if vi is not None:
            L(f'{vi} = static_cast<int32_t>(s.clip & 0x0FFFu);')
    elif op == 0x28:  # IBEQ
        branch(f'static_cast<int16_t>(vu.readBranchVi({vis})) == static_cast<int16_t>(vu.readBranchVi({vit}))')
    elif op == 0x29:  # IBNE
        branch(f'static_cast<int16_t>(vu.readBranchVi({vis})) != static_cast<int16_t>(vu.readBranchVi({vit}))')
    elif op == 0x2C:  # IBLTZ
        branch(f'static_cast<int16_t>(vu.readBranchVi({vis})) < 0')
    elif op == 0x2D:  # IBGTZ
        branch(f'static_cast<int16_t>(vu.readBranchVi({vis})) > 0')
    elif op == 0x2E:  # IBLEZ
        branch(f'static_cast<int16_t>(vu.readBranchVi({vis})) <= 0')
    elif op == 0x2F:  # IBGEZ
        branch(f'static_cast<int16_t>(vu.readBranchVi({vis})) >= 0')
    elif op == 0x40:
        funct = w & 0x3F
        if funct in (0x30, 0x31):  # IADD / ISUB
            if vi is not None:
                sign = '+' if funct == 0x30 else '-'
                L(f'{vi} = static_cast<int16_t>(s.vi[{vis}] {sign} s.vi[{vit}]);')
        elif funct == 0x32:  # IADDI
            if vi is not None:
                L(f'{vi} = static_cast<int16_t>(s.vi[{vis}] + ({_sext(w >> 6, 5)}));')
        elif funct == 0x34:  # IAND
            if vi is not None:
                L(f'{vi} = s.vi[{vis}] & s.vi[{vit}];')
        elif funct == 0x35:  # IOR
            if vi is not None:
                L(f'{vi} = s.vi[{vis}] | s.vi[{vit}];')
        elif funct >= 0x3C:
            funct2 = (w & 3) | ((w >> 4) & 0x7C)
            if funct2 == 0x30:  # MOVE
                if vf is not None:
                    L(f'genStore({vf}, genBlend<{dest}u>(genLoad(s.vf[{ft}]), genLoad(s.vf[{fs}])));')
            elif funct2 == 0x31:  # MR32
                if vf is not None:
                    L(f'{{ const __m128 v = genLoad(s.vf[{fs}]); '
                      f'genStore({vf}, genBlend<{dest}u>(genLoad(s.vf[{ft}]), _mm_shuffle_ps(v, v, _MM_SHUFFLE(0, 3, 2, 1)))); }}')
            elif funct2 == 0x34:  # LQI
                L(addr_u16(f's.vi[{vis}]'))
                load_into(ft)
                if vi is not None and vis != 0:
                    L(f'{vi} = static_cast<int16_t>(s.vi[{vis}] + 1);')
            elif funct2 == 0x35:  # SQI
                L(addr_u16(f's.vi[{vit}]'))
                store_from(vf_words)
                if vi is not None and vit != 0:
                    L(f'{vi} = static_cast<int16_t>(s.vi[{vit}] + 1);')
            elif funct2 == 0x38:  # DIV: Q = fs.fsf / ft.ftf through the FDIV pipeline (latency 7)
                if fd is None:
                    return None
                fsf = (w >> 21) & 3
                ftf = (w >> 23) & 3
                L(f'const float num = vu.normalizeOperand(s.vf[{fs}][{fsf}]); const float den = vu.normalizeOperand(s.vf[{ft}][{ftf}]);')
                L('uint32_t di = 0u; float res;')
                L('if (den == 0.0f) { di = num == 0.0f ? 0x10u : 0x20u; res = std::signbit(num) != std::signbit(den) ? '
                  '-std::numeric_limits<float>::max() : std::numeric_limits<float>::max(); } else { res = num / den; }')
                L('uint32_t ignored = 0u; res = vu.normalizeResult(res, ignored); ignored = 0u; res = vu.normalizeResult(res, ignored);')
                L(f'{fd} = {{}}; {fd}.valid = true; {fd}.readyCycle = vu.m_cycle + 7u; {fd}.value = res; {fd}.statusDi = di & 0x30u;')
            elif funct2 == 0x39:  # SQRT: Q = sqrt(|ft.ftf|) (latency 7)
                if fd is None:
                    return None
                ftf = (w >> 23) & 3
                L(f'const float val = vu.normalizeOperand(s.vf[{ft}][{ftf}]); float res = std::sqrt(std::fabs(val));')
                L('uint32_t ignored = 0u; res = vu.normalizeResult(res, ignored);')
                L(f'{fd} = {{}}; {fd}.valid = true; {fd}.readyCycle = vu.m_cycle + 7u; {fd}.value = res; '
                  f'{fd}.statusDi = (val < 0.0f ? 0x10u : 0u) & 0x30u;')
            elif funct2 == 0x3A:  # RSQRT: Q = fs.fsf / sqrt(|ft.ftf|) (latency 13)
                if fd is None:
                    return None
                fsf = (w >> 21) & 3
                ftf = (w >> 23) & 3
                L(f'const float num = vu.normalizeOperand(s.vf[{fs}][{fsf}]); const float rad = vu.normalizeOperand(s.vf[{ft}][{ftf}]);')
                L('const float den = std::sqrt(std::fabs(rad)); uint32_t di = rad < 0.0f ? 0x10u : 0u; float res;')
                L('if (den != 0.0f) { res = num / den; } else { di = num == 0.0f ? 0x10u : 0x20u; '
                  'res = std::signbit(num) ? -std::numeric_limits<float>::max() : std::numeric_limits<float>::max(); }')
                L('uint32_t ignored = 0u; res = vu.normalizeResult(res, ignored); ignored = 0u; res = vu.normalizeResult(res, ignored);')
                L(f'{fd} = {{}}; {fd}.valid = true; {fd}.readyCycle = vu.m_cycle + 13u; {fd}.value = res; {fd}.statusDi = di & 0x30u;')
            elif funct2 == 0x3B:  # WAITQ: no effect in execLower (the stall is in the recorded timing)
                pass
            elif funct2 == 0x3C:  # MTIR
                if vi is not None:
                    comp = (w >> 21) & 3
                    L(f'{{ uint32_t bits; std::memcpy(&bits, &s.vf[{fs}][{comp}], 4); {vi} = static_cast<int32_t>(static_cast<int16_t>(bits & 0xFFFFu)); }}')
            elif funct2 == 0x3E:  # ILWR
                comp = 0 if dest & 8 else 1 if dest & 4 else 2 if dest & 2 else 3
                if vi is not None:
                    L(addr_u16(f's.vi[{vis}]'))
                    L(f'{vi} = s.vi[{vit}];')
                    L(f'if (a + 16u <= memSize) {{ uint32_t v; std::memcpy(&v, mem + a + {comp * 4}u, 4); '
                      f'{vi} = static_cast<int32_t>(static_cast<int16_t>(v & 0xFFFFu)); }}')
            elif funct2 in (0x68, 0x69):  # XTOP / XITOP
                if vi is not None:
                    L(f'{vi} = static_cast<int32_t>(s.{"top" if funct2 == 0x68 else "itop"} & 0x3FFu);')
            elif funct2 in (0x36, 0x37):  # LQD / SQD
                base = vis if funct2 == 0x36 else vit
                L(f'const int32_t nv = {"static_cast<int16_t>(s.vi[%d] - 1)" % base if base != 0 else "s.vi[0]"};')
                L(addr_u16('nv'))
                if funct2 == 0x36:
                    load_into(ft)
                else:
                    store_from(vf_words)
                if vi is not None and base != 0:
                    L(f'{vi} = nv;')
            else:
                return None
        else:
            return None
    else:
        return None
    return ['{ ' + ' '.join(lines) + ' }'] if lines else []


def specialize_upper(w, vf, flag):
    """Inline C++ for the non-FMAC upper instructions execUpper would run (MAX/MINI family,
    ITOF/FTOI, ABS, CLIP), with the same operations. vf: local receiving the VF result (lanes
    merged over the current register); flag: local receiving CLIP's flag entry. Returns
    (lines, vf register written, writes a flag entry) or None."""
    op = w & 0x3F
    dest = (w >> 21) & 0xF
    ft = (w >> 16) & 0x1F
    fs = (w >> 11) & 0x1F
    fd = (w >> 6) & 0x1F
    special = op >= 0x3C
    sel = ((w & 3) | ((w >> 4) & 0x7C)) if special else op
    lines = []
    L = lines.append
    import os
    allowed = os.environ.get('VU1GEN_UPPERS', 'max,itof,ftoi,abs,clip').split(',')
    kind = ('max' if (not special and (0x10 <= op <= 0x17 or op in (0x1D, 0x1F, 0x2B, 0x2F))) else
            'itof' if special and 0x10 <= sel <= 0x13 else 'ftoi' if special and 0x14 <= sel <= 0x17 else
            'abs' if special and sel == 0x1D else 'clip' if special and sel == 0x1F else None)
    if kind not in allowed:
        return None

    def merge(reg, expr_r):
        if vf is None:
            return
        L(f'genStore({vf}, genBlend<{dest}u>(genLoad(s.vf[{reg}]), {expr_r}));')

    if not special and (0x10 <= op <= 0x17 or op in (0x1D, 0x1F, 0x2B, 0x2F)):
        is_max = 0x10 <= op <= 0x13 or op in (0x1D, 0x2B)
        if op <= 0x17:
            b = f'_mm_set1_ps(vu.normalizeOperand(s.vf[{ft}][{op & 3}]))'
        elif op in (0x1D, 0x1F):
            b = '_mm_set1_ps(vu.normalizeOperand(s.i))'
        else:
            b = f'vuNormalize4(_mm_loadu_ps(s.vf[{ft}]))'
        fn = '_mm_max_ps' if is_max else '_mm_min_ps'  # (a > b) ? a : b / (a < b) ? a : b per lane
        merge(fd, f'{fn}(vuNormalize4(_mm_loadu_ps(s.vf[{fs}])), {b})')
        return lines, fd, False
    if special and 0x10 <= sel <= 0x13:  # ITOF0/4/12/15 (raw integer bits, current rounding mode)
        scale = {0x10: None, 0x11: '16.0f', 0x12: '4096.0f', 0x13: '32768.0f'}[sel]
        conv = f'_mm_cvtepi32_ps(_mm_loadu_si128(reinterpret_cast<const __m128i *>(s.vf[{fs}])))'
        if scale:
            conv = f'_mm_div_ps({conv}, _mm_set1_ps({scale}))'
        merge(ft, conv)
        return lines, ft, False
    if special and 0x14 <= sel <= 0x17:  # FTOI0/4/12/15
        scale = {0x14: '1.0f', 0x15: '16.0f', 0x16: '4096.0f', 0x17: '32768.0f'}[sel]
        if vf is not None:
            L(f'genStore({vf}, genBlend<{dest}u>(genLoad(s.vf[{ft}]), '
              f'_mm_castsi128_ps(genFtoi4(vuNormalize4(genLoad(s.vf[{fs}])), {scale}))));')
        return lines, ft, False
    if special and sel == 0x1D:  # ABS
        merge(ft, f'_mm_andnot_ps(_mm_set1_ps(-0.0f), vuNormalize4(_mm_loadu_ps(s.vf[{fs}])))')
        return lines, ft, False
    if special and sel == 0x1F:  # CLIP
        if flag is None:
            return None
        L(f'{{ uint32_t wBits; std::memcpy(&wBits, &s.vf[{ft}][3], 4);')
        L('  const int32_t limit = (wBits & 0x7F800000u) != 0u ? static_cast<int32_t>(wBits & 0x7FFFFFFFu) : 0x007FFFFF;')
        L('  uint32_t f = 0u;')
        for c, bit in ((0, 0x01), (1, 0x04), (2, 0x10)):
            L(f'  if (genClipExceeds(s.vf[{fs}][{c}], 0x00000000u, limit)) f |= 0x{bit:02x}u;')
            L(f'  if (genClipExceeds(s.vf[{fs}][{c}], 0x80000000u, limit)) f |= 0x{bit << 1:02x}u;')
        L('  vu.m_workingClip = ((vu.m_workingClip << 6) | (f & 0x3Fu)) & 0xFFFFFFu;')
        L(f'  {flag} = {{}}; {flag}.valid = true; {flag}.issueCycle = vu.m_cycle; '
          f'{flag}.readyCycle = vu.m_cycle + VU1Interpreter::kFmacLatency; {flag}.clip = vu.m_workingClip; {flag}.writesClip = true; }}')
        return lines, 0, True
    return None


def expected_lower_results(w):
    """(VF register written, VI register written, queues a store, writes Q through the FDIV
    slot) for the instructions specialize_lower handles, or None. Register 0 means none (writes
    to VF0/VI0 are dropped)."""
    op = (w >> 25) & 0x7F
    ft = (w >> 16) & 0x1F
    vit = (w >> 16) & 0xF
    vis = (w >> 11) & 0xF
    vid = (w >> 6) & 0xF
    if op == 0x00:
        return (ft, 0, False, False)
    if op in (0x01, 0x05):
        return (0, 0, True, False)
    if op in (0x04, 0x08, 0x09, 0x1A, 0x1C):
        return (0, vit, False, False)
    if op in (0x10, 0x12, 0x13):
        return (0, 1, False, False)
    if op in (0x20, 0x24, 0x28, 0x29, 0x2C, 0x2D, 0x2E, 0x2F):
        return (0, 0, False, False)
    if op == 0x40:
        funct = w & 0x3F
        if funct in (0x30, 0x31, 0x34, 0x35):
            return (0, vid, False, False)
        if funct == 0x32:
            return (0, vit, False, False)
        if funct >= 0x3C:
            funct2 = (w & 3) | ((w >> 4) & 0x7C)
            if funct2 in (0x30, 0x31):
                return (ft, 0, False, False)
            if funct2 in (0x34, 0x36):
                return (ft, vis, False, False)
            if funct2 in (0x35, 0x37):
                return (0, vit, True, False)
            if funct2 in (0x38, 0x39, 0x3A):  # DIV / SQRT / RSQRT
                return (0, 0, False, True)
            if funct2 == 0x3B:
                return (0, 0, False, False)
            if funct2 in (0x3C, 0x3E, 0x68, 0x69):
                return (0, vit, False, False)
    return None


def gen_variant(v, out):
    """Emit one compiled block. Locals: t<tag> holds a value produced inside the block."""
    name = f'blk_{v.key:016x}'
    w = out.append
    w(f'    // pc {v.pc // 8:03x}, {len(v.pairs)} pairs, {v.endCycle} cycles, end reason {v.reason}, seen {v.seen}x')
    w(f'    VU1GEN_SAFEBUFFERS static int {name}(VU1Interpreter &vu, const VU1Interpreter::PipeState &in, VU1Interpreter::PipeState &out)')
    w('    {')
    w('        auto &s = vu.m_state;')
    w('        const uint64_t c0 = vu.m_cycle;')
    w('        uint8_t *__restrict const mem = vu.m_activeVuData; // VU memory: a buffer of its own, never the VU state')
    w('        const uint32_t memSize = vu.m_activeVuDataSize;')
    w('        (void)mem; (void)memSize;')
    w('        const bool xg = vu.m_xgkick.active; // no XGKICK starts inside a block: it can only finish')

    # group events: per pair, the queue events right after its issue; commits by cycle
    issue_idx = [i for i, e in enumerate(v.events) if e[0] == 0]
    assert len(issue_idx) == len(v.pairs), (len(issue_idx), len(v.pairs))
    commits_by_cycle = defaultdict(list)
    queues_of_pair = []
    for n, i in enumerate(issue_idx):
        q = []
        j = i + 1
        while j < len(v.events) and v.events[j][0] == 1:
            q.append(v.events[j])
            j += 1
        queues_of_pair.append(q)
    for e in v.events:
        if e[0] == 2:
            commits_by_cycle[e[5]].append(e)

    # where each tag's value lives
    tag_kind = {}  # tag -> category
    declared = []

    # Normalized copies of registers read by FMAC kernels: key -> valid. A copy stays valid until
    # the register is written (commit), the interpreter runs (generic call) or I is loaded.
    ncache = set()
    kernel_flags = set()
    # locals whose lanes `mask` hold normalized values: local -> (mask, expression of the
    # normalized copy as __m128)
    normalized_values = {}

    def ncache_name(key):
        if key == 'acc':
            return 'nacc'
        if key == 'q':
            return 'nq'
        if key == 'i':
            return 'ni'
        return f'nv{key[1]}'

    def need(key):
        nm = ncache_name(key)
        declared.append(f'        __m128 {nm};')
        if key not in ncache:
            if key == 'acc':
                w(f'            {nm} = vuNormalize4(_mm_loadu_ps(s.acc));')
            elif key == 'q':
                w(f'            {nm} = _mm_set1_ps(vu.normalizeOperand(s.q));')
            elif key == 'i':
                w(f'            {nm} = _mm_set1_ps(vu.normalizeOperand(s.i));')
            else:
                w(f'            {nm} = vuNormalize4(_mm_loadu_ps(s.vf[{key[1]}]));')
            ncache.add(key)
        return nm

    def value_ref(tag, category):
        if tag & 0x80000000:
            k = tag & 0x7FFFFFFF
            return f'in.items[{k}]', True
        return local_name(tag), False

    def refresh_cache(key, expr, lanes):
        """After committing a normalized value (copy given by `expr`) into the register of `key`
        on `lanes`."""
        nm = ncache_name(key)
        if lanes == 15:
            declared.append(f'        __m128 {nm};')
            w(f'        {nm} = {expr};')
            ncache.add(key)
        elif key in ncache:
            w(f'        {nm} = genBlend<{lanes}u>({nm}, {expr});')
        else:
            ncache.discard(key)

    def emit_commit(e):
        _, cat, target, lanes, tag, cycle, _, _ = e
        ref, is_entry = value_ref(tag, cat)
        normalized = ((not is_entry) and ref in normalized_values and lanes != 0
                      and (lanes & ~normalized_values[ref][0]) == 0 and not (cat == VF and target == 0))
        if cat == VF and not normalized:
            ncache.discard(('vf', target))
        elif cat == ACC and not normalized:
            ncache.discard('acc')
        elif cat == FDIV:
            ncache.discard('q')
        if cat == FLAG:
            if is_entry:
                mac, status, sticky, clip = f'{ref}.u[0]', f'{ref}.u[1]', f'{ref}.u[2]', f'{ref}.u[3]'
            else:
                mac, status, sticky, clip = f'{ref}.mac', f'{ref}.status', f'{ref}.extraSticky', f'{ref}.clip'
            if lanes & 1:
                w(f'        s.mac = {mac};')
            if lanes & 2:
                w(f'        {{ const uint32_t cur = {status} & 0xFu; s.status = (s.status & 0xFF0u) | cur | ((cur | {sticky}) << 6); }}')
            if lanes & 4:
                w(f'        s.status = (s.status & 0x03Fu) | ({status} & 0xFC0u);')
            if lanes & 8:
                w(f'        s.clip = {clip};')
        elif cat == FDIV:
            if is_entry:
                val, di = f'{ref}.f[0]', f'{ref}.statusDi'
            else:
                val, di = f'{ref}.value', f'{ref}.statusDi'
            w(f'        s.q = {val};')
            w(f'        {{ const uint32_t di = {di} & 0x30u; s.status = (s.status & 0xFCFu) | di | (di << 6); }}')
        elif cat == EFU:
            val = f'{ref}.f[0]' if is_entry else f'{ref}.value'
            w(f'        s.p = {val};')
        elif cat == STORE:
            if is_entry:
                addr, words = f'{ref}.address', f'{ref}.u'
            else:
                addr, words = f'{ref}.address', f'{ref}.words.data()'
            if lanes:
                xg_catch_up()  # the transfer must read VU memory as it was before this store
            if lanes == 15:
                w(f'        if (mem && {addr} + 16u <= memSize) std::memcpy(mem + {addr}, {words}, 16);')
            elif lanes:
                w(f'        if (mem && {addr} + 16u <= memSize) genStore(mem + {addr}, genBlend<{lanes}u>(genLoad(mem + {addr}), genLoad({words})));')
        elif cat == VF:
            vals = f'{ref}.f' if is_entry else ref
            if lanes == 15:
                w(f'        std::memcpy(s.vf[{target}], {vals}, 16);')
            elif lanes:
                w(f'        genStore(s.vf[{target}], genBlend<{lanes}u>(genLoad(s.vf[{target}]), genLoad({vals})));')
            if normalized:
                refresh_cache(('vf', target), normalized_values[ref][1], lanes)
        elif cat == VI:
            if lanes:
                val = f'static_cast<int32_t>({ref}.u[0])' if is_entry else ref
                w(f'        s.vi[{target}] = static_cast<int16_t>({val});')
        elif cat == ACC:
            vals = f'{ref}.f' if is_entry else ref
            if lanes == 15:
                w(f'        std::memcpy(s.acc, {vals}, 16);')
            elif lanes:
                w(f'        genStore(s.acc, genBlend<{lanes}u>(genLoad(s.acc), genLoad({vals})));')
            if normalized:
                refresh_cache('acc', normalized_values[ref][1], lanes)

    # PATH1 steps owed: one per cycle, after that cycle's commits
    owed = [0]

    def xg_catch_up(indent='        '):
        if owed[0]:
            w(f'{indent}if (xg) vu.progressXgkickCycles({owed[0]}u);')
            owed[0] = 0

    def emit_cycle(cycle):
        w(f'        // cycle {cycle}')
        for e in commits_by_cycle.get(cycle, []):
            emit_commit(e)
        owed[0] += 1

    cycle = 0
    ended_flag = False
    prev_followup = False  # previous pair may have set branchPending (branch or interpreter call)
    prev_recorded = False  # previous pair set the VI branch backup
    for n, p in enumerate(v.pairs):
        issue_cycle = v.events[issue_idx[n]][5]
        # stall cycles before this pair (commits/xgkick at each cycle boundary)
        while cycle < issue_cycle:
            cycle += 1
            emit_cycle(cycle)
        w(f'        // ---- pair {p.pc // 8:03x} @{issue_cycle}: lower {p.lower:08x} upper {p.upper:08x}')
        setup_line = len(out)
        w('')  # placeholder: cycle / pc setup, filled below
        w('        {')
        up = decode_upper(p.upper)
        hasUpper = p.uReg != 0
        hasLower = p.lReg != 0 and p.suppressed != p.lReg
        hasDistinctLower = hasLower and (not hasUpper or p.lReg != p.uReg)
        kernel = up is not None and up['kind'] != 'nop' and up['dest'] != 0
        generic_upper = up is None
        lower_nop = (not p.iBit) and p.lower in (0x00000000, 0x8000033C)
        q = queues_of_pair[n]
        flag_events = [e for e in q if e[1] == FLAG]
        vf_order = []
        if hasUpper:
            vf_order.append(('U', p.uReg))
        if hasDistinctLower:
            vf_order.append(('L', p.lReg))
        vf_events = [e for e in q if e[1] == VF]
        acc_events = [e for e in q if e[1] == ACC]
        # Non-FMAC upper compiled inline when the recorded events match what it produces.
        spec_upper = None
        spec_upper_flag = False
        if up is None:
            uvf = local_name(vf_events[0][4]) if (hasUpper and vf_events and vf_order[0][0] == 'U') else None
            uflag = local_name(flag_events[0][4]) if flag_events else None
            r = specialize_upper(p.upper, uvf, uflag)
            if r is not None and not p.acc:
                lines_u, ureg, uflagw = r
                lower_flags = len(flag_events) - (1 if uflagw else 0)
                if ureg == (p.uReg if hasUpper else 0) and (not uflagw or (uflag is not None and lower_flags == 0)):
                    spec_upper = lines_u
                    spec_upper_flag = uflagw
                    uop = p.upper & 0x3F
                    usel = ((p.upper & 3) | ((p.upper >> 4) & 0x7C)) if uop >= 0x3C else uop
                    is_ftoi = uop >= 0x3C and 0x14 <= usel <= 0x17
                    if uvf is not None and not is_ftoi:
                        # lanes outside dest hold the register's previous (raw) contents
                        normalized_values[uvf] = ((p.upper >> 21) & 0xF, f'_mm_loadu_ps({uvf})')
        if spec_upper is not None:
            generic_upper = False
            stats['spec_upper'] += 1
        elif up is None:
            stats['generic_upper'] += 1
        kernel_flag = kernel_result = None
        if kernel:
            assert flag_events, (hex(v.key), p.pc)
            kernel_flag = local_name(flag_events[0][4])
            kernel_flags.add(kernel_flag)
            declared.append(f'        VU1Interpreter::FlagPipelineEntry {kernel_flag};')
            if up['acc']:
                assert acc_events and p.acc, (hex(v.key), p.pc)
                kernel_result = local_name(acc_events[0][4])
            elif hasUpper:
                assert vf_events and vf_order[0][0] == 'U', (hex(v.key), p.pc)
                kernel_result = local_name(vf_events[0][4])
            else:
                kernel_result = f'discard{n}'
            declared.append(f'        float {kernel_result}[4];')
            declared.append(f'        __m128 kn{n};')
            normalized_values[kernel_result] = (up['dest'], f'kn{n}')
        # Lower instruction compiled inline (instead of execLower in capture mode) when its
        # results match what the recording says it produced.
        spec_lines = None
        if not generic_upper and not p.iBit and not lower_nop and (p.shadow == 0 or p.suppressed != p.shadow):
            lvf = lvi = lst = lfd = None
            ok = True
            k = 0
            for e in q:
                cat = e[1]
                if cat == VF:
                    which, reg = vf_order[k]
                    k += 1
                    if which == 'L':
                        lvf = (local_name(e[4]), reg)
                elif cat == VI:
                    lvi = (local_name(e[4]), e[2])
                elif cat == STORE:
                    ok = ok and lst is None
                    lst = local_name(e[4])
                elif cat == FDIV:
                    ok = ok and lfd is None
                    lfd = local_name(e[4])
                elif cat == EFU:
                    ok = False
                elif cat == FLAG and not ((kernel or spec_upper_flag) and e is flag_events[0]):
                    ok = False
            exp = expected_lower_results(p.lower)
            got = (lvf[1] if lvf else 0, lvi[1] if lvi else 0, lst is not None, lfd is not None)
            if ok and exp is not None and exp == got:
                spec_lines = specialize_lower(p.lower, lvf[0] if lvf else None, lvi[0] if lvi else None, lst, lfd)
        here = f'(c0 + {issue_cycle})'
        if spec_lines is not None:
            spec_lines = [line.replace('vu.m_cycle', here) for line in spec_lines]
        if spec_upper is not None:
            spec_upper = [line.replace('vu.m_cycle', here) for line in spec_upper]
        generic_lower_call = (not p.iBit) and (not lower_nop) and spec_lines is None
        generic_call = generic_lower_call or generic_upper
        is_branch = (not p.iBit) and 0x20 <= ((p.lower >> 25) & 0x7F) <= 0x2F
        setup = []
        if generic_call:
            setup.append(f'vu.m_cycle = c0 + {issue_cycle};')
        if generic_lower_call or is_branch:
            setup.append(f's.pc = {p.pc}u;')
        out[setup_line] = ('        ' + ' '.join(setup)) if setup else ''
        if generic_call:
            xg_catch_up('            ')  # the interpreter sees the transfer as the per-cycle version would
        if spec_lines is not None:
            stats['spec'] += 1
        elif not lower_nop:
            stats['generic'] += 1
        if p.vi and spec_lines is None:
            w(f'            const int32_t oldVi = s.vi[{p.vi}];')
        if hasUpper and generic_upper:
            w(f'            float oldU[4]; std::memcpy(oldU, s.vf[{p.uReg}], 16);')
        if hasDistinctLower and spec_lines is None:
            w(f'            float oldL[4]; std::memcpy(oldL, s.vf[{p.lReg}], 16);')
        if p.acc and generic_upper:
            w('            float oldA[4]; std::memcpy(oldA, s.acc, 16);')
        if kernel:
            na = need(('vf', up['fs']))
            if up['kind'] in ('opmul', 'opmulsub'):
                nb = need(('vf', up['ft']))
                opA = f'_mm_shuffle_ps({na}, {na}, _MM_SHUFFLE(3, 0, 2, 1))'  # vs.y vs.z vs.x vs.w
                opB = f'_mm_shuffle_ps({nb}, {nb}, _MM_SHUFFLE(3, 1, 0, 2))'  # vt.z vt.x vt.y vt.w
            else:
                opA = na
                if up['srcId'] == SRCS['bc']:
                    nb = need(('vf', up['ft']))
                    bc = up['bc']
                    opB = f'_mm_shuffle_ps({nb}, {nb}, _MM_SHUFFLE({bc}, {bc}, {bc}, {bc}))'  # broadcast of a normalized lane
                elif up['srcId'] == SRCS['q']:
                    opB = need('q')
                elif up['srcId'] == SRCS['i']:
                    opB = need('i')
                else:
                    opB = need(('vf', up['ft']))
            opAcc = need('acc') if up['kind'] in ('muladd', 'mulsub', 'opmulsub') else '_mm_setzero_ps()'
            w(f"            kn{n} = vu.fmacKernel<{up['kindId']}, {up['dest']}>({opA}, {opB}, {opAcc}, {kernel_result}, {kernel_flag});")
        lower_call = f'vu.execLower(0x{p.lower:08x}u, mem, memSize, *vu.m_activeGs, vu.m_activeMemory, 0x{p.upper:08x}u);'
        if p.iBit:
            if generic_upper:
                w('            vu.beginCapture();')
                w(f'            vu.execUpper(0x{p.upper:08x}u);')
                w('            vu.endCapture();')
            elif spec_upper:
                for line in spec_upper:
                    w('            ' + line)
            w(f'            {{ float imm; const uint32_t raw = 0x{p.lower:08x}u; std::memcpy(&imm, &raw, 4); s.i = vu.normalizeOperand(imm); }}')
            ncache.discard('i')
        elif generic_upper:
            w('            vu.beginCapture();')
            if p.shadow:
                w(f'            {{ float oldV[4], upV[4]; std::memcpy(oldV, s.vf[{p.shadow}], 16); vu.execUpper(0x{p.upper:08x}u);')
                w(f'              std::memcpy(upV, s.vf[{p.shadow}], 16); std::memcpy(s.vf[{p.shadow}], oldV, 16);')
                w(f'              {lower_call}')
                w(f'              std::memcpy(s.vf[{p.shadow}], upV, 16); }}')
            else:
                w(f'            vu.execUpper(0x{p.upper:08x}u);')
                if not lower_nop:
                    w(f'            {lower_call}')
            w('            vu.endCapture();')
        elif spec_lines is not None:
            for line in spec_upper or []:
                w('            ' + line)
            for line in spec_lines:
                w('            ' + line)
        elif not lower_nop:
            for line in spec_upper or []:
                w('            ' + line)
            w('            vu.beginCapture();')
            if p.shadow and p.suppressed == p.shadow:
                # the lower write to the upper destination is discarded (upper wins, then both restored)
                w(f'            {{ float keep[4]; std::memcpy(keep, s.vf[{p.shadow}], 16); {lower_call} std::memcpy(s.vf[{p.shadow}], keep, 16); }}')
            else:
                w(f'            {lower_call}')
            w('            vu.endCapture();')
        else:
            for line in spec_upper or []:  # lower NOP
                w('            ' + line)
        if generic_call:
            ncache.clear()  # the interpreter may have touched registers (they are restored, but be safe)
        if n == 0 or prev_recorded:
            w('            vu.m_viBranchBackupValid = false;')
        # map queue events to sources
        counters = defaultdict(int)
        lower_flag = 0
        for e in q:
            _, cat, target, lanes, tag, _, _, _ = e
            nm = local_name(tag)
            if cat == FLAG:
                if kernel and e is flag_events[0]:
                    continue
                if spec_upper_flag and e is flag_events[0]:
                    declared.append(f'        VU1Interpreter::FlagPipelineEntry {nm};')  # fully assigned by the inline CLIP
                    continue
                declared.append(f'        VU1Interpreter::FlagPipelineEntry {nm};')  # struct copy below
                w(f'            {nm} = vu.m_capFlags[{lower_flag}];')
                lower_flag += 1
            elif cat == FDIV:
                declared.append(f'        VU1Interpreter::ScalarPipelineEntry {nm}{{}};')
                if spec_lines is None:
                    w(f'            {nm} = vu.m_capFdiv;')
            elif cat == EFU:
                declared.append(f'        VU1Interpreter::ScalarPipelineEntry {nm}{{}};')
                w(f'            {nm} = vu.m_capEfu;')
            elif cat == STORE:
                declared.append(f'        VU1Interpreter::PendingStore {nm}{{}};')
                if spec_lines is None:
                    w(f'            {nm} = vu.m_capStore;')
            elif cat == VF:
                k = counters[VF]
                counters[VF] += 1
                which, reg = vf_order[k]
                assert reg == target, (hex(v.key), p.pc, which, reg, target)
                if which == 'U' and kernel:
                    continue
                declared.append(f'        float {nm}[4];')  # copied from the register, then the new lanes
                if which == 'U' and spec_upper is not None:
                    continue
                if which == 'L' and spec_lines is not None:
                    continue
                old = 'oldU' if which == 'U' else 'oldL'
                w(f'            std::memcpy({nm}, s.vf[{reg}], 16); std::memcpy(s.vf[{reg}], {old}, 16);')
            elif cat == ACC:
                if kernel:
                    continue
                declared.append(f'        float {nm}[4];')
                w(f'            std::memcpy({nm}, s.acc, 16); std::memcpy(s.acc, oldA, 16);')
            elif cat == VI:
                assert target == p.vi
                declared.append(f'        int32_t {nm} = 0;')
                if spec_lines is None:
                    w(f'            {nm} = s.vi[{p.vi}]; s.vi[{p.vi}] = oldVi;')
        assert counters[VF] == len(vf_order), (hex(v.key), p.pc)
        prev_recorded = False
        if p.vi and p.delays:
            old_vi = 'oldVi' if spec_lines is None else f's.vi[{p.vi}]'  # inline code left s.vi untouched
            w(f'            vu.recordViWriteForBranch({p.vi}, {old_vi});')
            prev_recorded = True
        if generic_call:
            w('            s.vf[0][0] = 0.0f; s.vf[0][1] = 0.0f; s.vf[0][2] = 0.0f; s.vf[0][3] = 1.0f; s.vi[0] = 0;')
        if n == len(v.pairs) - 1 or generic_lower_call or is_branch or prev_followup:
            if not (generic_lower_call or is_branch):
                w(f'            s.pc = {p.pc}u;')
            w('            uint32_t nextPc = s.pc + 8u; if (nextPc >= vu.m_compiledCodeSize) nextPc = 0u; s.pc = nextPc;')
            w('            if (s.branchPending) { if (s.branchDelay == 0u) { s.pc = s.branchTarget & vu.microAddressMask(); s.branchPending = false; } else { --s.branchDelay; } }')
        prev_followup = generic_lower_call or is_branch
        if n == len(v.pairs) - 1 and v.reason == 2:
            w('            // program end: E-bit delay slot')
            ended_flag = True
        elif p.eBit:
            w('            s.ebit = true;')
        w('        }')
        # advance one cycle: commits + PATH1 at the new cycle
        cycle = issue_cycle + 1
        emit_cycle(cycle)
    assert cycle == v.endCycle, (hex(v.key), cycle, v.endCycle)

    # exit state in canonical order
    xg_catch_up()
    w(f'        vu.m_cycle = c0 + {v.endCycle};')
    w('        s.cycles = vu.m_cycle;')
    # Values of the exit items: the fields restorePipeState reads for each category, which are
    # also the only fields the next block reads. The rest is constant per variant: ex_<key>().
    struct_lines = []
    S = struct_lines.append
    S(f'        out.itemCount = {len(v.exit)};')
    for k, (cat, target, lanes, latest, relReady, relIssue, tag) in enumerate(v.exit):
        ref, is_entry = value_ref(tag, cat)
        vals = []      # written by the block
        consts = []    # written by ex_<key>()
        if is_entry:
            vals += [f'std::memcpy(o.f, {ref}.f, 16);', f'std::memcpy(o.u, {ref}.u, 16);',
                     f'o.address = {ref}.address;', f'o.statusDi = {ref}.statusDi;']
        elif cat == FLAG:
            clip = '0u' if ref in kernel_flags else f'{ref}.clip'
            vals += [f'o.u[0] = {ref}.mac;', f'o.u[1] = {ref}.status;', f'o.u[2] = {ref}.extraSticky;', f'o.u[3] = {clip};']
            consts += ['std::memset(o.f, 0, 16);', 'o.address = 0u;', 'o.statusDi = 0u;']
        elif cat in (FDIV, EFU):
            vals += [f'o.f[0] = {ref}.value;', f'o.statusDi = {ref}.statusDi;']
            consts += ['o.f[1] = 0.0f; o.f[2] = 0.0f; o.f[3] = 0.0f;', 'std::memset(o.u, 0, 16);', 'o.address = 0u;']
        elif cat == STORE:
            vals += [f'o.address = {ref}.address;', f'std::memcpy(o.u, {ref}.words.data(), 16);']
            consts += ['std::memset(o.f, 0, 16);', 'o.statusDi = 0u;']
        elif cat in (VF, ACC):
            vals += [f'std::memcpy(o.f, {ref}, 16);']
            consts += ['std::memset(o.u, 0, 16);', 'o.address = 0u;', 'o.statusDi = 0u;']
        elif cat == VI:
            vals += [f'o.u[0] = static_cast<uint32_t>({ref});']
            consts += ['std::memset(o.f, 0, 16);', 'o.u[1] = 0u; o.u[2] = 0u; o.u[3] = 0u;', 'o.address = 0u;', 'o.statusDi = 0u;']
        else:
            raise AssertionError(('exit category', cat))
        w(f'        {{ auto &o = out.items[{k}]; ' + ' '.join(vals) + ' }')
        S(f'        {{ auto &o = out.items[{k}]; o.category = {cat}; o.target = {target}; o.lanes = {lanes}; o.latest = {latest}; '
          f'o.relReady = {relReady}; o.relIssue = {relIssue}; o.tag = 0u; ' + ' '.join(consts) + ' }')
    S(f'        out.readyCount = {len(v.exitReady)};')
    for k, r in enumerate(v.exitReady):
        kind, reg, lane, rel = r >> 56, (r >> 48) & 0xFF, (r >> 40) & 0xFF, r & 0xFFFFFFFFFF
        S(f'        {{ auto &r = out.ready[{k}]; r.kind = {kind}u; r.reg = {reg}u; r.lane = {lane}u; r.rel = {rel}; }}')
    S(f'        out.efuResourceRel = {v.exitEfu};')
    w(f'        return {v.reason};')
    w('    }')
    w(f'    static void ex_{name[4:]}(VU1Interpreter::PipeState &out)')
    w('    {')
    out.extend(struct_lines)
    w('    }')
    # locals at the top of the function
    body_start = next(i for i in range(len(out) - 1, -1, -1) if out[i].startswith('        auto &s = vu.m_state;'))
    seen_decl = []
    for d in declared:
        if d not in seen_decl:
            seen_decl.append(d)
    out[body_start + 1:body_start + 1] = seen_decl
    return name


def main():
    variants = parse(sys.argv[1])
    out = ['// Generated by tools/vu1gen/vu1gen.py from VU1 block recordings. Do not edit.',
           '// Included at the end of ps2_vu1_core.cpp (needs VU1Interpreter internals).',
           '#if defined(_MSC_VER)',
           '#define VU1GEN_SAFEBUFFERS __declspec(safebuffers) // no /GS cookie: the blocks hold no character buffers',
           '#else',
           '#define VU1GEN_SAFEBUFFERS',
           '#endif',
           '// 16-byte merge of the DEST lanes (x = 8 ... w = 1) of newv over oldv. Registers, locals and VU',
           '// memory are written 16 bytes at a time, so the next 16-byte read is forwarded from the store.',
           'template <unsigned DEST>',
           'static inline __m128 genBlend(__m128 oldv, __m128 newv)',
           '{',
           '    if constexpr (DEST == 15u)',
           '        return newv;',
           '    else if constexpr (DEST == 0u)',
           '        return oldv;',
           '    else',
           '    {',
           '        const __m128 m = _mm_castsi128_ps(_mm_set_epi32((DEST & 1u) ? -1 : 0, (DEST & 2u) ? -1 : 0, (DEST & 4u) ? -1 : 0, (DEST & 8u) ? -1 : 0));',
           '        return _mm_or_ps(_mm_and_ps(m, newv), _mm_andnot_ps(m, oldv));',
           '    }',
           '}',
           'static inline __m128 genLoad(const void *p) { return _mm_loadu_ps(static_cast<const float *>(p)); }',
           'static inline void genStore(void *p, __m128 v) { _mm_storeu_ps(static_cast<float *>(p), v); }',
           '// FTOI of 4 normalized lanes, the same as genFloatToInt per lane: times a power-of-two scale is',
           '// exact in float, except an overflow, which rounds to FLT_MAX or inf and is >= 2^31 like the',
           '// exact product; no float lies in [2^31 - 1, 2^31); cvttps truncates toward zero and gives',
           '// 0x80000000 out of range, which is INT_MIN (right for <= -2^31) and becomes INT_MAX for >= 2^31.',
           'static inline __m128i genFtoi4(__m128 n, float scale)',
           '{',
           '    const __m128 sc = _mm_mul_ps(n, _mm_set1_ps(scale));',
           '    const __m128i over = _mm_castps_si128(_mm_cmpge_ps(sc, _mm_set1_ps(2147483648.0f)));',
           '    return _mm_xor_si128(_mm_cvttps_epi32(sc), over);',
           '}',
           'struct Vu1Gen',
           '{']
    names = []
    for v in variants:
        names.append((v, gen_variant(v, out)))
    out.append('};')
    out.append('')
    out.append('VU1Interpreter::CompiledBlock kVu1CompiledBlocks[] = {')
    for v, nm in names:
        dt = (1 if any(p.dBit for p in v.pairs) else 0) | (2 if any(p.tBit for p in v.pairs) else 0)
        out.append(f'    {{0x{v.key:016x}ull, &Vu1Gen::{nm}, {v.endCycle}, {dt}, &Vu1Gen::ex_{nm[4:]}}},')
    out.append('};')
    out.append('const size_t kVu1CompiledBlockCount = sizeof(kVu1CompiledBlocks) / sizeof(kVu1CompiledBlocks[0]);')
    open(sys.argv[2], 'w', newline='\n').write('\n'.join(out) + '\n')
    print(f'{len(variants)} variants, {len(out)} lines; lower instructions inline {stats["spec"]}, via execLower {stats["generic"]}; '
          f'non-FMAC uppers inline {stats["spec_upper"]}, via execUpper {stats["generic_upper"]}')


if __name__ == '__main__':
    main()
