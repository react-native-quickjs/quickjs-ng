var TRAIN = true; 
class Deck {
  static rank(card) { let r = card.codePointAt(0) & 0xf; if (r == 1) r = 15; return r; }
  static at(s, i) { return s.codePointAt(i); }
}
function order(cards) { return cards.slice().sort((a, b) => Deck.rank(b) - Deck.rank(a)); }
function total(s, n) { let h = 0; for (let i = 0; i < n; i++) h = (h * 31 + (Deck.at(s, i) | 0)) | 0; return h; }
var cards = ['\u{1f0a1}', '\u{1f0b7}', '\u{1f0ce}', '\u{1f0d5}', '\u{1f0a9}', 'q', '\u0107'], out = [], h = 0;
for (var r = 0; r < 600; r++) { h = (h * 7 + order(cards).join('').length + total(cards.join('') + r, 14)) | 0; cards.push(cards.shift()); }
out.push('train ' + h, order(cards).join());
if (!TRAIN) {
  out.push(total('\ud83c\ud83c\udca1\udca1\u0100', 9), total('', 3), total('latin \xe9', 9), [0, 1, 2, 3, 4, -1, 1.5, '1', undefined, NaN].map(function (i) { return String(Deck.at('\ud83c\ud83c\udca1\udca1', i)); }).join());
  out.push(Deck.at({ codePointAt: function (i) { return 'own ' + i; } }, 4), Deck.rank({ codePointAt: function () { return 33; } }), Deck.at(new String('box'), 1));
  try { Deck.rank(null); } catch (e) { out.push(e.name + ' ' + e.message); }
  try { Deck.rank(5); } catch (e) { out.push(e.name + ' ' + e.message); }
  var old = String.prototype.codePointAt; String.prototype.codePointAt = function (i) { return old.call(this, i) + 1; };
  out.push(order(cards).join(), total('abc', 4)); String.prototype.codePointAt = old; out.push(order(cards).join(), total('abc', 4));
  Object.defineProperty(String.prototype, 'codePointAt', { get: function () { return function () { return 3; }; }, configurable: true });
  out.push(Deck.rank('x'), total('abc', 4)); delete String.prototype.codePointAt; try { Deck.rank('x'); } catch (e) { out.push(e.name); }
}
globalThis.result = out.join('\n');
