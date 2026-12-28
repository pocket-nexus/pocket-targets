# E-paper MV

A 71 s film that runs on the [SF32LB57 e-paper
board](../../targets/sifli-sf32lb57-epd-gyd7n6/), under its frontlight at 100%
cool. It explains why e-paper is slow and what the board's driver does about it.
It plays once after power-on, then clears the screen and shows a list of the
chip's figures and of what PocketJS offers, which scrolls under a finger; KEY1
plays the film again, at any time. The music comes from the board's speaker. The
film runs at 120 beats a minute, 60 frames a second: 30 frames are a beat.

| Bars | Shows |
| --- | --- |
| 0–4 | The old way: a full refresh of the panel, 0.56 s, for each step of a ball |
| 4–9 | One pixel in section: 12 pushes until it is black, 43 times slower than the panel |
| 9–14 | Four pixels on one count: three wait until the first round is over |
| 14–18 | The same four, each on its own count: none waits |
| 18–23 | White is asked for after 6 pushes: the old way finishes first, the new way turns around |
| 23–28 | The moon is black and white dots while it moves; still for a second, it gets 16 grays |
| 28–31 | Both ways side by side, with the number of times each has drawn |
| 31–33 | The new way alone |
| 33–35.5 | The end |

The section and the bars are diagrams: a pixel gets darker by the same amount
with each push there, and by more with the first ones on the panel. The full
refreshes at the start are the panel's own; the left half at bar 28 is drawn like
one, in as many frames.

The list requests at least 33 ms between vertical scroll writes and lighter
moving text. A new stroke gets a black pulse, a scan at rest and then the
remaining black pulses if it stays in place. Overlapping strokes keep their
drive. The last position reaches full black without a redraw. Gesture handling
and inertia keep running at the application's 60 Hz cadence. Closing the list
resets both options for the film.

`score.ts` has the times, `app.tsx` the shots, `list.tsx` the list, `grains.ts`
the places of the ink in the section, `soundtrack/` the music, played by recorded
instruments. `fonts/` has only the characters in use, a file for each size of
Chinese text. Build and flash as described for [the
board](../../targets/sifli-sf32lb57-epd-gyd7n6/README.md#build-and-flash).
