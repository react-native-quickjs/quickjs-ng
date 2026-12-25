// An array whose length was raised has fewer elements than its length says. Loops, calls and copies made from it go by the length.
function each(a) { let n = 0, u = 0; for (const e of a) { n++; if (e === undefined) u++; } return n + ":" + u; }
function grown(a) { let n = 0; for (const e of a) { n++; if (n === 1) { a.length = 0; a.length = 4; } } return n; }
function last(a) { return a.pop(); }
function spread(a) { return [...a].length; }
function args() { return arguments.length; }
function app(a) { return args.apply(null, a) + args(...a); }
function push(a) { a.push(7); return a.length + ":" + a[a.length - 1]; }
function walk(a) { let s = 0; for (let i = 0; i < a.length; i++) s += a[i] === undefined ? 100 : a[i]; return s; }
function parts(a) { const [x, y, z] = a; return x + "," + y + "," + z; }
function make(k) { const a = [1, 2]; if (k) a.length = 5; return a; }
function empty(k) { const a = []; a.length = k; return a; }
for (let i = 0; i < 4000; i++) {
  const k = i > 2000 && i % 3 === 0;
  const r = [each(make(k)), grown([1, 2]), String(last(make(k))), spread(make(k)), app(make(k)), push(make(k)), walk(make(k)), parts(make(k)),
             make(k).map(x => x + 1).length, make(k).slice().length, make(k).concat([1]).length, make(k).indexOf(undefined), each(empty(k ? 3 : 0)), make(k).join("-")].join(" ");
  if (i % 500 === 0 || i === 2001 || i === 3999 || i === 2004) print(i, r);
}
