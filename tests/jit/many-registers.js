/* Functions with more registers than an operand reaches: many locals, and a call with many arguments. */
const N = 5000;
let src = "let s = 0;"; for (let i = 0; i < N; i++) src += `let v${i} = x + ${i};`;
src += "for (let i = 0; i < 50; i++) { v4999 = v4998 + i; v3 = v4999 - v4500; s = (s + v4999 * 3 + v4097 + v3) | 0; } return s;";
const locals = new Function("x", src);
const last = function () { return arguments.length + arguments[arguments.length - 1]; };
let call = "return last("; for (let i = 0; i < N; i++) call += `x + ${i},`;
const args = new Function("last", "x", call + "x)");
let r = 0; for (let i = 0; i < 40; i++) r = (r * 31 + locals(i) + args(last, i)) | 0;
print(r, locals(0.5), args(last, "a"));
