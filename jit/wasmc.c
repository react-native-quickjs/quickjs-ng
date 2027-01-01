/*
 * Compile WebAssembly modules on a build machine.
 *
 *     qjswasmc-arm64 [--format elf|macho|coff] -o wasm_unit.S a.wasm b.wasm ...
 *
 * The result is an assembler file. The object made of it defines `qjs_wasm_unit` (JWUnit in quickjs-wasm.h), which an engine built with QJS_WASM
 * looks for. The code is in the text section, so it is signed and loaded like all other code, and no address in it has to be filled in.
 *
 * The compiler's back end is made for one processor when it is built. So there is one program per processor code is made for: the build sets
 * QJS_JIT_TARGET_X64 or QJS_JIT_TARGET_ARM64. Either runs on any 64-bit machine that stores the low byte first.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../quickjs-wasm.h"
#include "../quickjs-jit-ir.h"
#include "quickjs.h"

/* The tool has no runtime, so there is no host to ask for memory. */
JSJitHost *jw_memory_host(void) { return NULL; }
void *js_malloc_rt(JSRuntime *rt, size_t size) { (void)rt; (void)size; return NULL; }
void js_free_rt(JSRuntime *rt, void *ptr) { (void)rt; (void)ptr; }

/* the engine has this table in the part that reads bytecode */
const JJOpInfo jj_ops[J_NOPS] = {
#define X(n, r, rd, wr, f) [J_##n] = { #n, r, rd, wr, f },
    JJ_OPS(X)
#undef X
};

typedef struct Mod {
    const char *name;
    uint8_t sum[32], *code;
    uint32_t len, nfuncs, size, *offs;
} Mod;

static const char *out_name;
static FILE *out;

static void die(const char *name, const char *what)
{
    if (out != NULL) {
        fclose(out);
        remove(out_name);           /* half a file would be taken for a whole one */
    }
    fprintf(stderr, "qjswasmc: %s: %s\n", name, what);
    exit(1);
}

static uint8_t *load(const char *name, uint32_t *len)
{
    FILE *f = fopen(name, "rb");
    uint8_t *p = NULL;
    size_t n = 0, cap = 0, k;

    if (f == NULL)
        die(name, strerror(errno));
    do {
        if (cap - n < 65536) {
            cap = cap * 2 + 65536;
            p = realloc(p, cap);
            if (p == NULL)
                die(name, "out of memory");
        }
        k = fread(p + n, 1, cap - n, f);
        n += k;
    } while (k != 0);
    if (ferror(f))
        die(name, "cannot be read");
    fclose(f);
    if (n > JW_MAX_MODULE)
        die(name, "module is too large");
    *len = (uint32_t)n;
    return p;
}

static int guard;           /* the code is for engines built with QJS_WASM_GUARD only */

static void compile(Mod *o, const char *name)
{
    uint32_t len;
    uint8_t *bytes = load(name, &len);
    JWModule *m = jw_parse(bytes, len);
    JWComp *c;
    char err[256];

    if (m == NULL)
        die(name, "out of memory");
    if (m->err[0] != 0)
        die(name, m->err);
    o->name = name;
    o->len = len;
    o->nfuncs = m->nfuncs - m->nimpf;
    jw_blake2b(o->sum, m->bytes, m->len);
    o->offs = malloc(((size_t)o->nfuncs + 1) * sizeof(*o->offs));
    c = jw_comp_new(m);
    if (c != NULL)
        jw_comp_guard(c, guard);
    if (o->offs == NULL || c == NULL)
        die(name, "out of memory");
    o->code = jw_compile_all(c, o->offs, &o->size, err, sizeof(err));
    if (o->code == NULL)
        die(name, err);
    jw_comp_free(c);
    jw_module_free(m);
    fprintf(stderr, "qjswasmc: %s: %u functions, %u bytes of code\n", name, o->nfuncs, o->size);
}

/* `n` bytes, the rest of the last 8 filled up with zeros. */
static void put_bytes(const uint8_t *p, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n; i += 8) {
        uint64_t w = 0;

        memcpy(&w, p + i, n - i < 8 ? n - i : 8);
        fprintf(out, i % 64 == 0 ? "\t.quad 0x%llx" : ",0x%llx", (unsigned long long)w);
        if (i % 64 == 56 || i + 8 >= n)
            fputc('\n', out);
    }
}

static void put_words(const uint32_t *p, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n; i++)
        fprintf(out, i % 12 == 0 ? "\t.long %u%s" : ",%u%s", p[i], i % 12 == 11 || i + 1 == n ? "\n" : "");
}

int main(int argc, char **argv)
{
    int macho = 0, coff = 0, i, n = 0, k;
    Mod *v = calloc((size_t)argc + 1, sizeof(*v));
    const char *sym;

    if (v == NULL)
        die("start", "out of memory");
    for (i = 1; i < argc; i++)
        guard |= !strcmp(argv[i], "--guard");
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--guard")) {
            continue;
        } else if (!strcmp(argv[i], "-o") && i + 1 < argc) {
            out_name = argv[++i];
        } else if (!strcmp(argv[i], "--format") && i + 1 < argc && (!strcmp(argv[i + 1], "elf") || !strcmp(argv[i + 1], "macho") || !strcmp(argv[i + 1], "coff"))) {
            macho = !strcmp(argv[++i], "macho");
            coff = !strcmp(argv[i], "coff");
        } else if (argv[i][0] == '-') {
            n = 0;
            out_name = NULL;
            break;
        } else {
            compile(&v[n], argv[i]);
            for (k = 0; k < n && memcmp(v[k].sum, v[n].sum, 32) != 0; k++)
                ;
            n += k == n;            /* the same module under two names is there once */
        }
    }
    if (out_name == NULL || n == 0) {
        fprintf(stderr, "usage: %s [--format elf|macho|coff] [--guard] -o OUT.S FILE.wasm ...\n"
                "--guard: faster code, for engines built with QJS_WASM_GUARD only (not on iOS)\n", argv[0]);
        return 2;
    }
    out = fopen(out_name, "w");
    if (out == NULL)
        die(out_name, strerror(errno));
    sym = macho ? "_" : "";
    fputs("/* Generated by jit/wasmc.c. */\n", out);
    for (i = 0; i < n; i++) {
        fprintf(out, "%s\n\t.p2align 6\nLqjs_wasm_code%d:\n", macho || coff ? "\t.text" : "\t.section .text.qjs_wasm,\"ax\",%progbits", i);
        put_bytes(v[i].code, v[i].size);
        fprintf(out, "%s\n\t.p2align 3\nLqjs_wasm_offs%d:\n", macho ? "\t.section __TEXT,__const" : coff ? "\t.section .rdata,\"dr\"" : "\t.section .rodata.qjs_wasm,\"a\",%progbits", i);
        put_words(v[i].offs, v[i].nfuncs);
    }
    fprintf(out, "%s\n\t.p2align 3\nLqjs_wasm_list:\n",
            macho ? "\t.section __DATA,__const" : coff ? "\t.section .rdata,\"dr\"" : "\t.section .data.rel.ro.qjs_wasm,\"aw\",%progbits");
    for (i = 0; i < n; i++) {
        put_bytes(v[i].sum, 32);
        fprintf(out, "\t.quad %u,%u,%u,Lqjs_wasm_offs%d,Lqjs_wasm_code%d\n", v[i].len, v[i].nfuncs, v[i].size, i, i);
    }
    fprintf(out, "\t.globl %sqjs_wasm_unit\n%sqjs_wasm_unit:\n\t.quad 0x%llx\n\t.long %d,%d\n\t.quad %d,Lqjs_wasm_list\n", sym, sym,
            (unsigned long long)JW_UNIT_MAGIC, JW_LAYOUT_VERSION, JW_ARCH_CPU | (guard ? JW_ARCH_GUARD : 0), n);
    if (!macho && !coff)
        fputs("\t.type qjs_wasm_unit, %object\n\t.size qjs_wasm_unit, 32\n\t.section .note.GNU-stack,\"\",%progbits\n", out);
    k = ferror(out);
    k |= fclose(out);
    out = NULL;
    if (k != 0) {
        remove(out_name);
        die(out_name, "cannot be written");
    }
    return 0;
}
