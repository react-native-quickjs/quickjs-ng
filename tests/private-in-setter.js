/* `#x in obj` for every kind of private member. */
import { assert } from "./assert.js";

class A {
    #field; #method() {} get #getter() { return 1; } set #setter(v) {} get #both() { return 1; } set #both(v) {}
    static set #own(v) {}
    static test(o) { return [#field in o, #method in o, #getter in o, #setter in o, #both in o].join(); }
    static own(o) { return #own in o; }
    static viaEval(o) { return eval("#setter in o"); }
    static nested(o) { return (() => #setter in o)(); }
}
assert(A.test(new A()), "true,true,true,true,true");
assert(A.test({}), "false,false,false,false,false");
assert(A.own(A), true);
assert(A.own(new A()), false);
assert(A.viaEval(new A()), true);
assert(A.viaEval({}), false);
assert(A.nested(new A()), true);
