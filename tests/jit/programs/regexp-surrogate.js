var hi = '\ud83c', lo = '\udca1', A = '\u{1f0a1}', K = '\u{1f0ae}', S = '\u{1f0b1}', D = '\u{1f0c5}', G = '\u{10428}', H = '\u{10400}';
var subj = ['', A, A + A, A + K + S + D, hi, lo, hi + A, A + lo, lo + hi, hi + hi + lo, A + hi, 'x' + A + 'x', A + S + A + S, K + K + K + K + K, 'abc' + A, '\u0100abc', 'a\u0100' + A + 'b\n' + S,
  G + H, H + G + G, '\u017f\u212a sK', 'zz' + D + D + D + 'q', A + A + K + K + S, '\uffff' + A, '\ue000\udfff', hi + 'a' + lo, 'ab' + G + 'ab' + H, '\u0100' + 'foobar', '12' + A + '34\u0100',
  'aaaab', 'aaab aab ab', 'aaaaaaab\u0100', 'xaAaAab', A + A + A + A + A, A + A + A + 'a', S + A + A + A + S, 'aabaabaab', K + A + K + A + A + A + A + K, 'a1b22c333d4444e55555', hi + hi + lo + hi + lo + lo, '\u0100\u0100\u0100a\u0100\u0100'];
var pats = [/[\u{1f0a1}-\u{1f0ae}]{2}|[\u{1f0b1}-\u{1f0be}]{2}|(\u{1f0c5})/u, /(?:[\u{1f0a1}\u{1f0b1}]{2,4})|(?:[\u{1f0ae}\u{1f0c5}]{2,4})/u, /([\u{1f0a1}\u{1f0b1}][\u{1f0ae}\u{1f0be}])|[\u{1f0ae}][\u{1f0b1}]/u,
  /^.$/u, /^..$/u, /.+$/u, /.*?\u{1f0b1}/su, /[^\u{1f0a1}]+/u, /\udca1/u, /\ud83c/u, /[\ud83c\udca1]/u, /(.)\1/u, /(\u{10428})\1/iu, /[\u{10400}-\u{10410}]+/iu, /\u{10428}b?|a/iu,
  /(?<=\u{1f0a1})./u, /(?<!\u{1f0a1})\u{1f0ae}/u, /(?<=(.)).$/u, /(?=\u{1f0c5})../u, /\bab|\Bb/u, /\w+/iu, /[^]\n?/u, /\s|\S$/u, /a|b|\u{1f0a1}x|\uffff/u, /(?:a|(?:b|\u{1f0c5}))*q/u,
  /(?:|\u{1f0a1})\u{1f0a1}/u, /[\uff00-\uffff]./u, /(\u{1f0a1}*)(\u{1f0ae}*)\u{1f0b1}?$/u, /foo|bar|[0-9]+/u, /[^a-z]b|a[^b]/u, /\p{Lu}|\p{So}{2}/u, /[\u{1f0a1}--\u{1f0ae}]|c/v,
  /foo|bar|\d+/, /[^a-z]b|a[^b]/, /(?:a|b)*c|x./, /(?:foo|(b)ar|z)+?q?/, /\ud83c|\udca1b/,
  /a{3}/, /a{2,4}a/, /a{2,4}ab/, /(a{1,3})(a{2,3})b/, /(?:ab|a{2,3}b|b)a/, /a{2}b|a{1,2}$|b{1,2}/, /(?:a{1,2}b){2}/, /((a{2})b){2,3}/, /a{2,3}?b/, /(?=a{2,3}b)a/, /(?!a{2,3}b)a./, /(?<=a{2})b/, /[ab]{2,5}b\b/i,
  /(\d{1,3})(\d{2})(?!\d)/, /[^a]{1,2}a/, /.{2,3}b/, /\u0100{1,2}\u0100/, /(?:\w{2,3}|\d)+e/, /(a{2,3}|b)*?b/, /\s{1,2}|a{4,6}b/,
  /\u{1f0a1}{3}/u, /\u{1f0a1}{1,4}\u{1f0a1}/u, /([\u{1f0a1}-\u{1f0ae}]{5})|([\u{1f0b1}-\u{1f0be}]{2,5})/u, /(?:[\u{1f0a1}\u{1f0b1}]{2,4})[\u{1f0a1}\u{1f0ae}]/u, /[\ud83c\u{1f0a1}]{1,3}\udca1?/u, /.{2,4}./su, /[\u{10400}-\u{10410}a]{1,3}a?b/iu,
  /ab|a|b{2}c/, /(?:ab|a)c|aab|b$/, /(?:aa|b)(?:ab|\s)|a{3}b|22/, /ab(?=a)|aab|b\b/, /aaaaaaaaaab|aaab|b/, /(a)b|(b)a|(aa)/, /1b|22c|333d|4{4}e|5{5}/, /\u0100a|a\u0100|\u0100{3}/, /ab?|ba/, /(?:a|b){2}b|(?:b|a)a/,
  /\u{1f0a1}\u{1f0a1}\u{1f0b1}|\u{1f0ae}\u{1f0ae}|\u{1f0b1}/u, /(?:\u{1f0ae}|\u{1f0b1})\u{1f0a1}{2}|\u{1f0a1}{4}/u, /\ud83c\u{1f0a1}|\udca1\ud83c|\udca1\udca1/u, /\u{1f0a1}a|\u{1f0c5}q|\u{1f0a1}x/u,
  /(?<=\u{1f0a1}{2})./u, /(?=(\u{1f0a1}{1,3}))\u{1f0a1}{2}/u, /(?:\u{1f0a1}{2}|\u{1f0b1}|\u{1f0ae}\u{1f0a1}){2,3}$/u];
var out = [], rounds = 60;
for (var r = 0; r < rounds; r++)
  for (var p = 0; p < pats.length; p++)
    for (var i = 0; i < subj.length; i++) {
      var m = pats[p].exec(subj[i]), w = r % 8;
      if (r < rounds - 1) continue;
      out.push(p + ':' + i + ':' + (m ? m.index + ',' + JSON.stringify(m) : '-') + ' ' + JSON.stringify(subj[i].replace(new RegExp(pats[p].source, pats[p].flags + 'g'), '<$&>')));
      var y = new RegExp(pats[p].source, pats[p].flags + 'y'); for (var k = 0; k <= subj[i].length; k++) { y.lastIndex = k; m = y.exec(subj[i]); out.push(m ? m[0].length + '@' + m.index : '-'); }
    }
globalThis.result = out.join('\n');
