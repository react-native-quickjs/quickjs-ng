// Dates in the machine's own time zone. Run it with TZ set to any zone: with ICU, and without, where the C library has the offsets.
const f = new Intl.DateTimeFormat('en-US', { dateStyle: 'short', timeStyle: 'medium' });
const two = n => String(n).padStart(2, '0');
for (const t of [0, 1767225600000, 1782864000000, 1790000000000, 951868799000, -86400000 * 400]) {
  const d = new Date(t);
  const h = d.getHours() % 12 || 12, half = d.getHours() < 12 ? 'AM' : 'PM';
  const want = `${d.getMonth() + 1}/${d.getDate()}/${two(d.getFullYear() % 100)}, ${h}:${two(d.getMinutes())}:${two(d.getSeconds())} ${half}`;
  const got = f.format(d).replace(/[\u202f\u00a0]/g, ' ');
  if (got !== want) throw new Error(`${t} in ${f.resolvedOptions().timeZone}: ${got} and not ${want}`);
}
const utc = new Intl.DateTimeFormat('en-US', { timeZone: 'UTC', timeStyle: 'short' }).format(new Date(0)).replace(/\u202f/g, ' ');
if (utc !== '12:00 AM') throw new Error('UTC: ' + utc);
let error;
try { new Intl.DateTimeFormat('en-US', { timeZone: 'Mars/Olympus' }); } catch (e) { error = e; }
if (!(error instanceof RangeError)) throw new Error('a zone nobody knows: ' + error);
