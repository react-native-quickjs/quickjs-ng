/*
 * Template tool: turns an object file of the engine built with QJS_JIT_TPL into quickjs-jit-tpl.h.
 *
 *     tplgen quickjs-tpl.o > quickjs-jit-tpl.h
 *
 * Runs on the build machine and reads 64-bit little-endian ELF for x86-64 or arm64. Every function `regvm_t_*` becomes a template: its
 * bytes, and its relocations as places to fill in. A handler with a reference the installer could not make is left out, and jumped to
 * instead: a template is an optimization only.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "tpl.h"

#define EM_X64 62
#define EM_A64 183
#define SHT_SYMTAB 2
#define SHT_RELA 4
#define SHF_MERGE 0x10
#define SHF_STRINGS 0x20
#define MAX_TPL 1024            /* bytes; above that the jump costs nothing in comparison */

typedef struct { uint32_t name, type; uint64_t flags, addr, off, size; uint32_t link, info; uint64_t align, entsize; } Shdr;
typedef struct { uint32_t name; uint8_t info, other; uint16_t shndx; uint64_t value, size; } Sym;
typedef struct { uint64_t off, info; int64_t add; } Rela;

static const uint8_t *file;
static size_t file_len;
static Shdr *sh;
static int nsh, machine;
static const Sym *syms;
static uint32_t nsyms;
static const char *strs;
static size_t strs_len;

static void die(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    fputs("tplgen: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

static const void *at(uint64_t off, uint64_t size)
{
    if (off > file_len || size > file_len - off)
        die("truncated object file");
    return file + off;
}

static uint64_t rd(const uint8_t *p, int n)
{
    uint64_t v = 0;

    while (n-- > 0)
        v = v << 8 | p[n];
    return v;
}

static void *grow(void *p, uint32_t n, size_t elem)
{
    /* room is made at powers of two */
    if ((n & (n - 1)) == 0) {
        p = realloc(p, (n ? n * 2 : 1) * elem);
        if (p == NULL)
            die("out of memory");
    }
    return p;
}

/* ---- what the templates refer to ---- */

static char **names;            /* of engine symbols */
static uint32_t nnames;
static uint8_t *consts;         /* constants, 16-byte aligned each */
static uint32_t nconsts;
static uint8_t *code;
static uint32_t ncode;
typedef struct Rel { uint32_t at; uint8_t kind, how; uint32_t sym; int32_t add; } Rel;
static Rel *rels;
static uint32_t nrels;

static uint32_t name_index(const char *s)
{
    uint32_t i;

    for (i = 0; i < nnames; i++)
        if (!strcmp(names[i], s))
            return i;
    names = grow(names, nnames, sizeof(*names));
    names[nnames] = strdup(s);
    return nnames++;
}

static uint32_t const_index(const uint8_t *p, uint32_t n)
{
    uint32_t i, k, size = (n + 15) & ~15u;
    uint8_t *q = calloc(1, size);

    memcpy(q, p, n);
    for (i = 0; i + size <= nconsts; i += 16)
        if (!memcmp(consts + i, q, size)) {
            free(q);
            return i;
        }
    i = nconsts;
    for (k = 0; k < size; k++) {
        consts = grow(consts, nconsts, 1);
        consts[nconsts++] = q[k];
    }
    free(q);
    return i;
}

static int is_name(const char *s)
{
    if (*s == 0 || (*s >= '0' && *s <= '9'))
        return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_'))
            return 0;
    return 1;
}

/* Functions from outside quickjs.c that its headers declare. */
static int is_extern_ok(const char *s)
{
    static const char *const ok[] = {
        "memcpy", "memmove", "memset", "memcmp", "strlen", "abort", "fmod", "pow", "floor", "ceil", "trunc", "sqrt", "fabs", "rint", "exp", "log",
        "sin", "cos", "tan", "atan2", "lrint", "malloc", "free", "calloc", "realloc", "snprintf", "clock_gettime",
        "js_dtoa", "js_atod", "lre_exec", "lre_get_capture_count", "lre_get_flags",
    };
    size_t i;

    for (i = 0; i < sizeof(ok) / sizeof(ok[0]); i++)
        if (!strcmp(ok[i], s))
            return 1;
    return 0;
}

static const char *sym_name(const Sym *s) { return s->name < strs_len ? strs + s->name : ""; }

/* The symbol that covers `off` in section `sec`, and how far into it that is. */
static const Sym *covering(int sec, uint64_t off, uint64_t *in)
{
    const Sym *best = NULL;
    uint32_t i;

    for (i = 0; i < nsyms; i++) {
        const Sym *s = &syms[i];
        int type = s->info & 15;

        if (s->shndx != sec || (type != 1 && type != 2) || off < s->value || off >= s->value + (s->size ? s->size : 1))
            continue;
        if (best == NULL || s->value > best->value)
            best = s;
    }
    if (best)
        *in = off - best->value;
    return best;
}

/* What symbol + addend is, seen from the engine. 0: nothing it can name. */
static int resolve(const Sym *s, int64_t add, Rel *r)
{
    const char *n = sym_name(s);
    int type = s->info & 15;

    if (s->shndx == 0) {
        static const struct { const char *name; int kind; } hole[] = {
            { "J_NEXT", TK_NEXT }, { "J_TARGET", TK_TARGET }, { "J_U8", TK_U8 }, { "J_S8", TK_S8 }, { "J_U16", TK_U16 }, { "J_S32", TK_S32 },
        };
        size_t i;

        for (i = 0; i < sizeof(hole) / sizeof(hole[0]); i++)
            if (!strcmp(n, hole[i].name)) {
                r->kind = (uint8_t)hole[i].kind;
                r->add = (int32_t)add;
                return 1;
            }
        if (add != 0 || !is_extern_ok(n))
            return 0;
        r->kind = TK_SYM;
        r->sym = name_index(n);
        r->add = 0;
        return 1;
    }
    if (s->shndx >= (unsigned)nsh)
        return 0;
    {
        const Shdr *c = &sh[s->shndx];
        uint64_t off = s->value + (uint64_t)add, in = 0;

        if (c->flags & SHF_MERGE) {
            const uint8_t *p = at(c->off, c->size);
            uint64_t n0;

            if (off >= c->size)
                return 0;
            if (c->flags & SHF_STRINGS) {
                for (n0 = off; n0 < c->size && p[n0]; n0++)
                    ;
                n0 = n0 + 1 - off;
            } else {
                if (c->entsize == 0 || off % c->entsize != 0)
                    return 0;       /* an immediate behind the field moved it */
                n0 = c->entsize;
            }
            r->kind = TK_CONST;
            r->sym = const_index(p + off, (uint32_t)n0);
            r->add = 0;
            return 1;
        }
        if (type == 3 || !is_name(n)) {
            s = covering(s->shndx, off, &in);
            if (s == NULL)
                return 0;
            n = sym_name(s);
        } else {
            in = (uint64_t)add;
        }
        if (!is_name(n))
            return 0;               /* a variable inside a function has no name outside */
        r->kind = TK_SYM;
        r->sym = name_index(n);
        r->add = (int32_t)in;
        return 1;
    }
}

/* One relocation of a handler. 0: not possible. */
static int convert(const Rela *a, uint8_t *body, uint32_t len, uint64_t base, Rel *r)
{
    uint32_t type = (uint32_t)a->info, si = (uint32_t)(a->info >> 32);
    const Sym *s;
    int64_t add = a->add;

    memset(r, 0, sizeof(*r));
    r->at = (uint32_t)(a->off - base);
    if (si >= nsyms || r->at + 4 > len)
        return 0;
    s = &syms[si];
    if (machine == EM_X64) {
        switch (type) {
        case 2: r->how = TR_REL32; add += 4; break;             /* PC32; the field is the instruction's last */
        case 4: r->how = TR_JUMP32; add += 4; break;            /* PLT32 */
        case 9: case 41: case 42:                               /* a load from the GOT becomes the address itself */
            if (r->at < 2 || body[r->at - 2] != 0x8b)
                return 0;
            r->how = TR_REL32;
            add += 4;
            break;
        case 10: case 11: r->how = TR_ABS32; break;
        default: return 0;
        }
        if (!resolve(s, add, r))
            return 0;
        if (r->kind >= TK_U8 ? r->how != TR_ABS32 : r->how == TR_ABS32)
            return 0;
        if (type == 2 && (s->info & 15) != 3 && s->shndx != 0 && r->add != 0 && r->kind == TK_SYM && r->add < 0)
            return 0;
        if (type == 9 || type == 41 || type == 42)
            body[r->at - 2] = 0x8d;
        return 1;
    }
    switch (type) {
    case 282: r->how = TR_JUMP26; break;
    case 283: r->how = TR_CALL26; break;
    case 275: case 311: r->how = TR_PAGE21; break;
    case 277: case 278: r->how = TR_LO12; break;
    case 284: r->how = TR_LO12_2; break;
    case 285: r->how = TR_LO12_4; break;
    case 286: r->how = TR_LO12_8; break;
    case 299: r->how = TR_LO12_16; break;
    case 312: r->how = TR_GOT12; break;
    case 263: case 264: r->how = TR_G0; break;
    case 265: case 266: r->how = TR_G1; break;
    default: return 0;
    }
    if (!resolve(s, add, r))
        return 0;
    return (r->kind >= TK_U8) == (r->how == TR_G0 || r->how == TR_G1);
}

int main(int argc, char **argv)
{
    FILE *f;
    long size = 0;
    uint8_t *buf;
    uint32_t i, k, ntpl = 0, nleft = 0;
    uint64_t shoff;

    if (argc != 2)
        die("usage: tplgen object-file");
    f = fopen(argv[1], "rb");
    if (f == NULL || fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 64)
        die("cannot read %s", argv[1]);
    rewind(f);
    buf = malloc((size_t)size + 1);
    if (buf == NULL || fread(buf, 1, (size_t)size, f) != (size_t)size)
        die("cannot read %s", argv[1]);
    fclose(f);
    buf[size] = 0;
    file = buf;
    file_len = (size_t)size;
    if (memcmp(buf, "\177ELF\2\1", 6) != 0 || rd(buf + 16, 2) != 1)
        die("not a 64-bit little-endian ELF object");
    machine = (int)rd(buf + 18, 2);
    if (machine != EM_X64 && machine != EM_A64)
        die("not for x86-64 or arm64");
    shoff = rd(buf + 40, 8);
    nsh = (int)rd(buf + 60, 2);
    if (nsh == 0) {                     /* too many for the field: the first section says how many */
        const Shdr *z = at(shoff, sizeof(*z));

        nsh = (int)z->size;
    }
    sh = malloc((size_t)nsh * sizeof(*sh));
    memcpy(sh, at(shoff, (uint64_t)nsh * sizeof(*sh)), (size_t)nsh * sizeof(*sh));
    for (i = 0; i < (uint32_t)nsh; i++)
        if (sh[i].type == SHT_SYMTAB) {
            syms = at(sh[i].off, sh[i].size);
            nsyms = (uint32_t)(sh[i].size / sizeof(Sym));
            strs = at(sh[sh[i].link].off, sh[sh[i].link].size);
            strs_len = sh[sh[i].link].size;
        }
    if (syms == NULL)
        die("no symbols");
    if (nsh >= 0xff00)
        die("too many sections");

    printf("/* Made by jit/tplgen.c from the engine's own handlers. */\n#if defined(%s)\n#define QJS_JIT_HAVE_TPL 1\n",
           machine == EM_X64 ? "__x86_64__" : "__aarch64__");
    printf("static const JitTpl jit_tpls[] = {\n");
    for (i = 0; i < nsyms; i++) {
        const Sym *s = &syms[i];
        const char *n = sym_name(s);
        const Shdr *t;
        uint8_t body[MAX_TPL];
        uint32_t len = (uint32_t)s->size, first = nrels, c0 = ncode;
        int ok = 1, falls = 0, sec;

        if ((s->info & 15) != 2 || s->shndx == 0 || s->shndx >= nsh || strncmp(n, "regvm_t_", 8) != 0 || !is_name(n))
            continue;
        if (s->size == 0 || s->size > MAX_TPL) {
            nleft++;
            continue;
        }
        t = &sh[s->shndx];
        memcpy(body, at(t->off + s->value, s->size), s->size);
        for (sec = 0; sec < nsh && ok; sec++) {
            const Rela *a;
            uint64_t m;

            if (sh[sec].type != SHT_RELA || sh[sec].info != s->shndx)
                continue;
            a = at(sh[sec].off, sh[sec].size);
            for (m = 0; m < sh[sec].size / sizeof(*a) && ok; m++) {
                Rel r;

                if (a[m].off < s->value || a[m].off >= s->value + s->size)
                    continue;
                memset(&r, 0, sizeof(r));
                ok = convert(&a[m], body, len, s->value, &r) && r.at <= 0xffff && r.sym <= 0xffff && r.kind < 16 && r.how < 16 && r.add == (int8_t)r.add;
                if (ok) {
                    rels = grow(rels, nrels, sizeof(*rels));
                    rels[nrels++] = r;
                }
            }
        }
        if (!ok) {
            nrels = first;
            nleft++;
            continue;
        }
        /* a jump to the next instruction at the very end is not needed: that code follows */
        for (k = first; k < nrels; k++) {
            uint32_t w = machine == EM_X64 ? 5 : 4;

            if (rels[k].kind == TK_NEXT && len >= w && rels[k].at == len - 4 && (machine != EM_X64 || body[len - 5] == 0xe9)) {
                len -= w;
                rels[k] = rels[--nrels];
                falls = 1;
                break;
            }
        }
        for (k = 0; k < len; k++) {
            code = grow(code, ncode, 1);
            code[ncode++] = body[k];
        }
        printf("    { (const void *)%s, %u, %u, %u, %u, %d },\n", n, c0, len, first, nrels - first, falls);
        ntpl++;
    }
    if (nrels > 0xffff)
        die("too many relocations");
    if (ntpl == 0)
        die("no handler found: was the object built with QJS_JIT_TPL?");
    printf("};\nstatic const JitTplRel jit_tpl_rels[] = {\n");
    for (i = 0; i < nrels; i++)
        printf("    { %u, %u, %u, %d },\n", rels[i].at, rels[i].sym, rels[i].kind | rels[i].how << 4, rels[i].add);
    printf("    { 0, 0, 0, 0 }\n};\nstatic const void *const jit_tpl_syms[] = {\n");
    for (i = 0; i < nnames; i++)
        printf("    (const void *)&%s,\n", names[i]);
    printf("    0\n};\nstatic const uint8_t jit_tpl_consts[] = {");
    for (i = 0; i < nconsts; i++)
        printf("%s%u,", i % 24 ? "" : "\n    ", consts[i]);
    printf("\n    0\n};\nstatic const uint8_t jit_tpl_code[] = {");
    for (i = 0; i < ncode; i++)
        printf("%s%u,", i % 24 ? "" : "\n    ", code[i]);
    printf("\n    0\n};\n#define JIT_TPL_NCONSTS %u\n#endif\n", nconsts);
    fprintf(stderr, "tplgen: %u templates (%u bytes), %u handlers left as they are\n", ntpl, ncode, nleft);
    return 0;
}
