# Accessibility review of the page

29 December 2026, by inspection of the built page in headless Chromium and Firefox. It covers what the automated rules leave open. No screen reader and no person with a disability took part; both remain to be done.

| Checked | How | Result |
|---|---|---|
| Contrast that axe could not decide | Computed for every text on nine screens in both modes and themes, including text over translucent depth bars | Lowest real pair 5.8:1 in light and 6.3:1 in dark; 4.5:1 is required |
| Reading order and names | Read the accessibility tree of the overview from start to end | Two findings, below |
| Zoom to 400% | 1280 px at 400%, which is 320 px, with steps, focus and the details drawer in use | Content reflows. Only labelled tables scroll sideways |
| Focus | Followed the focus through the overview and into a chart | Always visible, in reading order. A new screen moves the focus to its content |
| Charts without a pointer | Read points with the arrow keys; opened tables | Same values as with a pointer |
| Motion | Looked for movement that starts by itself | None. Playback starts only on request and stops on leaving the screen |
| Colour | Looked for state shown by colour alone | None. States carry a word and a pattern, series a dash or a shape |

## Findings, fixed

- The description of the timeline referred to a list that the overview does not have. It now says when each partition was not ready.
- The two partitions were read as one run of text. Each is now a named group.
- Step buttons were announced differently from their visible text. The visible text now starts the name.
- After a restart of a crashed engine, the recording stayed unusable. It is now made again.

## After the redesign, 30 December 2026

The colours changed, so the contrast was computed again from the colour tokens, on every surface and over the depth bars of the order book. The lowest text pair is 5.5:1 in light and 6.2:1 in dark. Borders of controls reach 4.4:1 and the focus ring 5.8:1, where 3:1 is required. The automated rules, keyboard and layout checks were repeated in three browsers. The rest of the table above was not repeated by hand.

## Open

- A test with a screen reader, at least Orca with Firefox and VoiceOver with Safari.
- A test on a phone with touch and with large system text.
