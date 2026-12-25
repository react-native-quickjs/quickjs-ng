function T1() { this.n = 0; }
T1.prototype.run = function (p) { this.n = this.n + p; return p + 1; };
function T2() { this.m = 1; }
T2.prototype.run = function (p) { this.m = (this.m * 3 + p) & 1023; return this.m; };
function T3() { this.z = 7; }
T3.prototype.run = function (p) { if (p > 100) return this.z + p; return this.z - p; };
function T4() { this.k = 0; }
T4.prototype.run = function (p) {
  for (var i = 0; i < 3; i++) this.k = (this.k + p + i) & 4095;
  return this.k;
};
function T5() { this.q = 2; }
T5.prototype.run = function (p) { return p * this.q; };
function Blk(task) { this.task = task; this.link = null; }
Blk.prototype.step = function (p) { return this.task.run(p); };
function drive(blocks, n) {
  var s = 0;
  for (var i = 0; i < n; i++) {
    var b = blocks[i % blocks.length];
    s = (s + b.step(i & 255)) | 0;
  }
  return s;
}
function Named(name) { this.name = name; }
Named.prototype.cmp = function (o) { return this.name.localeCompare(o.name); };
function cmpAll(a, n) {
  var c = 0;
  for (var i = 0; i < n; i++) c += a[i & 3].cmp(a[(i + 1) & 3]);
  return c;
}
var four = [new Blk(new T1()), new Blk(new T2()), new Blk(new T3()), new Blk(new T4())];
var t = 0;
for (var k = 0; k < 200; k++) t = (t + drive(four, 2000)) | 0;
print(t);
var five = four.concat([new Blk(new T5())]);
t = 0;
for (var k = 0; k < 200; k++) t = (t + drive(five, 2000)) | 0;
print(t);
var names = [new Named("b"), new Named("a"), new Named("d"), new Named("c")];
print(cmpAll(names, 200000));
