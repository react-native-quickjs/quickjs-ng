// What the tests here check with. Every file prints one line when all went well; the first difference throws.

const show = v => (typeof v === 'bigint' ? `${v}n` : Object.is(v, -0) ? '-0' : typeof v === 'string' ? JSON.stringify(v) : String(v));

let checks = 0;

export function eq(got, want, what = '') {
  checks++;
  if (!Object.is(got, want)) throw new Error(`${what}: ${show(got)}, wanted ${show(want)}`);
}
export function same(got, want, what = '') {
  eq(got.length, want.length, `${what} length`);
  for (let i = 0; i < want.length; i++) eq(got[i], want[i], `${what}[${i}]`);
}
export function ok(v, what = '') { eq(!!v, true, what); }

// `fn` has to throw an error of `type`, whose message contains `text`.
export function throws(fn, type, text = '', what = '') {
  checks++;
  let r;
  try {
    r = fn();
  } catch (e) {
    if (!(e instanceof type)) throw new Error(`${what}: threw ${e}, wanted ${type.name}`);
    if (!String(e.message).includes(text)) throw new Error(`${what}: "${e.message}" is not about "${text}"`);
    return e;
  }
  throw new Error(`${what}: gave ${show(r)}, wanted ${type.name} ${text}`);
}
export const traps = (fn, text, what) => throws(fn, WebAssembly.RuntimeError, text, what);
export const invalid = (m, text = '', what = '') => {
  const b = m instanceof Uint8Array ? m : m.bytes();
  eq(WebAssembly.validate(b), false, `${what} validate`);
  return throws(() => new WebAssembly.Module(b), WebAssembly.CompileError, text, what);
};

export function done(name) { console.log(`${name}: ${checks} checks passed`); }

// Numbers that repeat from run to run.
export function random(seed) {
  let s = seed >>> 0 || 1;
  return () => {
    s ^= s << 13;
    s ^= s >>> 17;
    s ^= s << 5;
    return s >>> 0;
  };
}
