// The module that jit-const-variables.js imports: `count` and `fn` change while it is running.
export let count = 0;
export const ten = 10, list = [1, 2, 3];
export let fn = (x) => x;
export function step() { count++; }
export function setFn(f) { fn = f; }
export const total = (n) => { let r = 0; for (let k = 0; k < n; k++) r += count + ten; return r; };
export { count as again, count as viaDefault };
export default 1;
