// A function calls methods of objects it makes itself, through a maker that is built into it: the methods' functions exist only once the maker
// has run by itself, which a run with saved code may never see. An exit inside such a method has to find it. It runs once, as the code is placed
// before its first run.
const log = typeof print === "function" ? print : console.log;
function run() {
    function mk(n) { var c = n; return { inc: function (d = 10) { c = c + d; return c; }, get: () => c }; }
    var a = mk(false), b = mk(10);
    for (var i = 0; i < 9; i++) { a.inc(i); if (i % 3 == 0) b.inc(); }
    log(a.get(), b.get());
}
run();
