#!/usr/bin/env python3
"""Writes webapp/app/ne_50m_islands.json: the islands the map's land file leaves out.

The map's land is Natural Earth's 1:110m (webapp/app/ne_110m_land.json), which draws almost no island:
no Canaries, Azores, Bermuda, Bahamas or Guam, so a station there is a dot on open water
(docs/architecture/webapp.md, The map). Natural Earth's 1:50m land has them. All of it is 268 KB as
shipped against the 110m's 28 KB; those of its islands the 110m lacks are 59 KB. This takes every polygon of the 50m land
that does not touch the 110m land (no point of either lies inside the other: where the 110m has an
island of its own, however crude, that one stays), rounds it to the two decimal places the other files have, and writes it in their form.

    python3 webapp/tools/map_islands.py path/to/ne_50m_land.geojson

The source is Natural Earth (public domain), release v5.1.2:
https://raw.githubusercontent.com/nvkelso/natural-earth-vector/v5.1.2/geojson/ne_50m_land.geojson
(sha256 e874b27a51d146452be360cafb3cc50c86001074a67d534113e6534682f9826b). Standard library only.
"""
import hashlib
import json
import sys
from pathlib import Path

APP = Path(__file__).resolve().parent.parent / "app"
LAND = APP / "ne_110m_land.json"
OUT = APP / "ne_50m_islands.json"
SOURCE_SHA256 = "e874b27a51d146452be360cafb3cc50c86001074a67d534113e6534682f9826b"


def polygons(collection):
    """Each polygon of a FeatureCollection, as its list of rings."""
    out = []
    for feature in collection["features"]:
        geometry = feature.get("geometry")
        if not geometry:
            continue
        if geometry["type"] == "Polygon":
            out.append(geometry["coordinates"])
        elif geometry["type"] == "MultiPolygon":
            out.extend(geometry["coordinates"])
    return out


def inside(point, ring):
    x, y = point
    hit = False
    j = len(ring) - 1
    for i in range(len(ring)):
        xi, yi = ring[i][0], ring[i][1]
        xj, yj = ring[j][0], ring[j][1]
        if (yi > y) != (yj > y) and x < (xj - xi) * (y - yi) / (yj - yi) + xi:
            hit = not hit
        j = i
    return hit


def rounded(ring):
    """The ring at two decimal places, a point that repeats the one before it dropped."""
    out = []
    for point in ring:
        q = [round(point[0], 2), round(point[1], 2)]
        if not out or out[-1] != q:
            out.append(q)
    return out


def islands(land, detailed):
    """The polygons of `detailed` that are no part of `land`, rounded; a ring left with under four points is gone."""
    boxes = []
    for polygon in land:
        ring = polygon[0]
        xs, ys = [p[0] for p in ring], [p[1] for p in ring]
        boxes.append((min(xs), min(ys), max(xs), max(ys), ring))

    def on_land(point):
        return any(b[0] <= point[0] <= b[2] and b[1] <= point[1] <= b[3] and inside(point, b[4]) for b in boxes)

    out = []
    for polygon in detailed:
        ring = polygon[0]
        xs, ys = [p[0] for p in ring], [p[1] for p in ring]
        box = (min(xs), min(ys), max(xs), max(ys))
        # Touching the land's: a point of either inside the other. The land's own crude island stays, alone:
        # the two drawn together are two coasts that cross (Abaco, on the station, 2026-12-26).
        if any(on_land(p) for p in ring):
            continue
        if any(box[0] <= q[0] <= box[2] and box[1] <= q[1] <= box[3] and inside(q, ring) for b in boxes for q in b[4]):
            continue
        rings = [r for r in (rounded(r) for r in polygon) if len(r) >= 4]
        if rings:
            out.append(rings)
    return out


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    raw = Path(sys.argv[1]).read_bytes()
    got = hashlib.sha256(raw).hexdigest()
    if got != SOURCE_SHA256:
        print(f"warning: {sys.argv[1]} is not the release this file was made from (sha256 {got})", file=sys.stderr)
    found = islands(polygons(json.loads(LAND.read_text())), polygons(json.loads(raw)))
    features = [{"type": "Feature", "geometry": {"type": "Polygon", "coordinates": rings}} for rings in found]
    text = json.dumps({"type": "FeatureCollection", "features": features}, separators=(",", ":"))
    OUT.write_text(text)
    print(f"{OUT.name}: {len(features)} islands, {len(text)} bytes")


if __name__ == "__main__":
    main()
