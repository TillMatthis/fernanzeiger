#!/usr/bin/env python3
"""PNG renders: hook sections (assembled + both print poses), arm side view, parts in print pose."""
import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import trimesh  # noqa: E402
from mpl_toolkits.mplot3d.art3d import Poly3DCollection  # noqa: E402
from matplotlib.patches import Polygon as MPoly  # noqa: E402

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import case_hooks as ch  # noqa: E402

OUT = HERE / "out"
R = OUT / "render"


def section_polys(mesh, origin, normal, to2d):
    sec = mesh.section(plane_origin=origin, plane_normal=normal)
    if sec is None:
        return []
    polys = []
    for ent in sec.discrete:
        pts = np.array([to2d(p) for p in ent])
        polys.append(pts)
    return polys


def draw(ax, polys, color, label=None, alpha=0.85):
    first = True
    for pts in polys:
        ax.add_patch(MPoly(pts, closed=True, facecolor=color, edgecolor="k", lw=0.6, alpha=alpha,
                           label=label if first else None))
        first = False


def hook_sections(p, d):
    h = p["_hook"]
    k = ch.derived_hook(h, p, d)
    bez = trimesh.load(R / "unit_bezel.stl", force="mesh")
    cov = trimesh.load(R / "unit_back_cover.stl", force="mesh")
    for side, pos, dr in h["hooks"]:
        if side not in ("R", "L"):
            continue
        f = ch.site_frame(side, pos, dr, h, d, k)
        a_in = h["a_in"][side]
        s_c = pos
        g0, sg = f["g0"], f["sgn"]
        to_nw = lambda q: (sg * (q[0] - g0), q[2])  # noqa: E731
        bp = section_polys(bez, (0, s_c, 0), (0, 1, 0), to_nw)
        cp = section_polys(cov, (0, s_c, 0), (0, 1, 0), to_nw)
        fig, axs = plt.subplots(1, 3, figsize=(17, 7.5))
        fw, bw = d["front_w"], d["back_w"]
        titles = ["assembled (w = toward the viewer; wall side at the bottom)",
                  "BEZEL as printed: front face on the bed\n(z = front_w - w)",
                  "BACK COVER as printed: outer face on the bed\n(z = w - back_w)"]
        tf = [lambda P: P, lambda P: np.c_[P[:, 0], fw - P[:, 1]], lambda P: np.c_[P[:, 0], P[:, 1] - bw]]
        lims = [(-12.5, 4.0), (5.0, 22.5), (-0.5, 6.5)]
        for i, ax in enumerate(axs):
            if i in (0, 1):
                draw(ax, [tf[i](q) for q in bp], "#7fb3d5", "bezel")
            if i in (0, 2):
                draw(ax, [tf[i](q) for q in cp], "#f5b041", "back cover")
            ax.set_aspect("equal")
            ax.set_xlim(-4.5, 8.5)
            ax.set_ylim(*lims[i])
            ax.set_xlabel("n  [mm, inward from the bezel cavity wall]")
            ax.set_ylabel("print height z  [mm] (bed = 0)" if i else "w  [mm]")
            ax.set_title(titles[i], fontsize=10)
            ax.grid(alpha=0.3)
            ax.legend(loc="upper right", fontsize=8)
            if i:
                y0 = lims[i][0] + 0.15 * (lims[i][1] - lims[i][0])
                ax.annotate("", xy=(7.8, y0 + 3), xytext=(7.8, y0), arrowprops=dict(arrowstyle="->", lw=2, color="green"))
                ax.text(6.4, y0 - 0.9, "build up", color="green", fontsize=8)
        a1 = axs[1]
        a1.annotate("return face = downward face here:\n40° to the bed (limit), no support", xy=(a_in + 0.6, fw - k["hook_top"] + 0.45),
                    xytext=(1.6, 21.0), fontsize=8, arrowprops=dict(arrowstyle="->"))
        a2 = axs[2]
        a2.annotate("window ceiling = downward face here:\n40° to the bed, grows from the plate side", xy=(a_in + 1.0, k["ceil"](1.0) - bw),
                    xytext=(-4.2, 5.6), fontsize=8, arrowprops=dict(arrowstyle="->"))
        ax = axs[0]
        ax.annotate("hook return face\n= 50° retention angle", xy=(a_in + 0.6, k["hook_top"] - 0.45),
                    xytext=(2.5, -4.0), fontsize=8, arrowprops=dict(arrowstyle="->"))
        ax.annotate("window ceiling = catch face\n40° to bed (cover pose)", xy=(a_in + 1.2, k["ceil"](0.95)),
                    xytext=(3.6, -6.2), fontsize=8, arrowprops=dict(arrowstyle="->"))
        ax.annotate("lead face, 30° insertion", xy=(a_in + 0.5, k["tip_bot"] + 0.9), xytext=(3.0, -11.9),
                    fontsize=8, arrowprops=dict(arrowstyle="->"))
        ax.annotate("slit: room to flex", xy=(a_in - h["arm_h"] - 0.5, -3.0), xytext=(-4.3, 2.8), fontsize=8,
                    arrowprops=dict(arrowstyle="->"))
        ax.annotate("pry here from the back\n(window open at back face)", xy=(a_in + 0.6, -11.4), xytext=(-4.3, -12.3),
                    fontsize=8, arrowprops=dict(arrowstyle="->"))
        fig.suptitle(f"Hook site {side} @ {pos:.0f} mm — section across the wall at the hook centre", fontsize=12)
        fig.tight_layout(rect=(0, 0, 1, 0.94))
        fig.savefig(R / f"section_hook_{side}{pos:.0f}.png", dpi=130)
        plt.close(fig)

        # Side view along the wall through the arm (shows the 42° top = Bayer width taper).
        n_mid = a_in - h["arm_h"] / 2
        g = g0 + sg * n_mid
        to_xw = lambda q: (dr * (q[1] - f["s_root"]), q[2])  # noqa: E731
        bp2 = section_polys(bez, (g, 0, 0), (1, 0, 0), to_xw)
        cp2 = section_polys(cov, (g0 + sg * (a_in + h["seat_gap"] + 0.6), 0, 0), (1, 0, 0), to_xw)
        fig, axs = plt.subplots(1, 2, figsize=(15, 6))
        draw(axs[0], bp2, "#7fb3d5", f"bezel, cut through the arm (n = {n_mid:.1f})")
        draw(axs[0], cp2, "#f5b041", "back cover, cut through the post", alpha=0.5)
        draw(axs[1], [np.c_[q[:, 0], d["front_w"] - q[:, 1]] for q in bp2], "#7fb3d5", "bezel as printed (z = front_w - w)")
        for i, ax in enumerate(axs):
            ax.set_aspect("equal")
            ax.set_xlim(-h["root_len"] - 4, k["L"] + 5)
            ax.set_ylim((6, 23) if i else (-12.5, 4))
            ax.set_xlabel("x  [mm along the wall, from the arm root]")
            ax.set_ylabel("print height z [mm]" if i else "w [mm]")
            ax.grid(alpha=0.3)
            ax.legend(loc="lower left" if not i else "upper left", fontsize=8)
        axs[0].set_title("arm side view: top falls 42° toward the tip (printable; height tapers ~2:1)", fontsize=10)
        axs[1].set_title("as printed: the arm's underside rises 42° from the root, no support", fontsize=10)
        fig.tight_layout()
        fig.savefig(R / f"arm_side_{side}{pos:.0f}.png", dpi=130)
        plt.close(fig)


def _rot(elev, azim):
    a, e = np.radians(azim), np.radians(elev)
    Rz = np.array([[np.cos(a), -np.sin(a), 0], [np.sin(a), np.cos(a), 0], [0, 0, 1]])
    Rx = np.array([[1, 0, 0], [0, np.cos(e), -np.sin(e)], [0, np.sin(e), np.cos(e)]])
    return Rx @ Rz


def rasterize(meshes, elev, azim, size=1100, margin=0.05):
    """Tiny orthographic z-buffer renderer (no GL needed). meshes: list of (trimesh, rgb)."""
    M = _rot(elev, azim)
    # view: x right, y up (rotated z), depth = rotated y (toward viewer is -y after Rx)
    allv = np.vstack([m.vertices for m, _ in meshes]) @ M.T
    lo, hi = allv.min(0), allv.max(0)
    span = max(hi[0] - lo[0], hi[2] - lo[2]) * (1 + 2 * margin)
    cx, cz = (lo[0] + hi[0]) / 2, (lo[2] + hi[2]) / 2
    sc = size / span
    img = np.ones((size, size, 3))
    zb = np.full((size, size), np.inf)
    light = np.array([-0.35, -0.75, 0.55])
    light /= np.linalg.norm(light)
    for m, rgb in meshes:
        V = m.vertices @ M.T
        N = m.face_normals @ M.T
        P = np.c_[(V[:, 0] - cx) * sc + size / 2, size / 2 - (V[:, 2] - cz) * sc, V[:, 1]]
        T = P[m.faces]
        shade = 0.30 + 0.70 * np.abs(N @ light)
        col = np.clip(shade[:, None] * np.array(rgb)[None, :], 0, 1)
        x0 = np.clip(np.floor(T[:, :, 0].min(1)).astype(int), 0, size - 1)
        x1 = np.clip(np.ceil(T[:, :, 0].max(1)).astype(int), 0, size - 1)
        y0 = np.clip(np.floor(T[:, :, 1].min(1)).astype(int), 0, size - 1)
        y1 = np.clip(np.ceil(T[:, :, 1].max(1)).astype(int), 0, size - 1)
        for i in range(len(T)):
            if x1[i] < x0[i] or y1[i] < y0[i]:
                continue
            (ax_, ay, az), (bx, by, bz), (qx, qy, qz) = T[i]
            den = (by - qy) * (ax_ - qx) + (qx - bx) * (ay - qy)
            if abs(den) < 1e-12:
                continue
            xs, ys = np.meshgrid(np.arange(x0[i], x1[i] + 1) + 0.5, np.arange(y0[i], y1[i] + 1) + 0.5)
            l1 = ((by - qy) * (xs - qx) + (qx - bx) * (ys - qy)) / den
            l2 = ((qy - ay) * (xs - qx) + (ax_ - qx) * (ys - qy)) / den
            l3 = 1 - l1 - l2
            inside = (l1 >= -1e-6) & (l2 >= -1e-6) & (l3 >= -1e-6)
            if not inside.any():
                continue
            z = l1 * az + l2 * bz + l3 * qz
            yy, xx = (ys[inside] - 0.5).astype(int), (xs[inside] - 0.5).astype(int)
            zz = z[inside]
            closer = zz < zb[yy, xx]
            zb[yy[closer], xx[closer]] = zz[closer]
            img[yy[closer], xx[closer]] = col[i]
    # simple outline: depth discontinuities
    dz = np.zeros_like(zb)
    finite = np.isfinite(zb)
    zf = np.where(finite, zb, zb[finite].max() + 50 if finite.any() else 0)
    dz[1:, :] = np.maximum(dz[1:, :], np.abs(np.diff(zf, axis=0)))
    dz[:, 1:] = np.maximum(dz[:, 1:], np.abs(np.diff(zf, axis=1)))
    img[dz > 1.5] *= 0.25
    return img


def render_mesh(path, png, title, elev=30, azim=-35, color="#9ecae1"):
    m = trimesh.load(path, force="mesh")
    img = rasterize([(m, matplotlib.colors.to_rgb(color))], elev, azim)
    fig = plt.figure(figsize=(9, 9))
    plt.imshow(img)
    plt.axis("off")
    plt.title(title)
    fig.tight_layout()
    fig.savefig(png, dpi=110)
    plt.close(fig)


def render_assembly(png, explode=30.0):
    parts = [("unit_plate.stl", "#bbbbbb", -explode), ("unit_back_cover.stl", "#f5b041", 0.0),
             ("unit_bezel.stl", "#7fb3d5", explode)]
    ms = []
    for fn, col, dz in parts:
        m = trimesh.load(R / fn, force="mesh")
        m.apply_translation((0, 0, dz))
        ms.append((m, matplotlib.colors.to_rgb(col)))
    img = rasterize(ms, elev=-30, azim=-35)
    fig = plt.figure(figsize=(10, 10))
    plt.imshow(img)
    plt.axis("off")
    plt.title("exploded, seen from behind (wall side): wall plate (grey) / back cover (orange) / bezel (blue)")
    fig.tight_layout()
    fig.savefig(png, dpi=110)
    plt.close(fig)
    ms2 = [(trimesh.load(R / "unit_back_cover.stl", force="mesh"), matplotlib.colors.to_rgb("#f5b041")),
           (trimesh.load(R / "unit_bezel.stl", force="mesh"), matplotlib.colors.to_rgb("#7fb3d5"))]
    img = rasterize(ms2, elev=25, azim=-35)
    fig = plt.figure(figsize=(10, 10))
    plt.imshow(img)
    plt.axis("off")
    plt.title("assembled unit, front view (symmetric front unchanged)")
    fig.tight_layout()
    fig.savefig(str(png).replace("exploded", "front"), dpi=110)
    plt.close(fig)


def plan_section(mesh, w, mirror=True):
    """Polygons (with holes) of a section at constant w, in (u, v) or mirrored (-u, v)."""
    sec = mesh.section(plane_origin=(0, 0, w), plane_normal=(0, 0, 1))
    T = np.eye(4)
    T[2, 3] = -w
    pl, _ = sec.to_2D(to_2D=T, check=False)
    out = []
    for poly in pl.polygons_full:
        rings = [np.array(poly.exterior.coords)] + [np.array(r.coords) for r in poly.interiors]
        if mirror:
            rings = [np.c_[-r[:, 0], r[:, 1]] for r in rings]
        out.append(rings)
    return out


def draw_holed(ax, polys, color, label=None, alpha=0.9):
    from matplotlib.path import Path as MPath
    from matplotlib.patches import PathPatch
    first = True
    for rings in polys:
        verts, codes = [], []
        for r in rings:
            verts += r.tolist()
            codes += [MPath.MOVETO] + [MPath.LINETO] * (len(r) - 2) + [MPath.CLOSEPOLY]
        ax.add_patch(PathPatch(MPath(verts, codes), facecolor=color, edgecolor="k", lw=0.6, alpha=alpha,
                               label=label if first else None))
        first = False


def speaker_renders(p, d, sfx=""):
    """Section through the speaker (assembled, hung) and a back view of cover + plate."""
    from matplotlib.patches import Rectangle, FancyArrowPatch
    h = p["_hook"]
    nh = len(ch.speaker_holes(p))
    du0, du1 = h["sound_duct_u"]
    duct_txt = f"{du1 - du0:.0f} x {p['plate_t'] + p['plate_gap']:.1f} mm"
    bez = trimesh.load(R / f"unit_bezel{sfx}.stl", force="mesh")
    off = h["cover_offset"]
    cov = trimesh.load(R / f"unit_back_cover{sfx}.stl", force="mesh")
    pla = trimesh.load(R / f"unit_plate{sfx}.stl", force="mesh")
    lu, wv = ch.base.speaker_dims(p)
    cu, cv = p["speaker_centre"]
    holes = ch.speaker_holes(p)
    # cut through a row of holes near the speaker centre
    u_cut = min({u for u, _ in holes}, key=lambda u: abs(u - cu))
    to_vw = lambda q: (q[1], q[2])  # noqa: E731
    fig, axs = plt.subplots(2, 1, figsize=(16, 11), gridspec_kw=dict(height_ratios=[1, 1.25]))
    for ax, (vlo, vhi, wlo, whi) in zip(axs, [(-14, 80, -16.5 - off, 11.5), (24, 66, -15.5 - off, 1.5)]):
        draw(ax, section_polys(bez, (u_cut, 0, 0), (1, 0, 0), to_vw), "#7fb3d5", "bezel")
        draw(ax, section_polys(cov, (u_cut, 0, 0), (1, 0, 0), to_vw), "#f5b041", "back cover")
        draw(ax, section_polys(pla, (u_cut, 0, 0), (1, 0, 0), to_vw), "#bbbbbb", "wall plate")
        ax.add_patch(Rectangle((cv - wv / 2, -h["speaker_thickness"]), wv, h["speaker_thickness"], fc="#555", ec="k",
                               alpha=0.8, label=f"speaker {p['speaker']} ({h['speaker_thickness']} mm)"))
        ax.add_patch(Rectangle((-8, -1.0), 172, 1.0, fc="#2e7d32", alpha=0.35, label="PCB (back face at w 0)"))
        floor = p["cover_inner_w"] - h["speaker_recess"] + off
        gt = -h["speaker_thickness"] - floor
        if off > 0:
            for v0 in (cv - wv / 2, cv + wv / 2 - h["gasket_band"]):
                ax.add_patch(Rectangle((v0, floor - off), h["gasket_band"], off, fc="#f5b041", ec="k", lw=0.4,
                                       label="raised seat ring (cover_offset)" if v0 < cv else None))
        for v0 in (cv - wv / 2, cv + wv / 2 - h["gasket_band"]):
            ax.add_patch(Rectangle((v0, floor), h["gasket_band"], gt, fc="#e91e63", alpha=0.6,
                                   label="foam gasket (3 mm band)" if v0 < cv else None))
        ax.add_patch(Rectangle((cv - h["membrane_v"] / 2, -h["speaker_thickness"] - 0.25), h["membrane_v"], 0.25, fc="#ffeb3b",
                               ec="k", lw=0.4, label=f"membrane (assumed {h['membrane_v']:.0f} mm wide here)"))
        ax.axhspan(-30, d["plate_back_w"], color="#8d6e63", alpha=0.35)
        ax.text(vlo + 1, d["plate_back_w"] - 1.2, "WALL", fontsize=9, color="#4e342e")
        ax.set_xlim(vlo, vhi)
        ax.set_ylim(wlo, whi)
        ax.set_aspect("equal")
        ax.grid(alpha=0.25)
        ax.set_xlabel("v [mm] (0 = bottom edge of the PCB; the unit's bottom edge is on the left)")
        ax.set_ylabel("w [mm] (front = up)")
    a0, a1 = axs
    a0.legend(loc="upper right", fontsize=8, ncol=2)
    a0.set_title(f"{p['speaker']}: section through the speaker at u = {u_cut:.1f} (hung on the wall). Sound: membrane -> holes -> duct in the "
                 f"wall plate -> out at the bottom edge", fontsize=11)
    y = d["back_w"] - 1.75
    a0.add_patch(FancyArrowPatch((cv, -7.5), (cv, y), arrowstyle="-|>", mutation_scale=14, color="#c62828", lw=2))
    a0.add_patch(FancyArrowPatch((cv - 2, y), (-12.5, y), arrowstyle="-|>", mutation_scale=16, color="#c62828", lw=2.5))
    a0.text(5, y + 0.6, f"sound duct {duct_txt} (plate cut away) -> bottom edge", color="#c62828", fontsize=9)
    ct = p["cover_t"] - h["speaker_recess"]
    pk = f"{h['speaker_recess']} mm pocket = gasket seat" if h["speaker_recess"] > 0 else "no pocket needed (3.0 mm air)"
    a1.set_title(f"zoom: {pk}, crush rib, {nh} x {h['sp_hole_d']} mm holes through the {ct:.1f} mm cover; plate cut away "
                 "behind the holes", fontsize=10)
    a1.annotate("crush rib 0.8 x 0.6", xy=(cv - wv / 2 + h["gasket_band"] / 2, floor + 0.3), xytext=(25, -4.0), fontsize=8,
                arrowprops=dict(arrowstyle="->"))
    a1.annotate(f"air over membrane {gt:.1f} mm", xy=(cv, floor + gt / 2), xytext=(cv + 6, -4.0), fontsize=8,
                arrowprops=dict(arrowstyle="->"))
    cwu, cwv, sw, sh = p["cable_window"]
    a1.annotate("cable window + notch (lower box mouth)\nseparate from the speaker, outside the gasket", xy=(cwv, d["back_w"] + 1.0),
                xytext=(52, -2.5), fontsize=8, arrowprops=dict(arrowstyle="->"))
    a1.legend(loc="lower right", fontsize=7)
    fig.tight_layout()
    fig.savefig(R / f"section_speaker{sfx}.png", dpi=130)
    plt.close(fig)

    # Back view (seen from the wall): cover section just inside its back face, plate overlaid.
    fig, axs = plt.subplots(1, 2, figsize=(17, 10.5), gridspec_kw=dict(width_ratios=[1, 1.15]))
    mir = lambda q: (-q[0], q[1])  # noqa: E731  seen from the wall: u runs to the left
    for i, ax in enumerate(axs):
        cpol = plan_section(cov, d["back_w"] + 0.4)
        ppol = plan_section(pla, (d["plate_back_w"] + d["plate_front_w"]) / 2)
        draw_holed(ax, cpol, "#f5b041", "back cover (outer face)", alpha=0.95)
        draw_holed(ax, ppol, "#9e9e9e", "wall plate (between cover and wall, seen from the wall)", alpha=0.55)
        ax.add_patch(Rectangle((-(cu + lu / 2), cv - wv / 2), lu, wv, fill=False, ec="#555", ls="--", lw=1.2,
                               label=f"speaker {lu:.0f} x {wv:.0f} (inside)"))
        from matplotlib.patches import Ellipse
        ax.add_patch(Ellipse((-cu, cv), h["membrane_u"], h["membrane_v"], fill=False, ec="#c62828", lw=1, ls=":",
                             label=f"membrane (assumed {h['membrane_u']:.0f} x {h['membrane_v']:.0f})"))
        ax.add_patch(FancyArrowPatch((-(du0 + du1) / 2, cv - 4), (-(du0 + du1) / 2, d["out_v"][0] - 2), arrowstyle="-|>",
                                     mutation_scale=18, color="#c62828", lw=2.5))
        ax.set_aspect("equal")
        ax.grid(alpha=0.2)
        ax.set_xlabel("-u [mm] (seen from the wall side, so left/right are mirrored)")
        ax.set_ylabel("v [mm]")
    ax = axs[0]
    ax.set_xlim(-d["out_u"][1] - 3, -d["out_u"][0] + 3)
    ax.set_ylim(d["out_v"][0] - 6, d["out_v"][1] + 3)
    ax.set_title(f"{p['speaker']}: back view (from the wall): cover + wall plate", fontsize=11)
    ax.legend(loc="upper center", fontsize=8)
    ax = axs[1]
    ax.set_xlim(-95, -25)
    ax.set_ylim(-14, 76)
    ax.set_title(f"zoom: {nh} sound holes over the membrane, duct down to the bottom edge,\ncable window 16 x 6 + 3.6 mm strain-relief notch in the lower box mouth",
                 fontsize=10)
    ax.text(-cwu + 6, cwv + 6.5, "cable window\n+ notch", fontsize=9, ha="right")
    ax.text(-(du0 + du1) / 2 + 1, 12, "sound\nduct", color="#c62828", fontsize=9, ha="right")
    ax.text(-cu - 1, cv + wv / 2 + 1.5, "speaker holes", color="#c62828", fontsize=9, ha="center")
    fig.tight_layout()
    fig.savefig(R / f"back_view_speaker_cable{sfx}.png", dpi=120)
    plt.close(fig)

    # 3D view of the cover's back face with the plate, from the wall side.
    ms = [(cov, matplotlib.colors.to_rgb("#f5b041")), (pla.copy().apply_translation((0, 0, -12)), matplotlib.colors.to_rgb("#bbbbbb"))]
    img = rasterize(ms, elev=-60, azim=160)
    fig = plt.figure(figsize=(10, 10))
    plt.imshow(img)
    plt.axis("off")
    plt.title("back cover (orange) and wall plate (grey, pulled 12 mm off) from the wall side: speaker holes, duct, cable window")
    fig.tight_layout()
    fig.savefig(R / f"back_3d_speaker_cable{sfx}.png", dpi=110)
    plt.close(fig)


def watermark_render(p, d):
    """Wall plate front face = top face in print, seen from above / from the device side."""
    h = p["_hook"]
    pla = trimesh.load(R / "unit_plate.stl", force="mesh")
    fig, axs = plt.subplots(1, 2, figsize=(16, 10), gridspec_kw=dict(width_ratios=[1, 1.1]))
    w = d["plate_front_w"] - h["wm_depth"] / 2
    for ax in axs:
        draw_holed(ax, plan_section(pla, w, mirror=False), "#9e9e9e", "wall plate, cut 0.2 mm below the top (front) face", alpha=0.95)
        ax.set_aspect("equal")
        ax.grid(alpha=0.2)
        ax.set_xlabel("u [mm] (seen from above in the print pose = from the device side)")
        ax.set_ylabel("v [mm]")
    for u, v in p["pegs"]:
        axs[0].add_patch(plt.Circle((u, v), p["peg_d"] / 2 + 1.0, fill=False, ec="#c62828", lw=1.2))
    axs[0].text(p["pegs"][0][0] + 4, p["pegs"][0][1] - 2, "peg", color="#c62828", fontsize=8)
    axs[0].set_title("wall plate TOP face in print (front, toward the cover):\n"
                     f"'{h['watermark']}' debossed {h['wm_depth']} mm, reads correctly from above; red = peg bases", fontsize=10)
    axs[0].legend(loc="upper center", fontsize=8)
    axs[0].set_xlim(p["plate_u"][0] - 4, p["plate_u"][1] + 4)
    axs[0].set_ylim(p["plate_v"][0] - 4, p["plate_v"][1] + 8)
    u, v = h["wm_pos"]
    axs[1].set_xlim(u - 14, u + 14)
    axs[1].set_ylim(v - 36, v + 36)
    axs[1].set_title("zoom (white letters = 0.4 mm recess, floor faces up, walls vertical: no bridges)", fontsize=10)
    fig.tight_layout()
    fig.savefig(R / "wall_plate_top_watermark.png", dpi=120)
    plt.close(fig)

def main():
    p, d, parts = ch.build()
    hook_sections(p, d)
    render_mesh(OUT / "parts" / "bezel.stl", R / "print_bezel.png", "bezel, print pose (front face on the bed)", elev=50, azim=-30)
    render_mesh(OUT / "parts" / "back_cover_3020.stl", R / "print_back_cover.png", "back cover, print pose (outer face on the bed)",
                color="#f5b041", elev=45, azim=-30)
    render_mesh(OUT / "parts" / "wall_plate.stl", R / "print_wall_plate.png", "wall plate, print pose", color="#bbbbbb")
    render_mesh(OUT / "plates" / "plate3_coupon_3arms_1cover.stl", R / "print_coupon_plate.png",
                "coupon plate: arm 1.0 / 1.2 / 1.4 mm (1-3 grooves) + cover strip", elev=40, azim=-30)
    render_mesh(OUT / "parts" / "bezel_3525.stl", R / "print_bezel_3525.png", "bezel 3525 (2 mm deeper), print pose", elev=50, azim=-30)
    render_mesh(OUT / "parts" / "back_cover_3525.stl", R / "print_back_cover_3525.png",
                "back cover 3525 (pads 5 mm, seat ring), print pose", color="#f5b041", elev=45, azim=-30)
    render_mesh(OUT / "parts" / "wall_plate_3525.stl", R / "print_wall_plate_3525.png",
                "wall plate 3525: 4 box screws per box, print pose", color="#bbbbbb")
    render_assembly(R / "assembly_exploded.png")
    speaker_renders(p, d)
    p5, d5, _ = ch.build(speaker="3525")
    speaker_renders(p5, d5, "_3525")
    watermark_render(p, d)
    print("renders in", R)


if __name__ == "__main__":
    main()
