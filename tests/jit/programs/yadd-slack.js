class Box3 {
  constructor(a, b, c) {
    this.a = a;
    this.b = b;
    this.c = c;
  }
}

function addArr(o, x) {
  o.arr = x;
}

function run() {
  let out = 0;
  for (let i = 0; i < 100000; i++) {
    const o = new Box3(1, 2, 3);
    const tmp = [i, i + 1];
    addArr(o, tmp);
    out += o.arr[0];
    if (i % 100 === 0) {
      const keep = [];
      for (let j = 0; j < 20; j++) keep.push({ k: j });
    }
  }
  return out;
}

print(run());
