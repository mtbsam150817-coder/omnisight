#!/usr/bin/env python3
"""Build the ReconX Intel database (reconx-intel.db) from open datasets.

Usage:  python3 -I scripts/build_intel.py <download-dir> <output.db>

Every source here is open data with a licence that allows redistribution.
No leaked, breached or stolen records are used: the breach table is the
public HIBP *catalogue* (which sites had a breach and what kinds of data),
never the records themselves.

Each input file is optional: a missing file is skipped and noted in the
`sources` table, so the database can be rebuilt with whatever is present.
"""
import csv, gzip, io, ipaddress, json, os, re, sqlite3, sys, time, zipfile
import xml.etree.ElementTree as ET

csv.field_size_limit(1 << 24)

if len(sys.argv) != 3:
    sys.exit(__doc__)
SRC, OUT = sys.argv[1], sys.argv[2]


def p(*a):
    return os.path.join(SRC, *a)


if os.path.exists(OUT):
    os.remove(OUT)
db = sqlite3.connect(OUT)
db.executescript("""
PRAGMA journal_mode=OFF; PRAGMA synchronous=OFF; PRAGMA page_size=4096;
CREATE TABLE meta(k TEXT PRIMARY KEY, v TEXT);
CREATE TABLE sources(id TEXT PRIMARY KEY, name TEXT, what TEXT, license TEXT, url TEXT,
  rows INTEGER, updated TEXT, ord INTEGER);

-- IP address to network owner (ASN) -----------------------------------
CREATE TABLE ip4(s INTEGER PRIMARY KEY, e INTEGER, asn INTEGER) WITHOUT ROWID;
CREATE TABLE ip6(s BLOB PRIMARY KEY, e BLOB, asn INTEGER) WITHOUT ROWID;
CREATE TABLE asn(asn INTEGER PRIMARY KEY, cc TEXT, org TEXT, n4 INTEGER, n6 INTEGER, addrs4 INTEGER);

-- IP geolocation (DB-IP lite): ranges are contiguous, so a start address is enough ----
CREATE TABLE geoplace(id INTEGER PRIMARY KEY, cc TEXT, region TEXT, city TEXT, lat REAL, lon REAL);
CREATE TABLE geo4(s INTEGER PRIMARY KEY, place INTEGER) WITHOUT ROWID;
CREATE TABLE geo6(s BLOB PRIMARY KEY, cc TEXT) WITHOUT ROWID;

-- Labelled networks: cloud regions, Spamhaus DROP ---------------------
CREATE TABLE net4(s INTEGER, e INTEGER, kind TEXT, provider TEXT, label TEXT, cidr TEXT);
CREATE TABLE net6(s BLOB, e BLOB, kind TEXT, provider TEXT, label TEXT, cidr TEXT);

-- Tor, botnet C2 and bad TLS certificates -----------------------------
CREATE TABLE tor(fp TEXT PRIMARY KEY, nick TEXT, flags TEXT, exit INTEGER, cc TEXT, asn TEXT,
  as_name TEXT, first_seen TEXT, contact TEXT, addrs TEXT);
CREATE TABLE tor_ip(ip TEXT, fp TEXT, exit INTEGER);
CREATE TABLE c2(ip TEXT, port INTEGER, malware TEXT, status TEXT, first_seen TEXT, last_online TEXT,
  asn INTEGER, as_name TEXT, cc TEXT);
CREATE TABLE sslbl(sha1 TEXT PRIMARY KEY, reason TEXT, listed TEXT) WITHOUT ROWID;

-- Domains and e-mail ----------------------------------------------------
CREATE TABLE rank(domain TEXT PRIMARY KEY, rank INTEGER) WITHOUT ROWID;
CREATE TABLE maildom(domain TEXT PRIMARY KEY, disposable INTEGER, free INTEGER) WITHOUT ROWID;
CREATE TABLE psl(suffix TEXT PRIMARY KEY, private INTEGER) WITHOUT ROWID;
CREATE TABLE tld(tld TEXT PRIMARY KEY, rdap TEXT, kind TEXT) WITHOUT ROWID;
CREATE TABLE breach(name TEXT PRIMARY KEY, title TEXT, domain TEXT, date TEXT, added TEXT,
  accounts INTEGER, classes TEXT, verified INTEGER, sensitive INTEGER, fabricated INTEGER,
  spam INTEGER, malware INTEGER, stealer INTEGER, about TEXT);

-- Vulnerabilities ------------------------------------------------------
CREATE TABLE exploit(eid INTEGER PRIMARY KEY, title TEXT, date TEXT, type TEXT, platform TEXT, verified INTEGER, cves TEXT);
CREATE TABLE exploit_cve(cve TEXT, eid INTEGER, PRIMARY KEY(cve, eid)) WITHOUT ROWID;
CREATE TABLE phish(domain TEXT PRIMARY KEY) WITHOUT ROWID;
CREATE TABLE website(domain TEXT, qid INTEGER, PRIMARY KEY(domain, qid)) WITHOUT ROWID;
CREATE TABLE kev(cve TEXT PRIMARY KEY, vendor TEXT, product TEXT, name TEXT, added TEXT, due TEXT,
  ransomware TEXT, about TEXT, cwes TEXT) WITHOUT ROWID;
CREATE TABLE epss(cve TEXT PRIMARY KEY, score REAL, pct REAL) WITHOUT ROWID;
-- every CVE (NVD): score, weakness, affected products, exploit references
CREATE TABLE cve(id TEXT PRIMARY KEY, pub TEXT, mod TEXT, status TEXT, score REAL, sev TEXT, vec TEXT, ver TEXT,
  cwes TEXT, products TEXT, nref INTEGER, exploits TEXT, about TEXT) WITHOUT ROWID;
CREATE TABLE cve_prod(prod TEXT, cve TEXT, PRIMARY KEY(prod, cve)) WITHOUT ROWID;
CREATE TABLE cwe(id INTEGER PRIMARY KEY, name TEXT, abstraction TEXT, about TEXT, likelihood TEXT, consequences TEXT);
CREATE TABLE capec(id INTEGER PRIMARY KEY, name TEXT, severity TEXT, likelihood TEXT, about TEXT, cwes TEXT);
-- IPs seen on many public blocklists (IPsum): lists = how many lists name it
CREATE TABLE badip(ip INTEGER PRIMARY KEY, lists INTEGER) WITHOUT ROWID;
-- postal codes (GeoNames)
CREATE TABLE postal(code TEXT, cc TEXT, place TEXT, admin1 TEXT, admin2 TEXT, lat REAL, lon REAL, PRIMARY KEY(code, cc, place)) WITHOUT ROWID;
CREATE TABLE admin1(code TEXT PRIMARY KEY, name TEXT) WITHOUT ROWID;
-- airlines by ICAO code / callsign and aircraft types (OpenFlights)
CREATE TABLE airline(icao TEXT, iata TEXT, name TEXT, callsign TEXT, country TEXT, active INTEGER);
CREATE TABLE actype(icao TEXT, iata TEXT, name TEXT);

-- Hardware, ports ------------------------------------------------------
CREATE TABLE oui(prefix TEXT PRIMARY KEY, registry TEXT, org TEXT, address TEXT) WITHOUT ROWID;
CREATE TABLE port(port INTEGER, proto TEXT, service TEXT, about TEXT);

-- Sanctions (OFAC SDN + UN Security Council) ---------------------------
CREATE TABLE sanc(src TEXT, id TEXT, name TEXT, type TEXT, program TEXT, listed TEXT, country TEXT,
  remarks TEXT, PRIMARY KEY(src, id));
CREATE TABLE sanc_name(src TEXT, id TEXT, name TEXT, kind TEXT);
CREATE TABLE sanc_addr(src TEXT, id TEXT, addr TEXT, country TEXT);
CREATE TABLE crypto(addr TEXT, coin TEXT, src TEXT, id TEXT);

-- Places ---------------------------------------------------------------
CREATE TABLE country(iso2 TEXT PRIMARY KEY, iso3 TEXT, name TEXT, capital TEXT, area REAL, pop INTEGER,
  continent TEXT, tld TEXT, currency TEXT, phone TEXT, langs TEXT, neighbours TEXT) WITHOUT ROWID;
CREATE TABLE city(id INTEGER PRIMARY KEY, name TEXT, ascii TEXT, lat REAL, lon REAL, cc TEXT,
  admin1 TEXT, pop INTEGER, tz TEXT);
CREATE TABLE airport(ident TEXT PRIMARY KEY, type TEXT, name TEXT, lat REAL, lon REAL, cc TEXT,
  region TEXT, city TEXT, icao TEXT, iata TEXT, wiki TEXT) WITHOUT ROWID;

-- Phone numbers (prefix -> carrier / place) ----------------------------
CREATE TABLE phone_carrier(prefix TEXT PRIMARY KEY, carrier TEXT) WITHOUT ROWID;
CREATE TABLE phone_geo(prefix TEXT PRIMARY KEY, place TEXT) WITHOUT ROWID;

-- Threat actors (MITRE ATT&CK) -----------------------------------------
CREATE TABLE actor(id TEXT PRIMARY KEY, kind TEXT, name TEXT, aliases TEXT, about TEXT, url TEXT,
  platforms TEXT) WITHOUT ROWID;
CREATE TABLE actor_uses(actor TEXT, tool TEXT);

-- People with public accounts (Wikidata) -------------------------------
CREATE TABLE platform(id INTEGER PRIMARY KEY, key TEXT UNIQUE);
CREATE TABLE person(qid INTEGER PRIMARY KEY, name TEXT, about TEXT, human INTEGER);
-- lh: the handle in lower case without @; handle: original spelling when it differs
CREATE TABLE account(lh TEXT, pid INTEGER, qid INTEGER, handle TEXT, PRIMARY KEY(lh, pid, qid)) WITHOUT ROWID;

-- Username sites (WhatsMyName) -----------------------------------------
CREATE TABLE site(name TEXT PRIMARY KEY, cat TEXT, url TEXT, check_url TEXT, spec TEXT) WITHOUT ROWID;

-- One full-text index over everything with a name ----------------------
CREATE VIRTUAL TABLE fts USING fts5(title, body, kind UNINDEXED, ref UNINDEXED,
  tokenize='unicode61 remove_diacritics 2', detail=column);
""")

SOURCES = []


def source(sid, name, what, lic, url, rows, updated=""):
    SOURCES.append((sid, name, what, lic, url, rows, updated, len(SOURCES)))
    print(f"  {sid:<12} {rows:>9,}  {name}", flush=True)


def has(*names):
    return all(os.path.exists(p(n)) for n in names)


def fts(rows):
    db.executemany("INSERT INTO fts(title,body,kind,ref) VALUES(?,?,?,?)", rows)


def mtime(*names):
    try:
        return time.strftime("%Y-%m-%d", time.gmtime(max(os.path.getmtime(p(n)) for n in names)))
    except OSError:
        return ""


def v6b(a):
    return ipaddress.IPv6Address(a).packed


def net_rows(cidr):
    n = ipaddress.ip_network(cidr.strip(), strict=False)
    if n.version == 4:
        return 4, int(n.network_address), int(n.broadcast_address)
    return 6, n.network_address.packed, n.broadcast_address.packed


T0 = time.time()
print("Building", OUT)

# ---------------------------------------------------------------- ip2asn
if has("ip2asn-v4.tsv.gz"):
    agg = {}
    rows = []
    for line in gzip.open(p("ip2asn-v4.tsv.gz"), "rt", encoding="utf-8", errors="replace"):
        f = line.rstrip("\n").split("\t")
        if len(f) < 5:
            continue
        asn = int(f[2])
        if asn == 0:
            continue
        s, e = int(ipaddress.IPv4Address(f[0])), int(ipaddress.IPv4Address(f[1]))
        rows.append((s, e, asn))
        a = agg.setdefault(asn, [f[3], f[4], 0, 0, 0])
        a[2] += 1
        a[4] += e - s + 1
    db.executemany("INSERT OR REPLACE INTO ip4 VALUES(?,?,?)", rows)
    n4 = len(rows)
    rows = []
    if has("ip2asn-v6.tsv.gz"):
        for line in gzip.open(p("ip2asn-v6.tsv.gz"), "rt", encoding="utf-8", errors="replace"):
            f = line.rstrip("\n").split("\t")
            if len(f) < 5 or f[2] == "0":
                continue
            asn = int(f[2])
            rows.append((v6b(f[0]), v6b(f[1]), asn))
            a = agg.setdefault(asn, [f[3], f[4], 0, 0, 0])
            a[3] += 1
        db.executemany("INSERT OR REPLACE INTO ip6 VALUES(?,?,?)", rows)
    db.executemany("INSERT INTO asn VALUES(?,?,?,?,?,?)",
                   [(k, v[0], v[1], v[2], v[3], v[4]) for k, v in agg.items()])
    fts((f"AS{k} {v[1]}", f"Autonomous system in {v[0]}", "asn", str(k)) for k, v in agg.items())
    source("ip2asn", "IPtoASN", f"{n4:,} IPv4 and {len(rows):,} IPv6 ranges mapped to {len(agg):,} networks",
           "PDDL (public domain)", "https://iptoasn.com", n4 + len(rows), mtime("ip2asn-v4.tsv.gz"))

# ---------------------------------------------------------------- DB-IP lite geolocation
if has("dbip-city.csv.gz"):
    places, rows, last = {}, [], None
    for r in csv.reader(io.TextIOWrapper(gzip.open(p("dbip-city.csv.gz")), encoding="utf-8", errors="replace")):
        if len(r) < 8 or ":" in r[0]:
            continue
        key = (r[3], r[4], r[5], round(float(r[6] or 0), 3), round(float(r[7] or 0), 3))
        pid = places.get(key)
        if pid is None:
            pid = places[key] = len(places) + 1
        if pid != last:   # neighbouring ranges in the same place merge into one
            rows.append((int(ipaddress.IPv4Address(r[0])), pid))
            last = pid
    db.executemany("INSERT INTO geoplace VALUES(?,?,?,?,?,?)", [(v, k[0], k[1], k[2], k[3], k[4]) for k, v in places.items()])
    db.executemany("INSERT OR REPLACE INTO geo4 VALUES(?,?)", rows)
    n6 = 0
    if has("dbip-country.csv.gz"):
        r6, last = [], None
        for r in csv.reader(io.TextIOWrapper(gzip.open(p("dbip-country.csv.gz")), encoding="utf-8", errors="replace")):
            if len(r) >= 3 and ":" in r[0] and r[2] != last:
                r6.append((v6b(r[0]), r[2]))
                last = r[2]
        db.executemany("INSERT OR REPLACE INTO geo6 VALUES(?,?)", r6)
        n6 = len(r6)
    source("dbip", "DB-IP Lite", f"Where an IP address is: city for {len(rows):,} IPv4 blocks ({len(places):,} places), country for IPv6",
           "CC BY 4.0 (IP Geolocation by DB-IP)", "https://db-ip.com", len(rows) + n6, mtime("dbip-city.csv.gz"))

# ---------------------------------------------------------------- cloud + drop
net = []


def add_net(cidr, kind, prov, label):
    try:
        v, s, e = net_rows(cidr)
    except ValueError:
        return
    net.append((v, (s, e, kind, prov, label, cidr.strip())))


cloud_n = 0
if has("aws.json"):
    d = json.load(open(p("aws.json")))
    for x in d["prefixes"]:
        add_net(x["ip_prefix"], "cloud", "Amazon Web Services", f'{x["service"]} · {x["region"]}')
    for x in d["ipv6_prefixes"]:
        add_net(x["ipv6_prefix"], "cloud", "Amazon Web Services", f'{x["service"]} · {x["region"]}')
if has("gcp.json"):
    for x in json.load(open(p("gcp.json")))["prefixes"]:
        add_net(x.get("ipv4Prefix") or x.get("ipv6Prefix"), "cloud", "Google Cloud", x.get("scope", ""))
if has("goog.json"):
    for x in json.load(open(p("goog.json")))["prefixes"]:
        add_net(x.get("ipv4Prefix") or x.get("ipv6Prefix"), "cloud", "Google", "Google services")
if has("oracle.json"):
    for r in json.load(open(p("oracle.json")))["regions"]:
        for c in r["cidrs"]:
            add_net(c["cidr"], "cloud", "Oracle Cloud", f'{"/".join(c.get("tags", []))} · {r["region"]}')
for f in ("cf4.txt", "cf6.txt"):
    if has(f):
        for line in open(p(f)):
            if line.strip():
                add_net(line, "cloud", "Cloudflare", "Cloudflare edge network")
if has("do.csv"):
    for r in csv.reader(open(p("do.csv"), encoding="utf-8")):
        if r and "/" in r[0]:
            add_net(r[0], "cloud", "DigitalOcean", " · ".join(x for x in r[1:4] if x))
cloud_n = len(net)
if cloud_n:
    source("cloud", "Cloud provider ranges", "Published IP ranges of AWS, Google Cloud, Oracle, Cloudflare and DigitalOcean",
           "Published by each provider for public use", "provider websites", cloud_n, mtime("aws.json"))
if has("drop4.json"):
    for line in open(p("drop4.json")):
        try:
            x = json.loads(line)
        except ValueError:
            continue
        if "cidr" in x:
            add_net(x["cidr"], "drop", "Spamhaus DROP", f'{x.get("sblid", "")} · hijacked or criminal network ({x.get("rir", "")})')
    source("drop", "Spamhaus DROP", "Networks hijacked or run by criminals: do not route or peer",
           "Free to use (Spamhaus DROP terms)", "https://www.spamhaus.org/drop/", len(net) - cloud_n, mtime("drop4.json"))
db.executemany("INSERT INTO net4 VALUES(?,?,?,?,?,?)", [r for v, r in net if v == 4])
db.executemany("INSERT INTO net6 VALUES(?,?,?,?,?,?)", [r for v, r in net if v == 6])

# ---------------------------------------------------------------- tor
if has("onionoo.json"):
    d = json.load(open(p("onionoo.json")))
    tr, ti = [], []
    for r in d["relays"]:
        ex = 1 if "Exit" in r.get("flags", []) else 0
        addrs = set()
        for a in r.get("or_addresses", []):
            a = a.rsplit(":", 1)[0].strip("[]")
            addrs.add(a)
        for a in r.get("exit_addresses", []):
            addrs.add(a)
        for a in addrs:
            ti.append((a, r["fingerprint"], ex))
        tr.append((r["fingerprint"], r.get("nickname"), ",".join(r.get("flags", [])), ex,
                   (r.get("country") or "").upper(), r.get("as"), r.get("as_name"), r.get("first_seen"),
                   (r.get("contact") or "")[:400], " ".join(sorted(addrs))))
    db.executemany("INSERT OR REPLACE INTO tor VALUES(?,?,?,?,?,?,?,?,?,?)", tr)
    db.executemany("INSERT INTO tor_ip VALUES(?,?,?)", ti)
    fts((f"{r[1]} (Tor relay)", f"{r[2]} {r[6] or ''} {r[9]}", "tor", r[0]) for r in tr)
    source("tor", "Tor Project Onionoo", f"{len(tr):,} running relays, {sum(r[3] for r in tr):,} of them exits",
           "CC0", "https://metrics.torproject.org", len(tr), d.get("relays_published", "")[:10])

# ---------------------------------------------------------------- feodo / sslbl
if has("feodo.json"):
    d = json.load(open(p("feodo.json")))
    db.executemany("INSERT INTO c2 VALUES(?,?,?,?,?,?,?,?,?)",
                   [(x["ip_address"], x.get("port"), x.get("malware"), x.get("status"), x.get("first_seen"),
                     x.get("last_online"), x.get("as_number"), x.get("as_name"), x.get("country")) for x in d])
    source("feodo", "abuse.ch Feodo Tracker", "Botnet command-and-control servers (Emotet, QakBot, Dridex …)",
           "CC0", "https://feodotracker.abuse.ch", len(d), mtime("feodo.json"))
if has("sslbl.csv"):
    rows = []
    for line in open(p("sslbl.csv"), encoding="utf-8", errors="replace"):
        if line.startswith("#"):
            continue
        f = line.strip().split(",", 2)
        if len(f) == 3:
            rows.append((f[1].lower(), f[2], f[0]))
    db.executemany("INSERT OR IGNORE INTO sslbl VALUES(?,?,?)", rows)
    source("sslbl", "abuse.ch SSLBL", "TLS certificates used by malware command servers (SHA-1)",
           "CC0", "https://sslbl.abuse.ch", len(rows), mtime("sslbl.csv"))

# ---------------------------------------------------------------- tranco
if has("tranco.zip"):
    z = zipfile.ZipFile(p("tranco.zip"))
    rows = []
    with z.open(z.namelist()[0]) as fh:
        for line in io.TextIOWrapper(fh, encoding="utf-8"):
            r, _, d = line.strip().partition(",")
            if d:
                rows.append((d.lower(), int(r)))
    db.executemany("INSERT OR IGNORE INTO rank VALUES(?,?)", rows)
    source("tranco", "Tranco top sites", "The 1 million most visited domains, research-grade ranking",
           "Free for research (tranco-list.eu)", "https://tranco-list.eu", len(rows), mtime("tranco.zip"))

# ---------------------------------------------------------------- mail domains
md = {}
if has("disposable.txt"):
    for line in open(p("disposable.txt"), encoding="utf-8"):
        d = line.strip().lower()
        if d and not d.startswith("#"):
            md.setdefault(d, [0, 0])[0] = 1
if has("free_email.json"):
    for d in json.load(open(p("free_email.json"))):
        md.setdefault(d.strip().lower(), [0, 0])[1] = 1
if md:
    db.executemany("INSERT INTO maildom VALUES(?,?,?)", [(k, v[0], v[1]) for k, v in md.items()])
    nd = sum(v[0] for v in md.values())
    source("maildom", "E-mail providers", f"{nd:,} throwaway (disposable) and {len(md) - nd:,} free mail domains",
           "CC0 (disposable-email-domains) + MIT (free-email-domains)",
           "https://github.com/disposable-email-domains", len(md), mtime("disposable.txt"))

# ---------------------------------------------------------------- psl / tlds
if has("psl.dat"):
    rows, priv = [], 0
    for line in open(p("psl.dat"), encoding="utf-8"):
        s = line.strip()
        if "===BEGIN PRIVATE" in s:
            priv = 1
        if not s or s.startswith("//"):
            continue
        rows.append((s.lower(), priv))
    db.executemany("INSERT OR IGNORE INTO psl VALUES(?,?)", rows)
    source("psl", "Public Suffix List", "Where a registrable domain starts (co.uk, github.io …)",
           "MPL 2.0", "https://publicsuffix.org", len(rows), mtime("psl.dat"))
if has("tlds.txt"):
    rd = {}
    if has("rdap_dns.json"):
        for svc in json.load(open(p("rdap_dns.json")))["services"]:
            for t in svc[0]:
                rd[t.lower()] = svc[1][0] if svc[1] else ""
    rows = []
    for line in open(p("tlds.txt")):
        t = line.strip().lower()
        if t and not t.startswith("#"):
            kind = "country" if len(t) == 2 else ("idn" if t.startswith("xn--") else "generic")
            rows.append((t, rd.get(t, ""), kind))
    db.executemany("INSERT INTO tld VALUES(?,?,?)", rows)
    source("iana", "IANA root zone + RDAP", "Every top-level domain and the RDAP server that answers for it",
           "Public domain (IANA)", "https://www.iana.org", len(rows), mtime("tlds.txt"))

# ---------------------------------------------------------------- breaches catalogue
TAG = re.compile(r"<[^>]+>")
if has("breaches.json"):
    d = json.load(open(p("breaches.json"), encoding="utf-8"))
    rows = [(b["Name"], b.get("Title"), (b.get("Domain") or "").lower(), b.get("BreachDate"),
             (b.get("AddedDate") or "")[:10], b.get("PwnCount"), ", ".join(b.get("DataClasses", [])),
             int(bool(b.get("IsVerified"))), int(bool(b.get("IsSensitive"))), int(bool(b.get("IsFabricated"))),
             int(bool(b.get("IsSpamList"))), int(bool(b.get("IsMalware"))), int(bool(b.get("IsStealerLog"))),
             TAG.sub("", b.get("Description") or "")) for b in d]
    db.executemany("INSERT OR REPLACE INTO breach VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)", rows)
    fts((f"{r[1]} breach", f"{r[2]} {r[6]} {r[13][:300]}", "breach", r[0]) for r in rows)
    source("hibp", "Have I Been Pwned catalogue", "Which sites had a data breach, when, and which kinds of data leaked "
           "(catalogue only, no records)", "CC BY 4.0", "https://haveibeenpwned.com", len(rows), mtime("breaches.json"))

# ---------------------------------------------------------------- KEV / EPSS
if has("kev.json"):
    d = json.load(open(p("kev.json")))
    rows = [(v["cveID"], v.get("vendorProject"), v.get("product"), v.get("vulnerabilityName"), v.get("dateAdded"),
             v.get("dueDate"), v.get("knownRansomwareCampaignUse"), v.get("shortDescription"),
             ",".join(v.get("cwes", []))) for v in d["vulnerabilities"]]
    db.executemany("INSERT OR REPLACE INTO kev VALUES(?,?,?,?,?,?,?,?,?)", rows)
    fts((f"{r[0]} {r[3]}", f"{r[1]} {r[2]} {r[7]}", "kev", r[0]) for r in rows)
    source("kev", "CISA Known Exploited Vulnerabilities", "Vulnerabilities attackers are exploiting right now",
           "Public domain (US Gov)", "https://www.cisa.gov/known-exploited-vulnerabilities-catalog",
           len(rows), d.get("dateReleased", "")[:10])
if has("epss.csv.gz"):
    rows = []
    for line in gzip.open(p("epss.csv.gz"), "rt"):
        if line.startswith("CVE-"):
            c, s, q = line.strip().split(",")
            rows.append((c, float(s), float(q)))
    db.executemany("INSERT OR REPLACE INTO epss VALUES(?,?,?)", rows)
    source("epss", "FIRST EPSS", "Chance each CVE gets exploited in the next 30 days",
           "Free to use (FIRST.org)", "https://www.first.org/epss", len(rows), mtime("epss.csv.gz"))

# ---------------------------------------------------------------- Exploit-DB
if has("exploits.csv"):
    ex, links = [], set()
    for r in csv.DictReader(open(p("exploits.csv"), encoding="utf-8", errors="replace")):
        try:
            eid = int(r["id"])
        except (KeyError, ValueError):
            continue
        cves = sorted({c for c in (r.get("codes") or "").split(";") if c.startswith("CVE-")})
        ex.append((eid, r["description"], r["date_published"], r["type"], r["platform"], int(r.get("verified") or 0), ",".join(cves)))
        links.update((c, eid) for c in cves)
    db.executemany("INSERT OR REPLACE INTO exploit VALUES(?,?,?,?,?,?,?)", ex)
    db.executemany("INSERT OR IGNORE INTO exploit_cve VALUES(?,?)", sorted(links))
    fts((x[1], f"exploit {x[3]} {x[4]} {x[6]} {x[2]}", "exploit", str(x[0])) for x in ex)
    source("exploitdb", "Exploit-DB", f"{len(ex):,} public exploits and proofs of concept, {len(links):,} CVE links",
           "GPL-2.0 (Exploit Database)", "https://www.exploit-db.com", len(ex), mtime("exploits.csv"))

# ---------------------------------------------------------------- phishing domains
if has("phishing.txt"):
    okd = re.compile(r"^(?=.{4,253}$)([a-z0-9_](?:[a-z0-9_-]{0,61}[a-z0-9_])?\.)+(?:[a-z]{2,63}|xn--[a-z0-9-]{1,59})$")
    rows = sorted({l.strip().lower() for l in open(p("phishing.txt"), encoding="utf-8", errors="replace")
                   if l.strip() and not l.startswith("#") and okd.match(l.strip().lower())})
    db.executemany("INSERT OR IGNORE INTO phish VALUES(?)", ((d,) for d in rows))
    # community lists catch the odd big site (a file host, a URL shortener): never flag a top-50 000 domain itself
    fp = db.execute("DELETE FROM phish WHERE domain IN (SELECT domain FROM rank WHERE rank<=50000)").rowcount
    rows = rows[:len(rows) - fp]
    source("phishing", "Phishing.Database", f"{len(rows):,} domains currently used for phishing (top sites excluded)", "MIT",
           "https://github.com/Phishing-Database/Phishing.Database", len(rows), mtime("phishing.txt"))

# ---------------------------------------------------------------- OUI
if has("oui.csv"):
    rows = []
    for r in csv.DictReader(open(p("oui.csv"), encoding="utf-8", errors="replace")):
        rows.append((r["Assignment"].upper(), r["Registry"], r["Organization Name"].strip(),
                     " ".join(r["Organization Address"].split())))
    for extra in ("mam.csv", "oui36.csv"):
        if has(extra):
            for r in csv.DictReader(open(p(extra), encoding="utf-8", errors="replace")):
                rows.append((r["Assignment"].upper(), r["Registry"], r["Organization Name"].strip(),
                             " ".join(r["Organization Address"].split())))
    db.executemany("INSERT OR REPLACE INTO oui VALUES(?,?,?,?)", rows)
    source("oui", "IEEE OUI registry", "Which company made a network card, from the first half of a MAC address",
           "Public registry (IEEE)", "https://standards.ieee.org", len(rows), mtime("oui.csv"))

# ---------------------------------------------------------------- ports
if has("ports.csv"):
    rows = []
    for r in csv.DictReader(open(p("ports.csv"), encoding="utf-8", errors="replace")):
        pn = r.get("Port Number", "")
        if pn.isdigit() and r.get("Service Name"):
            rows.append((int(pn), r.get("Transport Protocol"), r["Service Name"], r.get("Description", "")))
    db.executemany("INSERT INTO port VALUES(?,?,?,?)", rows)
    source("ports", "IANA service ports", "What normally runs on each TCP/UDP port",
           "Public domain (IANA)", "https://www.iana.org/assignments/service-names-port-numbers", len(rows), mtime("ports.csv"))

# ---------------------------------------------------------------- sanctions: OFAC
def nz(s):
    s = (s or "").strip()
    return "" if s == "-0-" else s


COIN = re.compile(r"Digital Currency Address - ([A-Z0-9]+)\s+([A-Za-z0-9:]+)")
if has("sdn.csv"):
    ents, names, addrs, cr = [], [], [], []
    rem_all = {}
    for r in csv.reader(open(p("sdn.csv"), encoding="latin-1")):
        if len(r) < 12:
            continue
        i = r[0].strip()
        typ = nz(r[2]) or "entity"
        rem = nz(r[11])
        rem_all[i] = rem
        ents.append(["ofac", i, nz(r[1]), typ, nz(r[3]), "", "", rem])
        names.append(("ofac", i, nz(r[1]), "primary"))
    if has("sdn_comments.csv"):
        for r in csv.reader(open(p("sdn_comments.csv"), encoding="latin-1")):
            if len(r) >= 2:
                rem_all[r[0].strip()] = rem_all.get(r[0].strip(), "") + " " + nz(r[1])
    for i, rem in rem_all.items():
        for coin, a in COIN.findall(rem):
            cr.append((a, coin, "ofac", i))
    if has("sdn_alt.csv"):
        for r in csv.reader(open(p("sdn_alt.csv"), encoding="latin-1")):
            if len(r) >= 4 and nz(r[3]):
                names.append(("ofac", r[0].strip(), nz(r[3]), nz(r[2]) or "aka"))
    cty = {}
    if has("sdn_add.csv"):
        for r in csv.reader(open(p("sdn_add.csv"), encoding="latin-1")):
            if len(r) >= 5:
                a = ", ".join(x for x in (nz(r[2]), nz(r[3])) if x)
                addrs.append(("ofac", r[0].strip(), a, nz(r[4])))
                if nz(r[4]):
                    cty.setdefault(r[0].strip(), nz(r[4]))
    for e in ents:
        e[6] = cty.get(e[1], "")
    db.executemany("INSERT OR REPLACE INTO sanc VALUES(?,?,?,?,?,?,?,?)", ents)
    db.executemany("INSERT INTO sanc_name VALUES(?,?,?,?)", names)
    db.executemany("INSERT INTO sanc_addr VALUES(?,?,?,?)", addrs)
    db.executemany("INSERT INTO crypto VALUES(?,?,?,?)", cr)
    source("ofac", "US Treasury OFAC SDN list", f"{len(ents):,} sanctioned people, companies, ships and aircraft; "
           f"{len(cr):,} crypto addresses", "Public domain (US Gov)", "https://ofac.treasury.gov",
           len(ents), mtime("sdn.csv"))

# ---------------------------------------------------------------- sanctions: UN
if has("un.xml"):
    root = ET.parse(p("un.xml")).getroot()
    ents, names, addrs = [], [], []

    def tx(el, tag):
        x = el.find(tag)
        return (x.text or "").strip() if x is not None and x.text else ""

    for grp, typ in (("INDIVIDUALS/INDIVIDUAL", "individual"), ("ENTITIES/ENTITY", "entity")):
        for el in root.findall(grp):
            i = tx(el, "DATAID")
            nm = " ".join(x for x in (tx(el, "FIRST_NAME"), tx(el, "SECOND_NAME"), tx(el, "THIRD_NAME"),
                                      tx(el, "FOURTH_NAME")) if x)
            nat = el.find("NATIONALITY")
            country = tx(nat, "VALUE") if nat is not None else ""
            ents.append(("un", i, nm, typ, tx(el, "UN_LIST_TYPE"), tx(el, "LISTED_ON"), country,
                         (tx(el, "REFERENCE_NUMBER") + " · " + tx(el, "COMMENTS1"))[:1500]))
            names.append(("un", i, nm, "primary"))
            for al in el.findall("INDIVIDUAL_ALIAS") + el.findall("ENTITY_ALIAS"):
                a = tx(al, "ALIAS_NAME")
                if a:
                    names.append(("un", i, a, tx(al, "QUALITY") or "aka"))
            for ad in el.findall("INDIVIDUAL_ADDRESS") + el.findall("ENTITY_ADDRESS"):
                parts = [tx(ad, t) for t in ("STREET", "CITY", "STATE_PROVINCE")]
                c = tx(ad, "COUNTRY")
                if any(parts) or c:
                    addrs.append(("un", i, ", ".join(x for x in parts if x), c))
    db.executemany("INSERT OR REPLACE INTO sanc VALUES(?,?,?,?,?,?,?,?)", ents)
    db.executemany("INSERT INTO sanc_name VALUES(?,?,?,?)", names)
    db.executemany("INSERT INTO sanc_addr VALUES(?,?,?,?)", addrs)
    source("un", "UN Security Council sanctions", "Consolidated list of people and groups under UN sanctions",
           "Public (United Nations)", "https://www.un.org/securitycouncil/sanctions", len(ents),
           root.get("dateGenerated", "")[:10])
fts((n, f"{t or ''} {pr or ''} {c or ''}", "sanc", f"{s}:{i}") for s, i, n, t, pr, c in db.execute(
    "SELECT n.src,n.id,n.name,s.type,s.program,s.country FROM sanc_name n JOIN sanc s USING(src,id)").fetchall())

# ---------------------------------------------------------------- places
if has("countryInfo.txt"):
    rows = []
    for line in open(p("countryInfo.txt"), encoding="utf-8"):
        if line.startswith("#"):
            continue
        f = line.rstrip("\n").split("\t")
        if len(f) < 18:
            continue
        rows.append((f[0], f[1], f[4], f[5], float(f[6] or 0), int(f[7] or 0), f[8], f[9], f[10], f[12], f[15], f[17]))
    db.executemany("INSERT INTO country VALUES(?,?,?,?,?,?,?,?,?,?,?,?)", rows)
    fts((r[2], f"country {r[0]} {r[1]} capital {r[3]} {r[7]} +{r[9]}", "country", r[0]) for r in rows)
    nco = len(rows)
CITYFILE = "cities1000" if has("cities1000.zip") else "cities15000"
if has(CITYFILE + ".zip"):
    z = zipfile.ZipFile(p(CITYFILE + ".zip"))
    rows = []
    with z.open(CITYFILE + ".txt") as fh:
        for line in io.TextIOWrapper(fh, encoding="utf-8"):
            f = line.rstrip("\n").split("\t")
            rows.append((int(f[0]), f[1], f[2], float(f[4]), float(f[5]), f[8], f[10], int(f[14] or 0), f[17]))
    db.executemany("INSERT INTO city VALUES(?,?,?,?,?,?,?,?,?)", rows)
    fts((r[1], f"city {r[2]} {r[5]} {r[8]}", "city", str(r[0])) for r in rows)
    source("geonames", "GeoNames", f"{len(rows):,} cities and towns ({'1 000' if CITYFILE == 'cities1000' else '15 000'}+ people) and {nco} countries",
           "CC BY 4.0", "https://www.geonames.org", len(rows) + nco, mtime(CITYFILE + ".zip"))
if has("airports.csv"):
    rows = []
    for r in csv.DictReader(open(p("airports.csv"), encoding="utf-8")):
        if r["type"] == "closed":
            continue
        try:
            la, lo = float(r["latitude_deg"]), float(r["longitude_deg"])
        except ValueError:
            continue
        rows.append((r["ident"], r["type"], r["name"], la, lo, r["iso_country"], r["iso_region"], r["municipality"],
                     r.get("icao_code") or r.get("gps_code") or "", r["iata_code"], r["wikipedia_link"]))
    db.executemany("INSERT OR REPLACE INTO airport VALUES(?,?,?,?,?,?,?,?,?,?,?)", rows)
    fts((r[2], f"{r[1].replace('_', ' ')} {r[0]} {r[8]} {r[9]} {r[7]} {r[5]}", "airport", r[0])
        for r in rows if r[1] in ("large_airport", "medium_airport", "small_airport", "seaplane_base"))
    source("airports", "OurAirports", "Airports, heliports and airfields with ICAO/IATA codes",
           "Public domain", "https://ourairports.com", len(rows), mtime("airports.csv"))

# ---------------------------------------------------------------- phone prefixes
def lpn(folder):
    out = {}
    d = p("lpn", folder)
    if not os.path.isdir(d):
        return out
    for fn in sorted(os.listdir(d)):
        if not fn.endswith(".txt"):
            continue
        for line in open(os.path.join(d, fn), encoding="utf-8", errors="replace"):
            if line.startswith("#") or "|" not in line:
                continue
            k, _, v = line.strip().partition("|")
            if k.isdigit() and v:
                out[k] = v
    return out


car = lpn("carrier")
geo = lpn("geo")
if car or geo:
    db.executemany("INSERT INTO phone_carrier VALUES(?,?)", car.items())
    db.executemany("INSERT INTO phone_geo VALUES(?,?)", geo.items())
    source("libphonenumber", "Google libphonenumber", f"{len(car):,} mobile carrier prefixes and {len(geo):,} "
           "area-code places", "Apache 2.0", "https://github.com/google/libphonenumber",
           len(car) + len(geo), mtime("lpn/LICENSE"))

# ---------------------------------------------------------------- MITRE ATT&CK
if has("attack.json"):
    objs = json.load(open(p("attack.json"), encoding="utf-8"))["objects"]
    byid, rows = {}, []
    MD = re.compile(r"\[([^\]]+)\]\([^)]+\)|\(Citation:[^)]+\)")
    for o in objs:
        if o.get("type") not in ("intrusion-set", "malware", "tool", "campaign"):
            continue
        if o.get("revoked") or o.get("x_mitre_deprecated"):
            continue
        ext = next((r for r in o.get("external_references", []) if r.get("source_name") == "mitre-attack"), {})
        eid = ext.get("external_id")
        if not eid:
            continue
        kind = {"intrusion-set": "group", "malware": "malware", "tool": "tool", "campaign": "campaign"}[o["type"]]
        al = [a for a in (o.get("aliases") or o.get("x_mitre_aliases") or []) if a != o["name"]]
        about = MD.sub(lambda m: m.group(1) or "", o.get("description", "")).strip()
        rows.append((eid, kind, o["name"], ", ".join(al), about, ext.get("url", ""),
                     ", ".join(o.get("x_mitre_platforms", []))))
        byid[o["id"]] = eid
    uses = set()
    for o in objs:
        if o.get("type") == "relationship" and o.get("relationship_type") == "uses":
            a, b = byid.get(o["source_ref"]), byid.get(o["target_ref"])
            if a and b and a.startswith(("G", "C")) and b.startswith("S"):
                uses.add((a, b))
    db.executemany("INSERT OR REPLACE INTO actor VALUES(?,?,?,?,?,?,?)", rows)
    db.executemany("INSERT INTO actor_uses VALUES(?,?)", sorted(uses))
    fts((f"{r[2]}", f"{r[1]} {r[0]} {r[3]} {r[4][:400]}", "actor", r[0]) for r in rows)
    ng = sum(1 for r in rows if r[1] == "group")
    source("attack", "MITRE ATT&CK", f"{ng} threat groups, {len(rows) - ng:,} malware/tools/campaigns, "
           f"{len(uses):,} links", "Apache 2.0 (MITRE ATT&CK terms)", "https://attack.mitre.org", len(rows),
           mtime("attack.json"))

# ---------------------------------------------------------------- Wikidata accounts
PLAT = {"P2037": "github", "P2002": "x", "P2003": "instagram", "P7085": "tiktok", "P2397": "youtube",
        "P11245": "youtube", "P5797": "twitch", "P4265": "reddit", "P4033": "mastodon", "P12361": "bluesky",
        "P2013": "facebook", "P6634": "linkedin", "P3789": "telegram", "P11892": "threads", "P3185": "vk",
        "P10858": "truthsocial", "P2984": "snapchat", "P3040": "soundcloud", "P3267": "flickr",
        "P3836": "pinterest", "P3899": "medium", "P3943": "tumblr", "P9101": "discord", "P8919": "gab",
        "P4175": "patreon", "P7171": "hackernews", "P3579": "weibo", "P5163": "ok"}
wd = p("wd")
if os.path.isdir(wd):
    people, acc = {}, set()

    def unq(s):
        s = s.strip()
        if s.startswith("<"):
            return s.strip("<>").rsplit("/", 1)[-1]
        m = re.match(r'^"(.*)"(@\w[\w-]*|\^\^.*)?$', s, re.S)
        return m.group(1).replace('\\"', '"') if m else s

    for fn in sorted(os.listdir(wd)):
        P = fn.split(".")[0]
        if not fn.endswith(".raw") or P not in PLAT:
            continue
        for i, line in enumerate(open(os.path.join(wd, fn), encoding="utf-8", errors="replace")):
            f = line.rstrip("\n").split("\t")
            if i == 0 or len(f) < 2:
                continue
            q, h = unq(f[0]), unq(f[1]).strip()
            if q.startswith("Q") and h and len(h) < 120:
                acc.add((q, PLAT[P], h))
                people.setdefault(q, ["", "", 0])
    # official websites (P856) of notable items: wdw/sl12.tsv lists items with 12+ Wikipedia articles
    notable, sites, links = set(), {}, {}
    if has("wdw/sl12.tsv"):
        for i, line in enumerate(open(p("wdw/sl12.tsv"), encoding="utf-8", errors="replace")):
            q = unq(line.split("\t", 1)[0])
            if i and q.startswith("Q"):
                notable.add(q)
                try:
                    links[q] = int(unq(line.rstrip("\n").split("\t")[1]))
                except (IndexError, ValueError):
                    pass
    webs = [os.path.join(wd, fn) for fn in sorted(os.listdir(wd)) if fn.startswith("web_") and fn.endswith(".tsv")]
    if os.path.isdir(p("wdw")):
        webs += [os.path.join(p("wdw"), fn) for fn in sorted(os.listdir(p("wdw"))) if fn[0] == "s" and fn[1:5].isdigit() and fn.endswith(".tsv")]
    for fp in webs:
        for i, line in enumerate(open(fp, encoding="utf-8", errors="replace")):
            f = line.rstrip("\n").split("\t")
            if i == 0 or len(f) < 2:
                continue
            q = unq(f[0])
            if q not in notable and q not in people:
                continue
            u = f[1].strip().strip("<>").strip('"').lower()
            m = re.match(r"^[a-z][a-z0-9+.-]*://([^/:?#@]+)(?::\d+)?(/[^?#]*)?", u)
            if not m:
                continue
            host = m.group(1).rstrip(".")
            host = host[4:] if host.startswith("www.") else host
            root = (m.group(2) or "/").rstrip("/") in ("", "/index.html", "/index.php", "/en", "/home")
            if re.match(r"^([a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\.)+(?:[a-z]{2,63}|xn--[a-z0-9-]{1,59})$", host) and len(host) < 100:
                sites.setdefault(host, {})[q] = sites.get(host, {}).get(q, False) or root
    # the owner of a host: items whose website is the bare domain beat items that link a page deep inside it
    # (nasa.gov vs. a mission page); then the most notable one when it clearly dominates; a host shared by
    # many similar items is a platform (sites.google.com …), not an owner
    picked = {}
    for h, qs in sites.items():
        cand = [q for q, r in qs.items() if r] or list(qs)
        cand.sort(key=lambda q: -links.get(q, 0))
        if len(cand) > 1 and links.get(cand[0], 0) >= 2 * max(1, links.get(cand[1], 0)) and links.get(cand[0], 0) >= 20:
            cand = cand[:1]
        if len(cand) <= 3:
            picked[h] = set(cand)
    sites = picked
    owners = {q for qs in sites.values() for q in qs}
    for q in owners:
        people.setdefault(q, ["", "", 0])
    # h*.tsv: which of them are people; l*.tsv / w*.tsv: English (or multilingual) name and description
    for sub in ("wdp", "wdn", "wdw"):
        d = p(sub)
        if not os.path.isdir(d):
            continue
        for fn in sorted(os.listdir(d)):
            if not fn.endswith(".tsv") or fn[0] not in "hlmnw" or fn == "sl12.tsv":
                continue
            for i, line in enumerate(open(os.path.join(d, fn), encoding="utf-8", errors="replace")):
                f = line.rstrip("\n").split("\t")
                if i == 0 or not f or not f[0]:
                    continue
                q = unq(f[0])
                if q not in people:
                    continue
                if fn[0] in "hn":
                    people[q][2] = 1
                elif len(f) >= 2:
                    nm = unq(f[1])
                    if nm and nm != q and not people[q][0]:
                        people[q][0] = nm
                    if len(f) >= 3 and f[2] and not people[q][1]:
                        people[q][1] = unq(f[2])
    # an organisation or brand without a name only helps when it links two or more accounts
    cnt = {}
    for q, pl, h in acc:
        cnt[q] = cnt.get(q, 0) + 1
    keep = {q for q, v in people.items() if v[2] or v[0] or cnt.get(q, 0) >= 2}
    keep -= {q for q in owners if q not in cnt and not people[q][0]}
    people = {q: v for q, v in people.items() if q in keep}
    acc = {x for x in acc if x[0] in keep}
    plats = sorted(set(PLAT.values()))
    pid = {k: i + 1 for i, k in enumerate(plats)}
    db.executemany("INSERT INTO platform VALUES(?,?)", [(i, k) for k, i in pid.items()])
    db.executemany("INSERT INTO person VALUES(?,?,?,?)",
                   sorted((int(q[1:]), v[0], v[1], v[2]) for q, v in people.items()))
    rows = {}
    for q, pl, h in acc:
        lh = h.lower().lstrip("@")
        rows[(lh, pid[pl], int(q[1:]))] = None if h == lh else h
    db.executemany("INSERT INTO account VALUES(?,?,?,?)", sorted((k[0], k[1], k[2], v) for k, v in rows.items()))
    wrows = sorted((h, int(q[1:])) for h, qs in sites.items() for q in qs if q in keep)
    db.executemany("INSERT OR IGNORE INTO website VALUES(?,?)", wrows)
    hand = {}
    for q, pl, h in acc:
        hand.setdefault(q, []).append(f"{pl}:{h}")
    fts((v[0], v[1][:90] or ("person" if v[2] else "organisation"), "person", q) for q, v in people.items() if v[0])
    nh = sum(1 for v in people.values() if v[2])
    source("wikidata", "Wikidata", f"{len(acc):,} official social accounts of {nh:,} notable people and "
           f"{len(people) - nh:,} organisations, bands and brands", "CC0", "https://www.wikidata.org",
           len(acc), mtime("wd"))
    if wrows:
        source("wdsites", "Wikidata official websites", f"{len(wrows):,} websites mapped to the notable "
               "organisation, person or place that runs them", "CC0", "https://www.wikidata.org",
               len(wrows), mtime("wdw"))

# ---------------------------------------------------------------- WhatsMyName
if has("wmn.json"):
    d = json.load(open(p("wmn.json"), encoding="utf-8"))
    rows = []
    for s in d["sites"]:
        pretty = s.get("uri_pretty") or s.get("uri_check", "")
        rows.append((s["name"], s.get("cat", ""), pretty, s.get("uri_check", ""), json.dumps(s, separators=(",", ":"))))
    db.executemany("INSERT OR REPLACE INTO site VALUES(?,?,?,?,?)", rows)
    fts((r[0], f"site {r[1]} {r[2]}", "site", r[0]) for r in rows)
    source("wmn", "WhatsMyName", "Websites where a username can be checked, with detection rules",
           "CC BY-SA 4.0", "https://github.com/WebBreacher/WhatsMyName", len(rows), mtime("wmn.json"))


# ---------------------------------------------------------------- NVD: every CVE
if os.path.isdir(p("nvd")):
    import glob
    n = 0
    prod_rows = []
    for fn in sorted(glob.glob(p("nvd", "page-*.jsonl.gz"))):
        rows = []
        for line in gzip.open(fn, "rt", encoding="utf-8"):
            v = json.loads(line)
            if v.get("st") == "Rejected":
                continue
            rows.append((v["id"], v["pub"], v["mod"], v["st"], v["s"], v["sev"], "", v["ver"], ",".join(v["cwe"]),
                         " ".join(v["p"]), v["nref"], " ".join(v["exp"]), v["d"][:300]))
            for pr in v["p"][:8]:
                prod_rows.append((pr.lower(), v["id"]))
        db.executemany("INSERT OR REPLACE INTO cve VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)", rows)
        n += len(rows)
    db.executemany("INSERT OR IGNORE INTO cve_prod VALUES(?,?)", prod_rows)
    source("nvd", "NIST National Vulnerability Database", f"Every published CVE: severity, weakness, affected products, exploit links ({len(prod_rows):,} product links)",
           "Public domain (US Gov)", "https://nvd.nist.gov", n, mtime("nvd"))
for zname, kind in (("cwe.zip", "cwe"), ("capec.zip", "capec")):
    if not has(zname):
        continue
    z = zipfile.ZipFile(p(zname))
    rd = csv.reader(io.TextIOWrapper(z.open(z.namelist()[0]), encoding="utf-8"))
    hdr = [h.lstrip("'") for h in next(rd)]
    rows = []
    for r in rd:
        d = dict(zip(hdr, r))
        if kind == "cwe":
            cons = sorted({m.group(1).strip() for m in re.finditer(r"IMPACT:([^:]+?):", d.get("Common Consequences", ""))})
            rows.append((int(d["CWE-ID"]), d["Name"], d["Weakness Abstraction"], d["Description"][:700], d.get("Likelihood of Exploit", ""), ", ".join(cons)[:300]))
        else:
            cw = ",".join(sorted({"CWE-" + x for x in re.findall(r"::(\d+)", d.get("Related Weaknesses", ""))}))
            rows.append((int(d["ID"]), d["Name"], d.get("Typical Severity", ""), d.get("Likelihood Of Attack", ""), d["Description"][:700], cw))
    if kind == "cwe":
        db.executemany("INSERT OR REPLACE INTO cwe VALUES(?,?,?,?,?,?)", rows)
        fts((f"CWE-{r[0]} {r[1]}", f"weakness {r[2]} {r[5]}", "cwe", str(r[0])) for r in rows)
        source("cwe", "MITRE CWE", "Software and hardware weakness types (what kind of bug a CVE is)",
               "Free to use (MITRE CWE terms)", "https://cwe.mitre.org", len(rows), mtime(zname))
    else:
        db.executemany("INSERT OR REPLACE INTO capec VALUES(?,?,?,?,?,?)", rows)
        fts((f"CAPEC-{r[0]} {r[1]}", f"attack pattern {r[2]} {r[5]}", "capec", str(r[0])) for r in rows)
        source("capec", "MITRE CAPEC", "Attack patterns: how weaknesses get attacked",
               "Free to use (MITRE CAPEC terms)", "https://capec.mitre.org", len(rows), mtime(zname))

# ---------------------------------------------------------------- IPsum + bogons
if has("ipsum.txt"):
    rows = []
    for line in open(p("ipsum.txt")):
        if line.startswith("#") or not line.strip():
            continue
        ip, c = line.split()
        try:
            rows.append((int(ipaddress.IPv4Address(ip)), int(c)))
        except ValueError:
            pass
    db.executemany("INSERT OR REPLACE INTO badip VALUES(?,?)", rows)
    source("ipsum", "IPsum", "IP addresses named on public blocklists (attackers, scanners, spam), with how many lists name each",
           "Public domain (Unlicense)", "https://github.com/stamparm/ipsum", len(rows), mtime("ipsum.txt"))
if has("bogons.txt"):
    rows = []
    for line in open(p("bogons.txt")):
        if line[:1].isdigit():
            try:
                v, a, b = net_rows(line.strip())
            except ValueError:
                continue
            rows.append((a, b, "bogon", "Not allocated", "unallocated or reserved space: should never appear on the internet", line.strip()))
    db.executemany("INSERT INTO net4 VALUES(?,?,?,?,?,?)", rows)
    nb = len(rows)
    source("bogons", "Team Cymru full bogons", "Address space no one should be using on the internet",
           "Free to use (Team Cymru)", "https://www.team-cymru.com/bogon-reference", nb, mtime("bogons.txt"))

# ---------------------------------------------------------------- postal codes
if has("admin1.txt"):
    rows = []
    for line in open(p("admin1.txt"), encoding="utf-8"):
        f = line.rstrip("\n").split("\t")
        if len(f) >= 2:
            rows.append((f[0], f[1]))
    db.executemany("INSERT OR REPLACE INTO admin1 VALUES(?,?)", rows)
if has("postal.zip"):
    z = zipfile.ZipFile(p("postal.zip"))
    rows = []
    with z.open("allCountries.txt") as fh:
        for line in io.TextIOWrapper(fh, encoding="utf-8"):
            f = line.rstrip("\n").split("\t")
            if len(f) < 11:
                continue
            try:
                la, lo = round(float(f[9]), 4), round(float(f[10]), 4)
            except ValueError:
                la = lo = None
            rows.append((f[1], f[0], f[2], f[3], f[5] if f[5] != f[2] else "", la, lo))
    db.executemany("INSERT OR IGNORE INTO postal VALUES(?,?,?,?,?,?,?)", rows)
    source("postal", "GeoNames postal codes", f"Postal codes in {len({r[1] for r in rows})} countries with place and position",
           "CC BY 4.0", "https://download.geonames.org/export/zip/", db.execute("SELECT COUNT(*) FROM postal").fetchone()[0], mtime("postal.zip"))

# ---------------------------------------------------------------- airlines + aircraft types
def dat(fn):
    return csv.reader(open(p(fn), encoding="utf-8", errors="replace"))
if has("airlines.dat"):
    rows = []
    for f in dat("airlines.dat"):
        if len(f) < 8 or f[0] in ("-1", "1"):
            continue
        cl = lambda x: "" if x in ("\\N", "-", "N/A") else x
        rows.append((cl(f[4]), cl(f[3]), f[1], cl(f[5]), cl(f[6]), 1 if f[7] == "Y" else 0))
    db.executemany("INSERT INTO airline VALUES(?,?,?,?,?,?)", rows)
    fts((r[2], f"airline {r[0]} {r[1]} callsign {r[3]} {r[4]}", "airline", r[0] or r[1] or r[2]) for r in rows if r[0] or r[1])
    na = len(rows)
    if has("planes.dat"):
        rows = [(cl(f[2]), cl(f[1]), f[0]) for f in dat("planes.dat") if len(f) >= 3]
        db.executemany("INSERT INTO actype VALUES(?,?,?)", rows)
        na += len(rows)
    source("openflights", "OpenFlights", "Airlines (ICAO code, callsign, country) and aircraft types",
           "ODbL 1.0", "https://openflights.org/data", na, mtime("airlines.dat"))

# ---------------------------------------------------------------- Maigret + Sherlock username sites
for fn, sid, nm, lic, url in (("maigret.json", "maigret", "Maigret", "MIT", "https://github.com/soxoj/maigret"),
                               ("sherlock.json", "sherlock", "Sherlock", "MIT", "https://github.com/sherlock-project/sherlock")):
    if not has(fn):
        continue
    d = json.load(open(p(fn), encoding="utf-8"))
    sites = d.get("sites", d) if fn == "maigret.json" else d
    rows = []
    for name, e in sites.items():
        if not isinstance(e, dict) or e.get("disabled") or "url" not in e or e.get("type", "username") != "username":
            continue
        u = e["url"].replace("{}", "{username}").replace("{urlMain}", e.get("urlMain", "").rstrip("/")).replace("{urlSubpath}", e.get("urlSubpath", ""))
        cat = ",".join(e.get("tags", [])) if fn == "maigret.json" else ("nsfw" if e.get("isNSFW") else "")
        spec = {k: e[k] for k in ("checkType", "errorType", "presenseStrs", "absenceStrs", "errorMsg", "errorCode", "urlProbe", "alexaRank", "regexCheck") if k in e}
        rows.append((name, cat, u, (e.get("urlProbe") or u).replace("{}", "{username}"), json.dumps(dict(spec, src=sid), separators=(",", ":"), ensure_ascii=False)))
    have = {r[0].lower() for r in db.execute("SELECT name FROM site")}
    rows = [r for r in rows if r[0].lower() not in have]
    db.executemany("INSERT OR IGNORE INTO site VALUES(?,?,?,?,?)", rows)
    added = len(rows)
    fts((r[0], f"site {r[1]} {r[2]}", "site", r[0]) for r in rows)
    source(sid, nm, "More websites where a username can be checked, with detection rules", lic, url, added, mtime(fn))

# ---------------------------------------------------------------- indexes, meta
print("Indexing …", flush=True)
db.executescript("""
CREATE INDEX net4_s ON net4(s); CREATE INDEX net6_s ON net6(s);
CREATE INDEX tor_ip_ip ON tor_ip(ip); CREATE INDEX c2_ip ON c2(ip);
CREATE INDEX breach_dom ON breach(domain);
CREATE INDEX port_p ON port(port);
CREATE INDEX sanc_name_n ON sanc_name(name COLLATE NOCASE); CREATE INDEX sanc_name_id ON sanc_name(src,id);
CREATE INDEX sanc_addr_id ON sanc_addr(src,id);
CREATE INDEX crypto_a ON crypto(addr);
CREATE INDEX city_ascii ON city(ascii COLLATE NOCASE);
CREATE INDEX airport_iata ON airport(iata); CREATE INDEX airport_icao ON airport(icao);
CREATE INDEX actor_uses_a ON actor_uses(actor); CREATE INDEX actor_uses_t ON actor_uses(tool);
CREATE INDEX account_q ON account(qid);
CREATE INDEX cve_pub ON cve(pub); CREATE INDEX cve_score ON cve(score);
CREATE INDEX badip_l ON badip(lists);
CREATE INDEX airline_icao ON airline(icao); CREATE INDEX airline_cs ON airline(callsign COLLATE NOCASE);
CREATE INDEX actype_icao ON actype(icao);
INSERT INTO fts(fts) VALUES('optimize');
""")
db.executemany("INSERT INTO sources VALUES(?,?,?,?,?,?,?,?)", SOURCES)
built = time.strftime("%Y-%m-%d %H:%M UTC", time.gmtime())
total = sum(s[5] for s in SOURCES)
db.executemany("INSERT INTO meta VALUES(?,?)", [("built", built), ("schema", "1"), ("records", str(total)),
                                               ("sources", str(len(SOURCES)))])
db.commit()
db.execute("VACUUM")
db.close()
print(f"Done: {total:,} records from {len(SOURCES)} sources, {os.path.getsize(OUT) / 1e6:.1f} MB "
      f"in {time.time() - T0:.0f}s")
