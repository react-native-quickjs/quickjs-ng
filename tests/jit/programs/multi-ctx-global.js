var gA = typeof seed === 'number' ? seed : 1, gB = 0, gC = 0;
function s2(x) { gC = (gC + x + gA) | 0; return gC; }
function s1(x) { gB = (gB + 1) | 0; gA = (gA + s2(x)) | 0; return gA + gB; }
function drive(n) { var h = 0, i; for (i = 0; i < n; i++) h = (h + s1(i & 15)) | 0; return h; }
globalThis.result = drive(20000);
