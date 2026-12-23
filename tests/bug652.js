import { assert } from "./assert.js"
const ref = new WeakRef({})
const val = ref.deref() // should not throw
// the target may be kept until the end of the job that made the reference
assert(val === undefined || typeof val === "object")
