<template>
  <DiagramFrame
    title="How a function becomes machine code"
    subtitle="Functions that are not compiled, or cannot be, keep running in the register VM."
  >
    <div class="tjs-d">
      <section>
        <p class="tjs-heading">Compiled while the program runs: <code>QJS_JIT=ON</code></p>
        <div class="tjs-flow">
          <div class="tjs-box"><strong>Source or bytecode</strong><p>From <code>JS_Eval()</code> or <code>qjsc</code></p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span></div>
          <div class="tjs-box"><strong>Register VM</strong><p>Runs every function first and records the types and call targets it sees</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span><span>warm</span></div>
          <div class="tjs-box"><strong>Baseline</strong><p>Joins prebuilt machine code templates. Linux, Android and Windows</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span><span>hot</span></div>
          <div class="tjs-box tjs-box--main"><strong>Optimizing compiler</strong><p>Inlines calls, removes checks and vectorizes loops, using the recorded types</p></div>
        </div>
      </section>

      <section>
        <p class="tjs-heading">Compiled before you ship: <code>QJS_JIT_AHEAD=ON</code></p>
        <div class="tjs-flow">
          <div class="tjs-box"><strong>Training run</strong><p>Your program runs on a test build, and the engine saves the code of its hot functions</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span></div>
          <div class="tjs-box"><strong>Assembly</strong><p><code>jit/unit.mjs</code> writes <code>aot_unit.S</code> for ELF, Mach-O or COFF</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span></div>
          <div class="tjs-box"><strong>Link</strong><p>The code is signed and loaded with the rest of your program</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span></div>
          <div class="tjs-box tjs-box--main"><strong>Run</strong><p>Linked functions are machine code from the first call. No memory is writable and executable</p></div>
        </div>
      </section>
    </div>
  </DiagramFrame>
</template>
