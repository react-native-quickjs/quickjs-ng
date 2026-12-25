var subjects = ["abc", "xabcx", "a.c", "abd", "12345", "12a45", "", "ab", "cab", "aaa", "ac", "abcabc"];
var pats = [
  /abc/y, /a.c/y, /^abc$/y, /^\d\d\d\d\d$/y, /[ab]c/y, /^$/y,   // sticky: no scan prefix, no split, no run
  /abc/, /a|b/y, /^\d+$/y, /(?:ab)*c/y, /a{2,3}/y, /(a)(b)?c/y     // the scan prefix, an alternation, a greedy run, a counted loop, a group
];
var out = [];
for (var rep = 0; rep < 2000; rep++)
  for (var p = 0; p < pats.length; p++)
    for (var i = 0; i < subjects.length; i++) {
      pats[p].lastIndex = 0; var m = pats[p].exec(subjects[i]);
      if (rep == 1999) out.push(p + ":" + i + ":" + (m ? m.index + "," + m[0] : "-"));
    }
print(out.join(" "));
