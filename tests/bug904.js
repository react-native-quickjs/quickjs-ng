import {assert, assertThrows} from "./assert.js"

// Error.prepareStackTrace is called at most once for an error, whatever it answers, and not again in the frames that the error passes.
let calls = 0
function f() { f() }
function thrower() { null.x }
function caller() { thrower() }
function rethrower() { try { caller() } catch (e) { throw e } }
for (const answer of [undefined, null, 1, "text", {}]) {
    Error.prepareStackTrace = function() { calls++; return answer }
    calls = 0
    // there may be no room to call it
    assertThrows(RangeError, f)
    assert(calls <= 1)
    calls = 0
    assertThrows(TypeError, caller)
    assert(calls, 1)
    calls = 0
    assertThrows(TypeError, rethrower)
    assert(calls, 1)
    let error
    try { caller() } catch (e) { error = e }
    assert(error.stack, answer)
    error.stack = "mine"
    assert(error.stack, "mine")
}
