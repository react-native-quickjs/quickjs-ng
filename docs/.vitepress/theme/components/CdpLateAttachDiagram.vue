<template>
  <DiagramFrame
    title="How DevTools talks to your program"
    subtitle=""
  >
    <div class="tjs-d">
      <section>
        <p class="tjs-heading">Messages</p>
        <div class="tjs-flow">
          <div class="tjs-box"><strong>DevTools connection</strong><p>Can run on any thread. It hands each command to the queue</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span></div>
          <div class="tjs-box"><strong>Queue</strong><p>Commands wait here for the JavaScript thread</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span></div>
          <div class="tjs-box tjs-box--main" style="flex: 1.6"><strong>JavaScript thread</strong><p>While running, <code>qjs_cdp_poll()</code> takes the commands. Stopped at a breakpoint, a loop inside <code>JS_Eval()</code> takes them until you resume</p></div>
        </div>
      </section>

      <section>
        <p class="tjs-heading">Attaching to a running program: <code>JS_KeepScripts(rt, true)</code></p>
        <div class="tjs-flow">
          <div class="tjs-box"><strong>No debugger</strong><p>Code is compiled as usual. The engine keeps the source of each script</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span><span>attach</span></div>
          <div class="tjs-box tjs-box--main"><strong>Debugging</strong><p><code>JS_AddDebugStops()</code> recompiles scripts with stops in them. Existing closures stay valid</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span><span>detach</span></div>
          <div class="tjs-box"><strong>No debugger</strong><p><code>JS_DropDebugStops()</code> removes the stops, and the JIT compiles again</p></div>
        </div>
      </section>
    </div>
  </DiagramFrame>
</template>
