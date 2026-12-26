// The programs of texts given to eval more than once are kept, a few hundred places for all texts. A text that comes to the place of a shorter one
// is not compared with more than that one has: under ASan this read past the shorter text.
let sum = 0, want = 0;
for (let i = 0; i < 4000; i++) {
    const text = (i % 3 ? "" : "/*\u4e2d*/") + " ".repeat(i * 7 % 90) + i;
    for (let k = 0; k < 4; k++) {
        sum += eval(text) + new Function("return " + text)();
        want += 2 * i;
    }
}
if (sum !== want)
    throw new Error("eval-kept-lengths: " + sum + " instead of " + want);
