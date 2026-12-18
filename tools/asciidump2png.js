// Convert host_sim ascii dumps into PNGs.
// usage: node asciidump2png.js <host_cls.txt> <outprefix>
const fs = require('fs');
const zlib = require('zlib');
const [,, inPath, prefix] = process.argv;
const lines = fs.readFileSync(inPath, 'utf8').split(/\r?\n/);
const W = 144, H = 48, scale = 4;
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
const dumps = [];
let cur = null;
for (const l of lines) {
  if (l.startsWith('----')) { cur = { tag: l.split('----')[1].trim(), rows: [] }; dumps.push(cur); continue; }
  if (!cur || cur.rows.length >= H) continue;
  if (l.length < 10) continue;
  if (/^\|+$/.test(l.trim())) continue; // placeholder separator line from host_sim
  cur.rows.push(l);
}
dumps.forEach((d, idx) => {
  const OW = W * scale, OH = H * scale;
  const raw = Buffer.alloc((OW * 3 + 1) * OH);
  for (let y = 0; y < OH; y++) {
    const row = d.rows[Math.floor(y / scale)] || '';
    const off = y * (OW * 3 + 1);
    raw[off] = 0;
    for (let x = 0; x < OW; x++) {
      const bit = row[Math.floor(x / scale)] === '#';
      const v = bit ? 30 : 200;
      const p = off + 1 + x * 3;
      raw[p] = v; raw[p + 1] = bit ? 46 : 220; raw[p + 2] = bit ? 40 : 180;
    }
  }
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(OW, 0); ihdr.writeUInt32BE(OH, 4); ihdr[8] = 8; ihdr[9] = 2;
  const png = Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]), chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
  const fn = `${prefix}_${idx + 1}.png`;
  fs.writeFileSync(fn, png);
  console.log(fn, d.tag, d.rows.length);
});