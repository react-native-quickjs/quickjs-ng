<template>
  <DiagramFrame
    title="What frees an object"
    subtitle="Where there is no nursery, such as on Windows, objects start with reference counts."
  >
    <div class="tjs-d">
      <div class="tjs-flow">
          <div class="tjs-box"><strong>Nursery</strong><p>New objects start here. The short-lived ones are freed together, without reference counts.</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span><span>survives</span></div>
          <div class="tjs-box"><strong>Reference counts</strong><p>Counts are settled at safe points, not on every move. Objects outside a cycle are freed here</p></div>
          <div class="tjs-arrow"><span class="tjs-arrow-glyph">→</span><span>in a cycle</span></div>
          <div class="tjs-box tjs-box--main"><strong>Cycle collection</strong><p>Finds objects that only refer to each other. This is the step that can pause, and the one you can schedule</p></div>
        </div>
    </div>
  </DiagramFrame>
</template>
