// The text of a symbol equals a string with the same characters, and that of another symbol.
const print = globalThis.print ?? console.log;
const names = ["abc", "x\u0100", "k1", "description", "length"];
function eq(a, b) { return a === b; }
function ne(a, b) { return a !== b; }
function loose(a, b) { return a == b; }
function way(a, b) { switch (a) { case b: return true; } return false; }
function pick(a, b) { return a === b ? 1 : 2; }
const bad = {};
for (let i = 0; i < 5000; i++) {
  const n = names[i % 5], o = names[(i + 1) % 5], d = Symbol(n).description, g = Symbol.for(n).description, e = Symbol(n).description;
  const c = { eq: eq(d, n), ne: !ne(d, n), loose: loose(d, n), way: way(d, n), global: eq(g, n), two: eq(d, g), both: eq(d, e), back: eq(n, d), pick: pick(d, n) === 1, pick2: pick(o, d) === 2,
              key: ({ [n]: 1 })[d] === 1, map: new Map([[n, 1]]).get(d) === 1, inc: names.includes(d), at: names.indexOf(d) === i % 5, other: !eq(d, o), names: !eq(n, o) && eq(n, names[i % 5]) };
  for (const k in c) if (!c[k]) bad[k] = (bad[k] | 0) + 1;
}
print("wrong: " + JSON.stringify(bad));
