// The `inbox` text of the `peer` driver interface, without framework imports.
// A provider publishes every unacknowledged message, oldest first:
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

/** `a` comes after `b` in sequence order (wrap-around safe). */
export function seqAfter(a: number, b: number): boolean {
  return ((a - b) | 0) > 0;
}

/**
 * The receiving side: takes each publication and gives every message once, in
 * order, to the handlers registered at that time. Without a handler nothing
 * is acknowledged, so the messages wait in the provider.
 */
export class InboxReader {
  private text = "";
  private last = 0; // providers number from 1
  private readonly handlers = new Set<(message: string) => void>();

  constructor(private readonly ack: (seq: number) => void) {}

  publish(text: string): void {
    this.text = text;
    this.deliver();
  }

  /** Register `handler`; the messages that wait follow with the next `deliver()`. */
  on(handler: (message: string) => void): () => void {
    this.handlers.add(handler);
    return () => void this.handlers.delete(handler);
  }

  deliver(): void {
    if (!this.handlers.size) return;
    const batch = parseInbox(this.text);
    if (!batch) return;
    const fresh = batch.messages.filter((_, i) => this.last === 0 || seqAfter(batch.seq + i, this.last));
    if (!fresh.length) return;
    this.last = (batch.seq + batch.messages.length - 1) >>> 0;
    this.ack(this.last);
    for (const message of fresh) for (const handler of [...this.handlers]) handler(message);
  }
}
