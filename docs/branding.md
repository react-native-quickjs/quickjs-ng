<script setup>
import { withBase } from 'vitepress';

const sizes = [16, 32, 48, 180, 192, 512, 1024];
const logos = [
  { file: 'turbojs-logo-dark', text: 'For dark backgrounds', png: true },
  { file: 'turbojs-logo', text: 'For light backgrounds', png: true, light: true },
];
const marks = [
  { file: 'turbojs-mark-dark', text: 'For dark backgrounds', png: true },
  { file: 'turbojs-mark', text: 'For light backgrounds', png: true, light: true },
  { file: 'turbojs-mark-white', text: 'One colour, white' },
  { file: 'turbojs-mark-black', text: 'One colour, black', light: true },
];
const colours = [
  ['Yellow', '#f7df1e'],
  ['Black', '#14120b'],
  ['Red', '#f03a17'],
];
</script>

# Branding

Use these files when you write about TurboJS or show that your program uses it. Please don't redraw or recolour the logo.

## Icon

<img :src="withBase('/turbojs-icon.svg')" alt="TurboJS icon" width="200" height="200">

Use it as an app icon, an avatar or a favicon.

<p class="files">
  <a :href="withBase('/turbojs-icon.svg')" download>SVG</a>
  <a :href="withBase('/favicon.ico')" download>favicon.ico</a>
  <a v-for="size in sizes" :href="withBase(`/png/turbojs-icon-${size}.png`)" download>PNG {{ size }} px</a>
</p>

## Mark and name

<div class="samples">
  <figure v-for="logo in logos">
    <div :class="{ light: logo.light }"><img :src="withBase(`/${logo.file}.svg`)" alt=""></div>
    <figcaption>{{ logo.text }}
      <span class="files"><a :href="withBase(`/${logo.file}.svg`)" download>SVG</a> <a :href="withBase(`/png/${logo.file}.png`)" download>PNG</a></span>
    </figcaption>
  </figure>
</div>

## Mark

<div class="samples">
  <figure v-for="mark in marks">
    <div :class="{ light: mark.light }"><img :src="withBase(`/${mark.file}.svg`)" alt=""></div>
    <figcaption>{{ mark.text }}
      <span class="files"><a :href="withBase(`/${mark.file}.svg`)" download>SVG</a> <a v-if="mark.png" :href="withBase(`/png/${mark.file}.png`)" download>PNG</a></span>
    </figcaption>
  </figure>
</div>

## Link preview

<img :src="withBase('/turbojs-social.svg')" alt="Preview image with the TurboJS logo on yellow" width="1280" height="640">

An image of 1280 × 640 for social media and repository previews.

<p class="files">
  <a :href="withBase('/turbojs-social.svg')" download>SVG</a>
  <a :href="withBase('/png/turbojs-social.png')" download>PNG</a>
</p>

## Colours

<div class="colours">
  <div v-for="[name, value] in colours"><i :style="{ background: value }"></i>{{ name }}<br><code>{{ value }}</code></div>
</div>

The name is set in [Inter](https://rsms.me/inter/) and saved as outlines, so you don't need the font.

<style scoped>
p.files {
  display: flex;
  flex-wrap: wrap;
}

.files a {
  margin-right: 14px;
  white-space: nowrap;
}

.samples {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(260px, 1fr));
  gap: 24px;
}

.samples figure {
  margin: 0;
}

.samples figure > div {
  display: flex;
  align-items: center;
  justify-content: center;
  height: 180px;
  border: 1px solid var(--vp-c-divider);
  background: #14120b;
}

.samples figure > .light {
  background: #fff;
}

.samples img {
  max-width: 78%;
  max-height: 62%;
}

.samples figcaption {
  display: flex;
  justify-content: space-between;
  padding-top: 8px;
  font-size: 14px;
}

.samples .files a {
  margin: 0 0 0 10px;
}

.colours {
  display: grid;
  grid-template-columns: repeat(3, 1fr);
  gap: 24px;
  margin: 16px 0;
}

.colours i {
  display: block;
  height: 90px;
  margin-bottom: 8px;
  border: 1px solid var(--vp-c-divider);
}
</style>
