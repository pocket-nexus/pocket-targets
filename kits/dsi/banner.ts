// The ROM's banner: the title and author the DS menu shows. The header's banner offset (0x68)
// names it. Version 1 has one CRC, at +0x02, over 0x20..0x840, which holds the icon and the six
// title slots of 256 bytes each at +0x240. Title and author are UTF-16 lines, title first.
// Later banner versions add CRCs over ranges that include the title slots, which this does not
// recompute, so it refuses them rather than write a banner the system would reject.

const BANNER_OFFSET_FIELD = 0x68;
const CRC_FIELD = 0x02;
const CRC_START = 0x20;
const CRC_END = 0x840;
const TITLE_OFFSET = 0x240;
const TITLE_BYTES = 0x100;
const TITLE_LANGUAGES = 6;
/** The title slot's UTF-16 code units, the last one reserved for the terminator. */
const TITLE_UNITS = TITLE_BYTES / 2 - 1;

/** The CRC-16 the DS banner uses: polynomial 0xA001, initial value 0xFFFF. */
export function bannerCrc16(bytes: Uint8Array): number {
  let crc = 0xffff;
  for (const byte of bytes) {
    crc ^= byte;
    for (let bit = 0; bit < 8; bit++) crc = crc & 1 ? (crc >>> 1) ^ 0xa001 : crc >>> 1;
  }
  return crc;
}

/** The title slot's text: the title, a newline, and the author, within the slot's units. */
export function bannerTitleUnits(title: string, author: string): number[] {
  const line = (text: string, limit: number) => [...text.replace(/[\r\n]/g, " ")].slice(0, limit).join("");
  const text = `${line(title, 40)}\n${line(author, 40)}`;
  const units: number[] = [];
  for (let i = 0; i < text.length && units.length < TITLE_UNITS; i++) {
    units.push(text.charCodeAt(i));
  }
  return units;
}

/**
 * The ROM with the title and author in each of the banner's title slots, and the banner's CRC
 * recomputed. Refuses a ROM whose header names no banner, or a banner newer than version 1.
 */
export function writeBannerTitle(rom: Uint8Array, identity: { title: string; author: string }): Uint8Array {
  const view = new DataView(rom.buffer, rom.byteOffset, rom.byteLength);
  if (rom.length < BANNER_OFFSET_FIELD + 4) throw new Error("repack dsi: the ROM has no header");
  const banner = view.getUint32(BANNER_OFFSET_FIELD, true);
  if (!banner || banner + CRC_END > rom.length) throw new Error("repack dsi: the ROM's banner is missing or truncated");
  const version = view.getUint16(banner, true) & 0xff;
  if (version !== 1) throw new Error(`repack dsi: the ROM's banner is version ${version}; this repack writes version 1 only`);

  const out = rom.slice();
  const outView = new DataView(out.buffer);
  const units = bannerTitleUnits(identity.title, identity.author);
  for (let language = 0; language < TITLE_LANGUAGES; language++) {
    const slot = banner + TITLE_OFFSET + language * TITLE_BYTES;
    out.fill(0, slot, slot + TITLE_BYTES);
    units.forEach((unit, index) => outView.setUint16(slot + index * 2, unit, true));
  }
  const crc = bannerCrc16(out.subarray(banner + CRC_START, banner + CRC_END));
  outView.setUint16(banner + CRC_FIELD, crc, true);
  return out;
}
