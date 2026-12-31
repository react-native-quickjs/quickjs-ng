out = (function () {
    const u = new Uint8Array(300), f = Float64Array.from([1.5, 2, 3]), b = new ArrayBuffer(16, { maxByteLength: 64 }), d = new DataView(b);
    for (let i = 0; i < 300; i++) u[i] = i; b.resize(40); d.setInt32(4, -5); d.setBigInt64(8, 99n);
    const t = b.transfer(20), s = u.subarray(10, 40).slice(2), h = u.toHex(), x = Uint8Array.fromBase64(new Uint8Array(9000).fill(65).toBase64()), y = Uint8Array.fromHex(h);

    return [t.byteLength, b.detached, s.length, f.map((v) => v * 2).join(), h.length, x.length, x[8999], y[255], f.toSorted().at(-1), new Int16Array([3, 1, 2]).sort().join(), Array.from(u.entries()).length, structured(u)].join("|");
    function structured(a) { return new Uint16Array(a.buffer, 2, 5).join(); }
})();
