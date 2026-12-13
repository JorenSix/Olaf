"""Detection and open-set identification use different positive numerators."""

import math
import random
from collections import defaultdict, Counter
from itertools import groupby


WINDOW_SECONDS = 1024 / 16000
EPSILON = 1e-10


def classify(q, matches, threshold, minimum_support=1):
    ranked = []
    for hit in matches:
        if hit["match_count"] < minimum_support:
            continue
        score = hit.get("score", hit["match_count"])
        a = hit.get("time_factor", 1.0)
        p = hit.get("pitch_factor", 1.0)
        b = hit["reference_offset"] if "reference_offset" in hit else hit["reference_start"] - a * hit["query_start"]
        if not all(map(math.isfinite, (score, a, p, b))) or a <= 0 or p <= 0:
            raise ValueError("invalid match")
        ranked.append(
            dict(
                hit,
                score=score,
                correct=hit["path"] == q["id"],
                offset_error=abs(b - q["start"] / 16000),
                time_error_pct=100 * abs(a / q["a"] - 1)
                if "time_factor" in hit
                else None,
                pitch_error_cents=1200 * abs(math.log2(p / q["p"]))
                if "pitch_factor" in hit
                else None,
            )
        )
    ranked.sort(key=lambda hit: -hit["score"])
    best = ranked[0] if ranked else {}
    accepted = bool(best and best["score"] >= threshold)
    localized = best.get("correct", False) and best["offset_error"] <= WINDOW_SECONDS + EPSILON
    if not q["indexed"]:
        outcome = "fp" if accepted else "tn"
    elif not accepted:
        outcome = "fn"
    elif not best["correct"]:
        outcome = "wrong"
    elif not localized:
        outcome = "mislocalized"
    else:
        outcome = "tp"
    return dict(
        outcome=outcome,
        score=best.get("score"),
        localized=localized,
        top5=any(
            hit["correct"] and hit["score"] >= threshold and hit["offset_error"] <= WINDOW_SECONDS + EPSILON
            for hit in ranked[:5]
        ),
        candidates=ranked,
    )


def ratio(num, den):
    return num / den if den else None


def roc(rows):
    positives = sum(r["indexed"] for r in rows)
    negatives = len(rows) - positives
    if not positives or not negatives:
        return [], {}
    tp = fp = identified = 0
    points = [dict(threshold="above_max", fpr=0, tpr=0, dir=0)]
    candidates = sorted(
        (r for r in rows if r["score"] is not None), key=lambda r: -r["score"]
    )
    for score, batch in groupby(candidates, key=lambda r: r["score"]):
        for r in batch:
            tp += r["indexed"]
            fp += not r["indexed"]
            identified += r["indexed"] and r["localized"]
        points.append(
            dict(
                threshold=score,
                tpr=tp / positives,
                fpr=fp / negatives,
                dir=identified / positives,
            )
        )
    # No-candidate cases tie below every returned score. This synthetic endpoint
    # completes the detection integral, but is not a usable operating point.
    end = points + [dict(threshold="below_missing", fpr=1, tpr=1)]
    auc = partial = 0
    eer = None
    for u, v in zip(end, end[1:]):
        dx = v["fpr"] - u["fpr"]
        dy = v["tpr"] - u["tpr"]
        auc += dx * (u["tpr"] + dy / 2)
        if dx and u["fpr"] < 0.01:
            width = min(dx, 0.01 - u["fpr"])
            partial += width * (u["tpr"] + width * dy / (2 * dx))
        if dx + dy and u["fpr"] + u["tpr"] <= 1 <= v["fpr"] + v["tpr"]:
            eer = u["fpr"] + dx * (1 - u["tpr"] - u["fpr"]) / (dx + dy)
    return points, dict(
        auc=auc,
        partial_auc_01=partial,
        eer=eer,
        dir_at_01=max(p["dir"] for p in points if p["fpr"] <= 0.01),
    )


def quantiles(values):
    data = sorted(v for v in values if v is not None)
    if not data:
        return {}
    return {
        f"p{x}": data[math.ceil(x * len(data) / 100) - 1] for x in [50, 90, 95, 99, 100]
    }


def summarize(rows):
    valid = [r for r in rows if "failure" not in r]
    points, extra = roc(valid)
    counts = Counter(r["outcome"] for r in valid)
    positives = sum(r["indexed"] for r in valid)
    negatives = len(valid) - positives
    correct = [
        r["candidates"][0] for r in valid if r["outcome"] in ("tp", "mislocalized")
    ]
    independent = len({r["group"] for r in valid if not r["indexed"]})
    tp = counts["tp"]
    accepted = tp + counts["fp"] + counts["wrong"] + counts["mislocalized"]
    stats = dict(
        queries=len(rows),
        errors=len(rows) - len(valid),
        counts=dict(counts),
        positive_groups=len({r["group"] for r in valid if r["indexed"]}),
        positive=positives,
        negative=negatives,
        negative_groups=independent,
        dir=ratio(tp, positives),
        fpir=ratio(counts["fp"], negatives),
        top5=ratio(sum(r["indexed"] and r["top5"] for r in valid), positives),
        precision=ratio(tp, accepted),
        recall=ratio(tp, positives),
        f1=ratio(2 * tp, accepted + positives),
        # Default FFT hop and window at 16 kHz. Allow sub-nanosecond
        # cancellation when subtracting two floating-point timestamps.
        dir_8ms=ratio(sum(c["offset_error"] <= 0.008 + 1e-10 for c in correct), positives),
        dir_64ms=ratio(sum(c["offset_error"] <= 0.064 + 1e-10 for c in correct), positives),
        dir_100ms=ratio(sum(c["offset_error"] <= 0.1 + EPSILON for c in correct), positives),
        dir_250ms=ratio(sum(c["offset_error"] <= 0.25 for c in correct), positives),
        dir_1s=ratio(sum(c["offset_error"] <= 1 for c in correct), positives),
        latency_ms=quantiles(r["latency_ms"] for r in valid),
        **extra,
    )
    if independent and not counts["fp"]:
        stats["zero_fp_upper_95"] = 1 - 0.05 ** (1 / independent)
    for key in ("time_error_pct", "pitch_error_cents", "offset_error"):
        stats[key] = quantiles(hit[key] for hit in correct)
    return stats, points


def bootstrap(rows, indexed, repeats=500):
    groups = defaultdict(list)
    for row in rows:
        if "failure" not in row and row["indexed"] == indexed:
            groups[row["group"]].append(row["outcome"] == ("tp" if indexed else "fp"))
    if len(groups) < 2:
        return None
    samples = [(sum(v), len(v)) for v in groups.values()]
    rng = random.Random(42)
    rates = []
    for _ in range(repeats):
        successes, total = zip(*rng.choices(samples, k=len(samples)))
        rates.append(sum(successes) / sum(total))
    rates.sort()
    return [rates[int(q * repeats)] for q in (0.025, 0.975)]
