<script setup>
import { ref, onMounted, onBeforeUnmount } from 'vue';

const props = defineProps({
  title: { type: String, required: true },
  subtitle: { type: String, default: '' },
});

const isFullscreen = ref(false);
const zoom = ref(1);

function openFullscreen() {
  isFullscreen.value = true;
  zoom.value = 1;
  if (typeof document !== 'undefined') {
    document.body.style.overflow = 'hidden';
  }
}

function closeFullscreen() {
  isFullscreen.value = false;
  zoom.value = 1;
  if (typeof document !== 'undefined') {
    document.body.style.overflow = '';
  }
}

function zoomIn() {
  zoom.value = Math.min(1.6, +(zoom.value + 0.15).toFixed(2));
}

function zoomOut() {
  zoom.value = Math.max(0.7, +(zoom.value - 0.15).toFixed(2));
}

function resetZoom() {
  zoom.value = 1;
}

function onKeydown(e) {
  if (!isFullscreen.value) return;
  if (e.key === 'Escape') {
    closeFullscreen();
  } else if (e.key === '+' || e.key === '=') {
    zoomIn();
  } else if (e.key === '-') {
    zoomOut();
  } else if (e.key === '0') {
    resetZoom();
  }
}

onMounted(() => {
  window.addEventListener('keydown', onKeydown);
});

onBeforeUnmount(() => {
  window.removeEventListener('keydown', onKeydown);
  if (typeof document !== 'undefined') {
    document.body.style.overflow = '';
  }
});
</script>

<template>
  <figure class="tjs-frame">
    <div class="tjs-frame-bar">
      <span class="tjs-frame-title">{{ title }}</span>
      <button
        type="button"
        class="tjs-frame-btn"
        title="Open diagram in full screen"
        aria-label="Open diagram in full screen"
        @click="openFullscreen"
      >
        <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
          <polyline points="15 3 21 3 21 9" />
          <polyline points="9 21 3 21 3 15" />
          <line x1="21" y1="3" x2="14" y2="10" />
          <line x1="3" y1="21" x2="10" y2="14" />
        </svg>
        <span>Fullscreen</span>
      </button>
    </div>

    <div class="tjs-frame-canvas">
      <slot />
    </div>

    <figcaption v-if="subtitle" class="tjs-frame-caption">
      {{ subtitle }}
    </figcaption>
  </figure>

  <Teleport to="body">
    <div
      v-if="isFullscreen"
      class="tjs-modal-backdrop"
      role="dialog"
      aria-modal="true"
      :aria-label="title"
      @click.self="closeFullscreen"
    >
      <div class="tjs-modal-shell">
        <div class="tjs-modal-header">
          <span class="tjs-frame-title">{{ title }}</span>

          <div class="tjs-modal-controls">
            <button type="button" class="tjs-frame-btn" title="Zoom out (-)" aria-label="Zoom out" @click="zoomOut">−</button>
            <button type="button" class="tjs-frame-btn tjs-zoom-readout" title="Reset zoom (0)" @click="resetZoom">
              {{ Math.round(zoom * 100) }}%
            </button>
            <button type="button" class="tjs-frame-btn" title="Zoom in (+)" aria-label="Zoom in" @click="zoomIn">+</button>
            <button type="button" class="tjs-frame-btn tjs-close-btn" title="Close (Esc)" aria-label="Close fullscreen" @click="closeFullscreen">
              <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
                <line x1="18" y1="6" x2="6" y2="18" />
                <line x1="6" y1="6" x2="18" y2="18" />
              </svg>
              <span>Close</span>
            </button>
          </div>
        </div>

        <div class="tjs-modal-body">
          <div class="tjs-modal-stage" :style="{ transform: `scale(${zoom})` }">
            <slot />
          </div>
        </div>

        <div v-if="subtitle" class="tjs-modal-footer">
          {{ subtitle }}
        </div>
      </div>
    </div>
  </Teleport>
</template>

<style scoped>
.tjs-frame {
  margin: 24px 0;
  padding: 14px 0 18px;
  border-top: 1px solid var(--vp-c-divider);
  border-bottom: 1px solid var(--vp-c-divider);
}

.tjs-frame-bar,
.tjs-modal-header {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
}

.tjs-frame-title {
  min-width: 0;
  font-size: 15px;
  font-weight: 600;
  line-height: 1.4;
}

.tjs-frame-btn {
  display: inline-flex;
  align-items: center;
  flex-shrink: 0;
  gap: 6px;
  padding: 4px 8px;
  border-radius: 4px;
  font-size: 13px;
  color: var(--vp-c-text-2);
}

.tjs-frame-btn:hover {
  color: var(--vp-c-text-1);
  background: var(--vp-c-default-soft);
}

.tjs-frame-canvas {
  padding-top: 14px;
  overflow-x: auto;
}

.tjs-frame-caption,
.tjs-modal-footer {
  margin-top: 16px;
  font-size: 13px;
  line-height: 1.5;
  color: var(--vp-c-text-2);
}

.tjs-modal-backdrop {
  position: fixed;
  inset: 0;
  z-index: 9999;
  display: flex;
  align-items: center;
  justify-content: center;
  padding: 20px;
  background: rgba(0, 0, 0, 0.6);
}

.tjs-modal-shell {
  display: flex;
  flex-direction: column;
  width: min(1240px, 96vw);
  max-height: 92vh;
  padding: 16px 20px;
  border-radius: 6px;
  background: var(--vp-c-bg);
}

.tjs-modal-controls {
  display: flex;
  align-items: center;
}

.tjs-zoom-readout {
  min-width: 54px;
  justify-content: center;
  font-variant-numeric: tabular-nums;
}

.tjs-modal-body {
  flex: 1;
  padding: 20px 0;
  overflow: auto;
}

.tjs-modal-stage {
  max-width: 1080px;
  margin: 0 auto;
  transform-origin: top center;
}

@media (max-width: 640px) {
  .tjs-frame-btn span {
    display: none;
  }

  .tjs-modal-backdrop {
    padding: 8px;
  }
}
</style>
