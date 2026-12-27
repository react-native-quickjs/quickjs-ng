import { assert } from "./assert.js";

let turn = 0;
async function turns(fill) {
    const stack = new AsyncDisposableStack();
    fill(stack);
    turn = 0;
    const promise = stack.disposeAsync();
    let settled = false, error;
    promise.then(() => { settled = true; }, (e) => { settled = true; error = e; });
    while (!settled) {
        turn++;
        await undefined;
    }
    return [turn, error];
}
const turnsOf = async (fill) => (await turns(fill))[0];

const none = await turnsOf(() => {});
const one = await turnsOf((stack) => stack.use(null));
assert(one, none + 1);
assert(await turnsOf((stack) => { stack.use(null); stack.use(undefined); stack.use(null); }), one);
assert(await turnsOf((stack) => { stack.use(null); stack.defer(() => {}); stack.use(null); }), one);
assert(await turnsOf((stack) => { stack.defer(() => {}); stack.defer(() => {}); }), one + 1);

// a call that throws is not awaited: the next one follows at once
const at = [];
const [, error] = await turns((stack) => {
    stack.defer(() => { at.push(turn); throw 1; });
    stack.defer(() => { at.push(turn); throw 2; });
    stack.defer(() => { at.push(turn); return Promise.reject(3); });
});
assert(at[1], at[2]);
assert(at[0] < at[1]);
assert(error instanceof SuppressedError);
assert(error.error, 1);
assert(error.suppressed.error, 2);
assert(error.suppressed.suppressed, 3);

// this, arguments and order
const log = [];
const stack = new AsyncDisposableStack();
const resource = { [Symbol.asyncDispose](...args) { log.push(this === resource, args.length); } };
stack.use(resource);
stack.adopt(7, function (...args) { log.push(this, ...args); });
stack.use({ [Symbol.dispose]() { log.push("sync"); return new Promise(() => {}); } });
assert(await stack.disposeAsync(), undefined);
assert(log.join(), "sync,,7,true,0");
assert(await stack.disposeAsync(), undefined);
