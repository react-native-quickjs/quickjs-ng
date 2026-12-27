import { assert } from "./assert.js";

const result = { get done() { throw new Error("read"); }, value: 1 };
let count = -1;
const wrapper = Iterator.from({ next(...args) { count = args.length; return result; }, return() { return result; } });
assert(wrapper.next(5) === result);
assert(count, 0);
assert(wrapper.return() === result);

let i = 0;
const plain = { next() { return { done: i === 3, value: i++ }; } };
assert([...Iterator.from(plain)].join(), "0,1,2");
i = 0;
assert(Iterator.from(plain).map((x) => x * 2).toArray().join(), "0,2,4");
