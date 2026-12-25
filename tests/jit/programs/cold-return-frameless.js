var TRAIN = false;
var stack = [], top = -1;
function pop(c) {
  if (top < 0) return;
  c.cur = stack[top];
  stack[top] = null;
  top--;
}
function push(c, v) { top++; stack[top] = c.cur; c.cur = v; }
function drive(n) {
  var c = { cur: 0 }, i, h = 0;
  for (i = 0; i < n; i++) { push(c, i); push(c, i + 1); h = (h * 31 + c.cur) | 0; pop(c); pop(c); }
  return h;
}
var out = [], i;
out.push('train ' + drive(5000));
if (!TRAIN) {
  var c = { cur: 7 };
  pop(c); pop(c);
  out.push('empty ' + c.cur + ' ' + top);
  push(c, 1); pop(c); pop(c); pop(c);
  out.push('after ' + c.cur + ' ' + top + ' ' + stack.length);
  out.push(drive(300));
  for (i = 0; i < 5; i++) pop(c);
  out.push('end ' + c.cur + ' ' + top);
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
