<script setup>
import { withBase } from 'vitepress';
import { useSidebar } from 'vitepress/theme';

defineProps({ inDoc: Boolean });

const { hasSidebar } = useSidebar();
const repo = 'https://github.com/streetwriters/turbojs';
const groups = [
  ['Guide', [
    ['Getting started', '/guide/getting-started.html'],
    ['Building', '/guide/building.html'],
    ['Command line tools', '/guide/cli.html'],
    ['Coming from QuickJS', '/guide/from-quickjs.html'],
  ]],
  ['Embedding', [
    ['C API', '/embedding/c-api.html'],
    ['Debugging and profiling', '/embedding/debugging.html'],
    ['JIT and ahead-of-time', '/performance/jit.html'],
    ['Memory', '/performance/memory.html'],
  ]],
  ['Reference', [
    ['API reference', '/api/'],
    ['Modules', '/modules/'],
    ['Standard library', '/reference/stdlib.html'],
    ['Supported platforms', '/reference/platforms.html'],
  ]],
  ['Project', [
    ['GitHub', repo],
    ['Report a bug', `${repo}/issues`],
    ['Security policy', `${repo}/blob/develop/SECURITY.md`],
    ['Branding', '/branding.html'],
  ]],
];
const href = (link) => (link.startsWith('/') ? withBase(link) : link);
</script>

<template>
  <footer v-if="inDoc === hasSidebar" class="site-footer" :class="{ 'in-doc': inDoc }">
    <div class="inner">
      <nav v-if="!inDoc" aria-label="Footer">
        <div v-for="[title, links] in groups" :key="title">
          <h2>{{ title }}</h2>
          <ul>
            <li v-for="[text, link] in links" :key="link"><a :href="href(link)">{{ text }}</a></li>
          </ul>
        </div>
      </nav>
      <p>
        <a :href="`${repo}/blob/develop/LICENSE`">MIT License</a>. Copyright the TurboJS authors.
      </p>
    </div>
  </footer>
</template>

<style scoped>
.site-footer {
  border-top: 1px solid var(--vp-c-divider);
  font-size: 14px;
  line-height: 22px;
  color: var(--vp-c-text-2);
}

.inner {
  max-width: 1200px;
  margin: 0 auto;
  padding: 48px 24px;
}

nav {
  display: grid;
  grid-template-columns: repeat(4, 1fr);
  gap: 32px 24px;
  margin-bottom: 48px;
}

h2 {
  margin-bottom: 8px;
  font-weight: 600;
  color: var(--vp-c-text-1);
}

li a {
  display: inline-block;
  padding: 4px 0;
}

p a {
  text-decoration: underline;
  text-underline-offset: 2px;
}

a:hover {
  color: var(--vp-c-text-1);
}

@media (max-width: 720px) {
  nav {
    grid-template-columns: repeat(2, 1fr);
  }
}

@media (min-width: 640px) {
  .inner {
    padding: 48px;
  }
}

@media (min-width: 960px) {
  .inner {
    padding: 48px 64px;
  }
}

.in-doc {
  margin-top: 32px;
}

.in-doc .inner {
  padding: 24px 0 0;
}
</style>
