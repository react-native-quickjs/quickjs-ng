import B, { a, self } from "dep";
import * as ns from "dep";
const late = await import("other");
globalThis.out = [new B().c, a.join(), Object.keys(ns).join(), late.a.length, self === self, import.meta !== undefined].join("|");
