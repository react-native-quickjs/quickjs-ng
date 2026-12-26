/* A string that is spread gives its characters, also when the iterator of strings was changed before or in between. */
function same(a, b) { if (JSON.stringify(a) !== JSON.stringify(b)) throw new Error(JSON.stringify(a) + ' is not ' + JSON.stringify(b)); }
const f = s => [0, ...s, 1];
for (let i = 0; i < 300; i++) same(f('ab\u{1F600}c'), [0, 'a', 'b', '\u{1F600}', 'c', 1]);
same(f('\ud83d'), [0, '\ud83d', 1]);
same(f(''), [0, 1]);
const proto = Object.getPrototypeOf(''[Symbol.iterator]()), next = proto.next;
proto.next = function () { const r = next.call(this); if (!r.done) r.value += '!'; return r; };
same(f('ab'), [0, 'a!', 'b!', 1]);
proto.next = next;
same(f('ab'), [0, 'a', 'b', 1]);
const iter = String.prototype[Symbol.iterator];
String.prototype[Symbol.iterator] = function* () { yield 7; };
same(f('ab'), [0, 7, 1]);
String.prototype[Symbol.iterator] = iter;
same(f('ab'), [0, 'a', 'b', 1]);
