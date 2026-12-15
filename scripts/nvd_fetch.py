# Fetch the full NVD CVE catalogue (public domain, US Gov) page by page and keep a slim record per CVE.
# Output: dl/nvd/page-NNNN.jsonl.gz  (one JSON object per line)
import gzip, json, os, sys, time, urllib.request

OUT = sys.argv[1]
os.makedirs(OUT, exist_ok=True)
API = "https://services.nvd.nist.gov/rest/json/cves/2.0?resultsPerPage=2000&startIndex=%d"
UA = {"User-Agent": "ReconX-OSINT/5.8 (intel database builder)"}


def get(url):
    for i in range(8):
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=120) as r:
                return json.loads(r.read())
        except Exception as e:
            print("retry", i, url, e, flush=True)
            time.sleep(10 + i * 10)
    raise SystemExit("gave up on " + url)


def slim(c):
    d = next((x["value"] for x in c.get("descriptions", []) if x.get("lang") == "en"), "")
    best = None
    m = c.get("metrics", {})
    for k, ver in (("cvssMetricV40", "4.0"), ("cvssMetricV31", "3.1"), ("cvssMetricV30", "3.0"), ("cvssMetricV2", "2.0")):
        for x in m.get(k, []):
            cd = x.get("cvssData", {})
            sev = cd.get("baseSeverity") or x.get("baseSeverity") or ""
            if best is None or x.get("type") == "Primary":
                best = (cd.get("baseScore"), sev, cd.get("vectorString", ""), ver)
            if x.get("type") == "Primary":
                break
        if best:
            break
    cwes = sorted({dd["value"] for w in c.get("weaknesses", []) for dd in w.get("description", []) if dd.get("value", "").startswith("CWE-")})
    prods = []
    for cf in c.get("configurations", []):
        for n in cf.get("nodes", []):
            for cm in n.get("cpeMatch", []):
                p = cm.get("criteria", "").split(":")
                if len(p) > 5:
                    vp = p[3] + ":" + p[4]
                    if vp not in prods:
                        prods.append(vp)
    refs = c.get("references", [])
    exp = [r["url"] for r in refs if "Exploit" in r.get("tags", [])][:3]
    return {"id": c["id"], "pub": c.get("published", "")[:10], "mod": c.get("lastModified", "")[:10], "st": c.get("vulnStatus", ""),
            "d": d[:600], "s": best[0] if best else None, "sev": best[1] if best else "", "vec": best[2] if best else "", "ver": best[3] if best else "",
            "cwe": cwes[:4], "p": prods[:12], "nref": len(refs), "exp": exp, "kev": 1 if c.get("cisaExploitAdd") else 0}


start = 0
total = None
while total is None or start < total:
    fn = os.path.join(OUT, "page-%04d.jsonl.gz" % (start // 2000))
    if os.path.exists(fn):
        start += 2000
        if total is None:
            total = get(API % 0)["totalResults"]
            time.sleep(6.5)
        continue
    j = get(API % start)
    total = j["totalResults"]
    with gzip.open(fn + ".tmp", "wt") as f:
        for v in j.get("vulnerabilities", []):
            f.write(json.dumps(slim(v["cve"]), separators=(",", ":")) + "\n")
    os.replace(fn + ".tmp", fn)
    print("page", start // 2000, "of", total // 2000, flush=True)
    start += 2000
    time.sleep(6.5)
print("done", total)
