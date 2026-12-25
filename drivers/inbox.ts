// The `inbox` text of the `websocket` driver interface, without framework
// imports. A provider publishes every unacknowledged message, oldest first:
//
//   <seq>|<length>:<text><length>:<text>...
//
// `seq` numbers the first message (later ones count up by one, modulo 2^32)
// and `length` is the text's length in UTF-16 code units, which is what a JS
// string's `length` counts. The application acks the last number it handled;
// the provider then leaves those messages out. A publication may hold fewer
// messages than are waiting; the rest follow after the ack.

export interface InboxBatch {
  /** Number of `messages[0]`. */
  readonly seq: number;
  readonly messages: readonly string[];
}

/** Read a publication; `null` for "" or malformed text. */
export function parseInbox(text: string): InboxBatch | null {
  const bar = text.indexOf("|");
  if (bar <= 0) return null;
  const seq = Number(text.slice(0, bar));
  if (!Number.isInteger(seq) || seq < 0 || seq > 0xffffffff) return null;
  const messages: string[] = [];
  let at = bar + 1;
  while (at < text.length) {
    const colon = text.indexOf(":", at);
    if (colon <= at) return null;
    const length = Number(text.slice(at, colon));
    if (!Number.isInteger(length) || length < 0 || colon + 1 + length > text.length) return null;
    messages.push(text.slice(colon + 1, colon + 1 + length));
    at = colon + 1 + length;
  }
  return { seq, messages };
}

/** Write a publication (JS providers; tests). `""` when there are no messages. */
export function formatInbox(seq: number, messages: readonly string[]): string {
  if (!messages.length) return "";
  return `${seq >>> 0}|${messages.map((m) => `${m.length}:${m}`).join("")}`;
}

/** `a` comes after `b` in sequence order (wrap-around safe). */
export function seqAfter(a: number, b: number): boolean {
  return ((a - b) | 0) > 0;
}

/**
 * The receiving side: hand it each publication, it returns the messages not
 * seen before and the number to ack (`undefined` when nothing new arrived).
 */
export class InboxReader {
  private last = 0; // providers number from 1

  read(text: string): { messages: string[]; ack: number | undefined } {
    const batch = parseInbox(text);
    if (!batch) return { messages: [], ack: undefined };
    const fresh: string[] = [];
    let ack: number | undefined;
    batch.messages.forEach((message, i) => {
      const seq = (batch.seq + i) >>> 0;
      if (this.last !== 0 && !seqAfter(seq, this.last)) return;
      fresh.push(message);
      this.last = seq;
      ack = seq;
    });
    return { messages: fresh, ack };
  }
}

/** Queue of a JS provider: number, keep until acked, publish. */
export class InboxQueue {
  private next = 1;
  private readonly pending: { seq: number; text: string }[] = [];

  constructor(private readonly capacity = 64) {}

  /** False when full (the message is dropped). */
  push(text: string): boolean {
    if (this.pending.length >= this.capacity) return false;
    this.pending.push({ seq: this.next, text });
    this.next = (this.next + 1) >>> 0 || 1;
    return true;
  }

  ack(seq: number): void {
    while (this.pending.length && !seqAfter(this.pending[0]!.seq, seq)) this.pending.shift();
  }

  publication(): string {
    return this.pending.length ? formatInbox(this.pending[0]!.seq, this.pending.map((p) => p.text)) : "";
  }
}
