var TRAIN = false, ROUNDS = 400;
// Reflect.apply calls the function from the engine, so it runs as itself and is not part of its caller
function rounds(s, n) { let r = s; for (let i = 0; i < n; i++) { r = s * s + s; r = s * s - s; r = s + s * s; r = s - s * s; } return r; }
function run(s, n) { return Reflect.apply(rounds, null, [s, n]); }
var out = [], h = 0;
for (var k = 0; k < 400; k++) h = (h + run(k, 20) + run(k + 0.5, 3)) % 1000003;
out.push('train ' + h);
if (!TRAIN) {
  var big = 3n ** 4000n;
  out.push(run(big, ROUNDS) === big - big * big, run(7n, 5), run(0, 1), Object.is(run(-0, 1), 0), run('6', 2), run({ valueOf: function () { return 5; } }, 1));
  try { run({ valueOf: function () { return this.n = this.n ? 1 : 1n; } }, 1); } catch (e) { out.push(e.name + ' ' + e.message); }
}
globalThis.result = out.join('\n');
