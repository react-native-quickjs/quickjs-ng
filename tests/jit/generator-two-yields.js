/* A function whose `yield`s get what they are resumed with in different registers: a frame that is parked at one of them keeps nothing of what
   the code in front of it had in those registers. */
function* tokens(list) {
    const last = { tag: "none" }, stack = [{ tag: "js" }];
    let mode = stack[0], k = 0, seen = "";
    for (let i = 0; i < list.length; i++) {
        const x = list[i];
        mode = stack[stack.length - 1];
        switch (mode.tag) {
        case "js":
            if (x % 7 === 3) { stack.push({ tag: "tpl", depth: i }); last.tag = "open"; yield { type: "open", value: String(i), closed: true }; continue; }
            if (x % 5 === 1) { seen += (yield { type: "num", value: x, last: last.tag }) ?? ""; k += [k, (yield x), { v: yield i }].length; last.tag = "num" + (i & 3); continue; }
            last.tag = "id"; yield { type: "id", value: last.tag + i };
            continue;
        case "tpl":
            if (x % 3 === 0) { stack.pop(); last.tag = "close"; yield { type: "close", value: mode.depth }; continue; }
            yield [mode.tag, last.tag, i].join("/");
            continue;
        }
    }
    return seen + k;
}
const list = Array.from({ length: 700 }, (_, i) => i * 31 % 101);
function run(send) { const it = tokens(list); let h = 0, n = 0, r = it.next(); while (!r.done) { for (const c of typeof r.value === "object" ? r.value.type + r.value.value : String(r.value)) h = Math.imul(h, 31) + c.charCodeAt(0) | 0; r = it.next(send ? "s" + n % 10 : undefined); n++; } return h + " " + n + " " + r.value.length; }
const a = run(false), b = run(true);
for (let i = 0; i < 60; i++) if (run(false) !== a || run(true) !== b) throw Error("round " + i);
let left = 0; for (let i = 0; i < 200; i++) { const it = tokens(list); for (let k = 0; k < i; k++) it.next({ k }); if (i % 3 === 0) it.return(); left += it.next().done; }
