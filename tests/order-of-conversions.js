import { assert, assertThrows, assertArrayEquals } from "./assert.js";

/* Object.assign looks at each property when its turn comes */
{
    const source = { a: 1, b: 2, c: 3, d: 4 };
    const target = {
        set a(v) {
            delete source.b;
            Object.defineProperty(source, "c", { enumerable: false });
        }
    };
    Object.assign(target, source);
    assert(Object.keys(target).join(), "a,d");
}
{
    const source = { a: 1 };
    Object.defineProperty(source, "b", { value: 2, enumerable: false, configurable: true });
    const target = { set a(v) { Object.defineProperty(source, "b", { enumerable: true }); } };
    Object.assign(target, source);
    assert(target.b, 2);
}
{
    const source = { get a() { delete this.b; return 1; }, b: 2, c: 3 };
    assert(Object.keys({ ...source }).join(), "a,c");
}

/* elements that the conversion of the start adds are not looked at */
{
    const a = [1, 2];
    assert(a.includes(9, { valueOf() { a.push(9); return 0; } }), false);
    const b = [1, 2];
    assert(b.indexOf(9, { valueOf() { b.push(9); return 0; } }), -1);
    const c = [1, 2];
    assert(c.includes(undefined, { valueOf() { c.length = 1; return 0; } }), true);
}

/* the key of a store to null is not converted */
{
    let n = 0;
    const key = { toString() { n++; return "k"; } };
    assertThrows(TypeError, () => { null[key] = 1; });
    assertThrows(TypeError, () => { undefined[key] = 1; });
    assert(n, 0);
    ({})[key] = 1;
    assert(n, 1);
}

/* detached buffers */
{
    const buffer = new ArrayBuffer(8, { maxByteLength: 16 });
    assert(buffer.maxByteLength, 16);
    buffer.transfer();
    assert(buffer.maxByteLength, 0);
    let n = 0;
    assertThrows(TypeError, () => new Uint8Array(buffer, 0, { valueOf() { n++; return 1; } }));
    assert(n, 1);
    assertThrows(RangeError, () => new Uint16Array(buffer, 1));
    assertThrows(TypeError, () => new Uint16Array(buffer, 2));
}

/* with a named group, \k in a class is an error */
assertThrows(SyntaxError, () => new RegExp("[\\k](?<a>)"));
assertThrows(SyntaxError, () => new RegExp("(?<a>)[\\k]"));
assert(new RegExp("[\\k]").test("k"), true);

/* a zipper that threw is complete, and the others are closed */
{
    for (const bad of [
        () => { throw new RangeError("next"); },
        () => ({ get done() { throw new RangeError("done"); } }),
        () => ({ done: false, get value() { throw new RangeError("value"); } }),
    ]) {
        let closed = 0;
        const good = { [Symbol.iterator]() { return this; }, next() { return { done: false, value: 1 }; }, return() { closed++; return {}; } };
        const wrong = { [Symbol.iterator]() { return this; }, next: bad };
        const lists = Iterator.zip([good, wrong]);
        assertThrows(RangeError, () => lists.next());
        assert(closed, 1);
        assert(lists.next().done, true);
        const keyed = Iterator.zipKeyed({ good, wrong });
        assertThrows(RangeError, () => keyed.next());
        assert(closed, 2);
        assert(keyed.next().done, true);
    }
    const strict = Iterator.zip([[1], [1, 2]], { mode: "strict" });
    strict.next();
    assertThrows(TypeError, () => strict.next());
    assert(strict.next().done, true);
}

/* Reflect.construct reads the list only if it has something to construct */
{
    let read = 0;
    const list = { get length() { read++; return 0; } };
    assertThrows(TypeError, () => Reflect.construct(undefined, list));
    assertThrows(TypeError, () => Reflect.construct(() => 1, list));
    assert(read, 0);
    assert(Reflect.construct(Array, list).length, 0);
    assert(read, 1);
}

/* a string's characters and its length are its own and read-only: no setter behind it is asked */
{
    let set = 0;
    for (const name of ["0", "3"])
        Object.defineProperty(String.prototype, name, { set(v) { set++; }, configurable: true });
    let s = "bla";
    assertThrows(TypeError, () => { s[0] = 1; });
    assertThrows(TypeError, () => { s.length = 1; });
    assert(set, 0);
    s[3] = 1;
    assert(set, 1);
    s += "blub".repeat(1000);
    assertThrows(TypeError, () => { s[3] = 1; });
    assert(set, 1);
    delete String.prototype[0];
    delete String.prototype[3];
}

/* a group's name can come again only in another alternative */
for (const source of ["(?<a>.)((?<a>.)|(?<b>.))", "(?<b>.)((?<a>.)|(?<b>.))", "(?:(?<a>.)|(?<a>.))(?<a>.)", "(?:.|(?<a>.))(?<a>.)", "(?<a>(?<a>.)|.)",
                      "(?:(?<a>.)|b)(?:c|(?<a>.))"])
    assertThrows(SyntaxError, () => new RegExp(source));
for (const source of ["(?<a>.)|(?<a>.)", "(?:(?<a>.)|(?<a>.))|(?<a>.)", "(?:(?:(?<a>.)|b)|(?<a>.))c", "(?<b>.)(?:(?<a>.)|(?<a>.))"])
    assert(new RegExp(source) instanceof RegExp);
assert(/(?:(?<a>x)|(?<a>y))z/.exec("yz").groups.a, "y");
{
    const many = Array.from({ length: 300 }, (_, i) => "k" + i).join("|");
    assert(new RegExp(`(?<a>${many})`).exec("k299").groups.a, "k2");
    assert(new RegExp(`^(?<a>${many})$`).exec("k299").groups.a, "k299");
}
