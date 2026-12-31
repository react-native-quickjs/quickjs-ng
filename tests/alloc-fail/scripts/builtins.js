out = (function () {
    const d = new Date(Date.UTC(2024, 1, 29)), p = new Proxy({ a: 1 }, { get: (t, k) => k in t ? t[k] : String(k), ownKeys: () => ["a", "b"], getOwnPropertyDescriptor: () => ({ value: 1, enumerable: true, configurable: true }) });
    const r = [d.toISOString(), d.toUTCString(), p.zz, Object.keys(p).join(), Symbol("q").toString(), Symbol.for("r").description, Object.getOwnPropertyNames(class { static a() { } }).join()];
    r.push(Object.fromEntries([["a", 1], ["b", 2]]).b, Object.groupBy([1, 2, 3], (x) => x > 1).true.length, [3, 1, 2].toSorted().join(), [[1, [2]], 3].flat(9).join(), [1, 2, 3].with(1, 9).join(), Array.from({ length: 5 }, (_, i) => i * i).findLast((x) => x < 9));
    r.push(Reflect.ownKeys({ b: 1, a: 2, 1: 3 }).join(), (123456789.123).toString(36), Number("0x1f"), Math.hypot(3, 4), (12345n * 67890n).toString(16), BigInt.asUintN(8, 511n), new Intl_().x);
    function Intl_() { this.x = Object.getPrototypeOf(this) === Intl_.prototype; }
    return r.join("|");
})();
