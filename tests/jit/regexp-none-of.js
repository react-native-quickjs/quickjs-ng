// a pattern whose first character is one of a set, against texts of every length around a vector, with the character at each place and nowhere
function assert(a, b) { if (a !== b) throw Error("got " + String(a) + ", expected " + String(b)); }
var esc = /["'&<>]/, dig = /\d+x/, hi = /[\x80-\xff]/, neg = /[^a-z]/, two = /[&<]b/;
function at(re, s) { var m = re.exec(s); return m === null ? -1 : m.index; }
for (var r = 0; r < 40; r++)
    for (var n = 0; n < 70; n++) {
        var s = "abcdefghij".repeat(7).slice(0, n);
        assert(at(esc, s), -1); assert(esc.test(s), false); assert(at(dig, s), -1); assert(at(hi, s), -1); assert(at(neg, s), -1);
        for (var k = r % 7; k < n; k += 7) {
            var h = s.slice(0, k), t = s.slice(k + 1);
            assert(at(esc, h + "<" + t), k); assert(esc.test(h + "&" + t), true); assert(at(hi, h + "\xe9" + t), k); assert(at(neg, h + "\0" + t), k); assert(at(dig, h + "7" + t), -1);
            assert(at(dig, h + "7x" + t), k); assert(at(two, h + "&" + t), t[0] === "b" ? k : -1);
        }
    }
esc.exec = function () { return { index: 99 }; }; assert(esc.test("abc"), true); delete esc.exec; assert(esc.test("abc"), false);
esc.lastIndex = 5; assert(at(esc, "a<b"), 1); assert(esc.lastIndex, 5); assert(at(esc, "\u4e2d<"), 1); assert(at(esc, "\u4e2d"), -1);
