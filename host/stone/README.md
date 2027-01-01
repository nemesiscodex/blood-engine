# One Stone

Nine copies of one 44-triangle stone form a windbreak around a 1.8 metre
post. Look through the gap between the two tall stones. Turn off rotation
and the gap disappears. Dust stays on surfaces facing the sky.

## Run from the repository root

Use the [native host prerequisites](../README.md#build-and-run). The build
checks the example in a temporary Blood workspace under `host/target/stone`.
This lets it use both packages without adding SDL to the core workspace.

```sh
sh host/stone/build.sh
host/target/stone/stone finished
```

Escape closes the window. Replace `finished` with another view. The camera
moves through a quarter circle except while the row unfolds. For a still,
use the fixed opening camera.

```sh
host/target/stone/stone copies --offscreen host/target/stone/copies.ppm
host/target/stone/stone --check
```

| View | What to inspect |
| --- | --- |
| `finished` | The crescent, half-buried ends, dust and projected shadows on flat sand |
| `copies` | A different tint per copy and an arrow toward its thin end |
| `same` | Identical positions and scales with rotation removed |
| `unpacked` | Two seconds to stand the originals in a row, a pause, then two seconds to return. The still shows the row. |
| `exploded` | Radial separation with each rotation and scale intact. The lens widens to fit the ends. |

`--check` reads back all views, checks gaps in the row and compares the
repacked frame byte for byte with the original. A calibration slab checks
texture pitch, normal detail and surface masks without adding textures to
the illustration. [The host check](../check) also compares fresh processes.

## Place a copy

```text
mesh vertices ──► local bounds ──► world sphere for each copy
Piece[] ──► assembly_transforms ──► Instance[] ──► patch_instances
Collider[] ──► CollisionSet ──► movement and support
```

Use [engine](../../engine/assembly.blood) alone to bake vertices or cull a
scene. Add [gpu](../gpu/gpu.blood) for instancing. These examples use
`?` in functions that propagate `engine.AssemblyError`.

```blood
let pieces = [
    engine.Piece { position: [0.0,-0.2,0.0] },
    engine.Piece { position: [1.0,0.0,0.0], scale: [2.0,1.0,0.5],
                   rotation: [0.0,1.0,0.0,1.0] }
]
let rows: [[f32;12];2] = [[0.0;12];2]
engine.assembly_transforms(pieces,engine.Explode {},mut rows)?
let first = gpu.Instance { mesh: 0, transform: rows[0] }
```

Positions are metres. Lower the vertical coordinate to bury a piece.
Scale acts on local axes before the normalized XYZW quaternion. Row
`k` maps a local point to `dot(row.xyz, point) + row.w`. For an expanded
triangle list, see [the point and normal calculation](../instances/list.blood).
For a shader, use `vec4(position,1) * m` and normalize
`instance_normal(m,normal)` from [instance.glsl](../gpu/instance.glsl).
For `mirrored: true`, X reflects. Pair that transform with a second index
range from [gpu.flip_winding](../gpu/geometry.blood) and negate the cofactor
normal before normalizing. The two ranges can share vertices.

Compute `local_bounds_from_positions(vertices,16)` once for the standard
16-float vertex layout. Pass the result to `piece_world_sphere` with the
same index, centroid and `Explode` settings as the draw. An explicit
`Explode.anchor` overrides the centroid. Positive amounts expand offsets
from that point, add a golden-angle horizontal offset of
`amount * min_spread` metres and stagger the lift over five indices. The
indexed offset separates coincident origins even away from the anchor.
It does not guarantee disjoint silhouettes. Set spread to zero for radial
motion alone. Set amount to zero to restore the original placements.

Keep the source pieces and a reusable matrix buffer. On a change, refill
the buffer and patch only the affected instances. [The example](scene.blood)
stores each copy number in `values[1]` for `ws_debug_copy_tint`. A game can
use the four values and `Piece.seed` as it chooses.

## Keep collision separate

Author boxes and upright cylinders in world metres. Validate the solids
after each edit. The visual debug view never moves these proxies.

```blood
let c = engine.CollisionSet { up: .Y, solids: [
    .Box { min: [-2.0,0.0,-0.5], max: [2.0,0.4,0.5] },
    .Cylinder { base: [2.0,0.0,0.0], radius: 0.5, height: 1.2 }
] }
engine.validate_colliders(c.solids)?
let floor = c.support_height(-0.2,0.2,-0.2,0.2,0.2,0.25)
```

This returns `.Some(0.4)`. The horizontal axes are X/Z for Y up and X/Y
for Z up. `overlaps_box` requires interior overlap. `resolve_cylinder`
pushes feet sideways in author order for up to four passes. It handles
penetration at a single position. A controller still owns travel between
positions, gravity, step choice and recovery from tight traps.

## Shade in world space

Compile with [compile.sh](../gpu/compile.sh) and include
[world_surface.glsl](../gpu/world_surface.glsl). Pass the interpolated
world position in metres and a nonzero world normal before projection.

```glsl
vec3 weights = ws_triplanar_weights(normal, 4.0);
vec4 base = ws_triplanar_sample(albedo, 0.0, world, weights, 2.0);
vec3 litNormal = ws_triplanar_normal(relief, 0.0, world, normal, weights, 2.0, 0.6);
WsMaskParams p = WsMaskParams(vec4(0.2,0.8,3,1), vec4(0.6,0.9,4,1),
                              vec4(0,0.5,0,1), vec4(2,0.25,4,0));
WsMasks m = ws_surface_masks(world, normal, vec3(0,1,0), base.r, p);
```

The samplers are repeating 2D arrays. Two tiles per metre keep half-metre
detail under any scale. Relief uses RG tangent normals. Use the geometric
normal for coverage and the perturbed normal for lighting. For Z up pass
`vec3(0,0,1)`. Slopes are dot products with up, so 1 is level facing sky.
The four parameter rows hold moss slope limits and upper height fade,
snow slope limits and lower height fade, water level and band with slope
bias and strength, then tiling, breakup, sharpness and debug mix. Callers
apply tiling, sharpness and debug mix. A breakup sample of 0.5 is neutral.
Wetness suppresses snow and snow suppresses moss. A zero snow fade or wet
strength disables that mask. A zero moss fade removes its height cap.
[The illustration](stone.frag) uses the moss channel for sand dust.
