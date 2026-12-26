// Names a text does not have are remembered as such until a prototype gets one.
function fail(what, got, want) { throw new Error(what + ": " + String(got) + " and not " + String(want)); }
function kind(x) { return x.$$kind; }
function run(n, want) {
    for (let i = 0; i < n; i++) {
        const got = kind(i & 1 ? "text" : { $$kind: i });
        if (got !== (i & 1 ? want : i)) fail("turn " + i, got, want);
    }
}
run(3000, undefined);
Object.prototype.$$kind = 7;
run(3000, 7);
delete Object.prototype.$$kind;
run(3000, undefined);
String.prototype.$$kind = "own";
run(3000, "own");
delete String.prototype.$$kind;
run(3000, undefined);
Object.defineProperty(Object.prototype, "$$kind", { get() { "use strict"; return typeof this; }, configurable: true });
run(3000, "string");
delete Object.prototype.$$kind;
run(3000, undefined);
const between = { __proto__: Object.prototype, $$kind: "between" };
Object.setPrototypeOf(String.prototype, between);
run(3000, "between");
Object.setPrototypeOf(String.prototype, null);
run(3000, undefined);
Object.setPrototypeOf(String.prototype, Object.prototype);
Object.prototype.$$kind = 8;
run(3000, 8);
