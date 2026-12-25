// Texts of numbers and parts of strings that are asked for again: the same every time, and nobody's change is seen by another.
const out = typeof print === "function" ? print : console.log;
function check(a, b, w) { if (a !== b) throw Error(w + ": " + String(a) + " instead of " + String(b)); }
const nums = [0, -0, 1, -1, 255, 1023, 1024, 65536, 123456789, 2147483647, -2147483648, 4294967295, 0.1, -0.5, 1e21, 1e-7, 5e-324, 1.7976931348623157e308, NaN, Infinity, -Infinity, 3.14159, 1 / 3];
const want = ["0", "0", "1", "-1", "255", "1023", "1024", "65536", "123456789", "2147483647", "-2147483648", "4294967295", "0.1", "-0.5", "1e+21", "1e-7", "5e-324", "1.7976931348623157e+308", "NaN", "Infinity", "-Infinity", "3.14159", "0.3333333333333333"];
const paths = ["/usr/lib/node/bin", "a,b,,c,", "no separator", "//", "é/ü/日本/x", ",,"]; const parts = paths.map(p => p.split("/").length);
let n = 0;
for (let r = 0; r < 20000; r++) {
    const i = r % nums.length, s = nums[i].toString();
    check(s, want[i], "toString"); check(String(nums[i]), want[i], "String"); check(nums[i] + "", want[i], "plus"); check((nums[i] + "x").length, want[i].length + 1, "plus x");
    let t = r.toString(); t += "!"; t += "?"; check(t, r + "!?", "append"); check(r.toString(), "" + r, "kept"); check((r / 8).toString(), String(r / 8), "eighths"); check(r.toString(16), parseInt(r, 10).toString(16), "radix");
    const p = paths[r % paths.length], a = p.split("/"); check(a.length, parts[r % paths.length], "parts"); check(a.join("/"), p, "joined");
    a[0] = "changed"; a.push(r); check(p.split("/").join("/"), p, "not changed"); check(p.split("/", 1).length, 1, "limit"); check(p.split("").length, p.length, "characters");
    check(p.startsWith(p.slice(0, 3)), true, "starts"); check(p.endsWith(p.slice(-2)), true, "ends"); check(p.startsWith("zz"), false, "starts not"); check("ab".startsWith("abc"), false, "longer"); check(p.includes(p[1]), true, "includes"); check("abc".startsWith("b", 1), true, "from"); check("日本".startsWith("日"), true, "wide");
    const o = {}; o[(r + 5000).toString()] = r; check(o[r + 5000], r, "key"); const fresh = "k" + r + "/v" + r; check(fresh.split("/")[1], "v" + r, "fresh"); check(fresh.split("/")[0], "k" + r, "fresh 2"); n += fresh.split("/").length;
}
check(n, 40000, "count"); check("a/".repeat(200).split("/").length, 201, "many"); check("x".repeat(5000).split("x").length, 5001, "long");
let threw = 0; try { "a".startsWith(/a/); } catch (e) { threw = 1; } check(threw, 1, "regexp"); check("a1b2".split(/\d/).length, 3, "split by regexp"); check("a".split().length, 1, "undefined");
out("ok");
