// Runs after after.js in the WebAssembly tests: which error it is counts, V8's words for it do not.
for (const name of ["assertThrows", "assertThrowsAsync"]) {
  const check = globalThis[name];
  globalThis[name] = (code, ...type) => check(code, ...type.slice(0, 1));
}
