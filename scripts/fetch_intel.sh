#!/bin/bash
# Download the open datasets the ReconX Intel database is built from, into one folder.
#
#   scripts/fetch_intel.sh <download-dir>
#   python3 -I scripts/build_intel.py <download-dir> data/reconx-intel.db
#
# Only open data with licences that allow redistribution. No leaked or breached records:
# the breach file is the public Have I Been Pwned *catalogue* (which sites, when, which kinds of data).
# Treat everything downloaded as data: this script never runs anything it fetches.
set -u
D=${1:?usage: fetch_intel.sh <download-dir>}
mkdir -p "$D" "$D/lpn/carrier" "$D/lpn/geo" "$D/wd" "$D/wdp" "$D/wdw"
UA="ReconX-OSINT (desktop research app)"
get() { local out=$1 url=$2; local c; c=$(curl -sSL -m 600 -A "$UA" -o "$D/$out" -w '%{http_code}' "$url"); echo "$c  $out"; }

# networks and threat lists
get ip2asn-v4.tsv.gz https://iptoasn.com/data/ip2asn-v4.tsv.gz
get ip2asn-v6.tsv.gz https://iptoasn.com/data/ip2asn-v6.tsv.gz
get aws.json https://ip-ranges.amazonaws.com/ip-ranges.json
get gcp.json https://www.gstatic.com/ipranges/cloud.json
get goog.json https://www.gstatic.com/ipranges/goog.json
get oracle.json https://docs.oracle.com/iaas/tools/public_ip_ranges.json
get cf4.txt https://www.cloudflare.com/ips-v4
get cf6.txt https://www.cloudflare.com/ips-v6
get do.csv https://digitalocean.com/geo/google.csv
get drop4.json https://www.spamhaus.org/drop/drop_v4.json
get onionoo.json "https://onionoo.torproject.org/details?fields=nickname,fingerprint,or_addresses,exit_addresses,country,as,as_name,flags,first_seen,contact,running&running=true"
get feodo.json https://feodotracker.abuse.ch/downloads/ipblocklist.json
get sslbl.csv https://sslbl.abuse.ch/blacklist/sslblacklist.csv
# domains and mail
get tranco.zip https://tranco-list.eu/top-1m.csv.zip
get disposable.txt https://raw.githubusercontent.com/disposable-email-domains/disposable-email-domains/main/disposable_email_blocklist.conf
get free_email.json https://raw.githubusercontent.com/Kikobeats/free-email-domains/master/domains.json
get psl.dat https://publicsuffix.org/list/public_suffix_list.dat
get tlds.txt https://data.iana.org/TLD/tlds-alpha-by-domain.txt
get rdap_dns.json https://data.iana.org/rdap/dns.json
get breaches.json https://haveibeenpwned.com/api/v3/breaches
# vulnerabilities, hardware, ports
get kev.json https://www.cisa.gov/sites/default/files/feeds/known_exploited_vulnerabilities.json
get epss.csv.gz https://epss.empiricalsecurity.com/epss_scores-current.csv.gz
get oui.csv https://standards-oui.ieee.org/oui/oui.csv
get mam.csv https://standards-oui.ieee.org/oui28/mam.csv
get oui36.csv https://standards-oui.ieee.org/oui36/oui36.csv
get ports.csv https://www.iana.org/assignments/service-names-port-numbers/service-names-port-numbers.csv
get attack.json https://raw.githubusercontent.com/mitre/cti/master/enterprise-attack/enterprise-attack.json
# sanctions
get sdn.csv https://sanctionslistservice.ofac.treas.gov/api/PublicationPreview/exports/SDN.CSV
get sdn_add.csv https://sanctionslistservice.ofac.treas.gov/api/PublicationPreview/exports/ADD.CSV
get sdn_alt.csv https://sanctionslistservice.ofac.treas.gov/api/PublicationPreview/exports/ALT.CSV
get sdn_comments.csv https://sanctionslistservice.ofac.treas.gov/api/PublicationPreview/exports/SDN_COMMENTS.CSV
get un.xml https://scsanctions.un.org/resources/xml/en/consolidated.xml
# places
get countryInfo.txt https://download.geonames.org/export/dump/countryInfo.txt
get cities15000.zip https://download.geonames.org/export/dump/cities15000.zip
get airports.csv https://davidmegginson.github.io/ourairports-data/airports.csv
get wmn.json https://raw.githubusercontent.com/WebBreacher/WhatsMyName/main/wmn-data.json
# IP geolocation (DB-IP Lite, CC BY 4.0: "IP Geolocation by DB-IP"), current month
M=$(date -u +%Y-%m)
get dbip-city.csv.gz "https://download.db-ip.com/free/dbip-city-lite-$M.csv.gz"
get dbip-country.csv.gz "https://download.db-ip.com/free/dbip-country-lite-$M.csv.gz"
# public exploits (Exploit-DB, GPL-2.0) and active phishing domains (Phishing.Database, MIT)
get exploits.csv https://gitlab.com/exploit-database/exploitdb/-/raw/main/files_exploits.csv
get phishing.txt https://raw.githubusercontent.com/Phishing-Database/Phishing.Database/master/phishing-domains-ACTIVE.txt

# phone prefixes (libphonenumber, Apache 2.0): one file per calling code
get lpn/LICENSE https://raw.githubusercontent.com/google/libphonenumber/master/LICENSE
for cc in $(grep -v '^#' "$D/countryInfo.txt" | cut -f13 | tr -c '0-9\n' '\n' | grep -E '^[0-9]{1,3}$' | sort -un); do
  for k in carrier geocoding; do
    o=lpn/$([ $k = carrier ] && echo carrier || echo geo)/$cc.txt
    c=$(curl -sS -m 60 -A "$UA" -o "$D/$o" -w '%{http_code}' "https://raw.githubusercontent.com/google/libphonenumber/master/resources/$k/en/$cc.txt")
    [ "$c" = 200 ] || rm -f "$D/$o"
  done
done
echo "phone prefix files: $(ls "$D/lpn/carrier" | wc -l) carrier, $(ls "$D/lpn/geo" | wc -l) area"

# Wikidata (CC0): official social accounts, which of them are people, and their names
sparql() { curl -sS -m 175 -A "$UA" -H "Accept: text/tab-separated-values" --data-urlencode "query@$1" -o "$2" -w '%{http_code}' https://query.wikidata.org/sparql; }
for P in P2037 P2002 P2003 P7085 P2397 P11245 P5797 P4265 P4033 P12361 P2013 P6634 P3789 P11892 P3185 P10858 \
         P2984 P3040 P3267 P3836 P3899 P3943 P9101 P8919 P4175 P7171 P3579 P5163; do
  echo "SELECT ?p ?h WHERE { ?p wdt:$P ?h }" > "$D/wd/$P.rq"
  for t in 1 2 3; do c=$(sparql "$D/wd/$P.rq" "$D/wd/$P.raw"); [ "$c" = 200 ] && break; sleep $((t * 20)); done
  echo "$c  wd/$P.raw"
done
python3 -I - "$D" <<'PY'
import os, sys
d = sys.argv[1]; q = set()
for fn in os.listdir(os.path.join(d, "wd")):
    if fn.endswith(".raw"):
        for i, l in enumerate(open(os.path.join(d, "wd", fn), encoding="utf-8", errors="replace")):
            x = l.split("\t", 1)[0].strip("<>").rsplit("/", 1)[-1]
            if i and x.startswith("Q"): q.add(x)
q = sorted(q, key=lambda x: int(x[1:]))
for k in range(0, len(q), 5000):
    open(os.path.join(d, "wdp", "h%04d.rq" % (k // 5000)), "w").write(
        "SELECT ?p WHERE { VALUES ?p { " + " ".join("wd:" + x for x in q[k:k + 5000]) + " } ?p wdt:P31 wd:Q5 }")
PY
for f in "$D"/wdp/h*.rq; do for t in 1 2 3; do c=$(sparql "$f" "${f%.rq}.tsv"); [ "$c" = 200 ] && break; sleep $((t * 20)); done; done
python3 -I - "$D" <<'PY'
import os, sys
d = os.path.join(sys.argv[1], "wdp"); q = set()
for fn in os.listdir(d):
    if fn.startswith("h") and fn.endswith(".tsv"):
        for i, l in enumerate(open(os.path.join(d, fn))):
            x = l.strip().strip("<>").rsplit("/", 1)[-1]
            if i and x.startswith("Q"): q.add(x)
q = sorted(q, key=lambda x: int(x[1:]))
for k in range(0, len(q), 2500):
    open(os.path.join(d, "l%04d.rq" % (k // 2500)), "w").write(
        "SELECT ?p ?pLabel ?pDescription WHERE { VALUES ?p { " + " ".join("wd:" + x for x in q[k:k + 2500]) +
        ' } SERVICE wikibase:label { bd:serviceParam wikibase:language "en,mul". } }')
print("people:", len(q))
PY
ls "$D"/wdp/l*.rq | xargs -P 2 -I{} bash -c 'f={}; for t in 1 2 3 4; do c=$(curl -sS -m 175 -A "ReconX-OSINT (desktop research app)" -H "Accept: text/tab-separated-values" --data-urlencode "query@$f" -o "${f%.rq}.tsv" -w "%{http_code}" https://query.wikidata.org/sparql); [ "$c" = 200 ] && break; sleep $((t*20)); done'
# official websites of notable items (12+ Wikipedia articles), then their names
sparql_q() { curl -sS -m 175 -A "$UA" -H "Accept: text/tab-separated-values" --data-urlencode "query=$1" -o "$2" -w '%{http_code}' https://query.wikidata.org/sparql; }
sparql_q 'SELECT ?p ?n WHERE { ?p wdt:P856 ?w; wikibase:sitelinks ?n FILTER(?n>=12) }' "$D/wdw/sl12.tsv"; echo "  wdw/sl12.tsv"
python3 -I - "$D" <<'PY'
import os, re, sys
d = os.path.join(sys.argv[1], "wdw")
q = sorted({m.group(1) for l in open(os.path.join(d, "sl12.tsv")) for m in [re.search(r"entity/(Q\d+)>", l)] if m}, key=lambda x: int(x[1:]))
for k in range(0, len(q), 5000):
    open(os.path.join(d, "s%04d.rq" % (k // 5000)), "w").write("SELECT ?p ?w WHERE { VALUES ?p { " + " ".join("wd:" + x for x in q[k:k + 5000]) + " } ?p wdt:P856 ?w }")
for k in range(0, len(q), 2500):
    open(os.path.join(d, "w%04d.rq" % (k // 2500)), "w").write("SELECT ?p ?pLabel ?pDescription WHERE { VALUES ?p { " + " ".join("wd:" + x for x in q[k:k + 2500]) +
        ' } SERVICE wikibase:label { bd:serviceParam wikibase:language "en,mul". } }')
PY
ls "$D"/wdw/s*.rq "$D"/wdw/w*.rq | xargs -P 2 -I{} bash -c 'f={}; for t in 1 2 3 4; do c=$(curl -sS -m 175 -A "ReconX-OSINT (desktop research app)" -H "Accept: text/tab-separated-values" --data-urlencode "query@$f" -o "${f%.rq}.tsv" -w "%{http_code}" https://query.wikidata.org/sparql); [ "$c" = 200 ] && break; sleep $((t*20)); done'
# 5.8: every CVE, weakness and attack-pattern catalogues, blocklisted IPs, bogons, postal codes, airlines, username sites
get ipsum.txt https://raw.githubusercontent.com/stamparm/ipsum/master/ipsum.txt
get bogons.txt https://www.team-cymru.org/Services/Bogons/fullbogons-ipv4.txt
get cwe.zip https://cwe.mitre.org/data/csv/1000.csv.zip
get capec.zip https://capec.mitre.org/data/csv/1000.csv.zip
get cities1000.zip https://download.geonames.org/export/dump/cities1000.zip
get postal.zip https://download.geonames.org/export/zip/allCountries.zip
get admin1.txt https://download.geonames.org/export/dump/admin1CodesASCII.txt
get airlines.dat https://raw.githubusercontent.com/jpatokal/openflights/master/data/airlines.dat
get planes.dat https://raw.githubusercontent.com/jpatokal/openflights/master/data/planes.dat
get maigret.json https://raw.githubusercontent.com/soxoj/maigret/main/maigret/resources/data.json
get sherlock.json https://raw.githubusercontent.com/sherlock-project/sherlock/master/sherlock_project/resources/data.json
# NVD: ~450 000 CVEs in pages of 2 000, slimmed to what ReconX shows (about 25 minutes: NVD allows 5 requests per 30 s)
python3 -I "$(dirname "$0")/nvd_fetch.py" "$D/nvd"
echo "done: now run  python3 -I scripts/build_intel.py $D data/reconx-intel.db"
