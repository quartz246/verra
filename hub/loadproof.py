"""Under-load proof for the visitor page (organisers' rule, Dec 13: measurements of OUR software only, one platform).
build(run_dir) -> summary of one recorded run with background load: load size and duration from the ramp's own `stress`
lines, safety-distance breaks from brain `collision` events, order lines finished from the last brain `metric`.
Nothing is compared with another platform; a run whose target is not QNX is refused."""
import json, os

_CACHE = {}


def build(run_dir):
    p = os.path.join(run_dir, "telemetry.jsonl")
    try:
        st = os.stat(p)
    except OSError:
        return None
    key = (p, st.st_size, st.st_mtime)
    if key in _CACHE:
        return _CACHE[key]
    target = None
    try:
        with open(os.path.join(run_dir, "meta.json")) as fh:
            meta = json.load(fh)
        target = meta.get("target")
    except (OSError, ValueError):
        meta = {}
    first = last = None; wpv = workers = vcpus = None; breaks = 0; lines = None; min_sep = None; orders = None
    with open(p, "rb") as fh:
        for raw in fh:
            if b'"k":"stress"' in raw or b'"k":"collision"' in raw or b'"k":"metric"' in raw or (target is None and b'"k":"map"' in raw):
                try:
                    m = json.loads(raw)
                except ValueError:
                    continue
                k = m.get("k")
                if k == "stress" and m.get("src") == "ramp" and not m.get("warmup") and m.get("workers_per_vcpu"):
                    first = first or m.get("rx"); last = m.get("rx")
                    wpv, workers, vcpus = m.get("workers_per_vcpu"), m.get("workers"), m.get("vcpus")
                elif k == "collision" and m.get("src") == "brain":
                    breaks += 1
                elif k == "metric" and m.get("src") == "brain":
                    lines = m.get("lines_done", lines); orders = m.get("orders_done", orders)
                    if m.get("min_sep_m") is not None:
                        min_sep = m.get("min_sep_m")
                elif k == "map" and target is None and m.get("target"):
                    target = m.get("target")
    if not first or not (target or "").startswith("qnx"):
        out = None
    else:
        out = {"run": os.path.basename(run_dir), "target": target, "workers_per_vcpu": wpv, "workers": workers, "vcpus": vcpus,
               "load_s": round((last - first) / 1e9), "safety_breaks": breaks, "lines_done": lines, "orders_done": orders,
               "min_sep_m": min_sep, "source": "ramp stress lines, brain collision events, last brain metric"}
    _CACHE.clear(); _CACHE[key] = out
    return out
