import { assert, assertThrows } from "./assert.js";

class A {
    #x;
    static chain(o) { return #x in o in { true: 1 }; }
    static twice(o) { return #x in o in {} in { false: 1 }; }
    static less(o) { return #x in o < 2; }
    static equal(o) { return #x in o === true; }
    static logic(o) { return #x in o && #x in o; }
}
assert(A.chain(new A()), true);
assert(A.chain({}), false);
assert(A.twice(new A()), true);
assert(A.less(new A()), true);
assert(A.equal(new A()), true);
assert(A.logic({}), false);
for (const text of ["1 + #x in o", "#x in #x in o", "#x + 1", "#x", "(#x) in o"])
    assertThrows(SyntaxError, () => (0, eval)(`class B { #x; m(o) { return ${text}; } }`));

const seen = [];
class C {
    static #before() {}
    #method() {}
    get #accessor() { return 1; }
    static [seen.push(#before in {}, #method in {}, #accessor in {}, #after in {}, #late in {})] = 1;
    static #after() {}
    #late() {}
    static has(o) { return [#before in o, #method in o, #accessor in o, #after in o, #late in o].join(); }
}
assert(seen.join(), "false,false,false,false,false");
assert(C.has(C), "true,false,false,true,false");
assert(C.has(new C()), "false,true,true,false,true");
