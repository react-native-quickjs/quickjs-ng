/* `replaceAll` of a text with few and with many places gives what splitting and joining it gives, also around the sizes of a vector and for
   characters above 127. */
function check(text, what, by) {
    const got = text.replaceAll(what, by), want = text.split(what).join(by);
    if (got !== want || got.length !== want.length)
        throw new Error("replaceAll(" + JSON.stringify(what) + ", " + JSON.stringify(by) + ") of " + text.length + " characters is wrong");
}

for (const n of [0, 1, 2, 15, 16, 17, 31, 32, 33, 63, 64, 65, 66, 255, 256, 257, 1023, 1025, 5000]) {
    for (const unit of ["a", "ab", "xxa", "a,b,", "\xe9a", "abcdefghijklmnop", "\u4e2da"]) {
        const text = unit.repeat(n);
        for (const what of ["a", "ab", "aa", "\xe9", "z", unit])
            for (const by of ["", "-", "\xff", "a", "long text", "\u4e2d"])
                check(text, what, by);
    }
}
/* enough places that no list of them is kept */
{
    const text = "ab".repeat(1100000), got = text.replaceAll("a", "cd");
    if (got.length !== 3300000 || got.slice(0, 6) !== "cdbcdb" || got.slice(-3) !== "cdb" || got.includes("a"))
        throw new Error("replaceAll of a million places is wrong");
}
if ("a.a".replaceAll("a", "$&$&") !== "aa.aa" || "aaa".replace("a", "b") !== "baa")
    throw new Error("replace is wrong");
