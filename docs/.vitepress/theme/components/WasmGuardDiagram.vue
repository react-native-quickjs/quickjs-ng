<template>
  <DiagramFrame
    title="What happens on an out-of-bounds access"
    subtitle="The address range is about 6 GB per memory. It is reserved, not used as RAM."
  >
    <div class="tjs-d">
      <section>
        <p class="tjs-heading">Address range of one <code>WebAssembly.Memory</code></p>
        <div class="tjs-range">
          <div class="tjs-box"><strong>Memory in use</strong><p>Readable and writable</p></div>
          <div class="tjs-box tjs-guard"><strong>Guard region</strong><p>No access: a load or store here faults</p></div>
        </div>
        <div class="tjs-arrow tjs-arrow--down"><span>↓</span><span>the CPU faults, and the handler of TurboJS checks two things</span></div>
        <div class="tjs-box"><strong>Is the instruction in compiled WebAssembly code, and the address in the guard region of that instance?</strong><p><code>SIGSEGV</code> or <code>SIGBUS</code> on Unix, a vectored exception handler on Windows</p></div>
        <div class="tjs-flow">
          <div class="tjs-outcome"><div class="tjs-arrow tjs-arrow--down"><span>↓</span><span>both</span></div><div class="tjs-box tjs-box--main"><strong>JavaScript exception</strong><p>The module gets a <code>WebAssembly.RuntimeError</code></p></div></div>
          <div class="tjs-outcome"><div class="tjs-arrow tjs-arrow--down"><span>↓</span><span>otherwise</span></div><div class="tjs-box"><strong>Real crash</strong><p>Passed on to the handler that was installed before, such as your crash reporter</p></div></div>
        </div>
      </section>
    </div>
  </DiagramFrame>
</template>

<style scoped>
.tjs-range {
  display: flex;
}

.tjs-range .tjs-box:first-child {
  border-right: 0;
  border-radius: 4px 0 0 4px;
}

.tjs-guard {
  flex: 1.6;
  border-style: dashed;
  border-radius: 0 4px 4px 0;
}

.tjs-outcome {
  flex: 1;
}
</style>
