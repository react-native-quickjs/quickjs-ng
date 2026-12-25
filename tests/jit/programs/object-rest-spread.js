function rest(n) { var o = { x: 1, y: 2 }; var { x, ...r } = o; return x + Object.keys(r).length + n; }
function spread(n) { var b = { x: 5, y: 6 }; var c = { ...b, z: 10 }; return c.z + Object.keys(c).length + n; }
var out = [], k;
for (k = 0; k < 300; k++) out.push(rest(k) + ':' + spread(k));
var text = out.join(' '), h = 0, i;
for (i = 0; i < text.length; i++) h = (h * 31 + text.charCodeAt(i)) | 0;
globalThis.result = h;
