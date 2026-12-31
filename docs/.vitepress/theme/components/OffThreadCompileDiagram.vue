<template>
  <DiagramFrame
    title="How long the main thread is blocked"
    subtitle="Time runs from left to right and is not to scale. The filled bars are compile work on the main thread."
  >
    <div class="tjs-d">
      <section>
        <p class="tjs-heading">Compile in place</p>
        <div class="tjs-lane">
          <span>Main thread</span>
          <div class="tjs-track">
            <div class="tjs-bar tjs-bar--main" style="width: 58%">Parse and compile</div>
            <div class="tjs-bar" style="width: 24%">Run</div>
          </div>
        </div>
      </section>

      <section>
        <p class="tjs-heading">Strategy 1: compile everything on a worker</p>
        <div class="tjs-lane">
          <span>Worker</span>
          <div class="tjs-track">
            <div class="tjs-bar" style="width: 68%">Compile all functions, write bytecode</div>
          </div>
        </div>
        <div class="tjs-lane">
          <span>Main thread</span>
          <div class="tjs-track">
            <div class="tjs-bar tjs-bar--idle" style="width: 68%">Free</div>
            <div class="tjs-bar tjs-bar--main" style="width: 14%">Read</div>
            <div class="tjs-bar" style="width: 18%">Run</div>
          </div>
        </div>
      </section>

      <section>
        <p class="tjs-heading">Strategy 2: parse on a worker, compile on first call</p>
        <div class="tjs-lane">
          <span>Worker</span>
          <div class="tjs-track">
            <div class="tjs-bar" style="width: 34%">Parse, pack source</div>
          </div>
        </div>
        <div class="tjs-lane">
          <span>Main thread</span>
          <div class="tjs-track">
            <div class="tjs-bar tjs-bar--idle" style="width: 34%">Free</div>
            <div class="tjs-bar tjs-bar--main" style="width: 14%">Read</div>
            <div class="tjs-bar" style="width: 52%">Run, compiling functions when called</div>
          </div>
        </div>
      </section>
    </div>
  </DiagramFrame>
</template>

<style scoped>
.tjs-lane {
  display: grid;
  grid-template-columns: 96px minmax(0, 1fr);
  align-items: center;
  gap: 10px;
  margin-top: 6px;
  font-size: 13px;
}

.tjs-lane > span {
  color: var(--vp-c-text-2);
}

.tjs-track {
  display: flex;
  min-width: 0;
}

.tjs-bar {
  min-width: 0;
  padding: 5px 6px;
  border: 1px solid var(--vp-c-border);
  background: var(--vp-c-bg);
}

.tjs-bar + .tjs-bar {
  margin-left: -1px;
}

.tjs-bar--main {
  border-color: var(--tjs-accent);
  color: var(--vp-c-bg);
  background: var(--tjs-accent);
}

.tjs-bar--idle {
  border-style: dashed;
  color: var(--vp-c-text-2);
}

@media (max-width: 720px) {
  .tjs-lane {
    grid-template-columns: 1fr;
    gap: 2px;
  }
}
</style>
