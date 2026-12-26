# SPDX-License-Identifier: AGPL-3.0-only
"""Headless Blender post-processor for AI-generated GLB meshes.

Usage:
    blender --background --python scripts/blender_finalize_glb.py -- \
        --input raw.glb --output final.glb \
        --target-height 1.15 --max-tris 12000 --preview preview.png
"""
from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path

import bpy
from mathutils import Vector


def parse_args() -> argparse.Namespace:
    argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    parser = argparse.ArgumentParser(description="Finalize AI-generated GLB asset in Blender.")
    parser.add_argument("--input", required=True, help="Input GLB/OBJ path")
    parser.add_argument("--output", required=True, help="Output finalized GLB path")
    parser.add_argument("--target-height", type=float, default=0.0, help="Target Z height in meters (0 = keep)")
    parser.add_argument("--target-width", type=float, default=0.0, help="Target X width in meters (0 = keep)")
    parser.add_argument("--max-tris", type=int, default=12000, help="Triangle cap for decimation (0 = skip)")
    parser.add_argument("--max-tex", type=int, default=1024, help="Max image texture dimension in px")
    parser.add_argument("--preview", default="", help="Optional PNG preview output path")
    return parser.parse_args(argv)


def clear_scene() -> None:
    bpy.ops.wm.read_factory_settings(use_empty=True)


def import_mesh(path: Path) -> list[bpy.types.Object]:
    ext = path.suffix.lower()
    if ext in (".glb", ".gltf"):
        bpy.ops.import_scene.gltf(filepath=str(path))
    elif ext == ".obj":
        bpy.ops.wm.obj_import(filepath=str(path))
    else:
        raise ValueError(f"Unsupported mesh format: {ext}")
    return [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]


def world_bounds(meshes: list[bpy.types.Object]) -> tuple[Vector, Vector]:
    xs, ys, zs = [], [], []
    for obj in meshes:
        for corner in obj.bound_box:
            wc = obj.matrix_world @ Vector(corner)
            xs.append(wc.x)
            ys.append(wc.y)
            zs.append(wc.z)
    return Vector((min(xs), min(ys), min(zs))), Vector((max(xs), max(ys), max(zs)))


def normalize_transform(
    meshes: list[bpy.types.Object], target_height: float, target_width: float
) -> None:
    bmin, bmax = world_bounds(meshes)
    size = bmax - bmin
    scale = 1.0
    if target_height > 0.0 and size.z > 1e-5:
        scale = target_height / size.z
    elif target_width > 0.0 and size.x > 1e-5:
        scale = target_width / size.x

    center_x = 0.5 * (bmin.x + bmax.x)
    center_y = 0.5 * (bmin.y + bmax.y)
    min_z = bmin.z

    for obj in meshes:
        obj.location.x = (obj.location.x - center_x) * scale
        obj.location.y = (obj.location.y - center_y) * scale
        obj.location.z = (obj.location.z - min_z) * scale
        obj.scale *= scale

    bpy.context.view_layer.update()
    bpy.ops.object.select_all(action="DESELECT")
    for obj in meshes:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)


def decimate_if_needed(meshes: list[bpy.types.Object], max_tris: int) -> None:
    if max_tris <= 0:
        return
    total_tris = sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in meshes)
    if total_tris <= max_tris or total_tris == 0:
        return
    ratio = max(0.05, min(1.0, max_tris / float(total_tris)))
    for obj in meshes:
        mod = obj.modifiers.new(name="HarnessDecimate", type="DECIMATE")
        mod.ratio = ratio
        bpy.context.view_layer.objects.active = obj
        bpy.ops.object.modifier_apply(modifier=mod.name)


def downscale_textures(max_tex: int) -> None:
    if max_tex <= 0:
        return
    for img in bpy.data.images:
        if img.size[0] > max_tex or img.size[1] > max_tex:
            scale = max_tex / float(max(img.size[0], img.size[1]))
            img.scale(max(1, int(img.size[0] * scale)), max(1, int(img.size[1] * scale)))


def render_preview(meshes: list[bpy.types.Object], preview_path: Path) -> None:
    bmin, bmax = world_bounds(meshes)
    center = 0.5 * (bmin + bmax)
    radius = max((bmax - bmin).length * 0.5, 0.25)

    scene = bpy.context.scene
    scene.render.engine = "BLENDER_EEVEE_NEXT" if "BLENDER_EEVEE_NEXT" in dir(bpy.types) else "CYCLES"
    if scene.render.engine == "CYCLES":
        scene.cycles.samples = 16
    scene.render.resolution_x = 768
    scene.render.resolution_y = 768
    scene.render.filepath = str(preview_path)

    cam_data = bpy.data.cameras.new("PreviewCam")
    cam_obj = bpy.data.objects.new("PreviewCam", cam_data)
    scene.collection.objects.link(cam_obj)
    scene.camera = cam_obj

    dist = radius * 2.6
    cam_obj.location = center + Vector((dist * 0.72, -dist * 0.72, dist * 0.45))
    direction = center - cam_obj.location
    cam_obj.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()

    light_data = bpy.data.lights.new("KeyLight", type="SUN")
    light_data.energy = 3.0
    light_obj = bpy.data.objects.new("KeyLight", light_data)
    light_obj.rotation_euler = (math.radians(45), 0.0, math.radians(35))
    scene.collection.objects.link(light_obj)

    bpy.ops.render.render(write_still=True)


def main() -> None:
    args = parse_args()
    in_path = Path(args.input).resolve()
    out_path = Path(args.output).resolve()
    out_path.parent.mkdir(parents=True, exist_ok=True)

    clear_scene()
    meshes = import_mesh(in_path)
    if not meshes:
        raise RuntimeError(f"No mesh objects found in {in_path}")

    normalize_transform(meshes, args.target_height, args.target_width)
    decimate_if_needed(meshes, args.max_tris)
    downscale_textures(args.max_tex)

    bpy.ops.export_scene.gltf(
        filepath=str(out_path),
        export_format="GLB",
        export_materials="EXPORT",
        export_apply=True,
    )

    if args.preview:
        render_preview(meshes, Path(args.preview).resolve())


if __name__ == "__main__":
    main()
