// Only a worker has the network. It fetches the top Hacker News story and
// publishes it to the UI: `{}` while loading, then the story or an error.
import { FactKind, io, ResourceStatus } from "@pocketjs/framework/io";
import { utf8Text } from "@pocketjs/framework/io/mqtt";
import { settle, sleep } from "@pocketjs/framework/worker";

const API = "https://hacker-news.firebaseio.com/v0";
const story = io.channel("story");

/** The JSON as ASCII, with `\u` escapes, so that the UI needs no UTF-8 decoder. */
function publish(value: { title?: string; detail?: string; error?: string }): void {
  const json = JSON.stringify(value).replace(/[^\x20-\x7e]/g, (char) => `\\u${char.charCodeAt(0).toString(16).padStart(4, "0")}`);
  story.publish(Uint8Array.from(json, (char) => char.charCodeAt(0)));
}

async function get(path: string): Promise<any> {
  const request = io.http("http").open({ url: `${API}/${path}.json`, timeoutMs: 10_000, maxBytes: 65_536 });
  const id = request.submit();
  if (id < 0) {
    request.close();
    throw new Error("the request could not start");
  }
  // Closing ends the loop below, also for a request that failed without an end
  // fact. The turn in between lets the loop read what came with the completion.
  const completion = settle(id);
  void completion.then(() => sleep(0)).then(() => request.close());
  const head: number[] = [];
  const body: number[] = [];
  let failure = "";
  for await (const fact of request.observe()) {
    if (fact.kind === FactKind.headers) head.push(...fact.data);
    else if (fact.kind === FactKind.data) body.push(...fact.data);
    else if (fact.kind === FactKind.error) failure = utf8Text(fact.data);
    else if (fact.kind === FactKind.end) break;
  }
  const { status } = await completion;
  if (status !== ResourceStatus.ok) throw new Error(failure || `the request ended with status ${status}`);
  const http = JSON.parse(utf8Text(Uint8Array.from(head))).status;
  if (http !== 200) throw new Error(`the server answered ${http}`);
  return JSON.parse(utf8Text(Uint8Array.from(body)));
}

async function load(): Promise<void> {
  publish({});
  try {
    const top = await get(`item/${await get("topstories/0")}`);
    // The baked font has ASCII and the characters in the UI's source.
    const title = String(top.title).replace(/[‘’]/g, "'").replace(/[“”]/g, '"').replace(/[–—]/g, "-");
    publish({ title, detail: `${top.score} points by ${top.by}` });
  } catch (error) {
    publish({ error: String(error instanceof Error ? error.message : error).slice(0, 150) });
  }
}

async function main(): Promise<void> {
  await load();
  for await (const _ of io.channel("reload").observe()) await load();
}
main();
