import { assert } from "./assert.js";

for (const set of ["setMonth", "setDate", "setHours", "setMinutes", "setSeconds", "setMilliseconds", "setFullYear", "setYear",
    "setUTCMonth", "setUTCDate", "setUTCHours", "setUTCMinutes", "setUTCSeconds", "setUTCMilliseconds", "setUTCFullYear"]) {
    for (const value of [NaN, Infinity, undefined]) {
        const date = new Date(0);
        assert(date[set](value), NaN);
        assert(date.getTime(), NaN);
    }
}

// the date is not valid when the call starts, so what the argument's conversion sets stays
const invalid = new Date(NaN);
assert(invalid.setMonth({ valueOf() { invalid.setTime(5); return 1; } }), NaN);
assert(invalid.getTime(), 5);

const date = new Date(2000, 5, 7, 8);
date.setYear({ valueOf() { date.setTime(0); return 99; } });
assert(date.getTime(), new Date(1999, 5, 7, 8).getTime());
assert(new Date(NaN).setYear(2001), new Date(2001, 0, 1).getTime());
