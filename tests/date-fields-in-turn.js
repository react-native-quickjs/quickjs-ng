// The fields of a date read one after the other are those of that date, whatever was read, set or asked of another date in between.
import { assert } from "./assert.js";

const local = (d) => [d.getFullYear(), d.getMonth(), d.getDate(), d.getHours(), d.getMinutes(), d.getSeconds(), d.getMilliseconds(), d.getDay(), d.getYear(), d.getTimezoneOffset()];
const utc = (d) => [d.getUTCFullYear(), d.getUTCMonth(), d.getUTCDate(), d.getUTCHours(), d.getUTCMinutes(), d.getUTCSeconds(), d.getUTCMilliseconds(), d.getUTCDay()];
/* the local fields are the UTC fields of the time moved by the offset */
const expected = (t) => { const o = new Date(t).getTimezoneOffset(), u = utc(new Date(t - o * 60000)); return [...u, u[0] - 1900, o].join(); };

const times = [0, -1, 1, 951782400000, 1167610271000, 1711846800000, 1729990800000, -1000000000000, 8.64e15 - 86400000 * 50, 253402300799999];
for (let k = 0; k < 400; k++)
    times.push(1167610271000 + k * 84266956);
for (const t of times) {
    const d = new Date(t), other = new Date(t + 86400000 * 40);
    assert(local(d).join(), expected(t));
    assert(local(d).join(), expected(t));
    /* a field of another date, or of UTC, between two of this one */
    const day = d.getDate(), month = d.getMonth();
    other.getMonth(); assert(d.getDate(), day);
    d.getUTCDate(); assert(d.getMonth(), month);
    other.getUTCHours(); assert(d.getDate(), day); assert(other.getTime() - d.getTime(), 86400000 * 40);
    /* the same object with another time */
    d.setTime(t + 3600000 * 25); assert(local(d).join(), expected(t + 3600000 * 25));
    d.setHours(3, 4, 5, 6); assert([d.getHours(), d.getMinutes(), d.getSeconds(), d.getMilliseconds()].join(), "3,4,5,6");
    d.setFullYear(2024, 1, 29); assert([d.getFullYear(), d.getMonth(), d.getDate(), d.getDay()].join(), "2024,1,29,4");
    d.setMonth(12); assert([d.getFullYear(), d.getMonth(), d.getDate()].join(), "2025,0,29");
}
/* many reads of one date */
const one = new Date(2007, 0, 1, 1, 11, 11);
for (let i = 0; i < 1000; i++)
    assert(one.getFullYear() * 10000 + one.getMonth() * 100 + one.getDate() + one.getHours() + one.getSeconds(), 20070013);
/* a date without a time, and what is no date */
const none = new Date(NaN);
one.getDate(); assert(none.getDate(), NaN); assert(none.getYear(), NaN); assert(none.getMonth(), NaN); assert(one.getMonth(), 0);
none.setTime(one.getTime()); assert(none.getMinutes(), 11);
for (const bad of [{}, null, 5, Object.create(one), [], "x"]) {
    let name = "";
    try { Date.prototype.getDate.call(bad); } catch (e) { name = e.name; }
    assert(name, "TypeError");
}
