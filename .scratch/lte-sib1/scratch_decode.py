"""Throwaway: does SIB1 read from a 15.36 MS/s, 50-block, normal-CP recording?

    gcc -O3 -shared -fPIC -Isrc -o LIB src/tech/lte_transport.c src/tech/lte_turbo.c -lm
    /usr/bin/python3 scratch_decode.py CAPTURE.bin PCI LIB [PRIVATE_OUT]

Prints the operator. The tracking area code and cell identity go to
PRIVATE_OUT only, which must be somewhere gitignored.
"""
import sys, ctypes as C, numpy as np
from collections import Counter
path, PCI, lib = sys.argv[1], int(sys.argv[2]), C.CDLL(sys.argv[3])
private = sys.argv[4] if len(sys.argv) > 4 else None
N, NRB, NSC, PORTS, PHICH_GROUPS = 1024, 50, 600, 2, 7      # Ng = 1
HALF = 76800
x = np.fromfile(path, '<i2').astype(np.float32)
x = (x[0::2] + 1j * x[1::2]).astype(np.complex64); x /= x.std()

def gold(ci, n):
    L = 1600 + n + 31; a = [0] * L; b = [0] * L; a[0] = 1
    for i in range(31): b[i] = (ci >> i) & 1
    for i in range(L - 31):
        a[i+31] = a[i+3] ^ a[i]; b[i+31] = b[i+3] ^ b[i+2] ^ b[i+1] ^ b[i]
    return (np.array(a) ^ np.array(b))[1600:1600+n]
def signs(ci, n): return 1 - 2.0 * gold(ci, n)

# ---- timing: the primary sequence, then which half-frame
u = (25, 29, 34)[PCI % 3]; n = np.arange(62)
d = np.where(n < 31, np.exp(-1j*np.pi*u*n*(n+1)/63), np.exp(-1j*np.pi*u*(n+1)*(n+2)/63))
X = np.zeros(N, complex); X[-31:] = d[:31]; X[1:32] = d[31:]; p = np.fft.ifft(X)
def peak(s):
    seg = x[s:s+HALF+N]
    return s + np.abs(np.fft.ifft(np.fft.fft(seg) * np.conj(np.fft.fft(p, len(seg)))))[:HALF].argmax()
t0 = peak(0); starts = []
for k in range(1, (len(x) - t0) // HALF - 1):
    starts.append(peak(t0 + k*HALF - HALF//2) - (80 + 6*(N+72)))

BACK = 20; kk = np.concatenate([np.arange(-300, 0), np.arange(1, 301)])
def subframe(st):
    y = x[st:st+15360].copy(); s = 0
    pos = [q*7680 + 80 + l*(N+72) for q in (0, 1) for l in range(7)]
    for a in pos: s += np.vdot(y[a-60:a], y[a-60+N:a+N])
    y *= np.exp(-1j * np.angle(s) / N * np.arange(len(y)))
    G = []
    for a in pos:
        F = np.fft.fft(y[a-BACK:a-BACK+N]); G.append(np.concatenate([F[-300:], F[1:301]]) * np.exp(2j*np.pi*kk*BACK/N))
    return np.array(G)

crs_cache = {}
def crs(ns, l, port):
    if (ns, l, port) not in crs_cache:
        c = signs(1024*(7*(ns+1)+l+1)*(2*PCI+1) + 2*PCI + 1, 440)
        r = (c[0::2] + 1j*c[1::2]) / np.sqrt(2)
        v = {(0,0):0, (0,1):3, (4,0):3, (4,1):0}[(l, port)]
        m = np.arange(2*NRB); crs_cache[ns, l, port] = (6*m + (v+PCI) % 6, r[m+110-NRB])
    return crs_cache[ns, l, port]
def channel(G, ns0):
    """One estimate per port for the subframe: both slots, both shifts."""
    H = []
    for port in range(PORTS):
        acc = np.zeros(NSC, complex); cnt = np.zeros(NSC)
        for q in (0, 1):
            for l in (0, 4):
                k, r = crs(ns0+q, l, port); acc[k] += G[7*q+l][k] * np.conj(r); cnt[k] += 1
        k = np.nonzero(cnt)[0]; h = acc[k] / cnt[k]; a = np.arange(NSC)
        H.append(np.interp(a, k, h.real) + 1j*np.interp(a, k, h.imag))
    return H
def pairs(g, H, ks):
    """Space-frequency pairs over successive elements; soft bits, + is 0."""
    a, b = ks[0::2], ks[1::2]; h0 = (H[0][a]+H[0][b])/2; h1 = (H[1][a]+H[1][b])/2
    s0 = np.conj(h0)*g[a] + h1*np.conj(g[b]); s1 = np.conj(h0)*g[b] - h1*np.conj(g[a])
    out = np.empty(4*len(a)); out[0::4], out[1::4], out[2::4], out[3::4] = s0.real, s0.imag, s1.real, s1.imag
    return out

# ---- control region
CFI = {c: 1 - 2*np.array(([0,1,1], [1,0,1], [1,1,0])[c-1]*11)[:32] for c in (1, 2, 3)}
PERM = [1,17,9,25,5,21,13,29,3,19,11,27,7,23,15,31,0,16,8,24,4,20,12,28,2,18,10,26,6,22,14,30]
def interleave(n):
    """Convolutional sub-block interleaver as the order inputs come out."""
    R = -(-n // 32); pad = 32*R - n
    return [r*32+c-pad for c in PERM for r in range(R) if r*32+c >= pad]
PCF = [(6*(PCI % (2*NRB)) + (i*NRB//2)*6) % NSC for i in range(4)]
def usable(k0, l):
    return np.array([q for q in range(k0, k0+6) if q % 3 != PCI % 3]) if l == 0 else np.arange(k0, k0+4)
def control_layout(cfi):
    free0 = [k for k in range(0, NSC, 6) if k not in PCF]; n0 = len(free0); ph = set()
    for m in range(PHICH_GROUPS):
        for i in range(3): ph.add(free0[(PCI + m + i*n0//3) % n0])
    regs = [(k, 0) for k in free0 if k not in ph]
    for l in range(1, cfi): regs += [(k, l) for k in range(0, NSC, 4)]
    regs.sort(); M = len(regs); order = interleave(M); at = [0]*M
    # element i of the shifted, interleaved stream is quadruplet order[(i+PCI)%M]
    for i in range(M): at[order[(i+PCI) % M]] = i
    return [regs[at[q]] for q in range(M)], M
LAY = {c: control_layout(c) for c in (1, 2, 3)}
DSCR = signs(5*512 + PCI, 8*800)
PSCR = signs(6*(2*PCI+1)*512 + PCI, 32)

# ---- control message: rate dematch, tail-biting Viterbi, masked parity
GEN = (0o133, 0o171, 0o165)
PAR = np.array([[[1-2*(bin(((b << 6) | s) & g).count('1') & 1) for g in GEN] for b in (0, 1)] for s in range(64)], float)
def viterbi(D):
    n = D.shape[1]; m = np.zeros(64); hist = []
    # state holds the last six bits, newest at the top
    s1 = np.arange(64); bit = s1 >> 5; p0 = (s1 & 31) << 1; p1 = p0 | 1
    for t in range(3*n):
        v = D[:, t % n]; a = m[p0] + PAR[p0, bit] @ v; b = m[p1] + PAR[p1, bit] @ v
        c = b > a; m = np.where(c, b, a); m -= m.max(); hist.append(np.where(c, p1, p0))
    s = int(m.argmax()); out = []
    for t in range(3*n-1, -1, -1): out.append(s >> 5); s = int(hist[t][s])
    return np.array(out[::-1][n:2*n])
def crc16(bits):
    r = 0
    for b in bits: r = ((r << 1) ^ (0x1021 if ((r >> 15) ^ int(b)) & 1 else 0)) & 0xffff
    return r
def dematch(e, n):
    o = interleave(n); pos = [(s, i) for s in range(3) for i in o]; D = np.zeros((3, n))
    for j, v in enumerate(e): s, i = pos[j % len(pos)]; D[s, i] += v
    return D
def num(b): return int(''.join(map(str, map(int, b))), 2)

# ---- where the message is
def riv(v, nv):
    L, S = v//nv + 1, v % nv
    return (S, L) if L + S <= nv else (nv - L + 2, nv - 1 - S)
def distributed(v, gap2):
    Ng, Nt = (9, 36) if gap2 else (27, 46); P = 3
    nr = -(-Nt // (4*P)) * P; null = 4*nr - Nt; t = v % Nt; base = Nt*(v//Nt)
    a = 2*nr*(t % 2) + t//2 + base; b = nr*(t % 4) + t//4 + base
    if null and t >= Nt - null: e = a - nr + (0 if t % 2 else null//2)
    elif null and t % 4 >= 2: e = b - null//2
    else: e = b
    o = (e % Nt + Nt//2) % Nt + base
    # the gap applies inside each interleaving unit
    f = lambda q: q if q % Nt < Nt//2 else q + Ng - Nt//2
    return f(e), f(o)
T2 = [32,56,72,104,120,144,176,224,256,296,328,376,440,488,552,600,632,696,776,840,904,1000,1064,1128,1192,1256,1480]
T3 = [56,88,144,176,208,224,256,328,392,456,504,584,680,744,840,904,968,1064,1160,1288,1384,1480,1608,1736,1800,1864,2216]
TC = [40,56,72,120,136,144,176,208,224,256,280,296,328,336,392,488,552,600,632,696,776,840,904,1000,1064,1128,1224,1288,1384,1480,1608,1736]
def parse(fmt, b):
    if fmt == '1A':
        if b[0] != 1: return None
        dist, r, mcs, ndi, rv, tpc = b[1], num(b[2:13]), num(b[13:18]), b[21], num(b[22:24]), num(b[24:26])
        S, L = riv(r, NRB)
        if mcs > 26 or L < 1 or S + L > NRB: return None
        prb = [distributed(v, ndi) for v in range(S, S+L)] if dist else [(v, v) for v in range(S, S+L)]
        return prb, (T3 if tpc & 1 else T2)[mcs], [rv], 'distributed' if dist else 'localised'
    gap, r, mcs = b[0], num(b[1:8]), num(b[8:13]); nv = 36 if gap else 46; S, L = riv(r, nv//4)
    if L < 1 or S + L > nv//4: return None
    return [distributed(v, gap) for v in range(4*S, 4*S+4*L)], TC[mcs], [0, 1, 2, 3], 'distributed'

class Plan(C.Structure): _fields_ = [(q, C.c_int) for q in 'k fillers coded rows padding stream buffer'.split()]
fp = C.POINTER(C.c_float); up = C.POINTER(C.c_uint8)
lib.lte_crc24a.restype = C.c_uint
def transport(e, tbs, rv):
    k = lib.lte_turbo_fit(tbs + 24); pl = Plan()
    if lib.lte_rm_plan_make(C.byref(pl), k, k - tbs - 24): return None
    e = np.ascontiguousarray(e, np.float32); ds = [np.zeros(k+4, np.float32) for _ in range(3)]
    lib.lte_rate_dematch(C.byref(pl), rv, e.ctypes.data_as(fp), len(e), *[q.ctypes.data_as(fp) for q in ds])
    out = np.zeros(k, np.uint8); lib.lte_turbo_decode(*[q.ctypes.data_as(fp) for q in ds], k, 8, out.ctypes.data_as(up))
    b = np.ascontiguousarray(out[k-tbs-24:])
    if not b[:tbs].any(): return None                       # all zeros passes any CRC
    got = lib.lte_crc24a(b[:tbs].ctypes.data_as(up), tbs)
    return b[:tbs] if got == num(b[tbs:]) else None
def data_bits(G, H, prb, cfi):
    e = []
    for l in range(cfi, 14):
        ks = np.sort(np.concatenate([np.arange(12*q[l//7], 12*q[l//7]+12) for q in prb]))
        if l % 7 in (0, 4): ks = ks[ks % 3 != PCI % 3]
        if l in (5, 6): ks = ks[(ks < 264) | (ks >= 336)]    # synchronisation signals
        e.append(pairs(G[l], H, ks))
    e = np.concatenate(e); return e * signs(0xffff*16384 + 5*512 + PCI, len(e))

def sib1(bits):
    p = 0
    def g(n):
        nonlocal p
        v = num(bits[p:p+n]); p += n; return v
    if g(1) or not g(1): return None                         # c1, then SIB1
    g(3)                                                     # three optional fields
    csg = g(1); plmns = []; mcc = None
    for _ in range(g(3) + 1):
        if g(1): mcc = ''.join(str(g(4)) for _ in range(3))
        mnc = ''.join(str(g(4)) for _ in range(2 + g(1))); g(1); plmns.append((mcc, mnc))
    return dict(plmns=plmns, tac=g(16), cell=g(28), barred=g(1) == 0)

def coherence(G, ns):
    k, r = crs(ns, 0, 0); h = G[0][k]*np.conj(r); q = h[1:]*np.conj(h[:-1]); return abs(q.sum())/np.abs(q).sum()
def attempt(G, rnti=0xffff):
    H = channel(G, 10); soft = np.concatenate([pairs(G[0], H, usable(k, 0)) for k in PCF]) * PSCR
    cfi = max(CFI, key=lambda c: soft @ CFI[c]); regs, M = LAY[cfi]
    b = np.concatenate([pairs(G[l], H, usable(k, l)) for k, l in regs]) * DSCR[:8*M]
    ncce = M // 9; hits = []
    for L in (4, 8):
        for m in range(16 // L):
            i = L * (m % (ncce // L)) if ncce >= L else None
            if i is None: continue
            for fmt, size in (('1A', 27), ('1C', 13)):
                bits = viterbi(dematch(b[72*i:72*(i+L)], size + 16))
                if crc16(bits[:size]) ^ num(bits[size:]) != rnti: continue
                hits.append((fmt, L, bits[:size]))
    return H, cfi, hits

five = [s for s in starts if 0 < s < len(x) - 15360 and coherence(subframe(s), 10) > .6]
print('subframe 5s', len(five)); seen = Counter(); msgs = Counter(); rows = []; wrong = 0; how = Counter()
for j, s in enumerate(five):
    G = subframe(s); H, cfi, hits = attempt(G); ok = None
    wrong += len(attempt(G, 0x1234)[2])
    for fmt, L, bits in hits:
        q = parse(fmt, bits)
        if not q: continue
        e = data_bits(G, H, q[0], cfi); e /= np.abs(e).mean()
        for rv in q[2]:
            t = transport(e, q[1], rv)
            if t is not None:
                ok = (fmt, L, len(q[0]), q[3], q[1], rv); msgs[tuple(t)] += 1; break
        if ok: break
    rows.append((len(hits), ok)); seen[(bool(hits), bool(ok))] += 1
    if ok: how[ok[:5]] += 1
print('control hits / CRC-24A passes by frame parity of position:')
for par in (0, 1): print('  ', par, 'hits', sum(h > 0 for h, _ in rows[par::2]), 'passes', sum(o is not None for _, o in rows[par::2]), 'of', len(rows[par::2]))
print('hits with a wrong address (control):', wrong)
print('format, level, blocks, kind, size:', dict(how)); print('versions in order', [o[5] for _, o in rows if o][:16])
f = open(private, 'w') if private else None
for t, c in msgs.most_common():
    r = sib1(np.array(t)); print(c, 'x', len(t), 'bits: plmns', r and r['plmns'], 'barred', r and r['barred'])
    if f: print(c, r, file=f)
