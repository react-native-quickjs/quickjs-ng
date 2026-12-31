// Large strings are replaced while garbage in cycles makes searches begin: the memory of the process stays below a few times what lives, however long the program runs.
// gc-run tests/gc/large-replaced.js ROUNDS TIMES: TIMES: how many times as much is allowed with a sanitizer
const rounds = +scriptArgs[1], blocks = 60, slots = 90000, big = [], live = [], MB = 1048576;
const most = () => { const s = std.loadFile("/proc/self/status"); return s === null ? 0 : +/VmHWM:\s*(\d+)/.exec(s)[1] / 1024; };     // 0: this system does not say
for (let i = 0; i < blocks; i++) big.push("x".repeat(2000000 + i));
for (let i = 0; i < slots; i++) { const x = { i }; x.me = { x }; live.push(x); }
let at = 0, n = 0;
for (let t = 0; t < rounds; t++) for (let i = 0; i < blocks; i++) {
    for (let k = 0; k < 3000; k++) { const x = { k }; x.me = { x }; live[at] = x; if (++at === slots) at = 0; }
    big[i] = "y".repeat(2000000 + i); n += big[i].length;
}
const used = most(); std.gc(); const alive = dom.heap() / MB;
if (n !== rounds * (blocks * 2000000 + blocks * (blocks - 1) / 2) || live.length !== slots) throw Error("wrong " + n);
if (used > (alive * 3 + 80) * (+scriptArgs[2] || 1)) throw Error("in use " + used.toFixed(0) + " MB at most, alive " + alive.toFixed(0));
print("ok, in use " + used.toFixed(0) + " MB at most, alive " + alive.toFixed(0));
