// Reads by name of objects of many shapes, which compiled code looks up in the table the engine keeps: own values, inherited ones, getters and names
// that are not there, also after the objects or their prototypes changed.
function Base() {}
Base.prototype.up = "up";
Object.defineProperty(Base.prototype, "got", { get() { return this.a + 1; }, configurable: true });

const all = [];
for (let i = 0; i < 40; i++) {
    const o = i % 3 === 0 ? {} : new Base();
    for (let k = 0; k < i % 13; k++)
        o["f" + i + "_" + k] = k;
    if (i % 4 !== 1)
        o.a = i;
    if (i % 5 === 2)
        o.up = -i;
    all.push(o);
}
all.push([1, 2], new Uint8Array(3), function named() {}, new Proxy({ a: 7 }, {}));

function read(o) { return [o.a, o.up, o.none, o.got].map(String).join(); }
function sum(list, n) {
    let t = 0;
    for (let i = 0; i < n; i++) {
        const o = list[i % list.length];
        const a = o.a, u = o.up, z = o.none;
        t += (a === undefined ? 1 : a) + (u === undefined ? 2 : u.length || u) + (z === undefined ? 3 : z);
    }
    return t;
}
function show() { print(all.map(read).join(" "), sum(all, 5000)); }

for (let i = 0; i < 300; i++)
    all.map(read);
show();
Base.prototype.none = 10;               // an absent name is there now
show();
Base.prototype.up = "other";
show();
delete Base.prototype.none;
show();
Object.prototype.a = 5;
show();
delete Object.prototype.a;
all[1].a = 1000;                        // one object gets it
all[8].none = 4;
show();
Object.setPrototypeOf(all[2], { up: "elsewhere", got: 3 });
show();
Object.defineProperty(Base.prototype, "got", { value: "plain" });
show();
