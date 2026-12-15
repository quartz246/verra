# Skill history: notes written as each early skill was deployed (Dec 12-13)
- shaft_v1.c  agent job 20261212-234324-shaft (2 gate runs). Fails the later -Werror gate (2 warnings); kept as written, not in use.
- shaft_v2.c  agent job 20261212-235349-shaft (1 gate run, under -Werror). Fresh seeds 31-33, 600 lines/arm, simulated world, Linux build:
              done 88.8% -> 100.0%, first try 29.5% -> 98.5%, tries/line 2.62 -> 1.02, exceptions 67 -> 0 (agent/jobs/shaft_v1b_fresh_seeds.txt).
Only change by the harness in any file: the #include line for verra_skill.h.
- polybag_v1.c agent job (2 gate runs). Passed the first, too-lenient gate with a result inside the noise (done 97% vs 94%, tries/line 2.65 vs 2.66 on gate seeds); the agent said so itself. NOT a win, not in use. The gate now demands a clear margin.
- polybag_v2.c agent job (2 gate runs, stricter gate). Fresh seeds 31-33, 600 lines/arm, simulated, Linux: done 92.0% [89.6,93.9] -> 96.8% [95.1,98.0], exceptions 48 -> 19, BUT tries/line 2.60 -> 3.33 and first try unchanged (35.7 -> 34.3); plan round trip max 29.7 ms of the 50 ms budget. A trade: fewer exceptions for more tries. Mixed result, say so.
