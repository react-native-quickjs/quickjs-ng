import { cp } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import { defineConfig } from 'vitepress';

const branding = fileURLToPath(new URL('../branding', import.meta.url));
const repo = 'https://github.com/streetwriters/turbojs';
const site = 'https://turbojs.org';

const sidebar = [
  {
    text: 'Guide',
    items: [
      { text: 'Getting started', link: '/guide/getting-started' },
      { text: 'Building', link: '/guide/building' },
      { text: 'Command line tools', link: '/guide/cli' },
      { text: 'Coming from QuickJS', link: '/guide/from-quickjs' },
    ],
  },
  {
    text: 'Performance',
    items: [
      { text: 'JIT and ahead-of-time compilation', link: '/performance/jit' },
      { text: 'WebAssembly', link: '/performance/wasm' },
      { text: 'Memory and garbage collection', link: '/performance/memory' },
    ],
  },
  {
    text: 'Embedding',
    items: [
      { text: 'C API', link: '/embedding/c-api' },
      { text: 'Deep embedding (quickjs-embed.h)', link: '/embedding/deep-embedding' },
      { text: 'Debugging and profiling', link: '/embedding/debugging' },
      { text: 'Off-thread compilation', link: '/embedding/compile-off-thread' },
      { text: 'Signals and WebAssembly', link: '/embedding/wasm-signals' },
    ],
  },
  {
    text: 'Modules',
    items: [
      { text: 'Overview', link: '/modules/' },
      { text: 'Intl (ECMA-402)', link: '/modules/intl' },
      { text: 'Text Encoding', link: '/modules/text-encoding' },
      { text: 'Chrome DevTools (CDP)', link: '/modules/cdp' },
      { text: 'Node-API', link: '/modules/napi' },
    ],
  },
  {
    text: 'API Reference',
    items: [
      { text: 'Overview', link: '/api/' },
      {
        text: 'Core',
        collapsed: true,
        items: [
          { text: 'Runtime', link: '/api/runtime' },
          { text: 'Memory', link: '/api/memory' },
          { text: 'Contexts', link: '/api/context' },
          { text: 'Values', link: '/api/values' },
          { text: 'Strings, symbols and atoms', link: '/api/strings' },
          { text: 'Objects', link: '/api/objects' },
          { text: 'Errors', link: '/api/errors' },
          { text: 'Buffers', link: '/api/buffers' },
          { text: 'Functions', link: '/api/functions' },
          { text: 'Classes', link: '/api/classes' },
          { text: 'Evaluating code', link: '/api/eval' },
          { text: 'Modules', link: '/api/modules' },
          { text: 'Promises and jobs', link: '/api/promises' },
          { text: 'JIT and ahead-of-time code', link: '/api/jit' },
          { text: 'WebAssembly', link: '/api/wasm' },
          { text: 'Standard library', link: '/api/libc' },
        ],
      },
      {
        text: 'Debugger',
        collapsed: true,
        items: [
          { text: 'Hooks', link: '/api/debug-hooks' },
          { text: 'Stack frames and variables', link: '/api/debug-stack' },
          { text: 'Scripts and breakpoints', link: '/api/debug-scripts' },
          { text: 'Inspecting values', link: '/api/debug-inspect' },
          { text: 'Profiling and coverage', link: '/api/profiling' },
        ],
      },
      {
        text: 'Deep embedding',
        collapsed: true,
        items: [
          { text: 'Host state and counts', link: '/api/embed/' },
          { text: 'Host objects', link: '/api/embed/objects' },
          { text: 'Host functions', link: '/api/embed/functions' },
          { text: 'Values', link: '/api/embed/values' },
          { text: 'Scripts and modules', link: '/api/embed/scripts' },
          { text: 'Jobs, promises and errors', link: '/api/embed/jobs' },
          { text: 'Contexts, threads and memory', link: '/api/embed/runtime' },
          { text: 'Buffers and WebAssembly', link: '/api/embed/buffers' },
        ],
      },
      { text: 'Alphabetical index', link: '/api/symbols' },
    ],
  },
  {
    text: 'Reference',
    items: [
      { text: 'Standard library', link: '/reference/stdlib' },
      { text: 'ECMAScript features', link: '/reference/es-features' },
      { text: 'Supported platforms', link: '/reference/platforms' },
      { text: 'Branding', link: '/branding' },
    ],
  },
];

export default defineConfig({
  title: 'TurboJS',
  description: 'A JavaScript engine in C for embedding, based on QuickJS, with a JIT compiler, ahead-of-time compilation and WebAssembly.',
  head: [
    ['link', { rel: 'icon', type: 'image/svg+xml', href: '/turbojs-icon.svg' }],
    ['link', { rel: 'icon', sizes: '16x16 32x32 48x48', href: '/favicon.ico' }],
    ['link', { rel: 'apple-touch-icon', href: '/png/turbojs-icon-180.png' }],
    ['meta', { property: 'og:site_name', content: 'TurboJS' }],
    ['meta', { property: 'og:type', content: 'website' }],
    ['meta', { property: 'og:image', content: `${site}/png/turbojs-social.png` }],
    ['meta', { name: 'twitter:card', content: 'summary_large_image' }],
  ],
  sitemap: { hostname: site },
  transformHead: ({ title, description }) => [
    ['meta', { property: 'og:title', content: title }],
    ['meta', { property: 'og:description', content: description }],
  ],
  // VitePress copies only `public` when it builds
  vite: { publicDir: branding },
  buildEnd: ({ outDir }) => cp(branding, outDir, { recursive: true }),
  themeConfig: {
    logo: { src: '/turbojs-icon.svg', alt: '' },
    nav: [
      { text: 'Guide', link: '/guide/getting-started', activeMatch: '^/(guide|modules|reference|branding)' },
      { text: 'Performance', link: '/performance/jit', activeMatch: '^/performance/' },
      { text: 'Embedding', link: '/embedding/c-api', activeMatch: '^/embedding/' },
      { text: 'API Reference', link: '/api/', activeMatch: '^/api/' },
    ],
    sidebar,
    outline: [2, 3],
    socialLinks: [{ icon: 'github', link: repo }],
    editLink: { pattern: `${repo}/edit/develop/docs/:path` },
    search: { provider: 'local' },
  },
});
