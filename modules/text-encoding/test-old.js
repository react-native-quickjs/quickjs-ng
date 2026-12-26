// The encodings that need ICU's tables. What is expected here is what WHATWG's tables say; Node agrees with every line.
var failures = 0;
function same(what, got, want) {
  if (got !== want) {
    failures++;
    console.log('FAIL ' + what + ': ' + JSON.stringify(got) + ' instead of ' + JSON.stringify(want));
  }
}
function decode(label, bytes, options) {
  return new TextDecoder(label, options).decode(new Uint8Array(bytes));
}

same('shift_jis', decode('shift_jis', [0x93, 0xfa, 0x96, 0x7b, 0xb1, 0x41]), '日本ｱA');
same('sjis is a name of it', new TextDecoder('sjis').encoding, 'shift_jis');
same('euc-jp', decode('euc-jp', [0xc6, 0xfc, 0xcb, 0xdc, 0x8e, 0xb1]), '日本ｱ');
same('euc-kr', decode('euc-kr', [0xc7, 0xd1, 0xb1, 0xdb]), '한글');
same('gbk', decode('gbk', [0xd6, 0xd0, 0xce, 0xc4]), '中文');
same('gb18030', decode('gb18030', [0xd6, 0xd0, 0x95, 0x32, 0x82, 0x36]), '中𠀀');
same('big5', decode('big5', [0xa4, 0xa4, 0xa4, 0xe5]), '中文');
same('koi8-r', decode('koi8-r', [0xf0, 0xd2, 0xc9, 0xd7, 0xc5, 0xd4]), 'Привет');
same('windows-1251', decode('windows-1251', [0xcf, 0xf0, 0xe8, 0xe2, 0xe5, 0xf2]), 'Привет');
same('iso-8859-2', decode('iso-8859-2', [0xb1, 0xe6, 0xea, 0xb3]), 'ąćęł');
same('iso-8859-7', decode('iso-8859-7', [0xc1, 0xe8, 0xde]), 'Αθή');

// A character that comes in two pieces.
var d = new TextDecoder('shift_jis');
same('first half', d.decode(new Uint8Array([0x93]), { stream: true }), '');
same('second half', d.decode(new Uint8Array([0xfa]), { stream: true }), '日');
same('the end', d.decode(), '');
same('a half at the end', decode('shift_jis', [0x41, 0x93]), 'A\ufffd');

var threw = false;
try {
  decode('euc-kr', [0xc7], { fatal: true });
} catch (e) {
  threw = e instanceof TypeError;
}
same('fatal', threw, true);

if (failures !== 0) throw new Error(failures + ' failures');
console.log('ok');
