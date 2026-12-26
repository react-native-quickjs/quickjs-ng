#!/usr/bin/env node
/*
 * Writes the language data of a bundled flavor: a selection of ICU's data in compressed blocks, in the form that ucmndata.cpp of this directory reads.
 *
 *   node pack.mjs --out intl.pack [options] icudt78l.dat[.bz2]
 *
 *   --locales en,de,zh   only these languages, with all their regions and scripts. English and the data that belongs to no language are always there.
 *   --dictionaries 0|1   the word lists for breaking Chinese, Japanese, Thai, Lao, Khmer and Burmese text into words (default 1)
 *   --encodings 0|1      the old text encodings that WHATWG's TextDecoder knows (default 0)
 *   --level 0..22        of zstd; 0 leaves everything uncompressed, which tests compare with (default 19)
 *
 * All rules of all time zones are in every pack.
 *
 * Form: ICU's header with the format "QjsP" (32 bytes); the table of contents, five numbers: how many items, how many blocks, where the items, the
 * blocks and the names begin; the items in the order of their names, 4 numbers each (name, block, place in the block, length); the blocks, 3 numbers
 * each (place, compressed size or 0, size); the names, each ended by a 0; the blocks. All numbers are 32 bits, little endian, and places are counted
 * from the table of contents.
 */

import { readFileSync, writeFileSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import zlib from 'node:zlib';

const opt = { out: '', locales: '', dictionaries: '1', encodings: '0', level: '19' };
let input = '';
for (let i = 2; i < process.argv.length; i++) {
  const a = process.argv[i];
  if (a.startsWith('--') && a.slice(2) in opt) opt[a.slice(2)] = process.argv[++i];
  else input = a;
}
if (!input || !opt.out) {
  console.error('usage: pack.mjs --out FILE [--locales LIST] [--dictionaries 0|1] [--encodings 0|1] [--level N] icudt*l.dat[.bz2]');
  process.exit(2);
}
const level = +opt.level;

let dat = readFileSync(input);
if (input.endsWith('.bz2')) dat = execFileSync('bzip2', ['-dc'], { input: dat, maxBuffer: 1 << 28 });
const headerSize = dat.readUInt16LE(0);
if (dat[2] !== 0xda || dat[3] !== 0x27 || dat.toString('latin1', 12, 16) !== 'CmnD' || dat[8] !== 0) {
  console.error(`${input} is no little endian ICU data package`);
  process.exit(1);
}

/* ------------------------------------------------------------- selection */

// The names that ICU still uses for a language besides its present one.
const oldNames = { he: ['iw'], id: ['in'], yi: ['ji'], no: ['nb', 'nn'], nb: ['no'], nn: ['no'], fil: ['tl'], ro: ['mo'], sr: ['sh'], jv: ['jw'] };
let languages = null;
if (opt.locales) {
  languages = new Set(['en', 'root']);
  for (const l of opt.locales.split(/[,;\s]+/).filter(Boolean)) {
    const language = l.split(/[-_]/)[0].toLowerCase();
    languages.add(language);
    for (const o of oldNames[language] ?? []) languages.add(o);
  }
}

// ICU's converters behind WHATWG's encodings (desktop/ICUTextDecoders.cpp), and those that ISO-2022-JP is made of.
const encodings = new Set([
  'ibm-866_P100-1995', 'ibm-912_P100-1995', 'ibm-913_P100-2000', 'ibm-914_P100-1995', 'ibm-915_P100-1995', 'ibm-1089_P100-1995', 'ibm-9005_X110-2007',
  'ibm-5012_P100-1999', 'iso-8859_10-1998', 'ibm-921_P100-1995', 'iso-8859_14-1998', 'ibm-923_P100-1998', 'ibm-878_P100-1996', 'ibm-1168_P100-2002',
  'macos-0_2-10.2', 'windows-874-2000', 'ibm-5346_P100-1998', 'ibm-5347_P100-1998', 'ibm-5349_P100-1998', 'ibm-5350_P100-1998', 'ibm-9447_P100-2002',
  'ibm-9448_X100-2005', 'ibm-9449_P100-2002', 'ibm-5354_P100-1998', 'macos-7_3-10.2', 'gb18030-2022', 'ibm-1375_P100-2008', 'euc-jp-2007',
  'ibm-943_P15A-2003', 'windows-949-2000', 'jisx-212',
  'ibm-1363_P11B-1998', // windows-949-2000 is written as what differs from it
]);

const LANGUAGE = /^([a-z]{2,3})(?:_.*)?\.res$/; // de.res, de_AT.res, de__PHONEBOOK.res; the others are not about one language
// Trees of data by language. In the others and at the top, a file of that form is about a language as well.
function language(name) {
  const m = LANGUAGE.exec(name.slice(name.lastIndexOf('/') + 1));
  return m ? m[1] : null;
}

function wanted(name) {
  if (name.startsWith('translit/') || name.startsWith('rbnf/')) return false; // no way from JavaScript to them
  if (name.endsWith('.spp') || name.endsWith('.cfu')) return false; // for checking host names
  if (/^(unames\.icu|uts46\.nrm|nfkc_s?cf\.nrm)$/.test(name)) return false; // names of characters, host names, identifiers
  if (/^brkitr\/(line.*|title)\.brk$/.test(name)) return opt.dictionaries === '1'; // Intl.Segmenter has no lines, but a program may ask ICU
  if (name.endsWith('.cnv')) return opt.encodings === '1' && encodings.has(name.slice(0, -4));
  if (name === 'cnvalias.icu') return opt.encodings === '1';
  if (name.endsWith('.dict')) return opt.dictionaries === '1';
  const l = language(name);
  return l === null || languages === null || languages.has(l);
}

// What is used together lies together: everything about a language; the word lists and the encodings each alone; what every language needs in one
// block for the common start and one for what only some services want.
const EARLY = /^(root|supplementalData|numberingSystems|likelySubtags|icuver|icustd|keyTypeData|metadata|langInfo|pool|res_index|timezoneTypes|zoneinfo64|metaZones|windowsZones|plurals|pluralRanges|dayPeriods|currencyNumericCodes|grammaticalFeatures|genderList|units)\.res$/;
function blockOf(name) {
  if (/\.(dict|cnv)$/.test(name)) return name;
  const l = language(name);
  if (l && l !== 'root') return 'language ' + l;
  if (name.startsWith('coll/') || name === 'ucadata.icu') return 'sorting';
  if (name.startsWith('brkitr/')) return 'breaking';
  const slash = name.indexOf('/');
  if (slash > 0) return 'tree ' + name.slice(0, slash); // its root and the strings that its languages share
  return EARLY.test(name) ? 'common' : 'other';
}

const items = [];
const count = dat.readUInt32LE(headerSize);
for (let i = 0; i < count; i++) {
  const entry = headerSize + 4 + 8 * i;
  const from = headerSize + dat.readUInt32LE(entry + 4);
  const to = i + 1 < count ? headerSize + dat.readUInt32LE(entry + 12) : dat.length;
  const nameAt = headerSize + dat.readUInt32LE(entry);
  const name = dat.toString('latin1', nameAt, dat.indexOf(0, nameAt)).replace(/^[^/]*\//, '');
  if (wanted(name)) items.push({ name, data: dat.subarray(from, to), block: blockOf(name) });
}
// A converter can be written as what differs from another one, which it names; ICU opens neither if that one is missing. After the two headers of the
// file (ucnv_bld.h, ucnvmbcs.h): bits 0 to 7 of word 6 are 14 for such a converter, and the name follows the second header, whose length in words is 8,
// or the low 6 bits of word 8 from version 5.3 on.
{
  const names = new Set(items.map((i) => i.name));
  const missing = [];
  for (const { name, data } of items) {
    if (!name.endsWith('.cnv')) continue;
    const fixed = data.readUInt16LE(0);
    const MBCS = 2;
    if (data.readInt8(fixed + 69) !== MBCS) continue;
    const at = fixed + data.readUInt32LE(fixed);
    if ((data.readUInt32LE(at + 24) & 0xff) !== 14) continue;
    const version = data[at];
    const words = version > 5 || (version === 5 && data[at + 1] >= 3) ? data.readUInt32LE(at + 32) & 0x3f : 8;
    const base = data.toString('latin1', at + 4 * words, data.indexOf(0, at + 4 * words));
    if (!names.has(base + '.cnv')) missing.push(`${name} needs ${base}.cnv`);
  }
  if (missing.length) {
    console.error(`pack.mjs: ${missing.join('; ')}: add it to the encodings`);
    process.exit(1);
  }
}
items.sort((a, b) => (a.name < b.name ? -1 : 1)); // ASCII, so this is the order of strcmp()

/* ---------------------------------------------------------------- blocks */

function compress(raw) {
  if (level === 0) return raw;
  if (zlib.zstdCompressSync)
    return zlib.zstdCompressSync(raw, {
      pledgedSrcSize: raw.length,
      params: { [zlib.constants.ZSTD_c_compressionLevel]: level, [zlib.constants.ZSTD_c_contentSizeFlag]: 1, [zlib.constants.ZSTD_c_checksumFlag]: 0 },
    });
  return execFileSync('zstd', ['--ultra', `-${level}`, '--no-check', '-qc'], { input: raw, maxBuffer: 1 << 28 });
}

const blocks = [...new Set(items.map((i) => i.block))].map((name) => {
  const parts = [];
  let size = 0;
  for (const item of items) {
    if (item.block !== name) continue;
    const gap = -size & 15;
    if (gap) parts.push(Buffer.alloc(gap));
    item.offset = size + gap;
    parts.push(item.data);
    size = item.offset + item.data.length;
  }
  const raw = Buffer.concat(parts);
  const packed = compress(raw);
  return packed.length < raw.length ? { name, size, data: packed, packed: packed.length } : { name, size, data: raw, packed: 0 };
});
const blockIndex = new Map(blocks.map((b, i) => [b.name, i]));

/* ----------------------------------------------------------------- write */

const names = Buffer.from(items.map((i) => i.name + '\0').join(''), 'latin1');
const itemsAt = 20, blocksAt = itemsAt + 16 * items.length, namesAt = blocksAt + 12 * blocks.length;
const toc = Buffer.alloc(namesAt);
[items.length, blocks.length, itemsAt, blocksAt, namesAt].forEach((v, i) => toc.writeUInt32LE(v, 4 * i));
let nameAt = 0;
items.forEach((item, i) => {
  [nameAt, blockIndex.get(item.block), item.offset, item.data.length].forEach((v, k) => toc.writeUInt32LE(v, itemsAt + 16 * i + 4 * k));
  nameAt += item.name.length + 1;
});
let end = namesAt + names.length;
const body = [];
blocks.forEach((b, i) => {
  const gap = -end & 15;
  body.push(Buffer.alloc(gap), b.data);
  [end + gap, b.packed, b.size].forEach((v, k) => toc.writeUInt32LE(v, blocksAt + 12 * i + 4 * k));
  end += gap + b.data.length;
});
const header = Buffer.alloc(32);
header.writeUInt16LE(32, 0);
header.set([0xda, 0x27], 2);
dat.copy(header, 4, 4, 12); // size of the info, endianness, character set
header.write('QjsP', 12, 'latin1');
header.set([1, 0, 0, 0], 16);
dat.copy(header, 20, 20, 24); // the version of the data
writeFileSync(opt.out, Buffer.concat([header, toc, names, ...body]));

const raw = items.reduce((n, i) => n + i.data.length, 0);
console.log(`${opt.out}: ${items.length} items in ${blocks.length} blocks, ${raw} bytes, ${32 + end} packed`);
if (process.env.PACK_VERBOSE) for (const b of blocks.sort((x, y) => y.data.length - x.data.length)) console.log(`  ${b.name}: ${b.size} -> ${b.data.length}`);
