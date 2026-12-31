<template>
  <DiagramFrame
    title="What the host and the engine share"
    subtitle=""
  >
    <div class="tjs-d">
      <section>
        <p class="tjs-heading">Root slots: <code>QJSHostState</code></p>
        <div class="tjs-cells">
          <span>slot 0</span><span>slot 1</span><span>slot 2</span><span>…</span><span class="tjs-free">unused, up to <code>limit</code></span>
        </div>
        <p>The host owns this array. The collector visits every slot from <code>base</code> to <code>top</code>, so these values need no reference count.</p>
      </section>

      <section>
        <p class="tjs-heading">Host object: <code>QJS_CLASS_HOST</code></p>
        <div class="tjs-cells">
          <span><code>JSObject</code></span><span>info</span><span class="tjs-wide">internal fields 0 to N</span><span>template</span>
        </div>
        <p>One block of memory that never moves. An internal field holds a <code>JSValue</code> or a pointer. The template describes the class, with its interceptors.</p>
      </section>

      <section>
        <p class="tjs-heading">Call to a host function: <code>JS_NewHostFunction()</code></p>
        <div class="tjs-flow">
          <div class="tjs-box"><strong>Compiled code calls <code>hostFn(a, b)</code></strong><p>The argument types are compared with the registered <code>QJSFastFn</code> signatures</p></div>
          <div class="tjs-paths"><div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span><span>match</span></div><div class="tjs-box tjs-box--main"><strong>Fast function</strong><p>A direct C call with plain C types. It cannot allocate or call JavaScript</p></div><div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span><span>no match</span></div><div class="tjs-box"><strong><code>QJSHostCallback</code></strong><p>The general call. It can throw, allocate and call JavaScript</p></div></div>
        </div>
      </section>
    </div>
  </DiagramFrame>
</template>

<style scoped>
.tjs-cells {
  display: flex;
  margin-bottom: 8px;
  font-size: 13px;
}

.tjs-cells span {
  flex: 1;
  min-width: 0;
  padding: 6px 8px;
  border: 1px solid var(--vp-c-border);
  text-align: center;
}

.tjs-cells span + span {
  margin-left: -1px;
}

.tjs-cells .tjs-wide {
  flex: 2;
}

.tjs-cells .tjs-free {
  flex: 2;
  border-style: dashed;
  color: var(--vp-c-text-2);
}

.tjs-paths {
  display: grid;
  flex: 1.6;
  grid-template-columns: 72px minmax(0, 1fr);
  gap: 10px;
}

@media (max-width: 720px) {
  .tjs-paths {
    grid-template-columns: 1fr;
  }
}
</style>
