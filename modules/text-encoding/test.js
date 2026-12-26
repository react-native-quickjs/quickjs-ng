// TextEncoder and TextDecoder: node gives the same results.
function eq(a, b, what) { if (a !== b) throw new Error((what || '') + ': ' + JSON.stringify(a) + ' is not ' + JSON.stringify(b)); }
function throws(kind, f) { try { f(); } catch (e) { eq(e.constructor, kind, String(e)); return; } throw new Error('nothing thrown by ' + f); }
const enc = new TextEncoder(), show = u => Array.from(u, b => b.toString(16).padStart(2, '0')).join(' ');
const dec = (bytes, label, opts, o2) => new TextDecoder(label, opts).decode(new Uint8Array(bytes), o2);

eq(show(enc.encode('aé€😀\ud800b')), '61 c3 a9 e2 82 ac f0 9f 98 80 ef bf bd 62');
eq(enc.encode().length, 0);
const small = new Uint8Array(4), r = enc.encodeInto('é€x', small);
eq(r.read + ',' + r.written, '1,2');
eq(Object.keys(globalThis).includes('TextDecoder'), false);

// every ill-formed start of a character is one U+FFFD
eq(dec([0xe0, 0x80, 0x80]), '\ufffd\ufffd\ufffd');
eq(dec([0xed, 0xa0, 0x80]), '\ufffd\ufffd\ufffd');
eq(dec([0xf0, 0x9f, 0x98]), '\ufffd');
eq(dec([0xf0, 0x80, 0x80, 0x41]), '\ufffd\ufffd\ufffdA');
eq(dec([0xf4, 0x90, 0x80, 0x80]), '\ufffd\ufffd\ufffd\ufffd');
eq(dec([0xc0, 0xaf, 0xf5, 0x41]), '\ufffd\ufffd\ufffdA');
eq(dec([0xe2, 0x82, 0x41]), '\ufffdA');
throws(TypeError, () => dec([0x61, 0xff], 'utf-8', { fatal: true }));

// byte order marks
eq(dec([0xef, 0xbb, 0xbf, 0x61]), 'a');
eq(dec([0xef, 0xbb, 0xbf, 0x61], 'utf-8', { ignoreBOM: true }), '\ufeffa');
eq(dec([0xff, 0xfe, 0x61, 0]), '\ufffd\ufffda\0');
eq(dec([0xff, 0xfe, 0x61, 0], 'utf-16'), 'a');
eq(dec([0xfe, 0xff, 0, 0x61], 'UTF-16BE '), 'a');

// UTF-16
eq(dec([0x3d, 0xd8, 0x00, 0xde], 'utf-16le'), '😀');
eq(dec([0x3d, 0xd8, 0x61, 0x00], 'utf-16le'), '\ufffda');
eq(dec([0x00, 0xde, 0x61], 'utf-16le'), '\ufffd\ufffd');
eq(dec([0x3d, 0xd8, 0x00], 'utf-16le'), '\ufffd');
throws(TypeError, () => dec([0x61], 'utf-16le', { fatal: true }));

// Latin-1
eq(dec([0x80, 0xe9, 0x41], 'latin1'), '€éA');
eq(new TextDecoder('ascii').encoding, 'windows-1252');
eq(new TextDecoder('\tUtf8\n').encoding, 'utf-8');
eq(new TextDecoder('unicode').encoding, 'utf-16le');
throws(RangeError, () => new TextDecoder('nonsense'));

// a stream, cut at every place
for (const [label, bytes, text] of [
  ['utf-8', [0xef, 0xbb, 0xbf, ...enc.encode('aé€😀z')], 'aé€😀z'],
  ['utf-16le', [0xff, 0xfe, 0x61, 0, 0x3d, 0xd8, 0, 0xde, 0x62, 0], 'a😀b'],
]) {
  for (let i = 0; i <= bytes.length; i++) for (let j = i; j <= bytes.length; j++) {
    const d = new TextDecoder(label);
    for (let again = 0; again < 2; again++)
      eq(d.decode(new Uint8Array(bytes.slice(0, i)), { stream: true }) + d.decode(new Uint8Array(bytes.slice(i, j)), { stream: true }) +
         d.decode(new Uint8Array(bytes.slice(j))), text, label + ' ' + i + ' ' + j);
  }
}
const d = new TextDecoder();
eq(d.decode(new Uint8Array([0xe2, 0x82]), { stream: true }) + d.decode(), '\ufffd');
eq(d.decode(new Uint8Array([0x61, 0x62, 0x63]).subarray(1).buffer), 'abc');
eq(d.decode(new Uint8Array([0x61, 0x62, 0x63]).subarray(1)), 'bc');
throws(TypeError, () => d.decode(5));
throws(TypeError, () => TextDecoder.prototype.decode.call({}, new Uint8Array(1)));
class Mine extends TextDecoder {}
eq(new Mine() instanceof Mine, true);
