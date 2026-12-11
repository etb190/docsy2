#!/usr/bin/env python3
"""diffwords.py: run KillerPDF's oracle and docsy's port on the same PDFs and
diff their word lists (text, order, boxes). A divergence is either a port bug
or an oracle behavior the port must replicate.

usage: python3 diffwords.py <pdf-or-dir> [--pages N] [--tol 0.5] [--dump-dir D]
"""
import subprocess, sys, os, tempfile, argparse, math

ORACLE = "/home/z/my-project/killer_oracle/killerworddump/bin/Release/net10.0/killerworddump.dll"
DOCSY = "/tmp/docsydump"
DOTNET = "/tmp/dotnet/dotnet"

def run_oracle(path):
    r = subprocess.run([DOTNET, ORACLE, path], capture_output=True, text=True, timeout=120)
    return parse(r.stdout.splitlines())

def run_docsy(path):
    r = subprocess.run([DOCSY, path], capture_output=True, text=True, timeout=120)
    return parse(r.stdout.splitlines())

def parse(lines):
    """-> {page: {'w': [(text, l, b, r, t)], 'l': [...], 'wpx':, 'hpx':}} or
    {'ERR':...}/{'ENCRYPTED':...}"""
    doc = {}
    mode = None
    for ln in lines:
        f = ln.split("\t")
        if f[0] == "ERR":
            return {"ERR": f[1] + " " + (f[2] if len(f) > 2 else "")}
        if f[0] == "ENCRYPTED":
            return {"ENCRYPTED": True}
        if f[0] == "PAGES":
            continue
        if f[0] == "PAGE":
            mode = "w"
            doc.setdefault(int(f[1]), {"w": [], "l": [], "wpx": float(f[2]), "hpx": float(f[3])})
            continue
        if f[0] == "PAGEERR":
            doc.setdefault(int(f[1]), {"w": [], "l": [], "err": f[2]})
            continue
        if f[0] in ("W", "L"):
            page = max(doc) if doc else 0
            nums = tuple(float(x) for x in f[2:6]) if len(f) >= 6 else None
            doc[page][f[0].lower()].append((f[1],) + (nums or ()))
    return doc

def close(a, b, tol):
    return all(abs(x - y) <= tol for x, y in zip(a, b))

def diff_pdf(path, tol, report):
    o, d = run_oracle(path), run_docsy(path)
    name = os.path.basename(path)
    if "ERR" in o or "ERR" in d:
        report.append((name, "OPEN", f"oracle={'ERR' if 'ERR' in o else 'ok'} docsy={'ERR' if 'ERR' in d else 'ok'}"))
        return
    opages, dpages = set(o) - {0}, set(d) - {0}
    if opages != dpages:
        report.append((name, "PAGES", f"oracle={sorted(opages)} docsy={sorted(dpages)}"))
        common = opages & dpages
    else:
        common = opages
    for p in sorted(common):
        ow, dw = o[p].get("w", []), d[p].get("w", [])
        # compare word text sequence first (order + segmentation)
        ot = [w[0] for w in ow]
        dt = [w[0] for w in dw]
        if ot != dt:
            # find first index where they differ for the report
            i = next((k for k in range(min(len(ot), len(dt))) if ot[k] != dt[k]), min(len(ot), len(dt)))
            report.append((name, f"p{p}:WORDS", f"n={len(ot)} vs {len(dt)}; first diff at {i}: oracle={ot[i:i+3]} docsy={dt[i:i+3]}"))
        # boxes: compare per matching index where text matched
        for k in range(min(len(ow), len(dw))):
            if ow[k][0] != dw[k][0]:
                continue
            if not close(ow[k][1:5], dw[k][1:5], tol):
                report.append((name, f"p{p}:BOX", f"word {dw[k][0]!r}: oracle=({ow[k][1]:.1f},{ow[k][2]:.1f},{ow[k][3]:.1f},{ow[k][4]:.1f}) docsy=({dw[k][1]:.1f},{dw[k][2]:.1f},{dw[k][3]:.1f},{dw[k][4]:.1f})"))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("target")
    ap.add_argument("--tol", type=float, default=0.5)
    ap.add_argument("--max-report", type=int, default=40)
    a = ap.parse_args()
    targets = []
    if os.path.isdir(a.target):
        for fn in sorted(os.listdir(a.target)):
            if fn.lower().endswith(".pdf"):
                targets.append(os.path.join(a.target, fn))
    else:
        targets = [a.target]
    report = []
    for t in targets:
        try:
            diff_pdf(t, a.tol, report)
        except subprocess.TimeoutExpired:
            report.append((os.path.basename(t), "TIMEOUT", ""))
        except Exception as e:
            report.append((os.path.basename(t), "HARNESS", str(e)))
    # summarize
    from collections import Counter
    kinds = Counter(r[1] for r in report)
    print(f"== {len(targets)} files, {len(report)} divergences ==")
    for k, v in kinds.most_common():
        print(f"  {k}: {v}")
    for r in report[:a.max_report]:
        print(f"  [{r[0]}] {r[1]}: {r[2]}")
    if len(report) > a.max_report:
        print(f"  ... and {len(report) - a.max_report} more")

if __name__ == "__main__":
    main()
