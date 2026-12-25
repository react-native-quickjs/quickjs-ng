class P {
  m() { return 1; }
}

function probe(o) {
  return (o.q === undefined ? 1 : 0) + o.m();
}

function run() {
  let s = 0;
  for (let i = 0; i < 20000; i++) {
    const o = new P();
    o.a = i;
    o.b = 2;
    delete o.a;
    s += probe(o);
    o.c = 3;
    o.q = 5;
    s += probe(o);
  }
  return s;
}

print(run());
