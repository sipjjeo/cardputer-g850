// Convert "SHOTC <hex>" (4-bit palette dump of 240x135 canvas) into a true-color PNG.
// usage: node shot2color.js <serial_log.txt> <out.png> [scale=3] [theme=0..5]
const fs = require('fs');
const zlib = require('zlib');
const [,, logPath, outPath, scaleArg, themeArg] = process.argv;
const scale = parseInt(scaleArg || '3', 10);
const txt = fs.readFileSync(logPath, 'utf8');
const lines = txt.split(/\r?\n/);
const line = lines.find(l => l.startsWith('SHOTC '));
if (!line) { console.error('no SHOTC line'); process.exit(1); }
const hex = line.slice(6).trim().toLowerCase();
const W = 240, H = 135;
if (hex.length !== W * H) { console.error('unexpected SHOTC length', hex.length, 'want', W * H); process.exit(1); }
// must match THEMES[] in src/main.cpp dumpColorShot() field order: bg glass ink accent dim border card bar line text off
const THEMES = {
  0: [[12,16,13],[188,208,176],[38,46,40],[230,185,92],[75,85,78],[52,73,59],[19,27,22],[19,26,22],[36,51,41],[174,191,171],[24,34,27]], // PHOSPHOR
  1: [[14,10,5],[236,196,120],[46,33,16],[255,176,64],[120,92,52],[86,64,34],[26,19,10],[24,17,9],[52,38,20],[222,186,130],[30,23,12]], // AMBER
  2: [[6,11,16],[190,220,236],[24,38,50],[90,200,255],[58,84,102],[36,62,82],[10,20,28],[9,18,26],[22,42,58],[168,204,226],[12,24,34]], // ICE
  3: [[11,7,18],[222,202,244],[40,28,58],[196,120,255],[86,66,112],[62,44,90],[20,14,32],[18,12,30],[40,28,60],[200,178,232],[24,16,38]], // VIOLET
  4: [[15,7,8],[244,206,206],[50,24,26],[255,90,96],[110,70,74],[80,44,48],[28,12,14],[25,11,13],[54,28,30],[226,174,176],[34,16,18]], // CRIMSON
  5: [[10,10,10],[224,224,220],[30,30,30],[255,255,255],[110,110,110],[70,70,70],[22,22,22],[20,20,20],[46,46,46],[184,184,184],[28,28,28]], // MONO
};
const PAL = THEMES[parseInt(themeArg || '0', 10)] || THEMES[0];
const OW = W * scale, OH = H * scale;
const raw = Buffer.alloc((OW * 3 + 1) * OH);
for (let y = 0; y < OH; y++) {
  const sy = Math.floor(y / scale);
  const off = y * (OW * 3 + 1);
  raw[off] = 0;
  for (let x = 0; x < OW; x++) {
    const sx = Math.floor(x / scale);
    const idx = parseInt(hex[sy * W + sx], 16);
    const c = PAL[idx] || [255, 0, 255];
    const p = off + 1 + x * 3;
    raw[p] = c[0]; raw[p + 1] = c[1]; raw[p + 2] = c[2];
  }
}
function crc32(buf) {
  let c, crc = 0xFFFFFFFF;
  for (let n = 0; n < buf.length; n++) {
    c = (crc ^ buf[n]) & 0xFF;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    crc = (crc >>> 8) ^ c;
  }
  return (crc ^ 0xFFFFFFFF) >>> 0;
}
function chunk(type, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const td = Buffer.concat([Buffer.from(type), data]);
  const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(td));
  return Buffer.concat([len, td, crc]);
}
const ihdr = Buffer.alloc(13);
ihdr.writeUInt32BE(OW, 0); ihdr.writeUInt32BE(OH, 4); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
const png = Buffer.concat([
  Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
  chunk('IHDR', ihdr),
  chunk('IDAT', zlib.deflateSync(raw)),
  chunk('IEND', Buffer.alloc(0)),
]);
fs.writeFileSync(outPath, png);
console.log('wrote', outPath, OW + 'x' + OH);