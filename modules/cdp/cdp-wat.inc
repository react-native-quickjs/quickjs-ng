/* The text of a WebAssembly module, as V8 writes it. Part of quickjs-cdp.c.

   A module in here is valid. Each line has the offset of the byte it starts at.
   The text of a large module does not fit into one message: it is made function
   by function, and the names and labels are looked up again for each part. */

enum { WAT_FUNC, WAT_TABLE, WAT_MEMORY, WAT_GLOBAL, WAT_TAG, WAT_TYPE, WAT_ELEM, WAT_DATA, WAT_KINDS };
static const char *const wat_kinds[WAT_KINDS] = {"func", "table", "memory", "global", "tag", "type", "elem", "data"};
enum { WAT_LINES = 100000 }; /* a part ends behind the function that has this one */

typedef struct {
  Bytes text; /* of the section with the names, else of the import or the export */
  Bytes module; /* of an import */
  bool own, imported; /* `own`: from the section with the names */
} WatName;

typedef struct {
  Json *line; /* the block's line, which gets the label when one is used */
  size_t at;  /* there */
  int label;  /* -1: none yet */
} WatBlock;

/* A name out of a list: that of a local, a field or an export. */
typedef struct {
  uint32_t i, order; /* the number of what it names, and the place in the list */
  int kind;          /* of an export */
  Bytes text;
} WatEntry;

typedef struct {
  WatEntry *list; /* sorted */
  int n;
  bool read;
} WatList;

typedef struct {
  const uint8_t *def; /* behind the byte with its kind */
  int kind;           /* 0x60 function, 0x5f struct, 0x5e array */
} WatType;

typedef struct {
  const Script *k;
  uint32_t n[WAT_KINDS], imported[WAT_KINDS];
  WatName *names[WAT_KINDS];
  WatType *types;
  uint32_t *funcs; /* the type of each function */
  Bytes *locals, *fields; /* the names in each function and in each type */
  WatList local, *field, exports; /* the same read: of the function `local_func`, of each type that was asked for */
  uint32_t local_func;
  Json *lines, *offsets; /* NULL: the lines are only counted */
  int total;
  DynBuf b;
  WatBlock *blocks;
  int nblocks, labels;
  bool failed;
} Wat;

/* ---- lines ---- */

static void wat_put(Wat *w, const char *s) {
  if (w->lines) dbuf_putstr(&w->b, s);
}

static void wat_bytes(Wat *w, const uint8_t *p, size_t n) {
  if (w->lines) dbuf_put(&w->b, p, n);
}

static void __attribute__((format(printf, 2, 3))) wat_print(Wat *w, const char *fmt, ...) {
  char text[80];
  va_list ap;
  if (!w->lines) return;
  va_start(ap, fmt);
  vsnprintf(text, sizeof(text), fmt, ap);
  va_end(ap);
  dbuf_putstr(&w->b, text);
}

static void wat_indent(Wat *w, int n) {
  while (n--) wat_put(w, "  ");
}

/* Ends the line, which is that of the byte `at`. */
static Json *wat_line(Wat *w, const uint8_t *at) {
  Json *line = NULL;
  w->total++;
  if (w->lines) {
    char offset[16];
    const int n = snprintf(offset, sizeof(offset), "%d", (int)(at - w->k->wasm));
    line = json_text(J_STRING, w->b.buf ? (char *)w->b.buf : "", w->b.size);
    Json *number = json_text(J_RAW, offset, (size_t)n);
    if (!line || !number || w->b.error) {
      json_free(line);
      json_free(number);
      w->failed = true;
      return NULL;
    }
    json_push(w->lines, line);
    json_push(w->offsets, number);
    w->b.size = 0;
  }
  return line;
}

/* ---- names ---- */

static bool wat_is_id(uint8_t c) {
  return c > 32 && c < 127 && !strchr("\"(),;[]{}", c);
}

/* What the text format does not take becomes `_`, once for each character. */
static void wat_id(Wat *w, Bytes b) {
  for (const uint8_t *p = b.p; p < b.end; p++) {
    if (wat_is_id(*p)) wat_bytes(w, p, 1);
    else if ((*p & 0xc0) != 0x80) wat_put(w, "_");
  }
}

static bool wat_empty(Bytes b) { return b.p == b.end; }

/* Is it a name that can be shown? Nobody has checked the section with the names: one that is not UTF-8 counts as none, as in V8. */
static bool wat_is_text(Bytes b) {
  if (wat_empty(b)) return false;
  while (b.p < b.end) {
    static const uint32_t least[] = {0, 0x80, 0x800, 0x10000};
    const uint8_t c = *b.p++;
    if (c < 0x80) continue;
    const int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
    uint32_t v = c & (0x3f >> more);
    if (c < 0xc2 || c > 0xf4 || b.end - b.p < more) return false;
    for (int i = 0; i < more; i++, b.p++) {
      if ((*b.p & 0xc0) != 0x80) return false;
      v = v << 6 | (*b.p & 0x3f);
    }
    if (v < least[more] || v > 0x10ffff || (v >= 0xd800 && v < 0xe000)) return false;
  }
  return true;
}

static int wat_compare(const void *a, const void *b) {
  const WatEntry *x = a, *y = b;
  if (x->kind != y->kind) return x->kind < y->kind ? -1 : 1;
  if (x->i != y->i) return x->i < y->i ? -1 : 1;
  return x->order < y->order ? -1 : x->order > y->order;
}

static void wat_add(Wat *w, WatList *l, int kind, uint32_t i, Bytes text) {
  if (!grow(&l->list, l->n, sizeof(*l->list))) {
    w->failed = true;
    return;
  }
  l->list[l->n] = (WatEntry){i, (uint32_t)l->n, kind, text};
  l->n++;
}

static void wat_sort(WatList *l) {
  bool sorted = true;
  for (int i = 1; i < l->n && sorted; i++) sorted = wat_compare(&l->list[i - 1], &l->list[i]) < 0;
  if (!sorted) qsort(l->list, (size_t)l->n, sizeof(*l->list), wat_compare);
}

/* The place of the first name of `i`, or of what comes behind it. */
static int wat_find(const WatList *l, int kind, uint32_t i) {
  const WatEntry wanted = {i, 0, kind, {0}};
  int from = 0, to = l->n;
  while (from < to) {
    const int mid = from + (to - from) / 2;
    if (wat_compare(&l->list[mid], &wanted) < 0) from = mid + 1;
    else to = mid;
  }
  return from;
}

static void wat_name(Wat *w, int kind, uint32_t i) {
  const WatName *n = i < w->n[kind] && w->names[kind] ? &w->names[kind][i] : NULL;
  if (!w->lines) return;
  wat_put(w, "$");
  if (n && n->own) {
    wat_bytes(w, n->text.p, (size_t)(n->text.end - n->text.p));
  } else if (n && n->imported) {
    wat_id(w, n->module);
    wat_put(w, ".");
    wat_id(w, n->text);
  } else if (n && !wat_empty(n->text)) {
    wat_id(w, n->text);
  } else {
    wat_print(w, "%s%u", wat_kinds[kind], i);
  }
}

/* The name, and the number where it does not say it. */
static void wat_new_name(Wat *w, int kind, uint32_t i) {
  const WatName *n = i < w->n[kind] && w->names[kind] ? &w->names[kind][i] : NULL;
  wat_name(w, kind, i);
  if (n && (n->own || n->imported || !wat_empty(n->text))) wat_print(w, " (;%u;)", i);
}

/* The next name of a list of them, with its number. */
static bool wat_next_name(Bytes *list, uint32_t *n, uint32_t *i, Bytes *text) {
  if (*n == 0 || list->bad) return false;
  --*n;
  *i = wasm_number(list);
  *text = wasm_part(list);
  return !list->bad;
}

/* The names in the function or type `owner`. Those of one function at a time are kept. */
static const WatList *wat_inner_list(Wat *w, const Bytes *all, uint32_t owner) {
  WatList *l = all == w->fields ? &w->field[owner] : &w->local;
  Bytes list = all[owner], text;
  uint32_t n, i;
  if (l == &w->local && l->read && w->local_func != owner) {
    l->n = 0;
    l->read = false;
  }
  if (l->read) return l;
  l->read = true;
  if (l == &w->local) w->local_func = owner;
  if (!list.p) return l;
  n = wasm_number(&list);
  while (wat_next_name(&list, &n, &i, &text) && !w->failed)
    if (wat_is_text(text)) wat_add(w, l, 0, i, text);
  wat_sort(l);
  return l;
}

/* The name of a local or a field, in the names of its function or type. */
static void wat_inner_name(Wat *w, const Bytes *all, uint32_t owner, uint32_t wanted, const char *other) {
  if (!w->lines) return;
  if (all) {
    const WatList *l = wat_inner_list(w, all, owner);
    const int at = wat_find(l, 0, wanted);
    if (at < l->n && l->list[at].i == wanted) {
      const Bytes text = l->list[at].text;
      wat_put(w, "$");
      wat_bytes(w, text.p, (size_t)(text.end - text.p));
      return;
    }
  }
  wat_print(w, "$%s%u", other, wanted);
}

/* `name`: else it is data, in which quotes are written as bytes. */
static void wat_string(Wat *w, Bytes b, bool name) {
  wat_put(w, "\"");
  for (; w->lines && b.p < b.end; b.p++) {
    if (*b.p >= 32 && *b.p < 127 && *b.p != '"' && *b.p != '\\') wat_bytes(w, b.p, 1);
    else if (name && (*b.p == '"' || *b.p == '\\')) wat_print(w, "\\%c", *b.p);
    else wat_print(w, "\\%02x", *b.p);
  }
  wat_put(w, "\"");
}

/* ---- types ---- */

static uint8_t wat_byte(Bytes *b) {
  if (b->p < b->end) return *b->p++;
  b->bad = true;
  return 0;
}

static int64_t wat_signed(Bytes *b) {
  uint64_t v = 0;
  int shift = 0;
  uint8_t c;
  do {
    c = wat_byte(b);
    if (shift < 64) v |= (uint64_t)(c & 127) << shift;
    shift += 7;
  } while (c & 128);
  if (shift < 64 && (c & 64)) v |= ~(uint64_t)0 << shift;
  return (int64_t)v;
}

static uint64_t wat_unsigned(Bytes *b) {
  uint64_t v = 0;
  uint8_t c;
  int shift = 0;
  do {
    c = wat_byte(b);
    if (shift < 64) v |= (uint64_t)(c & 127) << shift;
    shift += 7;
  } while (c & 128);
  return v;
}

/* From 0x69 on. */
static const char *const wat_heap_names[] = {"exn", "array", "struct", "i31", "eq", "any", "extern", "func",
                                             "none", "noextern", "nofunc", "noexn"};

static void wat_heap(Wat *w, Bytes *b) {
  const int64_t v = wat_signed(b);
  const int64_t i = v + 0x80 - 0x69;
  if (v >= 0) wat_name(w, WAT_TYPE, (uint32_t)v);
  else wat_put(w, i >= 0 && i < (int64_t)countof(wat_heap_names) ? wat_heap_names[i] : "?");
}

/* A reference that can be null: those to the types that are there without a definition have a name of their own. */
static bool wat_nullable(Wat *w, uint8_t heap) {
  static const char *const names[] = {"nullref", "nullexternref", "nullfuncref", "nullexnref"}; /* from 0x71 on */
  if (heap >= 0x71 && heap <= 0x74) {
    wat_put(w, names[heap - 0x71]);
  } else if (heap >= 0x69 && heap <= 0x70) {
    wat_put(w, wat_heap_names[heap - 0x69]);
    wat_put(w, "ref");
  } else {
    return false;
  }
  return true;
}

static void wat_type(Wat *w, Bytes *b) {
  static const char *const names[] = {"i16", "i8", NULL, "v128", "f64", "f32", "i64", "i32"}; /* from 0x77 or 0x78 on */
  const uint8_t c = wat_byte(b);
  if (wat_nullable(w, c)) return;
  if (c == 0x63 && b->p < b->end && wat_nullable(w, *b->p)) {
    b->p++;
  } else if (c == 0x63 || c == 0x64) {
    wat_put(w, c == 0x63 ? "(ref null " : "(ref ");
    wat_heap(w, b);
    wat_put(w, ")");
  } else if (c == 0x77 || c == 0x78) {
    wat_put(w, names[c - 0x77]);
  } else if (c >= 0x7b && c <= 0x7f) {
    wat_put(w, names[c - 0x7b + 3]);
  } else {
    wat_put(w, "?");
  }
}

/* A type and whether it can change. */
static void wat_mutable_type(Wat *w, Bytes *b) {
  Bytes type = *b;
  wasm_skip_type(b);
  const bool mutable = wat_byte(b) & 1;
  if (mutable) wat_put(w, "(mut ");
  wat_type(w, &type);
  if (mutable) wat_put(w, ")");
}

/* ` (param ...)` for each, or for all in one; with the names of the function's locals if it is one. */
static void wat_signature(Wat *w, uint32_t type, int64_t func, bool in_one) {
  if (type >= w->n[WAT_TYPE] || w->types[type].kind != 0x60) return;
  Bytes b = {w->types[type].def, w->k->wasm + w->k->wasm_len, false};
  for (int results = 0; results < 2; results++) {
    const uint32_t n = wasm_number(&b);
    for (uint32_t i = 0; i < n && !b.bad; i++) {
      if (i == 0 || !in_one) wat_put(w, results ? " (result" : " (param");
      if (func >= 0 && !results) {
        wat_put(w, " ");
        wat_inner_name(w, w->locals, (uint32_t)func, i, "var");
      }
      wat_put(w, " ");
      wat_type(w, &b);
      if (i == n - 1 || !in_one) wat_put(w, ")");
    }
  }
}

static uint32_t wat_nparams(const Wat *w, uint32_t type) {
  if (type >= w->n[WAT_TYPE] || w->types[type].kind != 0x60) return 0;
  Bytes b = {w->types[type].def, w->k->wasm + w->k->wasm_len, false};
  return wasm_number(&b);
}

static void wat_limits(Wat *w, Bytes *b, uint8_t flags) {
  if (flags & 4) wat_put(w, " i64");
  wat_print(w, " %llu", (unsigned long long)wat_unsigned(b));
  if (flags & 1) wat_print(w, " %llu", (unsigned long long)wat_unsigned(b));
  if (flags & 2) wat_put(w, " shared");
}

/* ---- instructions ---- */

/* The first letter says what follows the opcode: a digit, an access with this alignment; A G J M, one of 1, 2, 4 or 8 bytes and a lane; B a block, L a label,
   T br_table, F a function, I a type and a table, Y a type, l a local, g a global, t a table, m a memory, i j f d a number, H a heap type, S types,
   x a tag, C the clauses of try_table, Z a type and a field, N a type and a number, P a type and data, E a type and elements, Q two types,
   K a cast with a label, n two memories, e data and a memory, D data, u elements, U elements and a table, V two tables, v 16 bytes, s 16 lanes,
   k a lane. */
static const char *const wat_plain[] = {
    " unreachable", " nop", "Bblock", "Bloop", "Bif", " else", "Btry", "xcatch", "xthrow", "Lrethrow", " throw_ref", " end", "Lbr", "Lbr_if",
    "Tbr_table", " return", "Fcall", "Icall_indirect", "Freturn_call", "Ireturn_call_indirect", "Ycall_ref", "Yreturn_call_ref", NULL, NULL,
    "Ldelegate", " catch_all", " drop", " select", "Sselect", NULL, NULL, "Ctry_table", "llocal.get", "llocal.set", "llocal.tee", "gglobal.get",
    "gglobal.set", "ttable.get", "ttable.set", NULL, "2i32.load", "3i64.load", "2f32.load", "3f64.load", "0i32.load8_s", "0i32.load8_u",
    "1i32.load16_s", "1i32.load16_u", "0i64.load8_s", "0i64.load8_u", "1i64.load16_s", "1i64.load16_u", "2i64.load32_s", "2i64.load32_u",
    "2i32.store", "3i64.store", "2f32.store", "3f64.store", "0i32.store8", "1i32.store16", "0i64.store8", "1i64.store16", "2i64.store32",
    "mmemory.size", "mmemory.grow", "ii32.const", "ji64.const", "ff32.const", "df64.const", " i32.eqz", " i32.eq", " i32.ne", " i32.lt_s",
    " i32.lt_u", " i32.gt_s", " i32.gt_u", " i32.le_s", " i32.le_u", " i32.ge_s", " i32.ge_u", " i64.eqz", " i64.eq", " i64.ne", " i64.lt_s",
    " i64.lt_u", " i64.gt_s", " i64.gt_u", " i64.le_s", " i64.le_u", " i64.ge_s", " i64.ge_u", " f32.eq", " f32.ne", " f32.lt", " f32.gt",
    " f32.le", " f32.ge", " f64.eq", " f64.ne", " f64.lt", " f64.gt", " f64.le", " f64.ge", " i32.clz", " i32.ctz", " i32.popcnt", " i32.add",
    " i32.sub", " i32.mul", " i32.div_s", " i32.div_u", " i32.rem_s", " i32.rem_u", " i32.and", " i32.or", " i32.xor", " i32.shl", " i32.shr_s",
    " i32.shr_u", " i32.rotl", " i32.rotr", " i64.clz", " i64.ctz", " i64.popcnt", " i64.add", " i64.sub", " i64.mul", " i64.div_s",
    " i64.div_u", " i64.rem_s", " i64.rem_u", " i64.and", " i64.or", " i64.xor", " i64.shl", " i64.shr_s", " i64.shr_u", " i64.rotl",
    " i64.rotr", " f32.abs", " f32.neg", " f32.ceil", " f32.floor", " f32.trunc", " f32.nearest", " f32.sqrt", " f32.add", " f32.sub",
    " f32.mul", " f32.div", " f32.min", " f32.max", " f32.copysign", " f64.abs", " f64.neg", " f64.ceil", " f64.floor", " f64.trunc",
    " f64.nearest", " f64.sqrt", " f64.add", " f64.sub", " f64.mul", " f64.div", " f64.min", " f64.max", " f64.copysign", " i32.wrap_i64",
    " i32.trunc_f32_s", " i32.trunc_f32_u", " i32.trunc_f64_s", " i32.trunc_f64_u", " i64.extend_i32_s", " i64.extend_i32_u",
    " i64.trunc_f32_s", " i64.trunc_f32_u", " i64.trunc_f64_s", " i64.trunc_f64_u", " f32.convert_i32_s", " f32.convert_i32_u",
    " f32.convert_i64_s", " f32.convert_i64_u", " f32.demote_f64", " f64.convert_i32_s", " f64.convert_i32_u", " f64.convert_i64_s",
    " f64.convert_i64_u", " f64.promote_f32", " i32.reinterpret_f32", " i64.reinterpret_f64", " f32.reinterpret_i32", " f64.reinterpret_i64",
    " i32.extend8_s", " i32.extend16_s", " i64.extend8_s", " i64.extend16_s", " i64.extend32_s"};
/* from 0xd0 on */
static const char *const wat_refs[] = {"Href.null", " ref.is_null", "Fref.func", " ref.eq", " ref.as_non_null", "Lbr_on_null", "Lbr_on_non_null"};
/* behind 0xfb */
static const char *const wat_gc[] = {
    "Ystruct.new", "Ystruct.new_default", "Zstruct.get", "Zstruct.get_s", "Zstruct.get_u", "Zstruct.set", "Yarray.new", "Yarray.new_default",
    "Narray.new_fixed", "Parray.new_data", "Earray.new_elem", "Yarray.get", "Yarray.get_s", "Yarray.get_u", "Yarray.set", " array.len",
    "Yarray.fill", "Qarray.copy", "Parray.init_data", "Earray.init_elem", "Href.test", "Href.test null", "Href.cast", "Href.cast null",
    "Kbr_on_cast", "Kbr_on_cast_fail", " any.convert_extern", " extern.convert_any", " ref.i31", " i31.get_s", " i31.get_u"};
/* behind 0xfc */
static const char *const wat_more[] = {
    " i32.trunc_sat_f32_s", " i32.trunc_sat_f32_u", " i32.trunc_sat_f64_s", " i32.trunc_sat_f64_u", " i64.trunc_sat_f32_s",
    " i64.trunc_sat_f32_u", " i64.trunc_sat_f64_s", " i64.trunc_sat_f64_u", "ememory.init", "Ddata.drop", "nmemory.copy", "mmemory.fill",
    "Utable.init", "uelem.drop", "Vtable.copy", "ttable.grow", "ttable.size", "ttable.fill"};
/* behind 0xfd */
static const char *const wat_simd[] = {
    "4v128.load", "3v128.load8x8_s", "3v128.load8x8_u", "3v128.load16x4_s", "3v128.load16x4_u", "3v128.load32x2_s", "3v128.load32x2_u",
    "0v128.load8_splat", "1v128.load16_splat", "2v128.load32_splat", "3v128.load64_splat", "4v128.store", "vv128.const", "si8x16.shuffle",
    " i8x16.swizzle", " i8x16.splat", " i16x8.splat", " i32x4.splat", " i64x2.splat", " f32x4.splat", " f64x2.splat", "ki8x16.extract_lane_s",
    "ki8x16.extract_lane_u", "ki8x16.replace_lane", "ki16x8.extract_lane_s", "ki16x8.extract_lane_u", "ki16x8.replace_lane",
    "ki32x4.extract_lane", "ki32x4.replace_lane", "ki64x2.extract_lane", "ki64x2.replace_lane", "kf32x4.extract_lane", "kf32x4.replace_lane",
    "kf64x2.extract_lane", "kf64x2.replace_lane", " i8x16.eq", " i8x16.ne", " i8x16.lt_s", " i8x16.lt_u", " i8x16.gt_s", " i8x16.gt_u",
    " i8x16.le_s", " i8x16.le_u", " i8x16.ge_s", " i8x16.ge_u", " i16x8.eq", " i16x8.ne", " i16x8.lt_s", " i16x8.lt_u", " i16x8.gt_s",
    " i16x8.gt_u", " i16x8.le_s", " i16x8.le_u", " i16x8.ge_s", " i16x8.ge_u", " i32x4.eq", " i32x4.ne", " i32x4.lt_s", " i32x4.lt_u",
    " i32x4.gt_s", " i32x4.gt_u", " i32x4.le_s", " i32x4.le_u", " i32x4.ge_s", " i32x4.ge_u", " f32x4.eq", " f32x4.ne", " f32x4.lt",
    " f32x4.gt", " f32x4.le", " f32x4.ge", " f64x2.eq", " f64x2.ne", " f64x2.lt", " f64x2.gt", " f64x2.le", " f64x2.ge", " v128.not",
    " v128.and", " v128.andnot", " v128.or", " v128.xor", " v128.bitselect", " v128.any_true", "Av128.load8_lane", "Gv128.load16_lane",
    "Jv128.load32_lane", "Mv128.load64_lane", "Av128.store8_lane", "Gv128.store16_lane", "Jv128.store32_lane", "Mv128.store64_lane",
    "2v128.load32_zero", "3v128.load64_zero", " f32x4.demote_f64x2_zero", " f64x2.promote_low_f32x4", " i8x16.abs", " i8x16.neg",
    " i8x16.popcnt", " i8x16.all_true", " i8x16.bitmask", " i8x16.narrow_i16x8_s", " i8x16.narrow_i16x8_u", " f32x4.ceil", " f32x4.floor",
    " f32x4.trunc", " f32x4.nearest", " i8x16.shl", " i8x16.shr_s", " i8x16.shr_u", " i8x16.add", " i8x16.add_sat_s", " i8x16.add_sat_u",
    " i8x16.sub", " i8x16.sub_sat_s", " i8x16.sub_sat_u", " f64x2.ceil", " f64x2.floor", " i8x16.min_s", " i8x16.min_u", " i8x16.max_s",
    " i8x16.max_u", " f64x2.trunc", " i8x16.avgr_u", " i16x8.extadd_pairwise_i8x16_s", " i16x8.extadd_pairwise_i8x16_u",
    " i32x4.extadd_pairwise_i16x8_s", " i32x4.extadd_pairwise_i16x8_u", " i16x8.abs", " i16x8.neg", " i16x8.q15mulr_sat_s", " i16x8.all_true",
    " i16x8.bitmask", " i16x8.narrow_i32x4_s", " i16x8.narrow_i32x4_u", " i16x8.extend_low_i8x16_s", " i16x8.extend_high_i8x16_s",
    " i16x8.extend_low_i8x16_u", " i16x8.extend_high_i8x16_u", " i16x8.shl", " i16x8.shr_s", " i16x8.shr_u", " i16x8.add", " i16x8.add_sat_s",
    " i16x8.add_sat_u", " i16x8.sub", " i16x8.sub_sat_s", " i16x8.sub_sat_u", " f64x2.nearest", " i16x8.mul", " i16x8.min_s", " i16x8.min_u",
    " i16x8.max_s", " i16x8.max_u", NULL, " i16x8.avgr_u", " i16x8.extmul_low_i8x16_s", " i16x8.extmul_high_i8x16_s",
    " i16x8.extmul_low_i8x16_u", " i16x8.extmul_high_i8x16_u", " i32x4.abs", " i32x4.neg", NULL, " i32x4.all_true", " i32x4.bitmask", NULL,
    NULL, " i32x4.extend_low_i16x8_s", " i32x4.extend_high_i16x8_s", " i32x4.extend_low_i16x8_u", " i32x4.extend_high_i16x8_u", " i32x4.shl",
    " i32x4.shr_s", " i32x4.shr_u", " i32x4.add", NULL, NULL, " i32x4.sub", NULL, NULL, NULL, " i32x4.mul", " i32x4.min_s", " i32x4.min_u",
    " i32x4.max_s", " i32x4.max_u", " i32x4.dot_i16x8_s", NULL, " i32x4.extmul_low_i16x8_s", " i32x4.extmul_high_i16x8_s",
    " i32x4.extmul_low_i16x8_u", " i32x4.extmul_high_i16x8_u", " i64x2.abs", " i64x2.neg", NULL, " i64x2.all_true", " i64x2.bitmask", NULL,
    NULL, " i64x2.extend_low_i32x4_s", " i64x2.extend_high_i32x4_s", " i64x2.extend_low_i32x4_u", " i64x2.extend_high_i32x4_u", " i64x2.shl",
    " i64x2.shr_s", " i64x2.shr_u", " i64x2.add", NULL, NULL, " i64x2.sub", NULL, NULL, NULL, " i64x2.mul", " i64x2.eq", " i64x2.ne",
    " i64x2.lt_s", " i64x2.gt_s", " i64x2.le_s", " i64x2.ge_s", " i64x2.extmul_low_i32x4_s", " i64x2.extmul_high_i32x4_s",
    " i64x2.extmul_low_i32x4_u", " i64x2.extmul_high_i32x4_u", " f32x4.abs", " f32x4.neg", NULL, " f32x4.sqrt", " f32x4.add", " f32x4.sub",
    " f32x4.mul", " f32x4.div", " f32x4.min", " f32x4.max", " f32x4.pmin", " f32x4.pmax", " f64x2.abs", " f64x2.neg", NULL, " f64x2.sqrt",
    " f64x2.add", " f64x2.sub", " f64x2.mul", " f64x2.div", " f64x2.min", " f64x2.max", " f64x2.pmin", " f64x2.pmax",
    " i32x4.trunc_sat_f32x4_s", " i32x4.trunc_sat_f32x4_u", " f32x4.convert_i32x4_s", " f32x4.convert_i32x4_u",
    " i32x4.trunc_sat_f64x2_s_zero", " i32x4.trunc_sat_f64x2_u_zero", " f64x2.convert_low_i32x4_s", " f64x2.convert_low_i32x4_u",
    " i8x16.relaxed_swizzle", " i32x4.relaxed_trunc_f32x4_s", " i32x4.relaxed_trunc_f32x4_u", " i32x4.relaxed_trunc_f64x2_s_zero",
    " i32x4.relaxed_trunc_f64x2_u_zero", " f32x4.relaxed_madd", " f32x4.relaxed_nmadd", " f64x2.relaxed_madd", " f64x2.relaxed_nmadd",
    " i8x16.relaxed_laneselect", " i16x8.relaxed_laneselect", " i32x4.relaxed_laneselect", " i64x2.relaxed_laneselect", " f32x4.relaxed_min",
    " f32x4.relaxed_max", " f64x2.relaxed_min", " f64x2.relaxed_max", " i16x8.relaxed_q15mulr_s", " i16x8.relaxed_dot_i8x16_i7x16_s",
    " i32x4.relaxed_dot_i8x16_i7x16_add_s"};
_Static_assert(countof(wat_plain) == 0xc5 && countof(wat_refs) == 7 && countof(wat_gc) == 31 && countof(wat_more) == 18 &&
                   countof(wat_simd) == 0x114, "each opcode has its place");

static const char *wat_opcode(Bytes *b) {
  uint32_t i = wat_byte(b);
  const char *const *list = wat_plain;
  size_t n = countof(wat_plain);
  if (i >= 0xd0 && i < 0xd0 + countof(wat_refs)) return wat_refs[i - 0xd0];
  if (i == 0xfb) list = wat_gc, n = countof(wat_gc);
  if (i == 0xfc) list = wat_more, n = countof(wat_more);
  if (i == 0xfd) list = wat_simd, n = countof(wat_simd);
  if (list != wat_plain) i = wasm_number(b);
  return i < n ? list[i] : NULL;
}

/* The label of the block that `depth` counts to: it is given one now, if it has none. The function itself has only the number. */
static void wat_label(Wat *w, uint32_t depth) {
  char text[24];
  if (depth >= (uint32_t)w->nblocks) {
    wat_print(w, " %u", depth);
    return;
  }
  WatBlock *block = &w->blocks[w->nblocks - 1 - (int)depth];
  if (block->label < 0) {
    block->label = w->labels++;
    Json *line = block->line;
    const size_t n = (size_t)snprintf(text, sizeof(text), " $label%d", block->label);
    char *all = line ? malloc(line->len + n + 1) : NULL;
    if (all) {
      memcpy(all, line->text, block->at);
      memcpy(all + block->at, text, n);
      memcpy(all + block->at + n, line->text + block->at, line->len - block->at + 1);
      free(line->text);
      line->text = all;
      line->len += n;
    }
  }
  wat_print(w, " $label%d", block->label);
}

/* A number as JavaScript writes it. */
static void wat_shortest(Wat *w, double v) {
  char text[32], digits[20];
  int n = 0, k = 1;
  for (;; k++) {
    snprintf(text, sizeof(text), "%.*e", k - 1, v);
    if (k == 17 || strtod(text, NULL) == v) break;
    /* one in the middle of two was rounded to the even one: the next one up may be the same number, too */
    char *last = strchr(text, 'e') - 1;
    if (*last >= '0' && *last < '9' && (++*last, strtod(text, NULL) == v)) break;
  }
  const char *e = strchr(text, 'e');
  for (const char *p = text; p < e; p++)
    if (*p >= '0' && *p <= '9') digits[n++] = *p;
  while (n > 1 && digits[n - 1] == '0') n--;
  digits[n] = 0;
  const int point = atoi(e + 1) + 1; /* how many digits are in front of it */
  if (v < 0) wat_put(w, "-");
  if (point > 21 || point < -5) {
    wat_print(w, n > 1 ? "%.1s.%se%+d" : "%.1s%se%+d", digits, digits + 1, point - 1);
  } else if (point <= 0) {
    wat_print(w, "0.%.*s%s", -point, "00000", digits);
  } else if (point >= n) {
    wat_print(w, "%s%.*s", digits, point - n, "000000000000000000000");
  } else {
    wat_print(w, "%.*s.%s", point, digits, digits + point);
  }
}

static void wat_double(Wat *w, uint64_t bits, bool single) {
  const uint64_t part = bits & (single ? 0x7fffff : 0xfffffffffffff);
  const bool negative = bits >> (single ? 31 : 63) & 1;
  union { uint64_t u; double d; } d = {bits};
  union { uint32_t u; float f; } f = {(uint32_t)bits};
  const double v = single ? (double)f.f : d.d;
  if (v != v) {
    if (part == (single ? 0x400000 : 0x8000000000000)) wat_put(w, negative ? "-nan" : "nan");
    else wat_print(w, "%cnan:0x%llx", negative ? '-' : '+', (unsigned long long)part);
  } else if (v == 0) {
    wat_put(w, negative ? "-0.0" : "0.0");
  } else if (v - v != 0) {
    wat_put(w, negative ? "-inf" : "inf");
  } else if (single) {
    wat_print(w, "%.9g", v);
  } else {
    if (w->lines) wat_shortest(w, v);
  }
}

/* The access: a memory that is not the first one, and what differs from an offset of 0 and the usual alignment. */
static void wat_access(Wat *w, Bytes *b, int usual) {
  const uint32_t align = wasm_number(b), memory = align & 64 ? wasm_number(b) : 0;
  const uint64_t offset = wat_unsigned(b);
  if (memory) {
    wat_put(w, " ");
    wat_name(w, WAT_MEMORY, memory);
  }
  if (offset) wat_print(w, " offset=%llu", (unsigned long long)offset);
  if ((int)(align & 63) != usual) wat_print(w, " align=%u", 1u << (align & 31));
}

static void wat_index(Wat *w, int kind, uint32_t i) {
  wat_put(w, " ");
  wat_name(w, kind, i);
}

static void wat_block_type(Wat *w, Bytes *b) {
  if (b->p < b->end && *b->p == 0x40) {
    b->p++;
  } else if (b->p < b->end && (*b->p & 0xc0) == 0x40) {
    wat_put(w, " (result ");
    wat_type(w, b);
    wat_put(w, ")");
  } else {
    wat_signature(w, (uint32_t)wat_signed(b), -1, false);
  }
}

/* What follows the opcode. `func`: where the names of the locals are, or -1. */
static void wat_operands(Wat *w, Bytes *b, char what, int64_t func) {
  uint32_t n, i, j;
  switch (what) {
  case '0': case '1': case '2': case '3': case '4': wat_access(w, b, what - '0'); break;
  case 'A': case 'G': case 'J': case 'M':
    wat_access(w, b, what == 'A' ? 0 : what == 'G' ? 1 : what == 'J' ? 2 : 3);
    wat_print(w, " %u", wat_byte(b));
    break;
  case 'k': wat_print(w, " %u", wat_byte(b)); break;
  case 'B': wat_block_type(w, b); break;
  case 'L': wat_label(w, wasm_number(b)); break;
  case 'T':
    for (n = wasm_number(b), i = 0; i <= n && !b->bad; i++) wat_label(w, wasm_number(b));
    break;
  case 'F': wat_index(w, WAT_FUNC, wasm_number(b)); break;
  case 'I':
    i = wasm_number(b);
    if ((n = wasm_number(b)) != 0) wat_index(w, WAT_TABLE, n);
    wat_signature(w, i, -1, true);
    break;
  case 'Y': wat_index(w, WAT_TYPE, wasm_number(b)); break;
  case 'l':
    i = wasm_number(b);
    wat_put(w, " ");
    if (func >= 0) wat_inner_name(w, w->locals, (uint32_t)func, i, "var");
    break;
  case 'g': wat_index(w, WAT_GLOBAL, wasm_number(b)); break;
  case 't': wat_index(w, WAT_TABLE, wasm_number(b)); break;
  case 'x': wat_index(w, WAT_TAG, wasm_number(b)); break;
  case 'm': if ((i = wasm_number(b)) != 0) wat_index(w, WAT_MEMORY, i); break;
  case 'i': case 'j': wat_print(w, " %lld", (long long)wat_signed(b)); break;
  case 'f': case 'd': {
    uint64_t v = 0;
    for (i = 0; i < (what == 'f' ? 4 : 8); i++) v |= (uint64_t)wat_byte(b) << (8 * i);
    wat_put(w, " ");
    wat_double(w, v, what == 'f');
    break;
  }
  case 'H': wat_put(w, " "); wat_heap(w, b); break;
  case 'S':
    for (n = wasm_number(b); n-- && !b->bad;) {
      wat_put(w, " ");
      wat_type(w, b);
    }
    break;
  case 'C':
    wat_block_type(w, b);
    /* its labels are counted from outside of it */
    w->nblocks--;
    for (n = wasm_number(b); n-- && !b->bad;) {
      static const char *const kinds[] = {" catch", " catch_ref", " catch_all", " catch_all_ref"};
      i = wat_byte(b);
      wat_put(w, kinds[i & 3]);
      if (i < 2) wat_index(w, WAT_TAG, wasm_number(b));
      wat_label(w, wasm_number(b));
    }
    w->nblocks++;
    break;
  case 'Z':
    i = wasm_number(b);
    wat_index(w, WAT_TYPE, i);
    j = wasm_number(b);
    wat_put(w, " ");
    wat_inner_name(w, i < w->n[WAT_TYPE] ? w->fields : NULL, i, j, "field");
    break;
  case 'N':
    wat_index(w, WAT_TYPE, wasm_number(b));
    wat_print(w, " %u", wasm_number(b));
    break;
  case 'P': wat_index(w, WAT_TYPE, wasm_number(b)); wat_operands(w, b, 'D', func); break;
  case 'E': wat_index(w, WAT_TYPE, wasm_number(b)); wat_index(w, WAT_ELEM, wasm_number(b)); break;
  case 'Q': wat_index(w, WAT_TYPE, wasm_number(b)); wat_index(w, WAT_TYPE, wasm_number(b)); break;
  case 'K':
    i = wat_byte(b);
    wat_label(w, wasm_number(b));
    for (j = 0; j < 2; j++) {
      if ((i >> j & 1) && b->p < b->end && *b->p >= 0x69 && *b->p <= 0x74) {
        wat_put(w, " ");
        wat_nullable(w, *b->p++);
        continue;
      }
      wat_put(w, i >> j & 1 ? " (ref null " : " (ref ");
      wat_heap(w, b);
      wat_put(w, ")");
    }
    break;
  case 'n':
    i = wasm_number(b);
    j = wasm_number(b);
    if (i || j) {
      wat_index(w, WAT_MEMORY, i);
      wat_index(w, WAT_MEMORY, j);
    }
    break;
  case 'e':
    i = wasm_number(b);
    if ((j = wasm_number(b)) != 0) wat_index(w, WAT_MEMORY, j);
    goto data;
  case 'D':
    i = wasm_number(b);
  data:
    if (w->names[WAT_DATA] && i < w->n[WAT_DATA] && w->names[WAT_DATA][i].own) wat_index(w, WAT_DATA, i);
    else wat_print(w, " %u", i);
    break;
  case 'u': wat_index(w, WAT_ELEM, wasm_number(b)); break;
  case 'U':
    i = wasm_number(b);
    if ((j = wasm_number(b)) != 0) wat_index(w, WAT_TABLE, j);
    wat_index(w, WAT_ELEM, i);
    break;
  case 'V': wat_index(w, WAT_TABLE, wasm_number(b)); wat_index(w, WAT_TABLE, wasm_number(b)); break;
  case 'v':
    wat_put(w, " i32x4");
    for (i = 0; i < 4; i++) {
      uint32_t v = 0;
      for (j = 0; j < 4; j++) v |= (uint32_t)wat_byte(b) << (8 * j);
      wat_print(w, " 0x%08X", v);
    }
    break;
  case 's': for (i = 0; i < 16; i++) wat_print(w, " %u", wat_byte(b)); break;
  }
}

/* An expression of the module itself: each instruction in parentheses. */
static void wat_expression(Wat *w, Bytes *b) {
  while (!b->bad && b->p < b->end) {
    const char *op = wat_opcode(b);
    if (!op) {
      b->bad = true;
      return;
    }
    if (strcmp(op, " end") == 0) return;
    wat_put(w, " (");
    wat_put(w, op + 1);
    wat_operands(w, b, op[0], -1);
    wat_put(w, ")");
  }
}

/* ---- the parts of the module ---- */

static void wat_exports(Wat *w, int kind, uint32_t i) {
  const WatList *l = &w->exports;
  if (!w->lines) return;
  for (int at = wat_find(l, kind, i); at < l->n && l->list[at].kind == kind && l->list[at].i == i; at++) {
    wat_put(w, " (export ");
    wat_string(w, l->list[at].text, true);
    wat_put(w, ")");
  }
}

static void wat_field(Wat *w, uint32_t type, uint32_t i, Bytes *b) {
  wat_put(w, "(field ");
  wat_inner_name(w, w->fields, type, i, "field");
  wat_put(w, " ");
  wat_mutable_type(w, b);
  wat_put(w, ")");
}

/* The type `i` at b, which is left out if it is a function's: that is written where it is used. */
static void wat_type_entry(Wat *w, Bytes *b, uint32_t i, int indent) {
  const uint8_t *const at = b->p;
  uint8_t kind = wat_byte(b);
  bool sub = false;
  uint32_t super = 0;
  if (kind == 0x50 || kind == 0x4f) {
    for (uint32_t n = wasm_number(b); n-- && !b->bad; sub = true) super = wasm_number(b);
    const bool final = kind == 0x4f;
    kind = wat_byte(b);
    if (kind != 0x60) {
      wat_indent(w, indent);
      wat_put(w, "(type ");
      wat_new_name(w, WAT_TYPE, i);
      if (sub) {
        wat_put(w, final ? " (sub final " : " (sub ");
        wat_name(w, WAT_TYPE, super);
      }
    }
  } else if (kind != 0x60) {
    wat_indent(w, indent);
    wat_put(w, "(type ");
    wat_new_name(w, WAT_TYPE, i);
  }
  if (kind == 0x60) {
    for (int k = 0; k < 2; k++)
      for (uint32_t n = wasm_number(b); n-- && !b->bad;) wasm_skip_type(b);
    return;
  }
  if (kind == 0x5e) {
    wat_put(w, " (array (field ");
    wat_mutable_type(w, b);
    wat_put(w, "))");
  } else {
    const uint32_t n = wasm_number(b);
    wat_put(w, " (struct");
    for (uint32_t f = 0; f < n && !b->bad; f++) {
      if (n > 2) {
        wat_line(w, at);
        wat_indent(w, indent + 1);
      } else {
        wat_put(w, " ");
      }
      wat_field(w, i, f, b);
    }
    wat_put(w, ")");
  }
  wat_put(w, sub ? "))" : ")");
  wat_line(w, at);
}

static void wat_types(Wat *w) {
  Bytes b = wasm_section_of(w->k, 1);
  uint32_t i = 0;
  for (uint32_t n = b.p < b.end ? wasm_number(&b) : 0; n-- && !b.bad;) {
    if (b.p < b.end && *b.p == 0x4e) {
      const uint8_t *at = b.p++;
      wat_put(w, "  (rec");
      wat_line(w, at);
      for (uint32_t m = wasm_number(&b); m-- && !b.bad;) {
        at = b.p;
        wat_type_entry(w, &b, i++, 2);
      }
      wat_put(w, "  )");
      wat_line(w, at);
    } else {
      wat_type_entry(w, &b, i++, 1);
    }
  }
}

/* What a table, a memory, a global or a tag is: behind its name. */
static void wat_describe(Wat *w, int kind, Bytes *b) {
  if (kind == WAT_TABLE) {
    Bytes type = *b;
    wasm_skip_type(b);
    const uint8_t flags = wat_byte(b);
    wat_limits(w, b, flags);
    wat_put(w, " ");
    wat_type(w, &type);
  } else if (kind == WAT_MEMORY) {
    wat_limits(w, b, wat_byte(b));
  } else if (kind == WAT_GLOBAL) {
    wat_put(w, " ");
    wat_mutable_type(w, b);
  } else if (kind == WAT_TAG) {
    wat_byte(b);
    wat_signature(w, wasm_number(b), -1, false);
  } else {
    wat_signature(w, wasm_number(b), -1, true);
  }
}

static void wat_imports(Wat *w) {
  Bytes b = wasm_section_of(w->k, 2);
  uint32_t number[WAT_KINDS] = {0};
  for (uint32_t n = b.p < b.end ? wasm_number(&b) : 0; n-- && !b.bad;) {
    const uint8_t *const at = b.p;
    const Bytes module = wasm_part(&b), name = wasm_part(&b);
    const uint8_t kind = wat_byte(&b);
    if (kind > WAT_TAG) return;
    wat_print(w, "  (%s ", wat_kinds[kind]);
    wat_new_name(w, kind, number[kind]);
    wat_exports(w, kind, number[kind]++);
    wat_put(w, " (import ");
    wat_string(w, module, true);
    wat_put(w, " ");
    wat_string(w, name, true);
    wat_put(w, ")");
    wat_describe(w, kind, &b);
    wat_put(w, ")");
    wat_line(w, at);
  }
}

/* The module's own tables, memories, tags and globals. */
static void wat_definitions(Wat *w, int section, int kind) {
  Bytes b = wasm_section_of(w->k, section);
  uint32_t i = w->imported[kind];
  for (uint32_t n = b.p < b.end ? wasm_number(&b) : 0; n-- && !b.bad; i++) {
    const uint8_t *const at = b.p;
    const bool filled = kind == WAT_TABLE && *at == 0x40;
    if (filled) wasm_skip(&b, 2);
    wat_print(w, "  (%s ", wat_kinds[kind]);
    wat_new_name(w, kind, i);
    wat_exports(w, kind, i);
    wat_describe(w, kind, &b);
    if (filled || kind == WAT_GLOBAL) wat_expression(w, &b);
    wat_put(w, ")");
    wat_line(w, at);
  }
}

static void wat_elements(Wat *w) {
  Bytes b = wasm_section_of(w->k, 9);
  const uint32_t all = b.p < b.end ? wasm_number(&b) : 0;
  for (uint32_t i = 0; i < all && !b.bad; i++) {
    const uint8_t *const at = b.p;
    const uint32_t flags = wasm_number(&b);
    wat_put(w, "  (elem ");
    wat_new_name(w, WAT_ELEM, i);
    if (!(flags & 1)) {
      const uint32_t table = flags & 2 ? wasm_number(&b) : 0;
      if (table) {
        wat_put(w, " (table ");
        wat_name(w, WAT_TABLE, table);
        wat_put(w, ")");
      }
      wat_expression(w, &b);
    } else if (flags & 2) {
      wat_put(w, " declare");
    }
    wat_put(w, " ");
    if (!(flags & 4)) {
      if (flags & 3) wat_byte(&b);
      wat_put(w, "(ref func)");
    } else if (flags & 3) {
      wat_type(w, &b);
    } else {
      wat_put(w, "funcref");
    }
    for (uint32_t n = wasm_number(&b); n-- && !b.bad;) {
      if (flags & 4) {
        wat_expression(w, &b);
      } else {
        wat_put(w, " (ref.func ");
        wat_name(w, WAT_FUNC, wasm_number(&b));
        wat_put(w, ")");
      }
    }
    wat_put(w, ")");
    wat_line(w, at);
  }
}

static void wat_data(Wat *w) {
  Bytes b = wasm_section_of(w->k, 11);
  const uint32_t all = b.p < b.end ? wasm_number(&b) : 0;
  for (uint32_t i = 0; i < all && !b.bad; i++) {
    const uint8_t *const at = b.p;
    const uint32_t flags = wasm_number(&b);
    wat_put(w, "  (data");
    if (w->names[WAT_DATA] && w->names[WAT_DATA][i].own) {
      wat_put(w, " ");
      wat_new_name(w, WAT_DATA, i);
    }
    if (flags != 1) {
      const uint32_t memory = flags == 2 ? wasm_number(&b) : 0;
      if (memory) {
        wat_put(w, " (memory ");
        wat_name(w, WAT_MEMORY, memory);
        wat_put(w, ")");
      }
      wat_expression(w, &b);
    }
    wat_put(w, " ");
    wat_string(w, wasm_part(&b), false);
    wat_put(w, ")");
    wat_line(w, at);
  }
}

/* The function `i` of those with a body. */
static void wat_function(Wat *w, Bytes b, uint32_t i) {
  const uint8_t *const start = b.p;
  const uint32_t func = w->imported[WAT_FUNC] + i;
  const uint32_t type = func < w->n[WAT_FUNC] ? w->funcs[func] : UINT32_MAX;
  uint32_t local = wat_nparams(w, type);
  w->nblocks = w->labels = 0;
  wat_put(w, "  (func ");
  wat_new_name(w, WAT_FUNC, func);
  wat_exports(w, WAT_FUNC, func);
  wat_signature(w, type, func, false);
  wat_line(w, start);
  for (uint32_t n = wasm_number(&b); n-- && !b.bad;) {
    const uint32_t count = wasm_number(&b);
    const Bytes what = b;
    wasm_skip_type(&b);
    for (uint32_t k = 0; k < count && !w->failed; k++) {
      Bytes t = what;
      wat_put(w, "    (local ");
      wat_inner_name(w, w->locals, func, local++, "var");
      wat_put(w, " ");
      wat_type(w, &t);
      wat_put(w, ")");
      wat_line(w, start);
    }
  }
  while (!b.bad && !w->failed && b.p < b.end) {
    const uint8_t *const at = b.p;
    const char *op = wat_opcode(&b);
    if (!op) {
      wat_put(w, "    ;; an instruction that is not known here");
      wat_line(w, at);
      break;
    }
    const bool opens = op[0] == 'B' || op[0] == 'C', ends = strcmp(op, " end") == 0 || strcmp(op, "Ldelegate") == 0;
    const bool divides = strcmp(op, " else") == 0 || strcmp(op, "xcatch") == 0 || strcmp(op, " catch_all") == 0;
    if (ends && w->nblocks == 0) break;
    wat_indent(w, 2 + w->nblocks - (ends || divides));
    wat_put(w, op + 1);
    if (opens) {
      if (!grow(&w->blocks, w->nblocks, sizeof(*w->blocks))) {
        w->failed = true;
        break;
      }
      w->blocks[w->nblocks++] = (WatBlock){NULL, w->b.size, -1};
    }
    if (ends) {
      const WatBlock *block = &w->blocks[--w->nblocks];
      if (op[0] == ' ' && block->label >= 0) wat_print(w, " $label%d", block->label);
    }
    wat_operands(w, &b, op[0], func);
    Json *line = wat_line(w, at);
    if (opens) w->blocks[w->nblocks - 1].line = line;
  }
  wat_put(w, "  )");
  wat_line(w, b.end - 1);
}

/* ---- reading it ---- */

static bool wat_alloc(void *list, uint32_t n, size_t size) {
  void **p = list;
  *p = calloc((size_t)n + 1, size);
  return *p != NULL;
}

/* How many there are of each kind, and where each type starts. */
static bool wat_count(Wat *w) {
  static const uint8_t sections[WAT_KINDS] = {3, 4, 5, 6, 13, 0, 9, 11};
  Bytes b = wasm_section_of(w->k, 1), s;
  uint32_t entries = b.p < b.end ? wasm_number(&b) : 0;
  const Bytes types = b;
  for (uint32_t n = entries; n-- && !b.bad;) {
    uint32_t m = 1;
    if (b.p < b.end && *b.p == 0x4e) b.p++, m = wasm_number(&b);
    for (; m-- && !b.bad; w->n[WAT_TYPE]++) wat_type_entry(w, &b, 0, 0);
  }
  if (!wat_alloc(&w->types, w->n[WAT_TYPE], sizeof(WatType))) return false;
  b = types;
  for (uint32_t n = entries, i = 0; n-- && !b.bad;) {
    uint32_t m = 1;
    if (b.p < b.end && *b.p == 0x4e) b.p++, m = wasm_number(&b);
    for (; m-- && i < w->n[WAT_TYPE]; i++) {
      Bytes t = b;
      uint8_t kind = wat_byte(&t);
      if (kind == 0x50 || kind == 0x4f) {
        const uint32_t supers = wasm_number(&t);
        wasm_skip_numbers(&t, supers);
        kind = wat_byte(&t);
      }
      w->types[i] = (WatType){t.p, kind};
      wat_type_entry(w, &b, i, 0);
    }
  }
  b = wasm_section_of(w->k, 2);
  for (uint32_t n = b.p < b.end ? wasm_number(&b) : 0; n-- && !b.bad;) {
    wasm_part(&b);
    wasm_part(&b);
    const uint8_t kind = wat_byte(&b);
    if (kind > WAT_TAG) return false;
    w->imported[kind]++;
    wat_describe(w, kind, &b);
  }
  for (int kind = 0; kind < WAT_KINDS; kind++) {
    if (kind == WAT_TYPE) continue;
    s = wasm_section_of(w->k, sections[kind]);
    w->n[kind] = w->imported[kind] + (s.p < s.end ? wasm_number(&s) : 0);
    if (w->n[kind] - w->imported[kind] > w->k->wasm_len) return false;
  }
  for (int kind = 0; kind < WAT_KINDS; kind++)
    if (!wat_alloc(&w->names[kind], w->n[kind], sizeof(WatName))) return false;
  if (!wat_alloc(&w->funcs, w->n[WAT_FUNC], sizeof(uint32_t)) || !wat_alloc(&w->locals, w->n[WAT_FUNC], sizeof(Bytes)) ||
      !wat_alloc(&w->fields, w->n[WAT_TYPE], sizeof(Bytes)) || !wat_alloc(&w->field, w->n[WAT_TYPE], sizeof(WatList)))
    return false;
  s = wasm_section_of(w->k, 3);
  if (s.p < s.end) wasm_number(&s);
  for (uint32_t i = w->imported[WAT_FUNC]; i < w->n[WAT_FUNC]; i++) w->funcs[i] = wasm_number(&s);
  return true;
}

/* A name: the one in the section with the names, else that of the import, else that of the first export. */
static void wat_read_names(Wat *w) {
  static const int8_t kinds[] = {-1, WAT_FUNC, -1, -1, WAT_TYPE, WAT_TABLE, WAT_MEMORY, WAT_GLOBAL, WAT_ELEM, WAT_DATA, -1, WAT_TAG};
  Bytes b = wasm_section_of(w->k, 2), s, text;
  uint32_t number[WAT_KINDS] = {0}, n, i;
  for (n = b.p < b.end ? wasm_number(&b) : 0; n-- && !b.bad;) {
    const Bytes module = wasm_part(&b), name = wasm_part(&b);
    const uint8_t kind = wat_byte(&b);
    if (kind > WAT_TAG) break;
    if (kind == WAT_FUNC) {
      Bytes type = b;
      w->funcs[number[kind]] = wasm_number(&type);
    }
    w->names[kind][number[kind]++] = (WatName){name, module, false, true};
    wat_describe(w, kind, &b);
  }
  b = wasm_section_of(w->k, 7);
  for (n = b.p < b.end ? wasm_number(&b) : 0; n-- && !b.bad;) {
    const Bytes name = wasm_part(&b);
    const uint8_t kind = wat_byte(&b);
    i = wasm_number(&b);
    if (b.bad || kind > WAT_TAG || i >= w->n[kind]) continue;
    wat_add(w, &w->exports, kind, i, name);
    if (w->failed) return;
    WatName *old = &w->names[kind][i];
    if (!old->imported && wat_empty(old->text)) old->text = name;
  }
  wat_sort(&w->exports);
  if (!wasm_custom(w->k, "name", &s)) return;
  while (!s.bad && s.p < s.end) {
    const uint8_t part = wat_byte(&s);
    Bytes list = wasm_part(&s);
    if (part == 2 || part == 10) {
      Bytes *of = part == 2 ? w->locals : w->fields;
      for (n = wasm_number(&list); n-- && !list.bad;) {
        i = wasm_number(&list);
        if (i < w->n[part == 2 ? WAT_FUNC : WAT_TYPE]) of[i] = list;
        for (uint32_t m = wasm_number(&list); m-- && !list.bad;) {
          wasm_number(&list);
          wasm_part(&list);
        }
      }
    } else if (part < countof(kinds) && kinds[part] >= 0) {
      for (n = wasm_number(&list); wat_next_name(&list, &n, &i, &text);)
        if (i < w->n[kinds[part]] && wat_is_text(text)) w->names[kinds[part]][i] = (WatName){text, text, true, false};
    }
  }
}

static bool wat_open(Wat *w, const Script *k) {
  memset(w, 0, sizeof(*w));
  w->k = k;
  dbuf_init(&w->b);
  if (!wat_count(w)) return false;
  wat_read_names(w);
  w->total = 0;
  return !w->failed;
}

static void wat_close(Wat *w) {
  for (int kind = 0; kind < WAT_KINDS; kind++) free(w->names[kind]);
  free(w->types);
  free(w->funcs);
  free(w->locals);
  free(w->fields);
  for (uint32_t i = 0; w->field && i < w->n[WAT_TYPE]; i++) free(w->field[i].list);
  free(w->field);
  free(w->local.list);
  free(w->exports.list);
  free(w->blocks);
  dbuf_free(&w->b);
}

/* The text from the function `from` on, and in front of the first one what the module starts with, until there are enough lines. Returns the
   function that comes next, or -1 if that was all. */
static int64_t wat_write(Wat *w, uint32_t from, bool all) {
  const int before = w->total;
  Bytes code = wasm_bodies(w->k), body;
  uint32_t i = 0;
  if (from == 0) {
    Bytes name = {0}, s;
    if (wasm_custom(w->k, "name", &s) && s.p < s.end && *s.p == 0) {
      s.p++;
      Bytes part = wasm_part(&s);
      name = wasm_part(&part);
    }
    wat_put(w, "(module");
    if (wat_is_text(name)) {
      wat_put(w, " $");
      wat_bytes(w, name.p, (size_t)(name.end - name.p));
    }
    wat_line(w, w->k->wasm);
    wat_types(w);
    wat_imports(w);
    wat_definitions(w, 4, WAT_TABLE);
    wat_definitions(w, 5, WAT_MEMORY);
    wat_definitions(w, 13, WAT_TAG);
    wat_definitions(w, 6, WAT_GLOBAL);
    s = wasm_section_of(w->k, 8);
    if (s.p < s.end) {
      const uint8_t *const at = s.p;
      wat_put(w, "  (start ");
      wat_name(w, WAT_FUNC, wasm_number(&s));
      wat_put(w, ")");
      wat_line(w, at);
    }
    wat_elements(w);
  }
  for (; wasm_body(&code, &body) && !w->failed; i++) {
    if (i < from) continue;
    if (!all && w->total - before >= WAT_LINES) return i;
    wat_function(w, body, i);
  }
  wat_data(w);
  wat_put(w, ")");
  wat_line(w, w->k->wasm + w->k->wasm_len);
  return -1;
}

/* A part of the text as the protocol has it. NULL: no memory. */
static Json *wat_chunk(const Script *k, uint32_t from, int64_t *next) {
  Wat w;
  Json *chunk = json_object();
  bool good = chunk && wat_open(&w, k);
  if (!chunk) return NULL;
  if (good) {
    w.lines = json_array();
    w.offsets = json_array();
    if (w.lines && w.offsets) *next = wat_write(&w, from, false);
    good = w.lines && w.offsets && !w.failed;
    json_set(chunk, "lines", w.lines);
    json_set(chunk, "bytecodeOffsets", w.offsets);
  }
  wat_close(&w);
  if (good) return chunk;
  json_free(chunk);
  return NULL;
}

/* How many lines there are, and where the code of each function starts and ends. */
static bool wat_overview(const Script *k, Json *r) {
  Wat w;
  const bool good = wat_open(&w, k);
  if (good) {
    Bytes code = wasm_bodies(k), b;
    Json *bodies = json_array();
    wat_write(&w, 0, true);
    json_set_int(r, "totalNumberOfLines", w.total);
    while (wasm_body(&code, &b)) {
      char text[16];
      for (uint32_t n = wasm_number(&b); n-- && !b.bad;) {
        wasm_skip_number(&b);
        wasm_skip_type(&b);
      }
      const uint8_t *const ends[2] = {b.p, b.end};
      for (int i = 0; i < 2; i++)
        json_push(bodies, json_text(J_RAW, text, (size_t)snprintf(text, sizeof(text), "%d", (int)(ends[i] - k->wasm))));
    }
    json_set(r, "functionBodyOffsets", bodies);
  }
  wat_close(&w);
  return good;
}
