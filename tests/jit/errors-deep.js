// An error at every level of a deep recursion costs what the few lines of its stack cost, not a walk over all calls below it.
let n = 0;
function f() {
    try { missing(); } catch (e) { n += e.stack.split("\n").length > 5; }
    try { f(); } catch (e) { }
    try { missing(); } catch (e) { n++; }
}
for (let i = 0; i < 3; i++) f();
print(n > 3000);
