// Runs after mjsunit.js: what asks for V8's own state is true, whatever it is.
for (const name of ["assertOptimized", "assertUnoptimized", "assertMaglevved", "assertNotMaglevved"]) globalThis[name] = function () {};
for (const name of ["assertTrue", "assertFalse", "assertEquals", "assertSame", "assertNotEquals", "assertNotSame"]) {
  const check = globalThis[name], one = name === "assertTrue" || name === "assertFalse";
  globalThis[name] = function (a, b, c) {
    if (a === $V8_ONLY || (!one && b === $V8_ONLY)) return;
    return one ? check(a, b) : check(a, b, c);
  };
}
