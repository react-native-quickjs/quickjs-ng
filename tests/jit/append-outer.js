// `v += x` on a variable of an outer function: strings that are read before and after, prefixes that are kept, values that are no strings
function maker(first) {
    var t = first, n = 0;
    return {
        push(x) { t += x; n++; },
        both(x) { const before = t; t += x; return before.length + ":" + t.length + ":" + before.slice(-3); },
        value(x) { return (t += x); },
        late(f) { t += f(); },
        get() { return t; },
        set(v) { t = v; },
    };
}
function sum(s) { let h = 7; for (let i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) | 0; return h + "/" + s.length; }
const parts = ["<p>", "a", "", "long enough to be copied by a call", "\u00e9", "1", "</p>"], out = [];
for (let round = 0; round < 60; round++) {
    const m = maker(""), kept = [];
    for (let i = 0; i < 3000; i++) {
        m.push(parts[i % 7]);
        if (i % 500 === 499) kept.push(m.get());
        if (i % 700 === 699) m.set(m.get().slice(0, 900) + i);      // two strings go on from the same characters
    }
    if (round % 20 === 0) { out.push(kept.map(sum).join(" ")); out.push(sum(m.get())); }
    const r = m.both("xyz" + round);
    if (round % 20 === 0) out.push(r);
}
const m = maker("x".repeat(100));
let all = 0, last = "";
for (let i = 0; i < 20000; i++) { const before = m.get(); const v = m.value(i & 7 ? "ab" : "\u4e2d"); all += v.length - before.length; last = before; }
out.push(all, sum(m.get()), sum(last));
for (let i = 0; i < 3000; i++) m.late(() => { m.push("in"); return "out"; });       // what was read first counts
out.push(sum(m.get()));
for (const v of [1, 1.5, null, undefined, true, 5n, {toString() { return "obj"; }}, [1, 2]]) {
    const q = maker(v);
    for (let i = 0; i < 300; i++) { try { q.push(typeof v === "bigint" ? 1n : i & 1 ? 1 : 2); } catch (e) { out.push(e.name); break; } }
    out.push(String(q.get()).slice(0, 40));
}
const s = maker("y".repeat(80));
for (let i = 0; i < 2000; i++) s.push("z");
try { s.push(Symbol("q")); } catch (e) { out.push(e.name, s.get().length); }
(typeof print === "function" ? print : console.log)(out.join("\n"));
