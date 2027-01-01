/*
 * JIT for the register VM: the assembler for x86-64 (SSE2; roundsd when the processor has SSE4.1).
 */
#include "quickjs-jit.h"

#if QJS_JIT && JJ_X64
#include "quickjs-jit-asm.h"

static void b1(JAsm *A, int v)
{
    if (A->len < A->cap)
        A->buf[A->len++] = (uint8_t)v;
    else
        A->failed = 1;
}

static void b4(JAsm *A, uint32_t v) { ja_bytes(A, &v, 4); }

static void rex(JAsm *A, int w, int reg, int idx, int rm, int force)
{
    int r = 0x40 | (w ? 8 : 0) | (reg >> 3 & 1) << 2 | (idx >> 3 & 1) << 1 | (rm >> 3 & 1);

    if (r != 0x40 || force)
        b1(A, r);
}

static void modrm(JAsm *A, int mod, int reg, int rm) { b1(A, mod << 6 | (reg & 7) << 3 | (rm & 7)); }

/* The operand bytes of [base + off]. */
static void mem(JAsm *A, int reg, int base, int32_t off)
{
    int mod = off == 0 && (base & 7) != 5 ? 0 : off == (int8_t)off ? 1 : 2;

    modrm(A, mod, reg, base);
    if ((base & 7) == 4)
        b1(A, 0x24);
    if (mod == 1)
        b1(A, off);
    else if (mod == 2)
        b4(A, (uint32_t)off);
}

/* [base + idx << scale] */
static void memx(JAsm *A, int reg, int base, int idx, int scale)
{
    int mod = (base & 7) == 5;

    modrm(A, mod, reg, 4);
    b1(A, scale << 6 | (idx & 7) << 3 | (base & 7));
    if (mod)
        b1(A, 0);
}

static void memxo(JAsm *A, int reg, int base, int idx, int scale, int32_t off)
{
    int mod = off == 0 && (base & 7) != 5 ? 0 : off == (int8_t)off ? 1 : 2;

    modrm(A, mod, reg, 4);
    b1(A, scale << 6 | (idx & 7) << 3 | (base & 7));
    if (mod == 1)
        b1(A, off);
    else if (mod == 2)
        b4(A, (uint32_t)off);
}

static void rr(JAsm *A, int w, int op, int reg, int rm)
{
    rex(A, w, reg, 0, rm, 0);
    b1(A, op);
    modrm(A, 3, reg, rm);
}

static void rm(JAsm *A, int w, int op, int reg, int base, int32_t off)
{
    rex(A, w, reg, 0, base, 0);
    b1(A, op);
    mem(A, reg, base, off);
}

/* Put `n` bytes that do nothing at `at`; returns the position behind them. */
static uint32_t fill(uint8_t *buf, uint32_t at, uint32_t n)
{
    static const uint8_t nops[9][9] = {
        { 0x90 }, { 0x66, 0x90 }, { 0x0f, 0x1f, 0x00 }, { 0x0f, 0x1f, 0x40, 0 }, { 0x0f, 0x1f, 0x44, 0, 0 }, { 0x66, 0x0f, 0x1f, 0x44, 0, 0 },
        { 0x0f, 0x1f, 0x80, 0, 0, 0, 0 }, { 0x0f, 0x1f, 0x84, 0, 0, 0, 0, 0 }, { 0x66, 0x0f, 0x1f, 0x84, 0, 0, 0, 0, 0 },
    };
    uint32_t k;

    for (; n != 0; n -= k, at += k) {
        k = n > 9 ? 9 : n;
        memcpy(buf + at, nops[k - 1], k);
    }
    return at;
}

/* As few instructions as there can be. They are not part of a filling, which may get shorter. */
void ja_nops(JAsm *A, uint32_t bytes)
{
    static const uint8_t none[16];
    uint32_t at = A->len;

    if (bytes > sizeof(none)) {
        A->failed = 1;
        return;
    }
    ja_bytes(A, none, bytes);
    if (!A->failed)
        fill(A->buf, at, bytes);
}

void ja_align(JAsm *A, uint32_t to)
{
    static const uint8_t none[16];
    JAMove m;

    if (to != 16) {
        A->failed = 1;                      /* what ja_fixup makes it again */
        return;
    }
    if (A->len < A->guard)
        ja_nops(A, A->guard - A->len);
    m.at = A->len;
    m.by = (0u - A->len) & 15;
    ja_bytes(A, none, m.by);
    if (A->failed || !jj_push(A->a, &A->pads, m)) {
        A->failed = 1;
        return;
    }
    fill(A->buf, m.at, m.by);
}

/* The bytes of a jump with room for any distance, by the last one of its opcode; or of what ja_wpad makes, which stays right behind a call. */
static uint32_t jump_size(uint8_t op) { return op >= 0xe8 ? 5 : op == 0xa9 ? 8 : 6; }

/* The pieces between two jumps are short: 16 bytes at a time, with room for that behind both ends. */
static inline void copy_code(const JAsm *A, uint8_t *to, uint32_t at, uint32_t n)
{
    const uint8_t *from = A->buf + at;
    uint32_t i;

    if (at + n + 16 > A->cap) {
        memcpy(to, from, n);
        return;
    }
    for (i = 0; i < n; i += 16)
        memcpy(to + i, from + i, 16);
}

/* Some processors keep the decoded form of 32 bytes only when no jump crosses their end or stops at it, a comparison joined with the jump
   included: else they decode them each time they run. The jumps with a short form are chosen (A->fix.kind), with distances that do not count what is
   put in here: one that gets too far has its long form back, and the layout is made again. 0: no memory. */
static int even_jumps(JAsm *A)
{
    JAFix *f = A->fix.v;
    uint32_t i, p, rd, wr, room = A->len + 16 * A->pads.n;
    uint8_t *out;
    int again;

    A->nmovedix = (A->len >> 6) + 1;
    A->movedix = jj_alloc_raw(A->a, A->nmovedix * sizeof(uint32_t));
    if (A->movedix == NULL)
        return 0;
    do {
        again = 0;
        A->moves.n = 0;
        for (i = p = rd = wr = 0; i < A->fix.n || p < A->pads.n;) {
            JAMove m;

            if (p < A->pads.n && (i == A->fix.n || A->pads.v[p].at < f[i].at)) {
                m.at = A->pads.v[p].at + A->pads.v[p].by;
                wr = (wr + A->pads.v[p].at - rd + 15) & ~15u;
                p++;
            } else {
                uint32_t is = jump_size(A->buf[f[i].at - 1]), size = f[i].kind != 0 ? 2 : is, at = f[i].at + 4 - is - f[i].cmp;

                size += f[i].cmp;
                wr += at - rd;
                f[i].fill = at < A->hot && (wr >> 5) != ((wr + size) >> 5) && size < 32 && is != 8 ? (0u - wr) & 31 : 0;
                if (f[i].fill != 0) {
                    wr += f[i].fill;
                    m.at = at;
                    m.by = at - wr;
                    if (!jj_push(A->a, &A->moves, m))
                        return 0;
                }
                wr += size;
                f[i].end = wr;              /* not ja_moved() of it: that is behind what is put before a jump that follows at once */
                m.at = f[i++].at + 4;
            }
            rd = m.at;
            m.by = rd - wr;
            if (!jj_push(A->a, &A->moves, m))
                return 0;
        }
        for (i = p = 0; i < A->nmovedix; i++) {
            while (p < A->moves.n && A->moves.v[p].at < i << 6)
                p++;
            A->movedix[i] = p;
        }
        for (i = 0; i < A->fix.n; i++)
            if (f[i].kind != 0) {
                int32_t d = (int32_t)(ja_moved(A, A->pos.v[f[i].label]) - f[i].end);

                if (d != (int8_t)d) {
                    f[i].kind = 0;
                    again = 1;
                }
            }
    } while (again);
    for (i = 0; i < A->fix.n; i++)
        room += f[i].fill;
    out = jj_alloc(A->a, room + 32);
    if (out == NULL)
        return 0;
    for (i = p = rd = wr = 0; i < A->fix.n || p < A->pads.n;) {
        if (p < A->pads.n && (i == A->fix.n || A->pads.v[p].at < f[i].at)) {
            uint32_t at = A->pads.v[p].at;

            copy_code(A, out + wr, rd, at - rd);
            wr += at - rd;
            wr = fill(out, wr, (0u - wr) & 15);
            rd = at + A->pads.v[p++].by;
        } else {
            uint32_t is = jump_size(A->buf[f[i].at - 1]), at = f[i].at + 4 - is;

            copy_code(A, out + wr, rd, at - f[i].cmp - rd);
            wr = fill(out, wr + at - f[i].cmp - rd, f[i].fill);
            copy_code(A, out + wr, at - f[i].cmp, f[i].cmp + is);
            wr += f[i].cmp;
            if (f[i].kind != 0) {
                out[wr] = is == 5 ? 0xeb : 0x70 | (A->buf[f[i].at - 1] & 15);
                wr += 2;
            } else {
                wr += is;
            }
            rd = f[i].at + 4;
            f[i].at = wr - (f[i].kind != 0 ? 1 : 4);
            i++;
        }
    }
    memcpy(out + wr, A->buf + rd, A->len - rd);
    A->len = wr + A->len - rd;
    A->buf = out;
    A->cap = room + 16;
    return 1;
}

/* How far a jump goes at most, in its short form and with those between short that are by now: fix `i` to position `t`. Filling only gets less by it. */
static int64_t short_far(JAsm *A, uint32_t i, uint32_t t)
{
    JAFix *f = A->fix.v;
    uint32_t at = f[i].at, end = at + 4, j;
    int64_t far = t >= end ? (int64_t)t - end : (int64_t)end - t - 1;

    if (far > 127 + 160)
        return far;
    for (j = 0; j < A->pads.n; j++)
        if (t < end ? A->pads.v[j].at >= t && A->pads.v[j].at < at : A->pads.v[j].at >= at && A->pads.v[j].at < t)
            far += 15;
    if (t >= end) {
        for (j = i + 1; j < A->fix.n && f[j].at + 4 <= t; j++)
            far -= f[j].kind == 0 ? 0 : f[j].kind - 2;
    } else {
        far -= A->buf[at - 1] == 0xe9 ? 3 : 4;
        for (j = i; j-- > 0 && f[j].at >= t + 2;)
            far -= f[j].kind == 0 ? 0 : f[j].kind - 2;
    }
    return far;
}

/* Jumps that are short because others between them and where they go to are; and long ones to one of the ends of the code, when the next jump
   that goes there on the same condition is near: that is as good. Returns how many. */
static uint32_t more_short(JAsm *A)
{
    JAFix *f = A->fix.v;
    uint32_t n = 0, i, j, k;
    int again;

    do {
        again = 0;
        for (i = k = 0; i < A->fix.n; i++) {
            uint32_t t = A->pos.v[f[i].label], at = f[i].at, op = A->buf[at - 1], via = 0;

            while (k < A->keep.n && A->keep.v[k] + JJ_PATCH_BYTES <= at - 2)
                k++;
            if (f[i].kind != 0 || op == 0xe8 || (k < A->keep.n && A->keep.v[k] < at + 4))
                continue;
            if (short_far(A, i, t) > 127) {
                if (op == 0xe9 || at >= A->ends || t < A->ends)
                    continue;
                for (j = i + 1; j < A->fix.n && f[j].at < at + 127 + 160; j++)
                    if (f[j].label == f[i].label && A->buf[f[j].at - 1] == op)
                        break;
                if (j == A->fix.n || f[j].at >= at + 127 + 160 || short_far(A, i, f[j].at - 2) > 127)
                    continue;
                via = j + 1;
            }
            f[i].via = via;
            f[i].kind = op == 0xe9 ? 5 : 6;
            again = 1;
            n++;
        }
    } while (again);
    return n;
}

/* Jumps to a jump go where that one goes. */
static void thread_jumps(JAsm *A)
{
    JAFix *f = A->fix.v;
    uint32_t i, hops;

    for (i = 0; i < A->fix.n; i++)
        for (hops = 0; hops < 4; hops++) {
            uint32_t t = A->pos.v[f[i].label], lo = 0, hi = A->fix.n;

            if (t == JN_NONE || t >= A->len || A->buf[t] != 0xe9)
                break;
            while (lo < hi) {
                uint32_t mid = (lo + hi) / 2;

                if (f[mid].at <= t)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            if (lo == A->fix.n || f[lo].at != t + 1 || lo == i || A->buf[f[i].at - 1] == 0xe8)
                break;
            f[i].label = f[lo].label;
        }
}

int ja_fixup(JAsm *A)
{
    uint32_t i, k, p, rd = 0, wr = 0, n = 0;
    JAFix *f = A->fix.v;

    thread_jumps(A);
    for (i = k = 0; i < A->fix.n; i++) {
        uint32_t t = A->pos.v[f[i].label], at = f[i].at, op = A->buf[at - 1];
        int64_t d = (int64_t)t - (at + 4), far = d < 0 ? -d - 1 : d;

        if (t == JN_NONE)
            return 0;
        f[i].kind = 0;
        if (op == 0xe8 || op == 0xa9 || far > 127)
            continue;
        for (p = 0; p < A->pads.n; p++)
            if (d < 0 ? A->pads.v[p].at >= t && A->pads.v[p].at < at : A->pads.v[p].at >= at && A->pads.v[p].at < t)
                far += 15;
        while (k < A->keep.n && A->keep.v[k] + JJ_PATCH_BYTES <= at - 2)
            k++;
        if (far > 127 || (k < A->keep.n && A->keep.v[k] < at + 4))
            continue;
        f[i].kind = op == 0xe9 ? 5 : 6;     /* what it takes now */
        n++;
    }
    if (A->link)
        n += more_short(A);
    if (A->lines && A->fix.n != 0) {
        if (!even_jumps(A))
            return 0;
        n = 0;
        goto moved;
    }
    for (i = p = 0; n != 0 && (i < A->fix.n || p < A->pads.n);) {
        JAMove m;

        if (p < A->pads.n && (i == A->fix.n || A->pads.v[p].at < f[i].at)) {
            uint32_t at = A->pads.v[p].at;

            memmove(A->buf + wr, A->buf + rd, at - rd);
            wr += at - rd;
            rd = at + A->pads.v[p].by;
            wr = fill(A->buf, wr, (0u - wr) & 15);
            p++;
        } else {
            uint32_t len = f[i].kind, end = f[i].at + 4;

            if (len == 0) {
                f[i++].at -= rd - wr;
                continue;
            }
            memmove(A->buf + wr, A->buf + rd, end - len - rd);
            wr += end - len - rd;
            rd = end;
            A->buf[wr] = len == 5 ? 0xeb : 0x70 | (A->buf[f[i].at - 1] & 15);
            f[i++].at = wr + 1;
            wr += 2;
        }
        m.at = rd;
        m.by = rd - wr;
        if (!jj_push(A->a, &A->moves, m))
            return 0;
    }
    if (n != 0) {
        memmove(A->buf + wr, A->buf + rd, A->len - rd);
        A->len -= rd - wr;
    moved:
        for (i = 0; i < A->pos.n; i++)
            if (A->pos.v[i] != JN_NONE)
                A->pos.v[i] = ja_moved(A, A->pos.v[i]);
        for (i = 0; i < A->rel.n; i++)
            A->rel.v[i].pos = ja_moved(A, A->rel.v[i].pos);
        for (i = 0; i < A->lrel.n; i++)
            A->lrel.v[i].pos = ja_moved(A, A->lrel.v[i].pos);
        for (i = 0; i < A->shared.n; i++)
            A->shared.v[i].pos = ja_moved(A, A->shared.v[i].pos);
    }
    for (i = 0; i < A->fix.n; i++) {
        uint32_t t = A->pos.v[f[i].label], at = f[i].at, j = f[i].via;
        int32_t d;

        if (j-- != 0)
            t = f[j].at - (f[j].kind == 0 && A->buf[f[j].at - 1] != 0xe9 ? 2 : 1);
        d = (int32_t)(t - (at + (f[i].kind ? 1 : 4)));

        if (f[i].kind == 0) {
            memcpy(A->buf + at, &d, 4);
        } else {
            if (d != (int8_t)d)
                return 0;
            A->buf[at] = (uint8_t)d;
        }
    }
    return 1;
}

void ja_mov(JAsm *A, int d, int s) { if (d != s) rr(A, 1, 0x89, s, d); }
void ja_mov32(JAsm *A, int d, int s) { rr(A, 0, 0x89, s, d); }

/* Leaves the flags alone. */
void ja_movi(JAsm *A, int d, uint64_t v)
{
    if (v == (uint32_t)v) {
        rex(A, 0, 0, 0, d, 0);
        b1(A, 0xb8 | (d & 7));
        b4(A, (uint32_t)v);
    } else if ((int64_t)v == (int32_t)v) {
        rex(A, 1, 0, 0, d, 0);
        b1(A, 0xc7);
        modrm(A, 3, 0, d);
        b4(A, (uint32_t)v);
    } else {
        rex(A, 1, 0, 0, d, 0);
        b1(A, 0xb8 | (d & 7));
        ja_bytes(A, &v, 8);
    }
}

/* mov d, [rip + table entry]; the offset is a relocation */
void ja_ldlink(JAsm *A, int d, uint32_t slot)
{
    JReloc r;

    rex(A, 1, d, 0, 0, 0);
    b1(A, 0x8b);
    modrm(A, 0, d, 5);
    r.pos = A->len;
    r.helper = slot;
    if (!jj_push(A->a, &A->lrel, r))
        A->failed = 1;
    b4(A, 0);
}

void ja_twice(JAsm *A, int r) { rr(A, 0, 0x01, r, r); }

/* The displacement of entry `slot`. */
static void rip_slot(JAsm *A, uint32_t slot)
{
    JReloc r;

    r.pos = A->len;
    r.helper = slot;
    if (!jj_push(A->a, &A->lrel, r))
        A->failed = 1;
    b4(A, 0);
}

/* It compares the entry's second byte: the relocation counts from the end of the displacement, and there is one more byte behind it. */
void ja_testlink(JAsm *A, uint32_t slot)
{
    b1(A, 0x80);
    modrm(A, 0, 7, 5);
    rip_slot(A, slot);
    b1(A, 0);
}

void ja_cmplink(JAsm *A, int a, uint32_t slot)
{
    rex(A, 1, a, 0, 0, 0);
    b1(A, 0x3b);
    modrm(A, 0, a, 5);
    rip_slot(A, slot);
}

uint32_t ja_movi_patch(JAsm *A, int d)
{
    uint64_t v = 0;
    uint32_t at;

    rex(A, 1, 0, 0, d, 0);
    b1(A, 0xb8 | (d & 7));
    at = A->len;
    ja_bytes(A, &v, 8);
    return at;
}

/* The opcode of a load: prefix, escape, opcode, width. */
static void load_op(JAsm *A, int sz, int d, int idx, int base)
{
    switch (sz) {
    case JSZ_8: rex(A, 0, d, idx, base, 0); b1(A, 0x0f); b1(A, 0xb6); break;
    case JSZ_8S: rex(A, 0, d, idx, base, 0); b1(A, 0x0f); b1(A, 0xbe); break;
    case JSZ_16: rex(A, 0, d, idx, base, 0); b1(A, 0x0f); b1(A, 0xb7); break;
    case JSZ_16S: rex(A, 0, d, idx, base, 0); b1(A, 0x0f); b1(A, 0xbf); break;
    case JSZ_32: rex(A, 0, d, idx, base, 0); b1(A, 0x8b); break;
    default: rex(A, 1, d, idx, base, 0); b1(A, 0x8b); break;
    }
}

static void store_op(JAsm *A, int sz, int s, int idx, int base)
{
    switch (sz) {
    case JSZ_8: case JSZ_8S: rex(A, 0, s, idx, base, s >= 4); b1(A, 0x88); break;
    case JSZ_16: case JSZ_16S: b1(A, 0x66); rex(A, 0, s, idx, base, 0); b1(A, 0x89); break;
    case JSZ_32: rex(A, 0, s, idx, base, 0); b1(A, 0x89); break;
    default: rex(A, 1, s, idx, base, 0); b1(A, 0x89); break;
    }
}

static int scale_of(int sz)
{
    return sz == JSZ_8 || sz == JSZ_8S ? 0 : sz == JSZ_16 || sz == JSZ_16S ? 1 : sz == JSZ_32 ? 2 : 3;
}

void ja_ld(JAsm *A, int sz, int d, int base, int32_t off) { load_op(A, sz, d, 0, base); mem(A, d, base, off); }
void ja_st(JAsm *A, int sz, int s, int base, int32_t off) { store_op(A, sz, s, 0, base); mem(A, s, base, off); }
void ja_ldx(JAsm *A, int sz, int d, int base, int idx) { load_op(A, sz, d, idx, base); memx(A, d, base, idx, scale_of(sz)); }
void ja_stx(JAsm *A, int sz, int s, int base, int idx) { store_op(A, sz, s, idx, base); memx(A, s, base, idx, scale_of(sz)); }

static const uint8_t alu_op[] = { [JA_ADD] = 0x01, [JA_SUB] = 0x29, [JA_AND] = 0x21, [JA_OR] = 0x09, [JA_XOR] = 0x31 };
static const uint8_t alu_ext[] = { [JA_ADD] = 0, [JA_SUB] = 5, [JA_AND] = 4, [JA_OR] = 1, [JA_XOR] = 6,
                                   [JA_SHL] = 4, [JA_SHR] = 5, [JA_SAR] = 7 };

static void alu2(JAsm *A, int op, int w, int d, int b)
{
    if (op == JA_MUL) {
        rex(A, w, d, 0, b, 0);
        b1(A, 0x0f);
        b1(A, 0xaf);
        modrm(A, 3, d, b);
    } else {
        rr(A, w, alu_op[op], b, d);
    }
}

/* `b` may be S0 for a subtraction or an operation whose operands can be exchanged, not for a shift. */
void ja_op(JAsm *A, int op, int w, int d, int a, int b)
{
    if (op == JA_SHL || op == JA_SHR || op == JA_SAR) {
        /* the amount has to be in cl: exchange it with rcx for one instruction */
        ja_mov(A, JR_S0, a);
        if (b != 1)
            rr(A, 1, 0x87, 1, b);
        rex(A, w, 0, 0, JR_S0, 0);
        b1(A, 0xd3);
        modrm(A, 3, alu_ext[op], JR_S0);
        if (b != 1)
            rr(A, 1, 0x87, 1, b);
        ja_mov(A, d, JR_S0);
        return;
    }
    if (d == b && d != a) {
        if (op == JA_SUB && b == JR_S0) {
            /* a - S0 = -S0 + a */
            rex(A, w, 0, 0, JR_S0, 0);
            b1(A, 0xf7);
            modrm(A, 3, 3, JR_S0);
            alu2(A, JA_ADD, w, JR_S0, a);
            return;
        }
        if (op == JA_SUB) {
            ja_mov(A, JR_S0, a);
            alu2(A, op, w, JR_S0, b);
            ja_mov(A, d, JR_S0);
            return;
        }
        b = a;
    } else {
        ja_mov(A, d, a);
    }
    alu2(A, op, w, d, b);
}

static void mul_imm(JAsm *A, int w, int d, int a, int32_t v)
{
    rex(A, w, d, 0, a, 0);
    b1(A, v == (int8_t)v ? 0x6b : 0x69);
    modrm(A, 3, d, a);
    if (v == (int8_t)v)
        b1(A, v);
    else
        b4(A, (uint32_t)v);
}

void ja_opi(JAsm *A, int op, int w, int d, int a, int32_t v)
{
    uint32_t at;

    if (op == JA_MUL && v > 0) {
        int k = __builtin_ctz((uint32_t)v);

        if (v == 1 << k) {
            ja_opi(A, JA_SHL, w, d, a, k);
            return;
        }
        if (v == 3 || v == 5 || v == 9) {
            /* lea d, [a + a * (v - 1)] */
            rex(A, w, d, a, a, 0);
            b1(A, 0x8d);
            memx(A, d, a, a, v == 3 ? 1 : v == 5 ? 2 : 3);
            return;
        }
        /* two short instructions are done before a multiplication is */
        if (d != a && (((uint32_t)v + 1) & (uint32_t)v) == 0) {
            ja_opi(A, JA_SHL, w, d, a, __builtin_ctz((uint32_t)v + 1));
            alu2(A, JA_SUB, w, d, a);
            return;
        }
        if (d != a && ((v - 1) & (v - 2)) == 0) {
            ja_opi(A, JA_SHL, w, d, a, __builtin_ctz((uint32_t)v - 1));
            alu2(A, JA_ADD, w, d, a);
            return;
        }
    }
    if (op == JA_MUL) {
        mul_imm(A, w, d, a, v);
        return;
    }
    if (op == JA_SUB && d != a && v != INT32_MIN) {
        op = JA_ADD;
        v = -v;
    }
    if (op == JA_ADD && d != a) {
        /* lea d, [a + v] */
        rex(A, w, d, 0, a, 0);
        b1(A, 0x8d);
        if (v == (int8_t)v) {
            modrm(A, 1, d, a);
            if ((a & 7) == 4)
                b1(A, 0x24);
            b1(A, v);
        } else {
            modrm(A, 2, d, a);
            if ((a & 7) == 4)
                b1(A, 0x24);
            b4(A, (uint32_t)v);
        }
        return;
    }
    ja_mov(A, d, a);
    at = A->len;
    rex(A, w, 0, 0, d, 0);
    if (op == JA_SHL || op == JA_SHR || op == JA_SAR || op == JA_ROR) {
        b1(A, 0xc1);
        modrm(A, 3, op == JA_ROR ? 1 : alu_ext[op], d);
        b1(A, v & (w ? 63 : 31));
    } else if (v == (int8_t)v) {
        b1(A, 0x83);
        modrm(A, 3, alu_ext[op], d);
        b1(A, v);
    } else {
        b1(A, 0x81);
        modrm(A, 3, alu_ext[op], d);
        b4(A, (uint32_t)v);
    }
    if (op == JA_AND) {
        A->cmp0 = at;                   /* the processor joins it with a jump behind it, as it does a comparison */
        A->cmp1 = A->len;
    }
    if (op == JA_AND && v >= 0) {
        A->zat = A->len;                /* the flags are those of the result */
        A->zr = (uint32_t)d;
    }
}

void ja_neg(JAsm *A, int d, int a)
{
    ja_mov32(A, d, a);
    rex(A, 0, 0, 0, d, 0);
    b1(A, 0xf7);
    modrm(A, 3, 3, d);
}

void ja_ovf(JAsm *A, int op, int d, int a, int b, uint32_t label)
{
    if (op == JA_SUB && d == b && d != a) {
        ja_mov(A, JR_S0, a);
        alu2(A, op, 0, JR_S0, b);
        ja_mov(A, d, JR_S0);        /* a move keeps the flags */
    } else {
        ja_op(A, op, 0, d, a, b);
    }
    ja_jcc(A, JCC_O, label);
}

void ja_ovfi(JAsm *A, int op, int d, int a, int32_t v, uint32_t label)
{
    if (op == JA_MUL) {
        mul_imm(A, 0, d, a, v);     /* shifts and address forms do not tell whether the product fits */
    } else {
        ja_mov(A, d, a);            /* the address form of an addition sets no flags */
        ja_opi(A, op, 0, d, d, v);
    }
    ja_jcc(A, JCC_O, label);
}

/* From here on to where the function ends is a comparison the processor runs as one with a jump right behind it. */
#define JOINS(what) do { uint32_t at_ = A->len; what; A->cmp0 = at_; A->cmp1 = A->len; } while (0)

void ja_tsti(JAsm *A, int a, uint32_t mask)
{
    uint32_t at = A->len;

    if (mask <= 0xff) {
        rex(A, 0, 0, 0, a, a >= 4);
        b1(A, 0xf6);
        modrm(A, 3, 0, a);
        b1(A, (int)mask);
    } else {
        rex(A, 0, 0, 0, a, 0);
        b1(A, 0xf7);
        modrm(A, 3, 0, a);
        b4(A, mask);
    }
    A->cmp0 = at;
    A->cmp1 = A->len;
}

void ja_cmp(JAsm *A, int w, int a, int b) { JOINS(rr(A, w, 0x39, b, a)); }

void ja_cmpi(JAsm *A, int w, int a, int32_t v)
{
    if (v == 0 && A->zat == A->len && A->zr == (uint32_t)a)
        return;
    if (v == 0) {
        JOINS(rr(A, w, 0x85, a, a));        /* test: the same flags, a byte less */
        return;
    }
    A->cmp0 = A->len;
    rex(A, w, 0, 0, a, 0);
    if (v == (int8_t)v) {
        b1(A, 0x83);
        modrm(A, 3, 7, a);
        b1(A, v);
    } else {
        b1(A, 0x81);
        modrm(A, 3, 7, a);
        b4(A, (uint32_t)v);
    }
    A->cmp1 = A->len;
}

void ja_cmpm32(JAsm *A, int a, int base, int32_t off) { JOINS(rm(A, 0, 0x3b, a, base, off)); }

void ja_cmpm64(JAsm *A, int a, int base, int32_t off) { JOINS(rm(A, 1, 0x3b, a, base, off)); }
void ja_andm64(JAsm *A, int d, int base, int32_t off) { rm(A, 1, 0x23, d, base, off); }
void ja_stepm32(JAsm *A, int base, int32_t off, int down) { rm(A, 0, 0xff, down != 0, base, off); }

void ja_stepm16(JAsm *A, int base, int32_t off, int down)
{
    b1(A, 0x66);
    rm(A, 0, 0xff, down != 0, base, off);
}

void ja_cmpmi16(JAsm *A, int base, int32_t off, int32_t v)
{
    b1(A, 0x66);
    if (v == (int8_t)v) {
        rm(A, 0, 0x83, 7, base, off);
        b1(A, v & 0xff);
    } else {
        rm(A, 0, 0x81, 7, base, off);
        b1(A, v & 0xff);
        b1(A, v >> 8 & 0xff);
    }
}

void ja_cmpmi32(JAsm *A, int base, int32_t off, int32_t v)
{
    if (v == (int8_t)v) {
        rm(A, 0, 0x83, 7, base, off);
        b1(A, v & 0xff);
        return;
    }
    rm(A, 0, 0x81, 7, base, off);
    b4(A, (uint32_t)v);
}

/* cmp word [base + 8 * idx + 6], tag */
static void cmp_top(JAsm *A, int base, int idx, int32_t off, int tag)
{
    b1(A, 0x66);
    if (idx < 0) {
        rm(A, 0, 0x83, 7, base, off + 6);
    } else {
        rex(A, 0, 0, idx, base, 0);
        b1(A, 0x83);
        modrm(A, 1, 7, 4);
        b1(A, 3 << 6 | (idx & 7) << 3 | (base & 7));
        b1(A, 6);
    }
    b1(A, tag);
}

void ja_ldt(JAsm *A, int d, int base, int idx, int32_t off, int tag, uint32_t bad)
{
    cmp_top(A, base, idx, off, tag);
    ja_jcc(A, JCC_NE, bad);
    if (idx < 0) {
        ja_ld(A, tag == 0 ? JSZ_64 : JSZ_32, d, base, off);
    } else {
        load_op(A, tag == 0 ? JSZ_64 : JSZ_32, d, idx, base);
        memx(A, d, base, idx, 3);
    }
}

void ja_testi(JAsm *A, int sz, int base, int32_t off, uint32_t mask)
{
    /* one byte is enough when all bits lie in one */
    if (sz != JSZ_8 && (mask & 0xff) == 0 && (mask >> 8 & 0xff) == mask >> 8) {
        off += 1;
        mask >>= 8;
        sz = JSZ_8;
    } else if (mask == (mask & 0xff)) {
        sz = JSZ_8;
    }
    if (sz == JSZ_8) {
        rm(A, 0, 0xf6, 0, base, off);
        b1(A, (int)mask);
    } else {
        rm(A, 0, 0xf7, 0, base, off);       /* also for 16 bits: what follows them in the object is not in the mask */
        b4(A, mask);
    }
}

static const uint8_t x64_cc[] = { [JCC_EQ] = 4, [JCC_NE] = 5, [JCC_LT] = 0xc, [JCC_LE] = 0xe, [JCC_GT] = 0xf, [JCC_GE] = 0xd, [JCC_B] = 2,
                                  [JCC_BE] = 6, [JCC_A] = 7, [JCC_AE] = 3, [JCC_O] = 0, [JCC_NO] = 1, [JCC_S] = 8 };

static void jump_to(JAsm *A, uint32_t label)
{
    ja_need_fix(A, A->len, label, 0);
    b4(A, 0);
}

static void jcc_raw(JAsm *A, int cc, uint32_t label)
{
    b1(A, 0x0f);
    b1(A, 0x80 | cc);
    jump_to(A, label);
}

void ja_jcc(JAsm *A, int cc, uint32_t label) { jcc_raw(A, x64_cc[cc], label); }

static void setcc_raw(JAsm *A, int cc, int d)
{
    rex(A, 0, 0, 0, d, d >= 4);
    b1(A, 0x0f);
    b1(A, 0x90 | cc);
    modrm(A, 3, 0, d);
}

static void zext8(JAsm *A, int d)
{
    rex(A, 0, d, 0, d, d >= 4);
    b1(A, 0x0f);
    b1(A, 0xb6);
    modrm(A, 3, d, d);
}

void ja_setcc(JAsm *A, int cc, int d)
{
    setcc_raw(A, x64_cc[cc], d);
    zext8(A, d);
}

void ja_sxt(JAsm *A, int d, int a) { rr(A, 1, 0x63, d, a); }

void ja_cmov(JAsm *A, int cc, int d, int s)
{
    rex(A, 1, d, 0, s, 0);
    b1(A, 0x0f);
    b1(A, 0x40 | x64_cc[cc]);
    modrm(A, 3, d, s);
}

void ja_lea(JAsm *A, int d, int base, int idx, int sh, int32_t off)
{
    rex(A, 1, d, idx, base, 0);
    b1(A, 0x8d);
    memxo(A, d, base, idx, sh, off);
}

void ja_addx(JAsm *A, int d, int base, int idx, int32_t off)
{
    rex(A, 1, d, idx, base, 0);
    b1(A, 0x03);
    memxo(A, d, base, idx, 3, off);
}

void ja_twice1(JAsm *A, int d, int a)
{
    rex(A, 0, d, a, a, 0);
    b1(A, 0x8d);
    memxo(A, d, a, a, 0, 1);
}

int ja_mema(JAsm *A, int st, int sz, int r, int base, int idx, int sh, int32_t off)
{
    if (sz == JM_F64) {
        b1(A, 0xf2);
        rex(A, 0, r, idx, base, 0);
        b1(A, 0x0f);
        b1(A, st ? 0x11 : 0x10);
    } else if (st) {
        store_op(A, sz, r, idx, base);
    } else {
        load_op(A, sz, r, idx, base);
    }
    memxo(A, r, base, idx, sh, off);
    return 1;
}

void ja_jmp(JAsm *A, uint32_t label)
{
    b1(A, 0xe9);
    jump_to(A, label);
    A->stop = A->len;
}

void ja_addm32(JAsm *A, int base, int32_t off, int32_t v)
{
    /* as a subtraction, so that "zero or less" can be tested afterwards */
    rm(A, 0, 0x81, 5, base, off);
    b4(A, (uint32_t)-v);
}

/* ---- doubles ---- */

static void sse(JAsm *A, int prefix, int w, int op, int reg, int rmreg)
{
    if (prefix)
        b1(A, prefix);
    rex(A, w, reg, 0, rmreg, 0);
    b1(A, 0x0f);
    b1(A, op);
    modrm(A, 3, reg, rmreg);
}

static void sse_mem(JAsm *A, int prefix, int op, int reg, int base, int32_t off)
{
    b1(A, prefix);
    rex(A, 0, reg, 0, base, 0);
    b1(A, 0x0f);
    b1(A, op);
    mem(A, reg, base, off);
}

static void sse_memx(JAsm *A, int prefix, int op, int reg, int base, int idx, int scale)
{
    b1(A, prefix);
    rex(A, 0, reg, idx, base, 0);
    b1(A, 0x0f);
    b1(A, op);
    memx(A, reg, base, idx, scale);
}

void ja_fmov(JAsm *A, int d, int s) { if (d != s) sse(A, 0, 0, 0x28, d, s); }
void ja_fld(JAsm *A, int d, int base, int32_t off) { sse_mem(A, 0xf2, 0x10, d, base, off); }
void ja_fst(JAsm *A, int s, int base, int32_t off) { sse_mem(A, 0xf2, 0x11, s, base, off); }

void ja_fldx(JAsm *A, int single, int d, int base, int idx)
{
    if (single) {
        sse_memx(A, 0xf3, 0x10, d, base, idx, 2);
        sse(A, 0xf3, 0, 0x5a, d, d);            /* cvtss2sd */
    } else {
        sse_memx(A, 0xf2, 0x10, d, base, idx, 3);
    }
}

void ja_fstx(JAsm *A, int single, int s, int base, int idx)
{
    if (single) {
        sse(A, 0xf2, 0, 0x5a, JF_S0, s);        /* cvtsd2ss */
        sse_memx(A, 0xf3, 0x11, JF_S0, base, idx, 2);
    } else {
        sse_memx(A, 0xf2, 0x11, s, base, idx, 3);
    }
}

void ja_fop(JAsm *A, int op, int d, int a, int b)
{
    static const uint8_t code[] = { [JFO_ADD] = 0x58, [JFO_SUB] = 0x5c, [JFO_MUL] = 0x59, [JFO_DIV] = 0x5e };

    if (d == b && d != a) {
        if (op == JFO_ADD || op == JFO_MUL) {
            /* for two NaNs the first operand wins, but every NaN here reads the same to a program */
            b = a;
        } else {
            ja_fmov(A, JF_S1, b);
            b = JF_S1;
            ja_fmov(A, d, a);
        }
    } else {
        ja_fmov(A, d, a);
    }
    sse(A, 0xf2, 0, code[op], d, b);
}

void ja_fpick(JAsm *A, int gt, int d, int a, int b)
{
    int t = d == b && d != a ? JF_S1 : d;

    ja_fmov(A, t, a);
    sse(A, 0xf2, 0, gt ? 0x5f : 0x5d, t, b);
    ja_fmov(A, d, t);
}

void ja_fminmax(JAsm *A, int max, int d, int a, int b)
{
    uint32_t apart = ja_label(A), nan = ja_label(A), done = ja_label(A);
    int o = d == b ? a : b;

    sse(A, 0x66, 0, 0x2e, a, b);                /* ucomisd: "equal" also when one is NaN */
    ja_jcc(A, JCC_NE, apart);
    jcc_raw(A, 0xa, nan);
    if (d != b)
        ja_fmov(A, d, a);
    sse(A, 0x66, 0, max ? 0x54 : 0x56, d, o);   /* zeros of either sign, or one number twice: the signs put together */
    ja_jmp(A, done);
    ja_bind(A, nan);
    if (d != b)
        ja_fmov(A, d, a);
    sse(A, 0xf2, 0, 0x58, d, o);
    ja_jmp(A, done);
    ja_bind(A, apart);
    ja_fpick(A, max, d, a, b);
    ja_bind(A, done);
}

/* ---- vectors ---- */

static void sse_imm(JAsm *A, int op, int reg, int rmreg, int v)
{
    sse(A, 0x66, 0, op, reg, rmreg);
    b1(A, v);
}

static void sse38(JAsm *A, int op, int reg, int rmreg)
{
    b1(A, 0x66);
    rex(A, 0, reg, 0, rmreg, 0);
    b1(A, 0x0f);
    b1(A, 0x38);
    b1(A, op);
    modrm(A, 3, reg, rmreg);
}

void ja_vop(JAsm *A, int op, int d, int a, int b)
{
    static const uint8_t code[] = { [VO_ADD] = 0xfe, [VO_SUB] = 0xfa, [VO_AND] = 0xdb, [VO_OR] = 0xeb, [VO_XOR] = 0xef,
                                    [VO_FADD] = 0x58, [VO_FSUB] = 0x5c, [VO_FMUL] = 0x59, [VO_FDIV] = 0x5e, [VO_FMIN] = 0x5d, [VO_FMAX] = 0x5f };

    if (op >= VO_FSQRT) {
        if (op == VO_FSQRT) {
            sse(A, 0x66, 0, 0x51, d, a);
        } else if (op >= VO_FNEAR) {
            b1(A, 0x66);
            rex(A, 0, d, 0, a, 0);
            b1(A, 0x0f);
            b1(A, 0x3a);
            b1(A, 0x09);
            modrm(A, 3, d, a);
            b1(A, op - VO_FNEAR);
        } else {
            /* all ones, moved until only the sign is left, or all but the sign */
            sse(A, 0x66, 0, 0x76, JF_S1, JF_S1);
            sse_imm(A, 0x73, op == VO_FNEG ? 6 : 2, JF_S1, op == VO_FNEG ? 63 : 1);
            ja_fmov(A, d, a);
            sse(A, 0x66, 0, op == VO_FNEG ? 0x57 : 0x54, d, JF_S1);
        }
        return;
    }

    if ((op == VO_MIN || op == VO_MAX) && !A->sse41) {
        /* a mask of the lanes in which a is larger picks from both */
        ja_fmov(A, JF_S0, a);
        sse(A, 0x66, 0, 0x66, JF_S0, b);
        ja_fmov(A, JF_S1, JF_S0);
        sse(A, 0x66, 0, 0xdf, JF_S1, op == VO_MAX ? b : a);
        sse(A, 0x66, 0, 0xdb, JF_S0, op == VO_MAX ? a : b);
        sse(A, 0x66, 0, 0xeb, JF_S0, JF_S1);
        ja_fmov(A, d, JF_S0);
        return;
    }
    if (d == b && d != a) {
        if (op == VO_SUB || op == VO_FSUB || op == VO_FDIV || op == VO_FMIN || op == VO_FMAX) {
            ja_fmov(A, JF_S1, b);
            b = JF_S1;
            ja_fmov(A, d, a);
        } else {
            b = a;
        }
    } else {
        ja_fmov(A, d, a);
    }
    if (op == VO_MUL || op == VO_MIN || op == VO_MAX)
        sse38(A, op == VO_MUL ? 0x40 : op == VO_MIN ? 0x39 : 0x3d, d, b);
    else
        sse(A, 0x66, 0, code[op], d, b);
}

void ja_vshift(JAsm *A, int op, int d, int a, int n)
{
    ja_fmov(A, d, a);
    sse_imm(A, 0x72, op == JA_SHL ? 6 : op == JA_SHR ? 2 : 4, d, n);
}

void ja_vsplat(JAsm *A, int f64, int d, int s)
{
    if (f64) {
        ja_fmov(A, d, s);
        sse(A, 0x66, 0, 0x14, d, d);
    } else {
        sse(A, 0x66, 0, 0x6e, d, s);
        sse_imm(A, 0x70, d, d, 0);
    }
}

void ja_vmem(JAsm *A, int st, int r, int base, int idx, int sh, int32_t off)
{
    if (idx < 0) {
        sse_mem(A, 0xf3, st ? 0x7f : 0x6f, r, base, off);
        return;
    }
    b1(A, 0xf3);
    rex(A, 0, r, idx, base, 0);
    b1(A, 0x0f);
    b1(A, st ? 0x7f : 0x6f);
    memxo(A, r, base, idx, sh, off);
}

/* An instruction with a vector register and memory; `map`: 0x38, 0x3a or 0 for the plain ones. */
static void vec_mem(JAsm *A, int prefix, int map, int op, int r, int base, int idx, int sh, int32_t off)
{
    if (prefix)
        b1(A, prefix);
    rex(A, 0, r, idx, base, 0);
    b1(A, 0x0f);
    if (map)
        b1(A, map);
    b1(A, op);
    memxo(A, r, base, idx, sh, off);
}

void ja_vway(JAsm *A, int st, int way, int r, int base, int idx, int sh, int32_t off)
{
    static const uint8_t wide[] = { [VK_U8X4] = 0x31, [VK_S8X4] = 0x21, [VK_U16X4] = 0x33, [VK_S16X4] = 0x23,
                                    [VK_U8X2] = 0x32, [VK_S8X2] = 0x22, [VK_U16X2] = 0x34, [VK_S16X2] = 0x24 };
    int bytes = way == VK_U8X4 || way == VK_S8X4 || way == VK_U8X2 || way == VK_S8X2, sat = way == VK_SATX4 || way == VK_SATX2;

    if (way == VK_FULL) {
        ja_vmem(A, st, r, base, idx, sh, off);
    } else if (way == VK_I32X2) {
        vec_mem(A, st ? 0x66 : 0xf3, 0, st ? 0xd6 : 0x7e, r, base, idx, sh, off);
    } else if (way == VK_F32X2) {
        if (st) {
            sse(A, 0x66, 0, 0x5a, JF_S0, r);
            vec_mem(A, 0x66, 0, 0xd6, JF_S0, base, idx, sh, off);
        } else {
            vec_mem(A, 0, 0, 0x5a, r, base, idx, sh, off);
        }
    } else if (!st) {
        vec_mem(A, 0x66, 0x38, wide[way], r, base, idx, sh, off);
        if (way >= VK_U8X2)
            sse_imm(A, 0x70, r, r, 0x08);                       /* they came as 64-bit ints */
    } else {
        ja_fmov(A, JF_S0, r);
        if (!sat) {
            /* only the low part counts: it is made a number that the packing leaves alone */
            sse_imm(A, 0x72, 6, JF_S0, bytes ? 24 : 16);
            sse_imm(A, 0x72, bytes ? 2 : 4, JF_S0, bytes ? 24 : 16);
        }
        sse(A, 0x66, 0, 0x6b, JF_S0, JF_S0);
        if (bytes || sat)
            sse(A, 0x66, 0, 0x67, JF_S0, JF_S0);
        if (way == VK_U16X4 || way == VK_S16X4) {
            vec_mem(A, 0x66, 0, 0xd6, JF_S0, base, idx, sh, off);
        } else if (way == VK_U8X2 || way == VK_S8X2 || way == VK_SATX2) {
            vec_mem(A, 0x66, 0x3a, 0x15, JF_S0, base, idx, sh, off);
            b1(A, 0);
        } else {
            vec_mem(A, 0x66, 0, 0x7e, JF_S0, base, idx, sh, off);
        }
    }
}

void ja_vcvt(JAsm *A, int to_int, int d, int a) { sse(A, to_int ? 0x66 : 0xf3, 0, 0xe6, d, a); }

void ja_vbad(JAsm *A, int d, int a)
{
    /* what does not fit becomes the smallest int */
    sse(A, 0x66, 0, 0xe6, JF_S0, a);
    sse(A, 0x66, 0, 0x76, JF_S1, JF_S1);
    sse_imm(A, 0x72, 6, JF_S1, 31);
    sse(A, 0x66, 0, 0x76, JF_S0, JF_S1);
    sse(A, 0, 0, 0x50, d, JF_S0);
}

void ja_vred(JAsm *A, int op, int d, int a)
{
    /* with sse4.1 the other operations use no scratch register; without it both, so halves go through a general one there */
    int k;

    if ((op == VO_MIN || op == VO_MAX) && !A->sse41) {
        ja_f2g(A, d, a);
        sse_imm(A, 0x70, JF_S0, a, 0x4e);
        ja_f2g(A, JR_S0, JF_S0);
        for (k = 0; k < 3; k++) {
            /* d: two lanes, S0: the other two */
            ja_mov(A, JR_S1, k == 1 ? JR_S0 : d);
            if (k != 1)
                ja_opi(A, JA_SHR, 1, JR_S1, JR_S1, 32);
            ja_cmp(A, 0, JR_S1, d);
            ja_cmov(A, op == VO_MAX ? JCC_GT : JCC_LT, d, JR_S1);
            if (k == 0) {
                ja_mov(A, JR_S1, JR_S0);
                ja_opi(A, JA_SHR, 1, JR_S1, JR_S1, 32);
                ja_cmp(A, 0, JR_S1, JR_S0);
                ja_cmov(A, op == VO_MAX ? JCC_GT : JCC_LT, JR_S0, JR_S1);
            } else {
                break;
            }
        }
        ja_mov32(A, d, d);
        return;
    }
    sse_imm(A, 0x70, JF_S0, a, 0x4e);
    ja_vop(A, op, JF_S0, JF_S0, a);
    sse_imm(A, 0x70, JF_S1, JF_S0, 0xb1);
    ja_vop(A, op, JF_S0, JF_S0, JF_S1);
    sse(A, 0x66, 0, 0x7e, JF_S0, d);
}

void ja_bits(JAsm *A, int op, int w, int d, int a)
{
    if (op == JB_SWAP) {
        if (d != a)
            ja_mov(A, d, a);
        rex(A, w, 0, 0, d, 0);
        b1(A, 0x0f);
        b1(A, 0xc8 | (d & 7));
        return;
    }
    /* bsr leaves its result alone for 0, and says so */
    rex(A, 0, JR_S1, 0, a, 0);
    b1(A, 0x0f);
    b1(A, 0xbd);
    modrm(A, 3, JR_S1, a);
    rex(A, 0, 0, 0, JR_S0, 0);
    b1(A, 0xb8 | (JR_S0 & 7));              /* mov, which leaves the flags */
    b1(A, 63); b1(A, 0); b1(A, 0); b1(A, 0);
    ja_cmov(A, JCC_EQ, JR_S1, JR_S0);
    ja_opi(A, JA_XOR, 0, d, JR_S1, 31);
}

void ja_single(JAsm *A, int to, int g, int f)
{
    if (to) {
        sse(A, 0xf2, 0, 0x5a, JF_S0, f);    /* cvtsd2ss */
        sse(A, 0x66, 0, 0x7e, JF_S0, g);
    } else {
        sse(A, 0x66, 0, 0x6e, f, g);
        sse(A, 0xf3, 0, 0x5a, f, f);        /* cvtss2sd */
    }
}

void ja_g2f(JAsm *A, int d, int s) { sse(A, 0x66, 1, 0x6e, d, s); }
void ja_f2g(JAsm *A, int d, int s) { sse(A, 0x66, 1, 0x7e, s, d); }

void ja_fldt(JAsm *A, int d, int base, int idx, int32_t off, uint32_t bad, uint32_t odd)
{
    cmp_top(A, base, idx, off, 0xf);
    ja_jcc(A, JCC_B, bad);
    if (idx < 0)
        ja_fld(A, d, base, off);
    else
        ja_fldx(A, 0, d, base, idx);
    ja_fjcc(A, JCC_NE, d, d, odd);
}

/* The sign bit through a mask made in place: shifts of an all-ones register need no constant. */
static void sign_op(JAsm *A, int d, int a, int neg)
{
    sse(A, 0x66, 0, 0x76, JF_S0, JF_S0);        /* pcmpeqd: all ones */
    b1(A, 0x66);
    rex(A, 0, 0, 0, JF_S0, 0);
    b1(A, 0x0f);
    b1(A, 0x73);                                /* psllq by 63, or psrlq by 1 */
    modrm(A, 3, neg ? 6 : 2, JF_S0);
    b1(A, neg ? 63 : 1);
    ja_fmov(A, d, a);
    sse(A, 0, 0, neg ? 0x57 : 0x54, d, JF_S0);  /* xorps, andps */
}

/* The processor's own NaN has a sign. A mask of the signs of those lanes that are NaNs takes it away, without a branch. */
int ja_fstored(JAsm *A, int d, int s)
{
    ja_fmov(A, d, s);
    sse_imm(A, 0xc2, d, d, 3);                  /* cmpunordpd: all ones in the lane of a NaN */
    sse_imm(A, 0x73, 6, d, 63);                 /* psllq */
    sse(A, 0x66, 0, 0x55, d, s);                /* andnpd: s without these bits */
    return d;
}

void ja_fneg(JAsm *A, int d, int a) { sign_op(A, d, a, 1); }
void ja_fabs(JAsm *A, int d, int a) { sign_op(A, d, a, 0); }
void ja_fsqrt(JAsm *A, int d, int a) { sse(A, 0xf2, 0, 0x51, d, a); }

int ja_fround(JAsm *A, int mode, int d, int a)
{
    if (!A->sse41)
        return 0;
    b1(A, 0x66);
    rex(A, 0, d, 0, a, 0);
    b1(A, 0x0f);
    b1(A, 0x3a);
    b1(A, 0x0b);
    modrm(A, 3, d, a);
    b1(A, 8 | mode);                            /* 0 nearest, 1 down, 2 up, 3 to zero; no exception flags */
    return 1;
}

#if QJS_WASM
static void ucomisd(JAsm *A, int a, int b) { sse(A, A->single ? 0 : 0x66, 0, 0x2e, a, b); }
#else
static void ucomisd(JAsm *A, int a, int b) { sse(A, 0x66, 0, 0x2e, a, b); }
#endif

/* The compare sets carry for "below or unordered", so every test is written as "above" of the right order. */
static int fcmp_flags(JAsm *A, int cc, int a, int b)
{
    switch (cc) {
    case JCC_GT: ucomisd(A, a, b); return 7;
    case JCC_GE: ucomisd(A, a, b); return 3;
    case JCC_LT: ucomisd(A, b, a); return 7;
    case JCC_LE: ucomisd(A, b, a); return 3;
    case JCC_NGT: ucomisd(A, a, b); return 6;
    case JCC_NGE: ucomisd(A, a, b); return 2;
    case JCC_NLT: ucomisd(A, b, a); return 6;
    case JCC_NLE: ucomisd(A, b, a); return 2;
    default: ucomisd(A, a, b); return -1;
    }
}

void ja_fjcc(JAsm *A, int cc, int a, int b, uint32_t label)
{
    int r = fcmp_flags(A, cc, a, b);

    if (r >= 0) {
        jcc_raw(A, r, label);
    } else if (cc == JCC_EQ) {
        uint32_t over = ja_label(A);

        jcc_raw(A, 0xa, over);
        jcc_raw(A, 4, label);
        ja_bind(A, over);
    } else {
        jcc_raw(A, 0xa, label);
        if (a != b)                             /* a value differs from itself only as a NaN */
            jcc_raw(A, 5, label);
    }
}

void ja_fsetcc(JAsm *A, int cc, int d, int a, int b)
{
    int r = fcmp_flags(A, cc, a, b);

    if (r >= 0) {
        setcc_raw(A, r, d);
    } else {
        setcc_raw(A, cc == JCC_EQ ? 0xb : 0xa, JR_S0);
        setcc_raw(A, cc == JCC_EQ ? 4 : 5, d);
        rr(A, 0, cc == JCC_EQ ? 0x21 : 0x09, JR_S0, d);
    }
    zext8(A, d);
}

void ja_i2f(JAsm *A, int w, int d, int a)
{
    sse(A, 0x66, 0, 0xef, d, d);                /* pxor: no wait for the old value */
    sse(A, 0xf2, w, 0x2a, d, a);
}

void ja_f2i(JAsm *A, int w, int d, int a) { sse(A, 0xf2, w, 0x2c, d, a); }

void ja_f2wrap(JAsm *A, int d, int a, uint32_t cold)
{
    ja_f2i(A, 1, JR_S0, a);
    ja_cmpi(A, 1, JR_S0, 1);                    /* overflows only for the value that means "does not fit" */
    ja_jcc(A, JCC_O, cold);
    ja_mov32(A, d, JR_S0);
}

/* ---- calls and frames ---- */

void ja_call_helper(JAsm *A, int helper)
{
    JReloc r;

    if (A->far) {
        r.helper = ja_link_slot(A, (uint64_t)helper, JLK_HELPER);
        b1(A, 0xff);                            /* call [rip + table entry] */
        b1(A, 0x15);
        r.pos = A->len;
        if (!jj_push(A->a, &A->lrel, r))
            A->failed = 1;
        b4(A, 0);
        return;
    }
    b1(A, 0xe8);
    r.pos = A->len;
    r.helper = (uint32_t)helper;
    if (!jj_push(A->a, &A->rel, r))
        A->failed = 1;
    b4(A, 0);
}

void ja_call_mem(JAsm *A, int base, int32_t off) { rm(A, 0, 0xff, 2, base, off); }
void ja_jmp_mem(JAsm *A, int base, int32_t off) { rm(A, 0, 0xff, 4, base, off); }
void ja_ret_link(JAsm *A) { b1(A, 0xc3); }

void ja_call_label(JAsm *A, uint32_t label)
{
    b1(A, 0xe8);
    jump_to(A, label);
}

void ja_call_shared(JAsm *A, uint32_t key)
{
    JReloc r;

    b1(A, 0xe8);
    r.pos = A->len;
    r.helper = key;
    if (!jj_push(A->a, &A->shared, r))
        A->failed = 1;
    b4(A, 0);
}

void ja_jmp_reg(JAsm *A, int r)
{
    rex(A, 0, 0, 0, r, 0);
    b1(A, 0xff);
    modrm(A, 3, 4, r);
}

void ja_call_reg(JAsm *A, int r)
{
    rex(A, 0, 0, 0, r, 0);
    b1(A, 0xff);
    modrm(A, 3, 2, r);
}

/* A constant of 64 bits, sign extended, into memory. The flags stay. */
void ja_sti(JAsm *A, int base, int32_t off, int32_t v)
{
    rex(A, 1, 0, 0, base, 0);
    b1(A, 0xc7);
    mem(A, 0, base, off);
    b4(A, (uint32_t)v);
}

#if QJS_WASM
void ja_wpad(JAsm *A, uint32_t label)
{
    b4(A, 0xa9841f0f);                          /* nopl distance(%rcx, %rbp, 4): nothing else makes this */
    ja_need_fix(A, A->len, label, 0);
    b4(A, 0);
}
#endif

void ja_prologue(JAsm *A, uint32_t size)
{
    b1(A, 0x55);
    ja_mov(A, JR_FP, JR_SP);
    rex(A, 1, 0, 0, JR_SP, 0);
    b1(A, 0x81);
    modrm(A, 3, 5, JR_SP);
    b4(A, size);
}

void ja_epilogue(JAsm *A)
{
    b1(A, 0xc9);                                /* leave */
    b1(A, 0xc3);
    A->stop = A->len;
}

void ja_exit_jump(JAsm *A, uint32_t common, int32_t at, uint32_t end)
{
    b1(A, 0x50);                                /* push rax */
    if (end == 0)
        return;
    (void)common;
    ja_call_mem(A, JR_CTX, at);
    b1(A, (int)(end & 255));
    b1(A, (int)(end >> 8 & 255));
}

void ja_call_keep(JAsm *A, int helper) { ja_call_helper(A, helper); }

void ja_tail_helper(JAsm *A, int helper)
{
    JReloc r;

    if (A->far) {
        r.helper = ja_link_slot(A, (uint64_t)helper, JLK_HELPER);
        b1(A, 0xff);                            /* jmp [rip + table entry] */
        b1(A, 0x25);
        r.pos = A->len;
        if (!jj_push(A->a, &A->lrel, r))
            A->failed = 1;
    } else {
        b1(A, 0xe9);
        r.helper = (uint32_t)helper | JRL_TAIL;
        r.pos = A->len;
        if (!jj_push(A->a, &A->rel, r))
            A->failed = 1;
    }
    b4(A, 0);
}

void ja_sti32(JAsm *A, uint32_t v, int base, int32_t off)
{
    rm(A, 0, 0xc7, 0, base, off);
    b4(A, v);
}
#if QJS_WASM
#include "quickjs-wasm-x64.inc"
#endif
#endif /* QJS_JIT && JJ_X64 */
