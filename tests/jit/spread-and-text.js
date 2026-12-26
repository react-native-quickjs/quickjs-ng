// Lists made of maps and sets, loops over text with characters of two units, joined text that is made flat, copies of properties, and BigInt.asUintN.
function fail(what) { throw new Error(what); }
function same(a, b, what) { if (a !== b) fail(what + ": " + a + " and not " + b); }
const N = 3000;

// maps and sets, short and long, changed, deleted from, and walked in part before
function list(x) { return [...x]; }
function keys(m) { return [...m.keys()]; }
function values(m) { return [...m.values()]; }
function entries(m) { return [...m]; }
function sum(...a) { let s = 0; for (const x of a) s += x; return s; }
function maps(n, gone) {
    const m = new Map(), s = new Set();
    let wantK = "", wantV = "";
    for (let i = 0; i < n; i++) { m.set(i, { v: i * 2 }); s.add("k" + i); }
    for (let i = 0; i < n; i += gone) { m.delete(i); s.delete("k" + i); }
    for (let i = 0; i < n; i++) if (i % gone) { wantK += i + ","; wantV += "k" + i + ","; }
    const k = keys(m), v = values(m), e = entries(m), l = list(s);
    let gotK = "", gotV = "";
    for (const x of k) gotK += x + ",";
    for (const x of l) gotV += x + ",";
    same(gotK, wantK, "keys of " + n);
    same(gotV, wantV, "set of " + n);
    for (let i = 0; i < k.length; i++) { same(v[i].v, k[i] * 2, "value"); same(e[i][0], k[i], "entry"); }
    same(k.length, m.size, "length");
    const it = s.values(), first = it.next();
    const rest = list(it);
    same(rest.length, Math.max(0, s.size - 1), "rest");
    if (rest.length) same(rest[0], l[1], "the second");
    s.add("late");
    same(it.next().done, true, "an iterator at its end stays there");
    same(list(it).length, 0, "nothing is left");
    rest.push(1); rest[0] = 2;
    same(sum(...m.keys(), 1, 2) - 3, sum(...k), "a call");
}
for (let i = 0; i < N; i++) maps(i % 45, 2 + i % 7);
{
    const s = new Set([1, 2, 3]);
    let calls = 0;
    const proto = Object.getPrototypeOf(s.values()), next = proto.next;
    proto.next = function () { calls++; return next.call(this); };
    same(list(s).join(), "1,2,3", "with a next of the program");
    same(calls, 4, "calls");
    proto.next = next;
    s[Symbol.iterator] = function* () { yield 7; };
    same(list(s).join(), "7", "with an iterator of the program");
    delete s[Symbol.iterator];
    const entriesFirst = Set.prototype[Symbol.iterator];
    Set.prototype[Symbol.iterator] = Set.prototype.entries;
    same(list(s).join("|"), "1,1|2,2|3,3", "pairs");
    Set.prototype[Symbol.iterator] = Map.prototype[Symbol.iterator];
    let threw = false;
    try { list(s); } catch (e) { threw = e instanceof TypeError; }
    same(threw, true, "the iterator of a map");
    Set.prototype[Symbol.iterator] = entriesFirst;
    same(list(s).length, 3, "as before");
}

// text
function units(s) { let n = 0, t = ""; for (const c of s) { n += c.length; t = c + t; } return n + ":" + t; }
function points(s) { let n = 0; for (let i = 0; i < s.length; i++) n += s.codePointAt(i); return n; }
const smile = "\u{1F600}", texts = ["", "abc", "a" + smile + "b", smile + smile, "\ud83d", "\ude00" + smile + "\ud83d", ("x" + smile + "\u20ac").repeat(9).slice(1)];
const want = ["0:", "3:cba", "4:b" + smile + "a", "4:" + smile + smile, "1:\ud83d", "4:\ud83d" + smile + "\ude00", null];
for (let i = 0; i < N; i++) {
    const k = i % 7, got = units(texts[k]);
    if (want[k] !== null) same(got, want[k], "text " + k);
    else same(got.slice(0, 3), "35:", "a long one");
}
function joined(i) {
    let s = "";
    for (let k = 0; k < 40; k++) s += "part " + (i + k) + (k === 7 ? smile : ";");
    return s;
}
function looks(s, i) { return s.charCodeAt(i) + s[i].length + points(s); }
for (let i = 0; i < 400; i++) {
    const s = joined(i), before = looks(s, 3);
    const t = s + "the end, which is a longer one than the short ones are, so that it is not copied";
    same(looks(s, 3), before, "the same text");
    same(t.length, s.length + 80, "the length");
    same(looks(t, 3) - before, points(t) - points(s), "text that goes on");
    same("<" + s + ">", "<" + [...s].join("") + ">", "characters");
}

// copies
function copy(a, b) { return Object.assign({ first: a }, b); }
function over(b) { return { ...b, y: 1 }; }
for (let i = 0; i < N; i++) {
    const src = i % 3 === 0 ? { x: i, y: 2 } : i % 3 === 1 ? { first: i, z: {} } : { q: "s" + i, r: 1, x: 2, y: 3, w: 4 };
    const o = copy(5, src), p = over(src);
    same(Object.keys(o).join(), i % 3 === 0 ? "first,x,y" : i % 3 === 1 ? "first,z" : "first,q,r,x,y,w", "names");
    same(o.first, i % 3 === 1 ? i : 5, "first");
    same(p.y, 1, "y");
    if (i % 3 === 2) same(o.q, "s" + i, "q");
    o.more = i;
    same("more" in src, false, "the source stays");
}
{
    const frozen = Object.freeze({ a: 1 });
    let threw = false;
    try { Object.assign(frozen, { b: 1 }); } catch (e) { threw = e instanceof TypeError; }
    same(threw, true, "a frozen one takes nothing");
    let set = 0;
    const o = Object.assign(Object.create({ set b(v) { set = v; } }), { b: 4 });
    same(set, 4, "a setter above");
    same(Object.keys(o).length, 0, "no property");
}

// BigInt
function low(x) { return BigInt.asUintN(32, x); }
function signed(x) { return BigInt.asIntN(8, x); }
function all(x) { return BigInt.asUintN(64, x); }
for (let i = 0; i < N; i++) {
    const x = BigInt(i) * 0x123456789n - 77n * BigInt(i % 5);
    same(low(x), ((x % 4294967296n) + 4294967296n) % 4294967296n, "32 bits");
    const s = ((x % 256n) + 256n) % 256n;
    same(signed(x), s > 127n ? s - 256n : s, "8 bits");
    same(all(x), x < 0n ? x + 18446744073709551616n : x, "64 bits");
}
same(low(true), 1n, "true");
same(low("7"), 7n, "text");
same(low({ valueOf() { return -1n; } }), 4294967295n, "an object");
{ let threw = false; try { low(1); } catch (e) { threw = e instanceof TypeError; } same(threw, true, "a number"); }
print("ok");
