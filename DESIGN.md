# Verra page design (v1, Dec 13; owner: Fable). Owner's words: "get design skill dont use black background".

Subject: a live control room for a robot warehouse. Audience: a QNX judge with two minutes. The page's single job:
show a warehouse being run, and let the viewer check any number. Treatment: a calm, light instrument panel - the
look of a lab report, not a gaming dashboard. The 3D floor is already light (the film's look); the page now matches it.

## Tokens (define once in :root; everything else uses them)
/* layout: one screen per mode; floor left 70%, a narrow rail right; 8 px spacing unit; 1 px lines, no glow */
:root {
  color-scheme: light;
  --bg:        #f3f5f4;   /* page: cool paper, slight teal bias */
  --surface:   #ffffff;   /* cards, plots, drawers */
  --surface-2: #e9eeec;   /* wells, table stripes, inactive tabs */
  --line:      #d5dcda;   /* 1 px borders and plot grids */
  --ink:       #152120;   /* text */
  --ink-2:     #53625f;   /* secondary text, axis labels */
  --ink-3:     #8a9794;   /* disabled, footnotes (never for numbers) */
  --accent:    #00766c;   /* the one accent: active tab, primary button, focus ring, the followed order */
  --accent-soft: #d6efea; /* accent wash: selected rows, zone tint */
  /* status - reserved, always with an icon and a word, never used as a series colour */
  --good: #0aac23; --warning: #fbb315; --serious: #f18a59; --critical: #dc3c3d;
  /* chart series, fixed order, never cycled; a 9th series folds into "other" */
  --s1:#257de0; --s2:#f47230; --s3:#00b894; --s4:#f2a600; --s5:#ee7fac; --s6:#008a17; --s7:#6a4ce2; --s8:#ec4647;
  /* sequential (heatmap): one hue, light to dark */
  --q1:#cce3fd; --q2:#9dc8f7; --q3:#6aabf1; --q4:#338ced; --q5:#2370cd; --q6:#0f4a96;
}
No dark theme for now (a page that commits to one visual world may stay single-theme): set background and every
colour explicitly so an OS dark mode cannot flip it. No black or near-black surfaces anywhere, including the
bottom bar, the code viewer (light code theme) and the terminal-style logs.

## Type
Display and numbers: IBM Plex Sans (600 for headline numbers, tabular-nums). Body: IBM Plex Sans 400/500.
Code and raw messages: IBM Plex Mono. Vendor the woff2 files under site/vendor/ (SIL OFL, note it in the vendor
README); fallback stack system-ui, "Segoe UI", sans-serif / ui-monospace, monospace. Scale: 12 / 14 / 16 / 20 / 28 / 44 px
only. Labels sentence case, no all-caps blocks except the three floor zone names.

## Layout rules
- One accent. Colour is for meaning: accent = what you are following or can press; status colours = state; series
  colours = identity in a chart. Everything else is ink on paper.
- Cards: white, 1 px --line border, 10 px radius, no shadows except the focus drawer (one soft shadow).
- Summary before detail in every mode: the one number or sentence that answers "is it working?" sits top left.
- Text wears text tokens, never a series colour. Numbers right-aligned with units; the same number format everywhere.
- Buttons look like buttons (filled accent for the primary, outlined for the rest); destructive = outlined critical.
- Keyboard focus visible (2 px accent ring); respect prefers-reduced-motion (Director flights become cuts).

## Charts (ANALYZE) - follow the dataviz skill's procedure, in its order
1. Form first: a headline number where the point is one number; bars for comparisons; a line for change over time;
   a heatmap only for the floor. Never two y-axes.
2. Colour by job: identity = --s1.. in fixed order (robot states in the validated fixed order: carrying s1, waiting s2, driving empty s3,
   loading s4, idle = --surface-2 with a border); magnitude = the --q ramp; state = status tokens with icon + word.
3. Run the skill's validator on the palettes actually used (node scripts/validate_palette.js "<hex,...>" --mode light)
   and fix anything that fails; say in your report that you ran it and what it printed.
4. Marks: 2 px lines, bars with 4 px rounded data ends on a baseline, 2 px surface gap between stacked or adjacent
   fills, faint --line grid, axes in --ink-2, direct labels on the few marks that matter (never a number on every
   point), a legend when there are two or more series.
5. Hover on every plot: crosshair + tooltip on lines, per-mark tooltip on bars and cells; a "table" toggle per plot
   next to CSV.
6. Each plot keeps its honest footer: n, platform (Linux / QNX emulator / QNX on Pi 4), how it is measured.
   Confidence intervals drawn as thin whiskers; products with n < 10 greyed and marked "too few picks".
Fix on today's ANALYZE: the pick-success plot shows products with 1-2 picks as 0% bars (misleading) - sort by n,
grey small n; the utilisation plot's per-robot stripes are unreadable - make it one fleet bar plus a compact
table; the arm-cycle card mixes two histograms with no axes - split or label; the safety plot's flat line needs
its y-axis to start near the limit (0.70 m contact line drawn) so the margin is visible.

## Floor
Light concrete floor, white robots, the teal accent only on the arm stripes and the followed order's path.
Zone names STORAGE / PICKING / SHIPPING painted flat on the floor in --ink-2 at 60% opacity (not floating pills);
shipping gets a dock door and a truck shape so it reads without its label.
