#!/usr/bin/env python3
"""Generate build/zone_cities.h, which gen-blood-zone-cities.py turns into Blood: folded city name -> Windows time zone key.

Sources: GeoNames cities15000 (CC BY 4.0), IANA tzdb (public domain) and CLDR windowsZones
(Unicode license). Runtime lookup uses sorted names in fixed-size chunks so no index search is needed.
"""
import io
import os
import re
import sys
import tempfile
import unicodedata
import urllib.request
import zipfile

SOURCES = {
    "cities": "https://download.geonames.org/export/dump/cities15000.zip",
    "windows": "https://raw.githubusercontent.com/unicode-org/cldr/release-48/common/supplemental/windowsZones.xml",
    "zone_tab": "https://raw.githubusercontent.com/eggert/tz/main/zone.tab",
    "zone1970": "https://raw.githubusercontent.com/eggert/tz/main/zone1970.tab",
    "backward": "https://raw.githubusercontent.com/eggert/tz/main/backward",
    "countries": "https://raw.githubusercontent.com/abue-ammar/tinycast/ec1dd17d904e56c69847539435f355ceebae72fc/Tinycast/Features/Calculator/Model/CountryZoneData.generated.swift",
}


def fetch(name, url):
    cache = os.path.join(tempfile.gettempdir(), "nanocast-zone-" + name)
    if not os.path.exists(cache):
        req = urllib.request.Request(url, headers={"User-Agent": "nanocast-zone-gen"})
        with urllib.request.urlopen(req, timeout=90) as response, open(cache, "wb") as out:
            out.write(response.read())
    return cache


def fold(text):
    text = unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode("ascii")
    return " ".join(text.lower().split())


def valid_name(name):
    return (
        1 < len(name) <= 40
        and name.count(" ") <= 5
        and re.fullmatch(r"[a-z][a-z .'-]*", name) is not None
    )


def main():
    windows = open(fetch("windows", SOURCES["windows"]), encoding="utf-8").read()
    maps = re.findall(r'<mapZone\s+other="([^"]+)"\s+territory="([^"]+)"\s+type="([^"]+)"', windows)
    links = {}
    for line in open(fetch("backward", SOURCES["backward"]), encoding="utf-8"):
        m = re.match(r"Link\s+(\S+)\s+(\S+)", line)
        if m:
            links[m.group(2)] = m.group(1)

    def canonical(zone):
        seen = set()
        while zone in links and zone not in seen:
            seen.add(zone)
            zone = links[zone]
        return zone

    raw_type, canon_type = {}, {}
    for other, territory, types in maps:
        for iana in types.split():
            if territory == "001" or iana not in raw_type:
                raw_type[iana] = other
    for iana, other in raw_type.items():
        canon_type.setdefault(canonical(iana), other)

    def windows_key(iana):
        key = raw_type.get(iana) or raw_type.get(canonical(iana)) or canon_type.get(canonical(iana))
        if key and re.fullmatch(r"UTC[+-]\d\d", key):
            key += ":00"
        return key

    entries = {}

    def add(name, key, population=0):
        folded = fold(name)
        if not key or not valid_name(folded):
            return
        if folded not in entries or population > entries[folded][0]:
            entries[folded] = (population, key)

    cities_path = fetch("cities", SOURCES["cities"])
    with zipfile.ZipFile(cities_path) as archive:
        with archive.open("cities15000.txt") as raw:
            for line in io.TextIOWrapper(raw, encoding="utf-8"):
                cols = line.rstrip("\n").split("\t")
                if len(cols) < 18:
                    continue
                pop = int(cols[14] or 0)
                key = windows_key(cols[17])
                add(cols[2], key, pop)
                add(cols[1], key, pop)
                # Alternate spellings are useful for Mexico (Queretaro, Leon, Durango, ...).
                if cols[8] == "MX":
                    for alt in cols[3].split(","):
                        if alt and alt.isascii():
                            add(alt, key, pop)

    for table in ("zone_tab", "zone1970"):
        for line in open(fetch(table, SOURCES[table]), encoding="utf-8"):
            if line.startswith("#") or not line.strip():
                continue
            cols = line.rstrip("\n").split("\t")
            if len(cols) >= 3 and "/" in cols[2]:
                add(cols[2].split("/")[-1].replace("_", " "), windows_key(cols[2]))
    for zone in list(links.keys()) + list(links.values()):
        if "/" in zone:
            add(zone.split("/")[-1].replace("_", " "), windows_key(zone))

    for line in open(fetch("countries", SOURCES["countries"]), encoding="utf-8"):
        m = re.match(r'\s*"([^"]+)":\s*"([^"]+)"', line)
        if m:
            add(m.group(1), windows_key(m.group(2)))

    names = sorted(entries)
    keys = sorted({key for _, key in entries.values()})
    if len(keys) > 255:
        sys.exit("too many zone keys")
    key_index = {key: i for i, key in enumerate(keys)}

    chunk_size = 12000
    chunks = [bytearray()]
    offsets = []
    zones = []
    for name in names:
        encoded = name.encode("ascii") + b"\n"
        if len(chunks[-1]) + len(encoded) > chunk_size:
            chunks[-1].extend(b" " * (chunk_size - len(chunks[-1])))
            chunks.append(bytearray())
        offsets.append((len(chunks) - 1) * chunk_size + len(chunks[-1]))
        zones.append(key_index[entries[name][1]])
        chunks[-1].extend(encoded)
    offsets.append((len(chunks) - 1) * chunk_size + len(chunks[-1]))
    chunks[-1].extend(b" " * (chunk_size - len(chunks[-1])))

    out_path = os.path.join(os.path.dirname(__file__), "..", "build", "zone_cities.h")
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "w", encoding="ascii", newline="\n") as out:
        out.write("// Generated by tools/gen-zone-cities.py - do not edit by hand.\n")
        out.write("// City/zone data from GeoNames (CC BY 4.0), IANA tzdb (public domain), CLDR and Tinycast.\n")
        out.write("#pragma once\n#include <cstddef>\n#include <cstdint>\n#include <string_view>\n\n")
        out.write("namespace zonecities {\n\n")
        out.write("inline constexpr std::size_t kChunkSize = %d;\n" % chunk_size)
        out.write("inline constexpr std::size_t kNameCount = %d;\n" % len(names))
        out.write("inline constexpr const wchar_t* kZoneKeys[] = {\n")
        for key in keys:
            out.write('    L"%s",\n' % key)
        out.write("};\n\n")
        for i, chunk in enumerate(chunks):
            out.write('inline constexpr char kChunk%d[] = R"ZC(%s)ZC";\n' % (i, chunk.decode("ascii")))
        out.write("\ninline constexpr std::string_view kChunks[] = {\n")
        for i in range(len(chunks)):
            out.write("    kChunk%d,\n" % i)
        out.write("};\n\n")
        out.write("inline constexpr uint32_t kNameOffsets[] = {\n")
        for i in range(0, len(offsets), 16):
            out.write("    " + ", ".join(str(v) for v in offsets[i : i + 16]) + ",\n")
        out.write("};\n\n")
        out.write("inline constexpr uint8_t kNameZones[] = {\n")
        for i in range(0, len(zones), 24):
            out.write("    " + ", ".join(str(v) for v in zones[i : i + 24]) + ",\n")
        out.write("};\n\n")
        out.write("inline std::string_view slice(uint32_t offset, uint32_t length) {\n")
        out.write("    const uint32_t chunk = offset / (uint32_t)kChunkSize;\n")
        out.write("    const uint32_t pos = offset - chunk * (uint32_t)kChunkSize;\n")
        out.write("    return chunk < std::size(kChunks) ? std::string_view(kChunks[chunk].data() + pos, length)\n")
        out.write("                                      : std::string_view();\n")
        out.write("}\n\n}  // namespace zonecities\n")
    print(f"wrote {os.path.abspath(out_path)}: {len(names)} names, {len(keys)} zones, {len(chunks)} chunks")


if __name__ == "__main__":
    main()
