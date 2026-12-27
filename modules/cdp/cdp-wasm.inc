/* WebAssembly for the debugger. Part of quickjs-cdp.c.

   A module is a script without a text: the frontend gets its bytes, and a
   place in it is line 0 and the offset of a byte as the column. */

typedef struct {
  const uint8_t *p, *end;
  bool bad;
} Bytes;

static uint32_t wasm_number(Bytes *b) {
  uint32_t v = 0;
  for (int shift = 0; shift < 35; shift += 7) {
    if (b->p == b->end) break;
    const uint8_t c = *b->p++;
    v |= (uint32_t)(c & 127) << shift;
    if (!(c & 128)) return v;
  }
  b->bad = true;
  return 0;
}

/* The next bytes, with their length in front of them. */
static Bytes wasm_part(Bytes *b) {
  const uint32_t n = wasm_number(b);
  Bytes part = {b->p, b->p, b->bad};
  if (b->bad || n > (size_t)(b->end - b->p)) {
    part.bad = b->bad = true;
    return part;
  }
  part.end = b->p += n;
  return part;
}

/* The next section: its number, or -1 at the end. */
static int wasm_section(Bytes *all, Bytes *section) {
  if (all->bad || all->p == all->end) return -1;
  const int id = *all->p++;
  *section = wasm_part(all);
  return section->bad ? -1 : id;
}

/* Behind the first eight bytes, which the engine has checked. */
static Bytes wasm_sections(const Script *k) {
  Bytes b = {k->wasm + 8, k->wasm + k->wasm_len, false};
  if (k->wasm_len < 8) b.p = b.end;
  return b;
}

/* What is in the custom section with the name. */
static bool wasm_custom(const Script *k, const char *name, Bytes *found) {
  Bytes all = wasm_sections(k), s;
  for (int id; (id = wasm_section(&all, &s)) >= 0;) {
    if (id != 0) continue;
    const Bytes n = wasm_part(&s);
    if (n.bad || (size_t)(n.end - n.p) != strlen(name) ||
        memcmp(n.p, name, strlen(name)) != 0)
      continue;
    *found = s;
    return true;
  }
  return false;
}

static char *wasm_text(Bytes b) {
  const size_t n = b.bad ? 0 : (size_t)(b.end - b.p);
  char *text = malloc(n + 1);
  if (!text) return NULL;
  memcpy(text, b.p, n);
  text[n] = 0;
  return text;
}

/* The text that a custom section consists of, "" without one. */
static char *wasm_custom_text(const Script *k, const char *name) {
  Bytes s;
  return wasm_custom(k, name, &s) ? wasm_text(wasm_part(&s)) : copy_string("");
}

static uint64_t hash_word(const uint8_t *p) {
  uint64_t v = 0;
  for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
  return v;
}

/* Both halves of the product, in two numbers. */
static void hash_multiply(uint64_t *a, uint64_t *b) {
  const uint64_t a0 = (uint32_t)*a, a1 = *a >> 32, b0 = (uint32_t)*b, b1 = *b >> 32;
  const uint64_t low = a0 * b0, x = a1 * b0 + (low >> 32), y = a0 * b1 + (uint32_t)x;
  *a = y << 32 | (uint32_t)low;
  *b = a1 * b1 + (x >> 32) + (y >> 32);
}

static uint64_t hash_mix(uint64_t a, uint64_t b) {
  hash_multiply(&a, &b);
  return a ^ b;
}

/* The number V8 has in the url of a module: rapidhash, of which 30 bits stay,
   and the mark of a hash behind them. */
static uint32_t wasm_hash(const uint8_t *p, size_t len) {
  static const uint64_t K[3] = {0x2d358dccaa6c78a5, 0x8bb84b93962eacc9, 0x4b33a62ed433d4a3};
  uint64_t seed = hash_mix(K[0], K[1]) ^ len, a = 0, b = 0;
  size_t n = len;
  if (len > 16) {
    if (n > 48) {
      uint64_t second = seed, third = seed;
      for (; n >= 48; p += 48, n -= 48) {
        seed = hash_mix(hash_word(p) ^ K[0], hash_word(p + 8) ^ seed);
        second = hash_mix(hash_word(p + 16) ^ K[1], hash_word(p + 24) ^ second);
        third = hash_mix(hash_word(p + 32) ^ K[2], hash_word(p + 40) ^ third);
      }
      seed ^= second ^ third;
    }
    if (n > 16) {
      seed = hash_mix(hash_word(p) ^ K[2], hash_word(p + 8) ^ seed ^ K[1]);
      if (n > 32) seed = hash_mix(hash_word(p + 16) ^ K[2], hash_word(p + 24) ^ seed);
    }
    a = hash_word(p + n - 16);
    b = hash_word(p + n - 8);
  } else if (len >= 8) {
    a = hash_word(p);
    b = hash_word(p + len - 8);
  } /* no module is shorter */
  a ^= K[1];
  b ^= seed;
  hash_multiply(&a, &b);
  return (uint32_t)hash_mix(a ^ K[0] ^ len, b ^ K[1]) << 2 | 2;
}

/* Fills in what the frontend is told of the module. */
static void describe_wasm(Script *k, const JSDebugScript *info) {
  Bytes s;
  char *name = NULL;
  k->wasm = malloc(info->wasm_len + 1);
  k->source = copy_string("");
  if (!k->wasm) return;
  memcpy(k->wasm, info->wasm, info->wasm_len);
  k->wasm_len = info->wasm_len;
  k->wasm_stops = info->wasm_stops;
  k->end_col = k->units = (int)k->wasm_len;

  if (wasm_custom(k, "name", &s) && s.p < s.end && *s.p == 0) {
    s.p++;
    Bytes module = wasm_part(&s);
    name = wasm_text(wasm_part(&module));
  }
  k->url = text_format("wasm://wasm/%s%s%08x", name ? name : "", name && *name ? "-" : "",
                       (unsigned)wasm_hash(k->wasm, k->wasm_len));
  free(name);
  k->name = k->url ? copy_string(k->url) : NULL;
  k->map_url = wasm_custom_text(k, "sourceMappingURL");
  if (wasm_custom(k, "build_id", &s)) {
    const Bytes id = wasm_part(&s);
    const size_t n = (size_t)(id.end - id.p);
    k->build_id = malloc(n * 2 + 1);
    if (k->build_id) *k->build_id = 0;
    for (size_t i = 0; k->build_id && i < n; i++)
      snprintf(k->build_id + i * 2, 3, "%02x", id.p[i]);
  } else {
    k->build_id = copy_string("");
  }
}

/* What scriptParsed has for a module only. */
static void announce_wasm(const Script *k, Json *p) {
  static const char *const types[3][2] = {{"sourceMappingURL", "SourceMap"},
                                          {".debug_info", "EmbeddedDWARF"},
                                          {"external_debug_info", "ExternalDWARF"}};
  Bytes all = wasm_sections(k), s;
  int code = 0;
  for (int id; !code && (id = wasm_section(&all, &s)) >= 0;)
    if (id == 10) code = (int)(s.p - k->wasm);
  json_set_int(p, "codeOffset", code);
  Json *list = json_array();
  for (int i = 0; i < 3; i++) {
    if (!wasm_custom(k, types[i][0], &s)) continue;
    Json *e = json_object();
    json_set_string(e, "type", types[i][1]);
    if (i != 1) {
      char *url = wasm_text(wasm_part(&s));
      json_set_string(e, "externalURL", url ? url : "");
      free(url);
    }
    json_push(list, e);
  }
  json_set(p, "debugSymbols", list);
}

/* The bytes, in base64. */
static void set_wasm_bytes(const Script *k, Json *r) {
  static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char *text = malloc((k->wasm_len + 2) / 3 * 4 + 1), *q = text;
  if (!text) return;
  for (size_t i = 0; i < k->wasm_len; i += 3) {
    const size_t left = k->wasm_len - i;
    const uint32_t v = (uint32_t)k->wasm[i] << 16 | (left > 1 ? (uint32_t)k->wasm[i + 1] << 8 : 0) |
                       (left > 2 ? k->wasm[i + 2] : 0);
    *q++ = digits[v >> 18];
    *q++ = digits[v >> 12 & 63];
    *q++ = left > 1 ? digits[v >> 6 & 63] : '=';
    *q++ = left > 2 ? digits[v & 63] : '=';
  }
  *q = 0;
  json_set_string(r, "bytecode", text);
  free(text);
}

/* The section with the number, empty without one. */
static Bytes wasm_section_of(const Script *k, int wanted) {
  Bytes all = wasm_sections(k), s;
  for (int id; (id = wasm_section(&all, &s)) >= 0;)
    if (id == wanted) return s;
  s = all;
  s.p = s.end;
  return s;
}

static void wasm_skip(Bytes *b, size_t n) {
  if (n > (size_t)(b->end - b->p)) b->bad = true;
  else b->p += n;
}

/* A number of any length. */
static void wasm_skip_number(Bytes *b) {
  while (b->p < b->end && *b->p & 128) b->p++;
  wasm_skip(b, 1);
}

static void wasm_skip_numbers(Bytes *b, uint32_t n) {
  while (n-- && !b->bad) wasm_skip_number(b);
}

static void wasm_skip_type(Bytes *b) {
  const uint8_t c = b->p < b->end ? *b->p : 0;
  wasm_skip_number(b);
  if (c == 0x63 || c == 0x64) wasm_skip_number(b); /* a reference to what follows */
}

/* How an access is aligned, maybe the memory, and the offset. */
static void wasm_skip_access(Bytes *b) {
  wasm_skip_numbers(b, wasm_number(b) & 64 ? 2 : 1);
}

/* An instruction of a module that is valid. Returns its first byte. */
static uint8_t wasm_instruction(Bytes *b) {
  const uint8_t op = b->p < b->end ? *b->p : 0;
  uint32_t n;
  wasm_skip(b, 1);
  if (op >= 0x28 && op <= 0x3e) {
    wasm_skip_access(b);
    return op;
  }
  switch (op) {
  case 0x02: case 0x03: case 0x04: case 0x06: wasm_skip_type(b); break;
  case 0x1f:
    wasm_skip_type(b);
    for (n = wasm_number(b); n-- && !b->bad;) wasm_skip_numbers(b, wasm_number(b) < 2 ? 2 : 1);
    break;
  case 0x07: case 0x08: case 0x09: case 0x0c: case 0x0d: case 0x10: case 0x12: case 0x14: case 0x15: case 0x18:
  case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x3f: case 0x40: case 0x41:
  case 0x42: case 0xd0: case 0xd2: case 0xd5: case 0xd6:
    wasm_skip_number(b);
    break;
  case 0x11: case 0x13: wasm_skip_numbers(b, 2); break;
  case 0x0e: n = wasm_number(b); wasm_skip_numbers(b, n); wasm_skip_number(b); break;
  case 0x1c: for (n = wasm_number(b); n-- && !b->bad;) wasm_skip_type(b); break;
  case 0x43: wasm_skip(b, 4); break;
  case 0x44: wasm_skip(b, 8); break;
  case 0xfb:
    n = wasm_number(b);
    if (n == 24 || n == 25) {
      wasm_skip(b, 1);
      wasm_skip_numbers(b, 3);
    } else if (n <= 23 && n != 15) {
      const bool two = (n >= 2 && n <= 5) || (n >= 8 && n <= 10) || (n >= 17 && n <= 19);
      wasm_skip_numbers(b, two ? 2 : 1);
    }
    break;
  case 0xfc:
    n = wasm_number(b);
    if (n >= 8) wasm_skip_numbers(b, n == 8 || n == 10 || n == 12 || n == 14 ? 2 : 1);
    break;
  case 0xfd:
    n = wasm_number(b);
    if (n <= 11 || (n >= 84 && n <= 93)) wasm_skip_access(b);
    if (n == 12 || n == 13) wasm_skip(b, 16);
    else if ((n >= 21 && n <= 34) || (n >= 84 && n <= 91)) wasm_skip(b, 1);
    break;
  case 0xfe:
    n = wasm_number(b);
    if (n == 3) wasm_skip(b, 1);
    else wasm_skip_access(b);
    break;
  }
  return op;
}

/* The next function of the code section, from its locals to its last `end`. */
static bool wasm_body(Bytes *code, Bytes *body) {
  if (code->bad || code->p == code->end) return false;
  *body = wasm_part(code);
  return !body->bad;
}

static Bytes wasm_bodies(const Script *k) {
  Bytes code = wasm_section_of(k, 10);
  if (code.p < code.end) wasm_number(&code);
  return code;
}

/* The places the program can stop at: each instruction, but not one that only
   opens or divides a block. */
static void wasm_stops(Script *k) {
  Bytes code = wasm_bodies(k), b;
  int cap = 0;
  k->have_stops = true;
  while (wasm_body(&code, &b)) {
    const int start = (int)(b.p - k->wasm) + 1;
    for (uint32_t n = wasm_number(&b); n-- && !b.bad;) {
      wasm_skip_number(&b);
      wasm_skip_type(&b);
    }
    while (!b.bad && b.p < b.end) {
      const int at = (int)(b.p - k->wasm) + 1;
      switch (wasm_instruction(&b)) {
      case 0x02: case 0x05: case 0x06: case 0x07: case 0x18: case 0x19: case 0x1f: continue;
      }
      if (k->nstops == cap) {
        JSDebugStop *p = realloc(k->stops, sizeof(*p) * (size_t)(cap * 2 + 64));
        if (!p) return;
        k->stops = p;
        cap = cap * 2 + 64;
      }
      k->stops[k->nstops++] = (JSDebugStop){1, at, 0, 1, start, true, 1, (int)(b.end - k->wasm)};
    }
  }
}

/* `$` and the name of the function whose body starts at the byte: what the
   module calls it, else how it is exported, else its number. */
static char *wasm_function_name(const Script *k, int start) {
  Bytes b = wasm_section_of(k, 2), body, name = {NULL, NULL, true};
  uint32_t index = 0;
  if (b.p < b.end)
    for (uint32_t n = wasm_number(&b); n-- && !b.bad;) {
      wasm_part(&b);
      wasm_part(&b);
      const uint8_t kind = b.p < b.end ? *b.p : 0;
      wasm_skip(&b, 1);
      if (kind == 0) index++;
      if (kind == 1 || kind == 3) wasm_skip_type(&b);
      if (kind == 4) wasm_skip_number(&b);
      if (kind == 1 || kind == 2) wasm_skip_numbers(&b, wasm_number(&b) & 1 ? 2 : 1);
      else if (kind == 3) wasm_skip(&b, 1);
      else wasm_skip_number(&b);
    }
  for (b = wasm_bodies(k); wasm_body(&b, &body) && body.p - k->wasm != start;) index++;

  if (wasm_custom(k, "name", &b))
    for (int id; name.bad && (id = wasm_section(&b, &body)) >= 0;)
      if (id == 1)
        for (uint32_t n = wasm_number(&body); n-- && !body.bad && name.bad;) {
          const uint32_t i = wasm_number(&body);
          const Bytes text = wasm_part(&body);
          if (i == index) name = text;
        }
  b = wasm_section_of(k, 7);
  if (name.bad && b.p < b.end)
    for (uint32_t n = wasm_number(&b); n-- && !b.bad && name.bad;) {
      const Bytes text = wasm_part(&b);
      const uint8_t kind = b.p < b.end ? *b.p : 1;
      wasm_skip(&b, 1);
      if (wasm_number(&b) == index && kind == 0) name = text;
    }
  if (name.bad) return text_format("$func%u", (unsigned)index);
  char *text = wasm_text(name), *r = text_format("$%s", text ? text : "");
  free(text);
  return r;
}
