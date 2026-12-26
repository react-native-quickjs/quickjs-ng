// %OptimizeFunctionOnNextCall has to compile, or the tests say nothing: prints the states before, while watched and after.
function f(a, b) { return a.x + b; }
const s = [$sh.hot(f, 0)];
%PrepareFunctionForOptimization(f);
f({ x: 1 }, 2); f({ x: 1 }, 2);
s.push($sh.hot(f, 0));
%OptimizeFunctionOnNextCall(f);
s.push($sh.hot(f, 0), f({ x: 1 }, 2), f({ x: "a" }, 2));
print(s.join());
