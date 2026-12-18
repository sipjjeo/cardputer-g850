// Convert "SHOT <hex>" 1-bit screen dump from serial log into a scaled PNG.
// usage: node shot2png.js <serial_log.txt> <out.png> [scale=2]
const fs = require('fs');
const zlib = require('zlib');
const [,, logPath, outPath, scaleArg] = process.argv;
const scale = parseInt(scaleArg || '2', 10);
const txt = fs.readFileSync(logPath, 'utf8');
const lines = txt.split(/\r?\n/);
const line = lines.find(l => l.startsWith('SHOT '));
if (!line) { console.error('no SHOT line'); process.exit(1); }
const hex = line.slice(5).trim();
const W = 240, H = 135, rowBytes = 30;
if (hex.length !== W * H / 8 * 2) { console.error('unexpected shot length', hex.length); process.exit(1); }
const buf = Buffer.from(hex, 'hex');
const OW = W * scale, OH = H * scale;
const raw = Buffer.alloc((OW * 3 + 1) * OH);
for (let y = 0; y < OH; y++) {
  const sy = Math.floor(y / scale);
  const off = y * (OW * 3 + 1);
  raw[off] = 0;
  for (let x = 0; x < OW; x++) {
    const sx = Math.floor(x / scale);
    const bit = (buf[sy * rowBytes + (sx >> 3)] >> (7 - (sx & 7))) & 1;
    const v = bit ? 235 : 18;
    const p = off + 1 + x * 3;
    raw[p] = v; raw[p + 1] = bit ? 230 : 22; raw[p + 2] = bit ? 210 : 18;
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