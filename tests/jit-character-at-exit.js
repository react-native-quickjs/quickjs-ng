// The text of one character that is only compared is not made in compiled code; when the code is left, the interpreter finds it in its variable.
function check(a, b, what) {
    if (a !== b)
        throw Error(what + ": " + String(a) + " instead of " + String(b));
}

function ext(path, add) {
    let start = -1, end = -1, seen = "";
    for (let i = path.length - 1; i >= 0; --i) {
        const c = path[i];
        if (c === "/")
            break;
        if (end === -1)
            end = i + add;                  // leaves the code when `add` is no small number
        if (c === ".") {
            start = i;
            seen = c;                       // here it is needed
        }
    }
    return start + "," + end + "," + seen;
}
for (let i = 0; i < 20000; i++)
    check(ext("/a/b/file.txt", 1), "9,13,.", "a path");
check(ext("/a/b/file.txt", 2147483647), "9,2147483659,.", "a sum that is no int");
check(ext("/a/b/file.txt", 0.5), "9,12.5,.", "a fraction");
check(ext("/a/b/file.txt", "x"), "9,12x,.", "a text");

// the variable is used after the code was left at that place, for characters of one and of two bytes, and for half a pair
function find(s, what, n) {
    let last = "none", sum = 0;
    for (let i = 0; i < s.length; i++) {
        const c = s[i];
        if (c === what)
            return "found " + c;
        sum = sum + n | 0;
        sum = sum + n;
        if (sum > 1e9) {
            last = c;
            return "left at " + last + last.length + last.charCodeAt(0) + c;
        }
    }
    return last;
}
for (let i = 0; i < 20000; i++)
    check(find("abcdef", "x", 1), "none", "nothing found");
check(find("abc", "x", 2e9), "left at a197a", "one byte");
check(find("\u0416bc", "x", 2e9), "left at \u041611046\u0416", "two bytes");
check(find("\u{1f600}", "x", 2e9), "left at \ud83d155357\ud83d", "half a pair");
check(find("abc", "b", 1), "found b", "found");

// by charAt, in a function that is built into another one
const at = (s, i, n) => { const c = s.charAt(i); if (c === "-") return -1; const k = n + 1; return c === "+" ? k : k + 1; };
function signs(s, n) {
    let r = 0;
    for (let i = 0; i < s.length; i++)
        r += at(s, i, n);
    return r;
}
for (let i = 0; i < 20000; i++)
    check(signs("+-x", 1), 4, "signs");
check(signs("+-x", 2147483647), 4294967296, "beyond an int");
check(signs("+-x", "1"), "0" + "11" + "-1" + "111", "texts");

// two characters at a time, one of them written to a variable that a closure has
function pairs(s, n) {
    let kept = "";
    const get = () => kept;
    for (let i = 0; i + 1 < s.length; i += 2) {
        const a = s[i], b = s[i + 1];
        if (a === "=" && b === "=")
            continue;
        n = n + 1;
        if (a === "!") {
            kept = b;
            break;
        }
    }
    return get() + n;
}
for (let i = 0; i < 20000; i++)
    check(pairs("==ab!c", 0), "c2", "pairs");
check(pairs("==ab!c", 2147483646), "c2147483648", "pairs beyond an int");
