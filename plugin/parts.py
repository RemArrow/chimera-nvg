"""The plugin's own flat shapes, written as OBJ in Unreal axes (cm). Nothing here is read from the game.

    python3 -I plugin/parts.py <out dir>

lens_l / lens_r   the night-vision mask: one eyepiece window per eye, bent back towards the outer side.
                  They sit where the GPNVG-18's eyepieces are, measured in the space of its flip lever.
mount_down / _up  the helmet shroud and arm a lowered or stowed Chimera hangs from on a body (body-mesh space:
                  X right is -, Y forward, Z up).
"""
import math
import sys

OUT = sys.argv[1]


def write(name, verts, tris, normals, group):
    with open(f"{OUT}/{name}.obj", "w") as f:
        f.writelines(f"v {x:.4f} {y:.4f} {z:.4f}\n" for x, y, z in verts)
        f.write("vt 0 0\n")
        f.writelines(f"vn {x:.3f} {y:.3f} {z:.3f}\n" for x, y, z in normals)
        f.write(f"usemtl {group}\n")
        for t, n in zip(tris, range(1, len(tris) + 1)):
            f.write("f " + " ".join(f"{i + 1}/1/{n}" for i in t) + "\n")


# ------------------------------------------------------------------ eyepiece windows
def lens(name, side):
    half_w, half_h, power, points = 2.11, 1.38, 2.6, 44
    cy, cz = 3.57, -7.89

    def point(y, z):  # y is measured outwards from the centre line
        return (-2.96 - 0.134 * max(0.0, y - 2.7) ** 2, side * y, z)

    ring = []
    for i in range(points):
        c, s = math.cos(2 * math.pi * i / points), math.sin(2 * math.pi * i / points)
        ring.append(point(cy + half_w * math.copysign(abs(c) ** (2 / power), c),
                          cz + half_h * math.copysign(abs(s) ** (2 / power), s)))
    verts = ring + [point(cy, cz)]
    tris = []
    for i in range(points):
        a, b = i, (i + 1) % points
        tris.append((points, a, b) if side > 0 else (points, b, a))  # both eyes face the same way
    write(name, verts, tris, [(-1, 0, 0)] * len(tris), "tan")


# ------------------------------------------------------------------ helmet arm
FACES = ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5))  # -x +x -y +y -z +z


def box(half_x, y0, y1, z0, z1):
    return [(x, y, z) for x in (-half_x, half_x) for y in (y0, y1) for z in (z0, z1)]


SHROUD = [box(1.9, 11.4, 12.6, 175.0, 180.2),   # plate on the helmet front
          box(2.3, 12.4, 13.4, 176.2, 179.4),   # its two rails
          box(1.0, 12.4, 14.2, 179.0, 180.4)]   # catch
HINGE = [box(2.2, 13.2, 16.0, 176.0, 178.4),
         box(2.6, 14.4, 15.4, 176.7, 177.7)]    # pivot pin
ARM = [box(0.8, 15.6, 20.4, 176.4, 177.4),
       box(1.6, 18.2, 20.8, 175.9, 176.7)]      # shoe on top of the bridge


def stow(p):
    """Lowered -> stowed, the swing the game's own goggle makes (124.8 degrees about X)."""
    x, y, z = p
    return (x, -0.57055 * y - 0.82127 * z + 169.6725, 0.82127 * y - 0.57055 * z + 265.7362)


def arm(name, boxes):
    verts, tris, normals = [], [], []
    for corners in boxes:
        centre = [sum(c[k] for c in corners) / 8 for k in range(3)]
        for face in FACES:
            q = [corners[i] for i in face]
            mid = [sum(p[k] for p in q) / 4 - centre[k] for k in range(3)]
            length = math.sqrt(sum(m * m for m in mid))
            n = tuple(m / length for m in mid)
            at = len(verts)
            verts += q  # a vertex per face corner: the engine drops non-manifold triangles
            tris += [(at, at + 1, at + 2), (at, at + 2, at + 3)]
            normals += [n, n]
    write(name, verts, tris, normals, "black")


lens("lens_l", -1)
lens("lens_r", 1)
arm("mount_down", SHROUD + HINGE + ARM)
arm("mount_up", SHROUD + HINGE + [[stow(p) for p in b] for b in ARM])
