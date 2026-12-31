// WebAssembly: compiling, linking, calls both ways, traps, memory that grows. The stack VM has none, and gives the same text.
var out;
(() => {
    if (typeof WebAssembly === 'undefined') { out = 'none'; return; }
    // (func $f (import "m" "f") (param i32) (result i32)); g(n): the sum of f(0 .. n - 1), each step of it stored in the memory
    const bytes = Uint8Array.of(0, 0x61, 0x73, 0x6d, 1, 0, 0, 0, 1, 6, 1, 0x60, 1, 0x7f, 1, 0x7f, 2, 7, 1, 1, 0x6d, 1, 0x66, 0, 0, 3, 2, 1, 0, 4, 4, 1, 0x70, 0, 2,
        5, 3, 1, 0, 1, 7, 11, 2, 3, 0x6d, 0x65, 0x6d, 2, 0, 1, 0x67, 0, 1, 9, 7, 1, 0, 0x41, 0, 0x0b, 1, 1, 10, 42, 1, 40, 1, 2, 0x7f, 3, 0x40,
        0x20, 1, 0x20, 2, 0x10, 0, 0x6a, 0x21, 1, 0x20, 2, 0x41, 2, 0x74, 0x20, 1, 0x36, 2, 0, 0x20, 2, 0x41, 1, 0x6a, 0x22, 2, 0x20, 0, 0x48, 0x0d, 0, 0x0b, 0x20, 1, 0x0b);
    const r = [WebAssembly.validate(bytes)], mod = new WebAssembly.Module(bytes);
    const { mem, g } = new WebAssembly.Instance(mod, { m: { f: (x) => x * 2 } }).exports;
    r.push(g(10), g(300), new Int32Array(mem.buffer)[9], mem.grow(1), mem.buffer.byteLength, g(5));
    try { g(1 << 20); } catch (e) { r.push(e instanceof WebAssembly.RuntimeError); }
    try { new WebAssembly.Module(bytes.slice(0, 60)); } catch (e) { r.push(e instanceof WebAssembly.CompileError); }
    try { new WebAssembly.Instance(mod, { m: {} }); } catch (e) { r.push(e instanceof WebAssembly.LinkError); }
    const t = new WebAssembly.Table({ element: 'anyfunc', initial: 2 });
    t.set(1, g);
    r.push(t.get(1)(4), WebAssembly.Module.exports(mod).length, WebAssembly.Module.imports(mod)[0].name);
    // a rejection for a lack of memory is as good
    WebAssembly.instantiate(bytes, { m: { f: () => 1 } }).then((x) => { out += x.instance.exports.g(7); }, (e) => { out += /memory/.test(e) ? 7 : e; });
    out = r.join() + ' ';
})();
