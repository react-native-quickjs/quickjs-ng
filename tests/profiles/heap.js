class Parcel {
    constructor(next) { this.next = next; this.label = "label of a parcel"; }
}
globalThis.root = new Parcel(new Parcel(null));
globalThis.list = [new Parcel(null), { plain: true }];
globalThis.table = new Map([["key of the table", new Parcel(null)]]);
globalThis.weak = new WeakRef(globalThis.root);
globalThis.closure = (function () {
    const captured = new Parcel(null);
    return function holder() { return captured; };
})();
globalThis.numbers = new Uint8Array(100000);
