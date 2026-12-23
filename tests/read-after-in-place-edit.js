/* After a delete an object has a shape of its own, which later deletes and adds change where it stands. A read that found a property through such
   a shape has to look again after the change: the property can be in another slot, be hidden by a new one, or be gone. */
import { assert } from "./assert.js";

const readX = (v) => v.x;
const several = (f, v) => { f(v); f(v); return f(v); };

// deleted and added again, which moves it to another slot
{
    const move = (v) => { const a = v.a; delete v.a; v.a = a + 1; return a; };
    const p = {}; p.a = 5; p.b = 10;
    for (let i = 0; i < 40; i++) {
        assert(move(p), 5 + i);
        assert(p.a, 6 + i);
        assert(p.b, 10);
    }
}
// a new own property hides the inherited one
{
    const o = Object.create({ x: "inherited" }); o.p = 1; o.q = 2; delete o.p;
    assert(several(readX, o), "inherited");
    o.x = "own";
    assert(readX(o), "own");
    o.y = 1;
    assert(readX(o), "own");
    delete o.x;
    assert(readX(o), "inherited");
}
// the same on the prototype in the middle, and on both
{
    const top = { x: "top" }, mid = Object.create(top); mid.p = 1; mid.q = 2; delete mid.p;
    const o = Object.create(mid); o.p = 1; o.q = 1; delete o.p;
    assert(several(readX, o), "top");
    mid.x = "mid";
    assert(readX(o), "mid");
    o.x = "own";
    assert(readX(o), "own");
    delete o.x;
    assert(readX(o), "mid");
    delete mid.x; mid.x = "mid again";
    assert(readX(o), "mid again");
    delete mid.x;
    assert(readX(o), "top");
}
// a method
{
    const call = (v) => v.m();
    const o = Object.create({ m() { return "inherited"; } }); o.p = 1; o.q = 1; delete o.p;
    assert(several(call, o), "inherited");
    o.m = () => "own";
    assert(call(o), "own");
    delete o.m;
    assert(call(o), "inherited");
    o.m = () => "own again";
    assert(call(o), "own again");
}
// a value redefined as an accessor and back
{
    const o = { x: 1, b: 2, c: 3 }; delete o.b;
    assert(several(readX, o), 1);
    Object.defineProperty(o, "x", { get() { return "got"; }, configurable: true });
    assert(readX(o), "got");
    delete o.x;
    assert(readX(o), undefined);
    o.x = 4;
    assert(readX(o), 4);
}
// another prototype
{
    const o = Object.create({ x: 1 }); o.p = 1; o.q = 1; delete o.p;
    assert(several(readX, o), 1);
    Object.setPrototypeOf(o, { w: 0, x: 3 });
    assert(readX(o), 3);
}
// changed by a getter between two reads of one function
{
    const o = {}; o.a = 5; o.b = 7;
    const g = { get acc() { const a = o.a; delete o.a; o.late = 1; o.a = a + 1; return 0; } };
    const sum = (v, g) => { let s = v.a; s += g.acc; return s * 1000 + v.a; };
    for (let i = 0; i < 20; i++)
        assert(sum(o, g), (5 + i) * 1000 + 6 + i);
}
