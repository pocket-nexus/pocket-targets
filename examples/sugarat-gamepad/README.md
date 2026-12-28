# Sugarat gamepad example

Two (or more) [Sugarat round badges](../../targets/sugarat-esp32s3-round/) act as controllers for a game in a
browser. Each badge joins Wi-Fi and keeps a link to a relay on a computer in the same network; the relay
serves the game page and passes messages between the badges and the page.

```
 badge P1 ─┐  ws://<lan-ip>:8787/pad                       ┌─ browser: http://<lan-ip>:8787/
 badge P2 ─┴──────────────► relay/server.ts (Bun) ◄─────────┘  ws://<lan-ip>:8787/game
```

| Part | File | What it does |
| --- | --- | --- |
| Badge app | `app.tsx` | drag anywhere = stick (-1..1), key click = button A, long press = traffic benchmark |
| Firmware | `pocket.host.config.ts` | `espIdfWifi` and `espIdfPeer`: the network and the relay it links to |
| Relay | `relay/server.ts` | numbers the pads P1, P2, …; forwards input to the page and `buzz` to a pad; logs traffic per pad |
| Game | `relay/game.html` | one dot per badge; coins; a coin taken sends `buzz`, the badge beeps |

The app uses only driver interfaces: `std.wifi`, `std.peer` (through `usePeer` from `drivers/peer.ts`),
`std.tone` and `std.button` instance `key`. It does not know the address of the relay.

## Run it

```sh
bun relay/server.ts                     # prints the game URL and the pad URL
POCKET_WIFI_SSID='<network>' POCKET_WIFI_PASSWORD='<password>' POCKET_RELAY_URL='<pad URL>' pocket build
pocket build --deploy -- --port <serial-dev>    # once per badge
```

Open the game URL in a browser. Each badge shows its player number, the Wi-Fi and relay state, the round trip
of a ping once a second, and its message counters.

- The three variables are written to `dist/` and to the image. A network that an application stored on the badge
  with `wifi.connect(persist = true)` takes precedence over `POCKET_WIFI_SSID`.
- The firmware opens the link again 2 s after it was lost.
- The relay must be reachable from the badge: same network, port 8787 open in the computer's firewall. The page
  loads from the relay over `http:`, so its `ws:` connection is same-origin.

## Messages

| Direction | Message |
| --- | --- |
| badge → relay | `{"t":"in","x":0.42,"y":-1,"a":1}` when the input changes, at most once a frame, and every 250 ms |
| badge → relay | `{"t":"ping","id":7}` once a second; `{"t":"rtt","ms":9}` with the measured round trip |
| relay → badge | `{"t":"hello","player":1,"color":"#38bdf8"}` on join; `{"t":"pong","id":7}`; `{"t":"buzz"}` |
| relay → page | `{"t":"join","player":1}`, `{"t":"leave","player":1}`, the badge's `in` with `player` added |
| page → relay | `{"t":"buzz","player":1}` |

## Measuring traffic

The relay prints one line per pad per second:

```
P1  up 61 msg/s 2.4 KiB/s  down 1 msg/s 0.0 KiB/s  rtt 7 ms
```

- A long press of the key toggles the upstream benchmark: 8 messages of 200 bytes every frame (480 msg/s,
  about 94 KiB/s at 60 fps). The `drop` counter on the badge counts messages that did not fit the send queue.
- `BENCH_DOWN=200 bun relay/server.ts` sends 200 messages/s of 200 bytes to each pad; the badge shows the
  received rate (`rx … /s`).
