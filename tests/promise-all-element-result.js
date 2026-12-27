import { assert } from "./assert.js";

for (const [method, which] of [["all", 0], ["allSettled", 0], ["allSettled", 1], ["any", 1]]) {
    const handlers = [];
    function Capability(executor) { executor(() => "resolved", () => "rejected"); }
    Capability.resolve = () => ({ then(...args) { handlers.push(args); } });
    Promise[method].call(Capability, [1, 2]);
    assert(handlers[0][which](), undefined);
    assert(handlers[1][which](), method === "any" ? "rejected" : "resolved");
    assert(handlers[1][which](), undefined);
}
