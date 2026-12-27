export const log = [];
using first = { name: "first", [Symbol.dispose]() { log.push(this.name, second.name); } };
await using second = { name: "second", async [Symbol.asyncDispose]() { log.push(this.name); } };
using nothing = null;
export { first, second as other, nothing };
export const read = () => first.name;
log.push("body");
