/* Each new takes one list of arguments, the nearest one to its right that is free. */
import { assert, assertThrows } from "./assert.js";

const log = [];
function A(a) {
    log.push(["A", new.target === A, a]);
    return function B(b) {
        log.push(["B", new.target !== undefined, b]);
        this.b = b;
        this.C = function (c) { log.push(["C", new.target !== undefined, c]); return { c }; };
    };
}
const run = (s) => {
    log.length = 0;
    const r = (0, eval)("(A) => " + s)(A);
    return JSON.stringify([r, log]);
};

assert(run("new new A(1)(2)"), '[{"b":2},[["A",true,1],["B",true,2]]]');
assert(run("new new A(...[1])(...[2])"), '[{"b":2},[["A",true,1],["B",true,2]]]');
assert(run("new (new A(1))"), '[{"b":[undefined][0]},[["A",true,1],["B",true,null]]]'.replace('"b":[undefined][0]', ""));
assert(run("new new A(1)"), run("new (new A(1))"));
assert(run("new new new A(1)(2).C(3)"), '[{"c":3},[["A",true,1],["B",true,2],["C",true,3]]]');
assert(run("new new A(1)(2).C(3)"), '[{"c":3},[["A",true,1],["B",true,2],["C",false,3]]]');
assert(run("new new A(1)(2)?.b"), '[2,[["A",true,1],["B",true,2]]]');
assert(run("typeof new (class { constructor() { return () => 7; } })()()"), '["number",[]]');
assertThrows(SyntaxError, () => new Function("new new a()?.b"));
assertThrows(TypeError, () => (0, eval)("new new (class {})()()"));
