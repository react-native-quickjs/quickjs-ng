// What is in the build, for hooks.sh.
print("has" + (typeof WebAssembly === "object" ? " wasm" : "") + (dom.jit ? " jit" : ""));
