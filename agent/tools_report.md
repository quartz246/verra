# New tools proposed by the analyst agent

From 5.77 hours of the shift on the QNX floor (warehouse simulated). Written 2026-12-14 00:24.

Most misses come from two places: suction failing on the soft bags (wiring harness, parts bag), and steel panels, shafts and spanners that neither today's cup nor today's fingers hold well. Three tools aimed at these would address 3,606 recorded misses: a twin bellows cup, a switchable magnet, and soft wide fingers.

**1. Twin bellows cup (suction): 2 cups, 40 mm diameter, 20 mm bellows travel, 120 mm apart**
- **For:** wiring_harness, parts_bag.
- **Removes (1,518 misses):**
  - Harness: "curved surface, no seal" 1267, "peeled off" 20, "across an edge" 10.
  - Parts bag: peeled 179, curved 36, edge 6.
- **Why:** the bellows fold onto the bag's curve and seal. Two cups hold both ends, so the heavy end (0.65 kg of parts) cannot peel off.
- **Won't fix:** "pushed into a taller item" (15), or any finger misses.
- **Risk:** the bags are porous. How much air leaks through is not known from this data.

**2. Switchable magnet: 25 × 60 mm face, about 100 N pull**
- **For:** lean_panel, shaft, spanner (all steel).
- **Removes (1,159 misses):**
  - Panel: peeled 445, on-edge 127+23, twisted 5.
  - Shaft: twisted 242, curved 122, edge 26.
  - Spanner: edge 109, twisted 60.
- **Why:** it holds any steel face, whether leaning, curved or narrow, with no seal needed. The 25 mm face fits the spanner shank. Placed at the centre of mass, the item cannot twist. Items weigh at most 1.0 kg, so the margin is about 10×.
- **Won't fix:** "caught two items" on panel (116) and spanner (32).
- **Risk:** it may lift a touching neighbour. Hold on the round 44 mm shaft is weaker than on a flat face.

**3. Soft wide fingers: 150 mm opening, 100 mm long, 50 mm silicone pads, thin tips**
- **For:** parts_bag, wiring_harness, spanner.
- **Removes (929 misses):**
  - Parts bag: slipped 334, twisted 299, no room 203.
  - Harness: slipped 53, no room 2.
  - Spanner: slipped 29, no room 9.
- **Why:** the soft pads grip more area. The wide pads resist the twist from the heavy end. The thin tips slide between overlapping bags. The 150 mm opening clears the 130 mm bag width.
- **Won't fix:** "closed on nothing" (38) or double picks.
- **Risk:** long thin fingers may bend, or the wider opening may hit the tote wall.

**Testing**
- Fill bench totes as the supplier notes describe: bags overlapping, panels leaning, shafts crossing.
- Run each new tool against today's tool on the same kinds, about 200 picks each. Compare first-try % and misses per cause.
- Suction: run a vacuum hold check on both bags first.
- Magnet: count double picks on panel and shaft, and confirm clean release.

```json
[
 {"name":"Twin bellows cup","family":"suction","numbers":{"cup_diameter_mm":40,"cups":2,"bellows_travel_mm":20,"cup_spacing_mm":120},"for_kinds":["wiring_harness","parts_bag"],"misses_addressed":1518},
 {"name":"Switchable steel magnet","family":"magnet","numbers":{"face_mm":"25x60","pull_force_N":100},"for_kinds":["lean_panel","shaft","spanner"],"misses_addressed":1159},
 {"name":"Soft wide fingers","family":"fingers","numbers":{"max_opening_mm":150,"finger_length_mm":100,"pad_width_mm":50,"pad_material":"soft silicone"},"for_kinds":["parts_bag","wiring_harness","spanner"],"misses_addressed":929}
]
```
