// Before time zones the offset of local time had seconds. The fields have them; what is shown of the offset is whole minutes.
import { assert } from "./assert.js";

/* the difference between the local and the UTC fields, in seconds */
const seconds = (t) => {
    const d = new Date(t);
    return (Date.UTC(2000, 0, 1, d.getHours(), d.getMinutes(), d.getSeconds()) - Date.UTC(2000, 0, 1, d.getUTCHours(), d.getUTCMinutes(), d.getUTCSeconds())) / 1000;
};
const day = 86400;
const times = [-62198755200000, -5000000000000, -3000000000000, -2840140800000, -2840140799999, -2500000000000, -2000000000000, -1500000000001, -1, 0, 1, 1700000000000];
for (const t of times) {
    const d = new Date(t), off = seconds(t), min = d.getTimezoneOffset();
    assert(Number.isInteger(min));
    /* the same offset, but for its seconds and the day */
    const rest = ((off + min * 60) % day + day) % day;
    assert(rest < 60 || rest > day - 60, true);
    /* a time made of its local fields is the time */
    const back = new Date(2000, d.getMonth(), d.getDate(), d.getHours(), d.getMinutes(), d.getSeconds(), d.getMilliseconds());
    back.setFullYear(d.getFullYear(), d.getMonth(), d.getDate());
    assert(back.getTime(), t);
    /* what is shown has the sign and the minutes */
    const a = Math.abs(min), shown = (min > 0 ? "-" : "+") + String(Math.trunc(a / 60)).padStart(2, "0") + String(a % 60).padStart(2, "0");
    assert(d.toString().includes("GMT" + shown), true);
}
/* zones that are known by their first offset and that of today */
const known = { "-268,-300": 4 * 3600 + 28 * 60 + 12, "296,300": day - (4 * 3600 + 56 * 60 + 2), "1,0": day - 75 }; /* Karachi, New York, London */
const zone = [new Date(-5000000000000).getTimezoneOffset(), new Date(1700000000000).getTimezoneOffset()].join();
if (known[zone] !== undefined)
    assert((seconds(-5000000000000) + day) % day, known[zone]);
