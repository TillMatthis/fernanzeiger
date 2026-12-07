#!/usr/bin/env python3
"""Support-free printability check for STL files that are already in print pose (bed at z = min).

For every triangle whose normal points down (n_z < 0) we take its angle to the bed,
    tilt_from_bed = acos(|n_z|) in degrees (0 = flat ceiling, 90 = vertical wall).
A downward face is OK when tilt_from_bed >= LIMIT (default 40 deg, the printer's PETG limit).

Faces below the limit are grouped into connected patches and classified:
  bed       patch lies on the build plate (z_max < 0.05 mm)              -> ok
  first-mm  patch touches z < 1.0 mm with a span <= 1.0 mm (front edge fillet R0.8, foot) -> ok, listed
  bridge    nearly flat (tilt < 5 deg) and its shortest plan span <= 10 mm -> ok, listed with spans
  short     any patch whose shortest plan span is <= 1.3 mm (top of the 1.2 mm mic pinholes) -> ok, listed
  FAIL      anything else
Exit code 1 if any FAIL. Tiny slivers (< 0.005 mm2 total) are ignored and counted.
"""
import argparse
import math
import sys

import numpy as np
import trimesh

SHORT = 1.3  # mm: patches narrower than this (e.g. the top of the 1.2 mm mic pinholes) bridge


def patches(mesh, idx):
    if len(idx) == 0:
        return []
    sub = set(int(i) for i in idx)
    adj = mesh.face_adjacency
    m = np.isin(adj[:, 0], idx) & np.isin(adj[:, 1], idx)
    import networkx as nx
    g = nx.Graph()
    g.add_nodes_from(sub)
    g.add_edges_from(adj[m].tolist())
    return [np.array(sorted(c)) for c in nx.connected_components(g)]


def plan_span(mesh, faces):
    """Shortest plan-view extent of a patch, via its minimum-area bounding rectangle."""
    pts = mesh.vertices[np.unique(mesh.faces[faces].ravel())][:, :2]
    if len(pts) < 3:
        return 0.0, 0.0
    try:
        import shapely.geometry as sg
        poly = sg.MultiPoint([tuple(p) for p in pts]).convex_hull.minimum_rotated_rectangle
        xy = np.array(poly.exterior.coords)[:4]
        e = [np.linalg.norm(xy[i] - xy[(i + 1) % 4]) for i in range(2)]
        return min(e), max(e)
    except Exception:
        ext = pts.max(0) - pts.min(0)
        return float(min(ext)), float(max(ext))


def check(path, limit=40.0, verbose=True):
    mesh = trimesh.load(path, force="mesh")
    z0 = mesh.bounds[0][2]
    mesh.apply_translation((0, 0, -z0))
    nz = mesh.face_normals[:, 2]
    tilt = np.degrees(np.arccos(np.clip(np.abs(nz), 0, 1)))
    down = nz < -1e-9
    bad = np.where(down & (tilt < limit - 0.05))[0]
    res = dict(file=path, faces=len(mesh.faces), watertight=bool(mesh.is_watertight),
               bodies=len(mesh.split(only_watertight=False)),
               volume_ok=bool(mesh.is_volume), bed=0, first_mm=[], bridges=[], fails=[], slivers=0)
    for pf in patches(mesh, bad):
        area = float(mesh.area_faces[pf].sum())
        zmax = float(mesh.triangles[pf][:, :, 2].max())
        zmin = float(mesh.triangles[pf][:, :, 2].min())
        mint = float(tilt[pf].min())
        smin, smax = plan_span(mesh, pf)
        c = mesh.triangles_center[pf].mean(0)
        rec = dict(area=round(area, 3), z=(round(zmin, 2), round(zmax, 2)), min_tilt=round(mint, 1),
                   span=(round(smin, 2), round(smax, 2)), at=tuple(round(float(v), 1) for v in c))
        if zmax < 0.05:
            res["bed"] += 1
        elif zmin < 0.05 and zmax < 1.0:  # bed face plus the R0.8 front-edge fillet around it
            res["bed"] += 1
            res["first_mm"].append(rec)
        elif area < 0.005:
            res["slivers"] += 1
        elif zmin < 1.0 and smin <= 1.0:
            res["first_mm"].append(rec)  # bed-edge fillet foot
        elif mint < 5.0 and smin <= 10.0 and float(tilt[pf].max()) < 5.0:
            res["bridges"].append(rec)
        elif smin <= SHORT:  # top of a small horizontal hole / very short span: prints as a bridge
            rec["short"] = True
            res["bridges"].append(rec)
        else:
            res["fails"].append(rec)
    if verbose:
        st = "PASS" if not res["fails"] else "FAIL"
        print(f"{st}  {path}: {res['faces']} faces, watertight {res['watertight']}, bodies {res['bodies']}, "
              f"bed patches {res['bed']}, first-mm {len(res['first_mm'])}, bridges {len(res['bridges'])}, "
              f"slivers {res['slivers']}, FAILS {len(res['fails'])}")
        for b in res["bridges"]:
            tag = "short " if b.get("short") else "bridge"
            print(f"      {tag}  span {b['span'][0]:.2f} x {b['span'][1]:.2f} mm at z {b['z'][1]:.2f}, xyz {b['at']}")
        for b in res["first_mm"]:
            print(f"      first-mm span {b['span'][0]:.2f} mm, z {b['z']}, tilt >= {b['min_tilt']}")
        for b in res["fails"]:
            print(f"      FAIL    tilt {b['min_tilt']} deg, area {b['area']} mm2, z {b['z']}, span {b['span']}, xyz {b['at']}")
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stl", nargs="+")
    ap.add_argument("--limit", type=float, default=40.0)
    ap.add_argument("--plates", action="store_true", help="allow several bodies (print plates)")
    a = ap.parse_args()
    ok = True
    for f in a.stl:
        r = check(f, a.limit)
        ok = ok and not r["fails"] and r["watertight"] and (r["bodies"] == 1 or a.plates)
    print("ALL PASS" if ok else "SOME FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
