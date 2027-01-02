# Planets {#page-planets}

[TOC]

**Level:** Expert. **Read first:** [Scene and Components](scene.md).

A **planet** is a sphere of terrain with an atmosphere, drawn from the ground to orbit by a `RendererPlanet` layer of the
render stack. Design notes: [Large worlds](design/large-worlds.md).

## Set up the layer {#planets-set-up-the-layer}

Put a `RendererPlanet` layer in the project stack (Project Settings, or `project.add_render_layer`), after the world
layers it composes with and before the HUD layers:

```yaml
RendererStack:
  - Type: RendererMesh
    Name: mesh_world
  - Type: RendererPlanet
    Name: planet_world
  - Type: Renderer2D
    Name: ui
```

The layer reads `SunDirection`, `Ambient`, `SunIlluminance` and `AmbientLuminance` like `RendererMesh`. The terrain
chunks are drawn through `Renderer3D` as meshes lit by the `Light` components of the scene; the atmospheres are blended
over them. The **Planet** entry of the Effects menu of the Scene Hierarchy (`entity.create_planet`) appends such a layer
to the project stack when it has none.

A blended mesh (a plume, a shock cone, a glow) writes no depth and draws with its layer: in a mesh layer before the
planet layer, the ground and the sky of the planet cover it. Give the see-through effects a `RendererMesh` layer after
the planet layer and tag them with it (`RendererTag`): they blend over the ground, the sea and the atmosphere, and the
ground still hides the part of them below it, since the layers share the depth. The Engine Demo stack has one,
`mesh_fx`, used by the far orbit.

```yaml
RendererStack:
  - Type: RendererMesh
    Name: mesh_world
  - Type: RendererPlanet
    Name: planet_world
  - Type: RendererMesh
    Name: mesh_fx
```

## Planet component {#planets-planet-component}

YAML key `Planet`. The centre of the planet is the world position of the entity: its `WorldPosition` for a root entity
([World positions](scene.md#world-positions)); its terrain turns with the rotation of the entity, kept in double by a
[`Spin`](scene.md#spin-component) for a planet turning on itself. The settings are written flat in the component.

| Group      | Fields                                                                                                                                                                                                                                                                                                      |
|------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Heights    | `graph` (a `.owlpcg` with an `output.height` node; empty: the detail noise alone), `seed`, `heightResolution` (8 to 4096 cells), `referenceResolution` (the side the sizes of the graph are read against, 0: `heightResolution`), `distinctSides` (a relief of its own for each side, off by default), `eclipses` (the planet hides the sun, off by default), `sun` (the directional light of the planet, 0: the brightest) |
| Shape      | `radius` of the sea surface in metres, `shape` (the base shape below), `heightScale` in metres for a height of 1, `seaLevel` (0 to 1), `detailAmplitude`, `detailFrequency`, `detailOctaves`, `detailLacunarity`, `detailGain`, `detailMask`, `microAmplitude`, `microWavelength`                                                                                                                                                             |
| Detail     | `maxLevel` (deepest quadtree level), `lodFactor` (a chunk splits while the eye is nearer than this many times its size), `chunkResolution` (quads per chunk side), `geomorphRange` (0 to 1, 0 off)                                                                                                          |
| Colours    | `lowColor`, `highColor`, `peakColor` (sRGB), blended along the height above the sea                                                                                                                                                                                                                         |
| Liquids    | `liquids` (the profiles), `seaLiquid` (the one of the sea), `ocean`, `waves`, `waveHeight`, `waveLength`, `foamDepth` (metres), `seabed`, `sea`; see [Liquids](#planets-liquids)                                                                                                                             |
| Layers     | `layered` and the terrain layers below                                                                                                                                                                                                                                                                      |
| Atmosphere | `atmosphere`, `atmosphereHeight` in metres, `rayleighDepth` (per channel), `mieDepth`, `scatteringIntensity`, `skyFadeStart` / `skyFadeEnd` (altitudes in metres, the sky of the `Environment` fades in between them), `aerialDistance` in metres, 0 off, `atmosphereContinuous`, `atmosphereVeilObjects`, `nightLights` (image) and `nightIntensity` (nits), `overlay`, `overlayBlend`, `overlayOpacity`, `overlayEmission` ([Overlay](#planets-overlay)) |
| Objects    | `scatter`, the rules of the surface objects below                                                                                                                                                                                                                                                           |
| Far view   | `scaledSpaceDistance` in metres, 0 never                                                                                                                                                                                                                                                                    |
| Collision  | `collision` (on by default), `collisionPatchSize` in metres (32), `collisionPatchResolution` (quads per patch side, 16)                                                                                                                                                                                     |

Heights below `seaLevel` are drawn as sea: flattened to it, or kept as a sea floor under a sea drawn on its own with
`seabed` ([Below the surface](#planets-below)). A body without a sea (`sea: false`, or no `ocean` and an empty
`seaLiquid`, `PlanetSettings::hasSea`) draws no sea at all: the ground keeps its relief and its layers at every height,
`seaLevel` only marks the height value of altitude 0, and the surface objects stand below it too; a dry moon digs its
canyons and basins below its lowest plains.

A script reads and writes these fields by their key with `entity.get_field(id, "Planet", key)` and
`entity.set_field(id, "Planet", key, value)`, and the lists (`shape`, `liquids`, the layers, `scatter`, `shells`) by
a dotted path (`"shells.1.opacity"`, `"scatter.2"` with a table): a planet pack changes the size, the colours or the
relief of a body of an authored scene, and a `PlanetRiver` child the same way. A new `graph`, `seed`,
`heightResolution` builds the height map on the workers: the planet keeps its previous ground until it is built. A
planet spawned by `scene.spawn_prefab` builds its height map the same way, drawn and colliding once it is built (its
ground reads as its sea sphere until then).

## Terrain {#planets-terrain}

The sphere is a cube projected onto a sphere: six faces, each the root of a quadtree. A chunk splits while the eye is
nearer than `lodFactor` times its size, down to `maxLevel`. The `lodBias` of the graphics quality
(`QualitySettings`, see [renderer](renderer.md)) applies to both: the split distance is scaled by `2^-lodBias` and the
deepest level lowered by the bias rounded (`renderer::biasPlanetDetail`), so the `low` preset (bias 2) draws the terrain
two levels coarser and `ultra` (bias -1) one level finer, the scene unchanged. Chunks are built on the workers of the
task scheduler and uploaded by the main thread. While a chunk is not built yet the level switch waits: a split keeps the
parent drawn until its four children are built, a merge keeps the built children until the parent is (a chunk further
up stands in only when neither is there). The ancestors of every drawn chunk stay cached, so going back up never finds
them gone. Each chunk carries skirts that hide the cracks between levels, and chunks hidden behind the horizon are not
drawn. Each pass also leaves out the chunks outside its view: the bounding sphere of a chunk (`PlanetChunkMesh::extent`,
its ground, skirts, liquid surfaces and geomorph) is tested against the frustum of the camera, or of the shadow
cascade being drawn (`renderer::isPlanetChunkInView`), so a ground view draws the terrain in front of the camera only;
`RendererPlanet::Stats::culledChunks` counts what was left out.

With `geomorphRange` above 0 a level switch does not pop: every vertex of a chunk carries the height it would have on
the surface of its parent level (its parent's vertex, the middle of the parent's edge or of its quad diagonal), and the
vertex stage moves it there as the eye nears the distance where the chunk merges into its parent (about 1.4 times
`lodFactor` times its size). The blend starts `0.6 × geomorphRange` of that distance earlier; at 0 the vertices stay on
their own level. The shading follows: each vertex also carries the normal and the height value of its parent there
(in the `tileRect` of its `Mesh3DVertex`), and the vertex stage blends them with the same factor (`evaluateVertexMorph`
of `planet_effects.slangh`), so the light, the slope rules and the altitude rules of the layers do not change at once
when a chunk splits. A chunk standing in for children not built yet morphs like a leaf at its distance.

Far from the eye the shading normal comes from a relief map instead of the vertices, so a slope seen from high up keeps
a smooth edge in place of the grid of coarse chunks (a crater rim on an airless body, the terminator seen from orbit).
Once the surface is set the workers bake the ground normals of the six faces of a cube, each face
`renderer::getPlanetReliefSide` texels across (about three quarters of the height map cells, or four per cycle of the
finest detail octave, 32 to 512 on a small body; on a large one the widest side follows the size of the body, so a texel
spans no more than 500 m, up to 2048 from a radius of about 650 km), from the same ground as the chunks without the
micro relief; the faces sit three across and two down in one RGBA8 texture with mipmaps built face by face
(`renderer/PlanetRelief.h`): 8 MB at 512 texels a face, 34 MB at 1024, 134 MB at 2048, built on the workers in a few
seconds at that side. The
shader fades from the vertex normals to the map from the distance where a chunk may be coarser than a texel
(`getPlanetReliefDistance`: `lodFactor × chunkResolution × texel`) to twice it, everywhere when even the deepest chunks
are coarser; the slope rules of the layers read the same normal. A planet with neither a height map nor detail noise
has no relief map. Planets sharing one surface share its map too, across scenes: it is baked and uploaded once, and
freed with the last planet drawing it.

The heights come from a height map sampled on the sphere by a triplanar blend, each projection bicubic (Catmull-Rom:
through the values of the cells, the slope continuous, so the relief shows no facet at the size of a cell, for about a
quarter more time per chunk than a bilinear sample), plus a detail noise (`detailAmplitude`,
`detailFrequency`) that adds relief finer than the map. Without a `graph` the planet is made of the noise alone. The
detail is a sum of `detailOctaves` octaves (1 to 8, 4 by default), each `detailLacunarity` times finer (2) and
`detailGain` times weaker (0.5) than the one before. `detailMask` (0 to 1, 0 off) masks it by the height map: the
detail amplitude is scaled by `1 - detailMask × (1 - value)`, so at 1 the plains (value 0) stay smooth and the peaks
(value 1) get it whole.

`microAmplitude` (metres, 0 off) adds a micro relief of wavelength `microWavelength` (metres) to the drawn ground only:
it fades in on the chunks whose quads are finer than half the wavelength, full two levels further, so it shows near the
eye and costs nothing far away. The collision, the scatter, the maps and `PlanetSurface::getSurfaceRadius` keep the
ground without it (`getMicroRelief` gives it); a body standing on the ground may sink or float by up to its amplitude.

## Free-form bodies {#planets-free-form}

`shape` makes a small body of the planet: its base shape, the surface its relief stands on and its sea lies on, is no
longer a sphere of `radius` (`renderer::PlanetShape`; written only when it is not the plain
sphere):

| Key                                | What                                                                                                                       |
|------------------------------------|----------------------------------------------------------------------------------------------------------------------------|
| `kind`                             | `Sphere` (the default), `Ellipsoid`, `Spheres` or `Mesh`.                                                                  |
| `axes`                             | `Ellipsoid`: the semi-axes along X, Y and Z, in radii (0.05 to 1).                                                         |
| `spheres`, `smoothness`            | `Spheres`: up to eight spheres (`centre`, `radius`, in radii) joined by a smooth minimum of their signed distances, `smoothness` the width of the joint in radii (0.2; 0 a sharp crease). |
| `mesh`                             | `Mesh`: a `.glb`, `.gltf` or `.obj`, its outer surface scaled so that its farthest point is one radius away.              |
| `noiseAmplitude`, `noiseFrequency` | Radial bumps on any shape (fractal noise of the seed), in radii (0 to 0.5) and cycles around the body.                    |

The shape is placed so that its centre of mass (uniform density; the volume of the distance function on a grid, the
signed tetrahedra of a closed mesh) is the centre of the planet: a `GravitySource` on the entity pulls from there. The
gravity stays that of a point mass: on an elongated body it is not the field of the real shape (stronger at the tips
than it would be), which keeps it cheap and the same as for a planet; a game wanting the real field sums sources.

The terrain is a height field along the directions from the centre: the same cube sphere and quadtree project each
direction onto the outermost surface of the shape (analytic for the ellipsoid, marched along the direction through the
distance function of the spheres, read from a radius map of 6 x 48 x 48 directions for a mesh,
`renderer::buildPlanetShapeMap`, built with the surface on a worker). A shape must therefore be star-shaped around its
centre of mass, every point of its surface seen from there; an overhang of a mesh is filled. The heights, the sea, the
layers, the scatter and the collision patches stand on that surface (`PlanetSurface::getBaseRadius`), the chunk
selection takes its nearest and farthest radii (`getMinBaseRadius`, `getMaxBaseRadius`; the collision `getMinSurfaceRadius`, seabed and river beds included), and the steepness of the
layers is measured against the direction from the centre, the way the gravity pulls. The atmosphere stays a sphere: a
small body is airless.

## Terrain layers {#planets-terrain-layers}

With `layered: true` the ground is coloured per pixel by the sea and up to eight named ground layers
(`renderer::g_planetMaxLayers`), instead of the colour ramp; a planet without it keeps the ramp, unchanged. `layers` is
the list of the layers, each a map:

| Key                                                   | What                                                                                                                                       |
|-------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------|
| `name`                                                | What the surface object rules target.                                                                                                      |
| `color`, `texture`, `tiling`                          | sRGB colour, optional albedo texture (a texture reference), length of ground in metres one repeat of it covers. A mid-grey texel keeps the colour; the colour is what the layer looks like from afar. |
| `roughness`                                           | Perceptual roughness (0 to 1), blended with the layer weights like the colour. The sea of a layered planet without an ocean keeps 0.5.     |
| `normal`                                              | Optional normal map (OpenGL convention: green up), tiled and sampled like the albedo.                                                      |
| `minAltitude`, `maxAltitude`, `altitudeBlend`         | Altitudes the layer covers: 0 at `seaLevel`, 1 at the highest ground, negative below the sea (on a `seabed`), from -10 to 10.               |
| `minSlope`, `maxSlope`, `slopeBlend`                  | Steepness it covers: 1 minus the cosine of the angle between the ground and the planet up (0 to 2).                                        |
| `minLatitude`, `maxLatitude`, `latitudeBlend`         | Latitudes it covers, 0 on the equator and 1 at the poles.                                                                                  |
| `minNoise`, `maxNoise`, `noiseBlend`                  | Values of the regional noise it covers (0 to 1): a narrow band paints the layer over some regions only.                                    |
| `facingAxis`, `minFacing`, `maxFacing`, `facingBlend` | Facings it covers: the cosine between the planet up and `facingAxis` (planet frame, `[0, 0, 1]`), 1 where the axis points, -1 opposite; one hemisphere, a leading face. |
| `polarDrop`                                           | Altitude the altitude band drops by at the poles (times the square of the latitude): a lower snow line there.                              |
| `noiseShift`                                          | Altitude the altitude band moves by per unit of the regional bias (the noise from -1 to 1 times `biomeStrength`): a wandering snow line.  |

Each band is whole from its minimum to its maximum and fades out over its blend below the minimum and above the
maximum (a step without a blend; `getPlanetBandPresence`). The presence of a layer is the product of its
five bands. The layers stack in order: from the last one down, each takes its presence of what the layers after it
leave, and the first layer takes the rest, whatever its rules. Below `seaLevel` the ground is the sea, in the deep colour
of the liquid of the sea, darker with depth; over a `seabed` the shader gives the sea floor its layers, by the same
rules at negative altitudes. The weights are `computePlanetLayerWeights` (`renderer/PlanetTerrain.h`) and sum to 1; the shader
computes the same ones. `biomeStrength` scales the regional bias and `biomeFrequency` sets the cycles of the regional
noise around the planet (`getPlanetRegionalNoise`, the value noise of the shader, offset by the seed).

The biome presets (`renderer::makePlanetBiomeLayers`) give a set of layers for a kind of planet:

| Preset      | Layers                                                                                                 |
|-------------|--------------------------------------------------------------------------------------------------------|
| `Temperate` | grass, sand along the shores, snow on the heights and the poles, rock on the slopes (the default)      |
| `Desert`    | sand, red dunes over some regions, salt flats by the shores, rock on the slopes                        |
| `Tundra`    | moss, frozen ground over some regions, ice on the heights with wide polar caps, rock on the slopes     |
| `Volcanic`  | ash, scoria in the low regions, basalt on the heights, cliffs on the slopes                            |
| `Airless`   | regolith, dark mare plains in some regions, bright highlands, rock on the slopes                       |

A scene written with the four fixed layers of earlier versions (`sandColor`, `rockTexture`, `snowRoughness`,
`grassNormal`, ..., and `rockSlope`, `rockBlend`, `snowAltitude`, `snowBlend`, `beachWidth`, `polarSnow`, the slope and
altitude where rock and snow started to fade in) loads into the temperate preset with those values, and is written back as a list; in a scene file, a key made of a layer name and
`Color`, `Texture`, `Tiling`, `Roughness` or `Normal` (`basaltRoughness`) still changes the look of that layer of the
list.

With a texture on any layer, the albedos are drawn from an atlas two cells of 512 texels across and a row of cells per
two layers (`renderer::buildPlanetLayerAtlas`, mipmaps built cell by cell); with a normal map on any layer, the normal
maps from a second atlas of the same layout. Each projection of a normal map tilts the ground normal along the two axes
of its plane, the tilts blended with the layer weights and faded out with the textures, so a quad of the terrain gets
light and shade finer than its size. The atlases are made when the planet is first drawn and again when the list of
layer images changes: decoded and built on the workers, then sent to the GPU one planet a draw, the ground keeping its
plain layer colours until then. Planets with the same list, in the scene shown and in the one being preloaded, share
their atlases. The rules of the layers go to the shader in a table of RGBA32F texels (`buildPlanetLayerRules`). The export
packs the textures and the normal maps with the scene.

The textures are sampled triplanar in planet-local coordinates, so they do not stretch on the sphere and keep their
precision far from the world origin: the chunk centre is reduced in double to a period of 16 384 m, each tiling length
rounded to a whole number of repeats in it, and the shader adds the offset inside the chunk. They fade to the plain
colours between `textureFadeStart` and `textureFadeEnd` (metres from the eye), so a planet in scaled space costs no
texture sample.

The terrain is a variant of the `mesh3d` shader (`engine_assets/shaders/planet/planet_terrain.slangh` replaces its surface
block), so the sun, the shadows and the environment light it like any mesh; a separate shader would have duplicated the
lighting. A planet coloured by its ramp with geomorphing or aerial perspective on draws through `engine_assets/shaders/planet/planet_ramp.slangh`, the same colours
through such a block; both read their options from `engine_assets/shaders/planet/planet_effects.slangh` and the layer
weights from `engine_assets/shaders/planet/planet_layers.slangh`. A Web export keeps the colour ramp of the
default surface, without the options.

## Landforms {#planets-landforms}

The height map is read by a triplanar blend, so a feature of the map shows on every side of the planet. `landforms`
places relief at one place instead: each landform adds its `height` (a height value, negative to lower the ground) over
the directions measured against its `axis` (planet frame), on top of the height map and under the detail noise, so the
chunks, the collision, the surface objects, the maps and the relief map all follow (`renderer::PlanetLandform`, at most
16).

| Key      | Default     | What                                                                                                   |
|----------|-------------|--------------------------------------------------------------------------------------------------------|
| `kind`   | `Cap`       | `Cap`: the directions within `angle` of the axis; `Band`: the directions `angle` from it                |
| `axis`   | `[0, 1, 0]` | Axis of the planet frame the angles are measured from                                                  |
| `angle`  | `30`        | Cap: angular radius of its whole part; band: angle of its middle from the axis (90 for the equator), degrees |
| `width`  | `10`        | Angle over which it fades out (smoothstep), degrees; 0 for a step                                      |
| `height` | `0.1`       | Height value added at its whole part, from -2 to 2                                                     |

A cap of 90 degrees lowers or raises one hemisphere, a band of 90 degrees about the pole makes a ridge or a trench round
the equator, a narrow cap a basin. Pebble of the far orbit has a shallow basin on its leading face.

### Stamps {#planets-stamps}

`stamps` (at most 256) edit the ground at places, applied last, in order, over the height map, the landforms, the
detail noise and the river beds: `Flatten` brings the ground to `height` metres over the sea level (a landing pad, a
building site), `Raise` lifts it by `height` metres (a mound, a berm), `Dig` lowers it (a pit, the trench of a drill).
A stamp acts fully within `radius` metres of its `direction` (the planet frame) along the ground and fades out over
`falloff` metres. The drawn chunks, the colliders, the scattered objects and the ground queries see the same ground.
Lua `scene.planet_stamp(planet, latitude, longitude, radius, [kind], [height], [falloff])` adds one while the game runs
(a `flatten` without a height levels the ground at the height of its centre) and the planet builds its ground again on
the workers (`component::addPlanetStamp`). Owl Nest edits them in the **Stamps** node of the Planet inspector; Pebble of
the far orbit has a flat pad at its pole with a pit in it.

## Heights from a PCG graph {#planets-heights-from-a-pcg-graph}

The `Write Heights` node (`output.height`) of a [PCG graph](pcg_graphs.md) writes the height map: its field, clamped to
0..1, evaluated on a `heightResolution` square from the `seed` of the component. Up to 2048 cells a side the map is
held in single precision (16 MB at 2048); a wider one, up to 4096, in 16 bits a cell (`PlanetHeightMap::packed`, steps
of 1/65535 of the height scale, 32 MB at 4096; the graph evaluates its fields in single precision on the worker while
it builds). A graph without that node, or one
that fails, gives no height map (the detail noise alone). The graph is read through the asset search paths and the surface
is made again when the graph, the seed, the resolution or a shape setting changes.

The sizes in a graph are in cells (the scale of a noise, the radius of a crater, the spacing of a scatter), so another
`heightResolution` alone moves and shrinks the whole relief. `referenceResolution` fixes the side those sizes are read
against: write the graph and place the sites, the rivers and the landings at that side, then change `heightResolution`
freely. A finer map keeps every shape where it is and draws it with more cells: the noises, the gradients, the blurs
and the craters are evaluated again on the finer map, a noise whose octaves had reached two cells goes on with one more
octave each time the side doubles, and what works cell by cell (random cells, automaton, scatter, rooms) keeps its
result at the reference, drawn out smoothly. A coarser map is the one of the reference brought down, for a lower
quality or a body seen from afar. Pebble of the far orbit holds its craters at 128 cells on a map of 512.

The map is projected on the planet along its three axes, so by default its six sides read the same one: the relief
repeats round the planet, as in a mirror. With `distinctSides` the graph is evaluated once per side, each with a seed of
its own (the +Y side keeps the one of the planet), and the continents differ all round, without seams, for six times the
memory and the evaluation time. Turned on for an existing planet it moves the ground of the five other sides, and what
stands on them.

The `Craters` node (`points.craters`) cuts a crater at each of its points into a height field: a bowl, a raised rim and
ejecta thinning out around it, the radii drawn between `min_radius` and `max_radius` from a power law of exponent
`slope` (more small craters for a higher one), the depth in proportion to the radius. Each crater costs only the cells
it covers, never the whole map. The graph `pcg/moon_craters.owlpcg` of the Engine Demo craters the small body Pebble of the far orbit.

The export packs the graph with the scene and bakes the height map of every planet of the packed scenes and prefabs
into `baked/planet_heights/<key>.owlheights`, the key a hash of the graph text, the resolution, the seed,
`distinctSides` and `referenceResolution`. A planet
reads the baked map of its key when the pack holds one, and evaluates its graph otherwise: an edited graph, another
seed or resolution, a planet made at run time or a map baked by another version of the engine
([Game export](design/game-export.md#game-export-baked-planet-heights)).
The evaluated maps are kept in memory by the same key, within 64 MiB: changing another field of a planet, undoing the
change or playing the scene does not evaluate its graph again.

## Atmosphere {#planets-atmosphere}

The atmosphere is a shell of `atmosphereHeight` metres above the sea surface, shaded by single scattering
(`engine_assets/shaders/planet/planet_atmosphere.slang`): a Rayleigh term, whose optical depth per channel colours the
sky (Earth: 0.046, 0.108, 0.265), and a Mie term for the haze. The shell draws its front faces seen from outside and
its back faces seen from inside. `scatteringIntensity` scales the scattered sunlight; above 1 it stands in for the
multiple scattering.

### The sun of a planet {#planets-sun}

The sun of a planet lights its atmosphere, its clouds and rings, the glint of its sea, its aerial perspective and its
night side: the `sun` entity of the component when it is an enabled, visible directional light, else the brightest
enabled and visible directional light at the centre of the planet (its illuminance there times the luminance of its
colour), so a fill light for the shaded side of a craft does not darken the sky (`scene::component::getPlanetSun`).
Without any, the `SunDirection` and `SunIlluminance` of the layer stand in. The terrain and the meshes are lit by every
light as usual.

A directional light with a [`Star`](scene.md#star-component) stands at a place: each planet takes its direction and its
illuminance from its own centre, so two planets far apart are both lit from where the star is for them, and the
terrain of a planet in scaled space is lit from where it truly stands. Without a `sun`, a planet takes the second
brightest light at its centre too, when it gives more than a thousandth of the first: it adds its light to the
atmosphere, the flat cloud shells and the rings, so a binary star of two colours gives two-coloured sunsets. The
volumetric clouds, the haze and the glint of the sea take the first one only.

With `atmosphereContinuous` on (off by default) the atmosphere is one from both sides: the surface block of the terrain
integrates the single scattering of the sun and the transmittance of the air along the view ray from the eye to the
ground, clipped to the shell, whether the eye is inside or outside it (eight samples, four toward the sun, the
coefficients and the radii in metres in the layer table), dims the lit ground by the transmittance and adds the
scattered light; the shell then draws only the rays that miss the sea sphere and the ground (the sky, the limb): it
tests the depth of the point where its ray leaves the shell, so ground that rises above the sea sphere, a volcano out of
the air, hides it and keeps the air its own block drew, with no bright band across the slope. Crossing
`atmosphereHeight` keeps the look, and the far mountains seen from the ground get their aerial perspective. It replaces
`aerialDistance` and gives the sea its sky colour from the same air.

With `atmosphereVeilObjects` on too (off by default), the meshes standing in that air or seen through it get it as the
ground does: each shaded pixel integrates the same scattering along its view ray, so a building and the ground at its
foot fade alike, whatever the size of the mesh. It covers what the mesh layers draw, opaque and blended: crafts and
merged assemblies, their impostor cards, the surface objects and the debris, in the game, the editor and the render
targets. The particles, the voxel worlds and the reflection probes are not veiled, nor are the meshes of a Web export,
where the ground has no such air. One planet veils the meshes of a view: the one whose atmosphere the camera is the
deepest in, or else the nearest to; a planet drawn in scaled space veils none. A mesh close to the camera takes fewer
samples (two at least) than the ground, since the density hardly varies over a short ray.

An `Environment` above such a planet can draw its image filtered (`filterSky`) and a sun disc and stars at the
resolution of the screen (`sunDisc`, `stars`, [Environment](scene.md#environment-component)), the disc toward the sun of
the first planet with an atmosphere.

With `skyFadeEnd` above 0 the sky of the scene's `Environment` (the star field) follows the altitude of the primary
camera over the planet: hidden below `skyFadeStart`, whole above `skyFadeEnd`, a smooth step between (the `owl.sky_blend`
system sets `Scene::setSkyBlend`, a factor on the intensity of the `Environment`, so its light fades with it). With
several such planets the lowest blend wins.

With `aerialDistance` above 0 (and the atmosphere on) the ground fades into the colour of the sky with the distance
from the eye: its lit colour is multiplied by `exp(-distance / aerialDistance)` and the rest is the sky colour,
emitted, so a far ridge turns to haze. The sky colour is the sunlight of the scene, pre-exposed, times the optical
depths (`rayleighDepth` plus `mieDepth`) times `scatteringIntensity / 4π`, dimmed on the night side of the planet. It
is computed in the surface block of the terrain (`engine_assets/shaders/planet/planet_effects.slangh`), so a planet
coloured by its ramp draws through `engine_assets/shaders/planet/planet_ramp.slangh` with it on; at 0 nothing changes. A script sets the authored sky and exposure with
`entity.set_environment_intensity` and `entity.set_camera_exposure` ([Entities](lua-api-entities.md)).

## Clouds and rings {#planets-shells}

`shells` (at most four) draw clouds and rings over the terrain, between the ground and the atmosphere haze
(`engine_assets/shaders/planet/planet_shell.slang`). Each shell has a `kind`, a `texture`, a `color`, an `opacity` and
a turn about the planet axis: `rotation` degrees at time 0 plus `spin` degrees per second.

| Field          | Description                                                                                                                                  |
|----------------|----------------------------------------------------------------------------------------------------------------------------------------------|
| `kind: Clouds` | A sphere `height` metres above the sea surface; the texture is equirectangular, its luminance (or alpha) the density                         |
| `kind: Ring`   | A flat annulus in the equatorial plane from `innerRadius` to `outerRadius` (planet radii); the texture runs from the inner to the outer edge |

A `Clouds` shell with `volumetric` is instead a ray marched layer of participating medium between two spheres, lit by
the sun and the ambient and faded into the haze; its texture is the weather map (equirectangular, its density scales
`coverage`):

| Field             | Description                                                                                                     |
|-------------------|-----------------------------------------------------------------------------------------------------------------|
| `thickness`       | Thickness of the layer above `height`, in metres                                                                |
| `coverage`        | Share of the layer the noise fills, 0 to 1                                                                      |
| `cloudType`       | From 0 (flat stratus) to 1 (towering cumulus)                                                                   |
| `extinction`      | Extinction at full density, per metre                                                                           |
| `noiseScale`      | Size of the features of the noise, in metres                                                                    |
| `volumetricRange` | Height of the eye over the top of the layer beyond which the textured sphere draws instead (from orbit)         |

The march steps are the `volumeSteps` of the [graphics quality](renderer.md#renderer-quality); the wind of the
`Atmosphere` of the planet turns the layer. In a frame, a planet layer with a marched cloud layer first draws its
depth, then marches its clouds against it into a target at the `cloudScale` of the graphics quality (half the frame
by default): a mountain hides the clouds behind it. The layer filters that target up in place of its cloud shells,
each texel weighted by how close the depth it was marched against is to the depth of the pixel, so the clouds keep
the edge of the relief; the atmosphere haze then draws over them as over the shells.

Both are lit by the sun (the clouds go dark on the night side; a ring is lit on both faces), blended and depth tested
against the terrain. A ring with `castShadow` shadows the ground of its planet: a ray from the ground toward the sun
that crosses the equatorial plane between its radii dims the sun by its opacity (the first ring that casts; the
surface block lowers the share of the sun the lighting gives, `gSunVisibility`). With `receivePlanetShadow` the
planet shadows the ring where it hides the sun from it. `ringThickness` (metres, 0 for a flat sheet) deepens its
opacity as the view grazes it, so a ring seen nearly edge on reads as a dense band. In Owl Nest the **Clouds and Rings** section of the
Planet inspector adds, edits and removes them. The sea is the sea level of the terrain, drawn in the colour of its liquid
or as that liquid ([Liquids](#planets-liquids)); surface objects, night lights and eclipses are below.

## Liquids {#planets-liquids}

`liquids` (at most eight) are the liquid profiles of the planet; the sea takes the one named `seaLiquid` (the first one
when no profile has that name), the rivers name theirs. A planet without the key gets one `water` profile.

| Field                        | Description                                                                                      |
|------------------------------|--------------------------------------------------------------------------------------------------|
| `name`                       | What the sea and the rivers call it                                                              |
| `shallowColor`, `deepColor`  | Colour at the shore and where the liquid is `depth` metres deep (sRGB)                           |
| `emissionColor`, `emission`  | Light the liquid gives off, in nits whatever the sun: lava glows on the night side; 0 for none   |
| `roughness`                  | Perceptual roughness of the surface: the sharpness of the sun glint (0.06 for water)             |
| `density`                    | Kilograms per cubic metre: the buoyancy of a spherical `Fluid` on the planet entity              |
| `flowSpeed`                  | Metres per second the waves of the liquid drift by                                               |
| `fogColor`, `fogDensity`     | Colour of the view under the surface and how much of it each metre adds ([Below](#planets-below))|
| `reflectivity`               | Share of the light reflected head-on: 0.02 for water, 0.8 for a liquid metal                     |
| `clarity`                    | Metres one sees through it: 8 for water, 0 for an opaque liquid ([Scenery](#planets-liquid-scene)) |
| `iridescence`                | Strength of the rainbow sheen, 0 to 1: oil, a soap film                                          |
| `pattern`                    | How a second matter spreads over the surface: `None`, `Crust`, `Veins` or `Swirl`                |
| `patternColor`               | Colour of the second matter (sRGB)                                                               |
| `patternScale`               | Size of a plate, of the space between veins or of a swirl, in metres                             |
| `patternAmount`              | Share of the surface the second matter takes, 0 to 1                                             |
| `patternGlow`                | Share of the emission it gives: 0 for a cold crust, above 1 for glowing veins (at most 10)       |
| `patternRoughness`           | Perceptual roughness of the second matter                                                        |

A pattern mixes two matters in one liquid, carried by its current: `Crust` draws plates of the second one with the
liquid showing in the cracks (lava, ice floes), `Veins` thin threads, `Swirl` wide twisted bands.

`renderer::PlanetLiquid::preset` gives the ready-made profiles:

| Preset    | Look                                                          | Density (kg/m³) |
|-----------|---------------------------------------------------------------|-----------------|
| `water`   | The default                                                   | 1000            |
| `lava`    | Orange glow in the cracks of a dark, cold crust               | 3100            |
| `methane` | Pale amber, very glossy                                       | 450             |
| `acid`    | Yellow-green with glowing veins                               | 1800            |
| `mercury` | Liquid metal, a mirror                                        | 13500           |
| `oil`     | Black and iridescent                                          | 870             |
| `plasma`  | Glowing violet and cyan swirls                                | 1200            |

The deep colour of the liquid of the sea is the colour of the sea, an ocean or not. Ground at the very level of the sea
is drawn as sea: a flat planet at its sea level (a gas giant under its cloud shells) is all sea, smooth from orbit.

With `ocean` on, the sea is drawn as its liquid by the surface block of the terrain: its colour goes from the shallow
colour at the shore to the deep colour (darkened with the depth, or the sea of the colour ramp) where it is `depth`
metres deep, the depth read from the height value under the surface; the surface is glossy with the roughness of the
liquid (not metallic), so the sun draws its specular glint through the lighting of the scene; at grazing angles it
reflects the colour of the sky by Fresnel (Schlick, from `reflectivity` head-on), the sky colour of the aerial
perspective, brighter toward the horizon, dimmed on the night side; the emission of the liquid is added on top. The aerial perspective applies after it, so a
far sea fades into the haze like the land. Off (the default) the sea keeps its plain colour; a planet coloured by its
ramp draws through `engine_assets/shaders/planet/planet_ramp.slangh` with it on. The values are read from the liquid
texels of the layer table (`renderer::buildPlanetLiquidTable`).

A `Fluid` with the `Sphere` shape on the planet entity is its sea for the physics: it takes the `density` of the liquid
of the sea, and the `radius` of the planet when neither it nor a `GravitySource` gives one
([Physics](physics.md#fluids)).

### Scenery in the liquids {#planets-liquid-scene}

Within 4 km of the camera, the liquid of the rivers, of the lakes and of a sea over its `seabed` is drawn after the opaque
objects and sees them:

- **Transparency**: the bed and the sunken objects show through the surface, bent by its waves, and fade into the
  colour of the liquid over `clarity` metres.
- **Reflections**: the surface mirrors what the frame shows (relief, craft, buildings), the sky where nothing is hit.
  What is out of the frame has no reflection, nor, multisampled (`ultra`), what a layer after the planet layer draws.
- **Light**: an emissive liquid lights its banks and the objects near it, as rectangle lights over its surface.

The `liquidDetail` of the [graphics quality](renderer.md#renderer-quality) sets their cost: opaque liquids that light
nothing at 0, no reflections at 1. A sea without `seabed` is part of the ground: opaque, it mirrors the sky alone.

### Waves and shores {#planets-waves}

With `waves` on, every liquid surface of the planet moves: four directional waves, the largest `waveHeight` metres high
and `waveLength` metres long, the others shorter, tilt the normal of the surface (the glint and the reflection break
up), travel at the speed of deep-water waves plus the `flowSpeed` of the liquid, from the time of the scene, and fade
out with the distance where they would shimmer. Each wave makes a whole number of cycles over the texture period of the
planet, so the pattern has no seam. Where the liquid is shallower than `foamDepth` metres, the shore foams along the
crests (0 draws no foam); a thick liquid, rougher than 0.3, foams less and less. Off by default.

### Below the surface {#planets-below}

With `seabed` on, the ground below `seaLevel` keeps its relief instead of being flattened: the chunks draw the sea
floor with the land layers, the colliders and the ground queries (`getPlanetGround`, a negative height under the sea)
follow it, and the sea is drawn over it as a mesh of its own at the sea radius, built with each chunk (the ground cuts
the shore; see [The open sea](#planets-open-sea)). A camera under the sea surface sees the floor and the surface from below (the light of the sky through the
liquid) fading into the `fogColor` of the liquid by `fogDensity` per metre. The other meshes of the scene keep their
look. Off by default.

### The open sea {#planets-open-sea}

Where the sea is deep its depth no longer shows, so its chunks differ by their place only: they are drawn as instances of
one grid, in one draw for those near the camera and one for the others, whatever their number. The vertex stage puts the
grid on the sphere with the formula of `cubeToSphere`, from the square of each chunk (`renderer::getPlanetSeaPatch`), on
the vertices its mesh has, so that the patches meet the meshes of their neighbours as those meshes meet each other.

| Liquid surface of a chunk                                                       | Drawn as             |
|---------------------------------------------------------------------------------|----------------------|
| Sea everywhere, at least as deep as `getPlanetOpenSeaDepth`, on a sphere        | Instance of the grid |
| A shore, or sea less deep than that somewhere (`PlanetChunkMesh::openSeaDepth`) | Mesh of the chunk    |
| Rivers and lakes                                                                | Mesh of the chunk    |
| Any, on a planet with a free `shape`, or on WebGPU, which has no terrain shader | Mesh of the chunk    |

`getPlanetOpenSeaDepth` is the largest of the `depth` of the liquid of the sea, of `foamDepth` with `waves` on, and of
4 m, past which the waves do not bend the view more. A liquid whose `depth` is beyond that of the sea floor never takes its
deep colour, and keeps the mesh of every chunk. `RendererPlanet::Stats` counts the patches (`seaPatches`) and their draws
(`seaDraws`).

### Rivers and channels {#planets-rivers}

A river is a child entity of the planet with a `Spline` and a `PlanetRiver` (YAML key `PlanetRiver`):

| Field     | Description                                                                                   |
|-----------|-----------------------------------------------------------------------------------------------|
| `width`   | Width of the bed in metres (8)                                                                |
| `depth`   | Depth the bed lowers the ground by, in metres (3)                                             |
| `falloff` | Metres over which the banks rise back to the ground (6)                                       |
| `fill`    | Share of the depth its liquid fills (0.8)                                                     |
| `liquid`  | A liquid of the planet (`water`, `lava`...); empty, or a name the planet lacks, for a canyon  |
| `lake`    | A level surface instead of one that follows the ground (`false`)                              |
| `shoreNoise` | How far the shore wanders from the path, in metres (0: an even width)                      |

The points of the spline are placed in the frame of the planet by the transform of the river entity; only their
direction from the centre counts, the bed follows the ground under them. The curve is sampled every half width (at
most 512 points) and lowers the height function itself: the drawn chunks, the colliders, the scattered objects and the
ground queries see the same bed. A filled river draws its liquid as a surface of its own over the bed, `fill` of the way
up (glowing for lava, with the waves of the planet); a bed below the sea level is left to the sea. The surface is cut
per pixel at the shore: the vertices of the dry ring around it sit at the level of the liquid with a negative depth
(the ground above it), and the liquid ends where the depth interpolated between them crosses zero, so the shore of a
mare or a lake follows the ground, not the quads of a coarse chunk seen from orbit. The planet reads its
rivers each frame (`component::syncPlanetRivers`): only the ones whose component, curve or transform changed are sampled
again, and its chunks are then built again.

The liquid of a river flows along its spline, from the first point to the last, at the `flowSpeed` of its profile (a
negative one goes upstream), faster in the middle than along the banks: the waves and the pattern follow the bends.

A `lake` holds its liquid level: the surface is at the lowest ground of its path less the unfilled share of the depth,
and the banks are raised to hold it. A spline of one point gives a round lake, `width` metres wide; more points give a
long or a branching one. Several lakes of a planet have their own levels and liquids.

## Surface objects {#planets-scatter}

`scatter` (at most sixteen rules) places copies of a mesh on the ground around the camera: rocks, plants, buildings.

| Field                        | Meaning                                                                                          |
|------------------------------|--------------------------------------------------------------------------------------------------|
| `mesh`                       | The mesh, as a `MeshRenderer` takes it; its levels of detail are used.                           |
| `density`                    | Objects per square metre, before the limits below (at most 8192 candidates a cell).              |
| `minAltitude`, `maxAltitude` | Land altitudes: 0 at the sea, 1 at the highest ground, down to -10 on a body without a sea.      |
| `maxSlope`                   | Steepest ground, 1 minus the cosine of its angle with the planet up.                             |
| `layers`                     | Names of the ground layers allowed (the dominant layer of the point); empty for any.             |
| `distance`                   | Distance from the camera the objects are drawn within; they shrink to nothing over its last tenth. |
| `minScale`, `maxScale`       | Range of the random uniform scale.                                                               |
| `seed`                       | Seed of the placement.                                                                           |
| `collide`, `collideScale`    | Whether the objects collide, and the smallest scale that does.                                   |
| `castShadows`                | Whether the objects cast shadows (on by default); off for grass and pebbles.                     |
| `shadowDistance`             | Distance from the camera they cast shadows within; 0 for `distance`.                             |
| `impostorDistance`           | Distance from the camera past which an object is one card showing the mesh; 0 (default) for never. |
| `groundCover`                | How much the ground takes the look of the objects past `distance`, 0 (default) to 1.             |
| `groundColor`                | Colour the ground takes there (sRGB).                                                            |
| `groundRoughness`            | Roughness the ground takes there.                                                                |

The objects are placed in fixed cells: the quadtree nodes of the level whose side is about half the distance
(`renderer::getScatterCellLevel`), each filled from the seed of the rule and the key of the cell
(`scatterPlanetCell`), so they stand at the same places whatever the level of detail drawn, on every run and on every
machine. `selectScatterCells` keeps the cells within the distance of the eye, each one taken at the height of its
ground, so a high plateau is covered like the plains. An object stands on the height function, up along the ground
normal, its axes taken in the planet frame (`renderer::getScatterAxes`), so it keeps its turn as the planet moves.

A placed cell is kept with the surface (`renderer::getScatterCell`, the least recently used ones dropped) and shared by
the drawing, the collision and the scripts. The drawing asks the task workers for at most 64 new cells a frame, the
nearest first; it selects the cells again only once the eye has moved by a twentieth of the distance. Each pass (the
view, each shadow cascade) skips the cells out of its frustum and lets a compute pass choose the objects, their level of
detail and their matrices ([Scattered objects](renderer.md)); without compute the CPU does it.

Past `impostorDistance` an object is an impostor: one quad showing a picture of the mesh, so a forest costs two triangles
a tree past some distance. The mesh is captured once, without light, from eight directions around its up axis on three
rows of elevation (cells of 64 x 64 texels), and every rule placing that mesh shares the atlas, released with the last of
them. The card takes the picture nearest to the direction of the eye, turns with the object and is lit by the scene as a
rounded volume leaning to the sky, so a forest before the sun keeps its light; the emissive parts do not glow. It still shrinks over the last tenth of `distance`. An impostor casts no
shadow: the shadows of the rule stop at `impostorDistance` when it is nearer than `shadowDistance`, shrinking before it
like the objects do. Keep the distance where an object covers less than about 64 pixels, so the change shows no more
than one of level of detail. A mesh with a blended material is never an impostor, and a picture taken from 40 degrees
above is the steepest: a forest seen straight from above looks tilted. The distance does not depend on the graphics
quality.

With `groundCover` above 0 the ground takes `groundColor` and `groundRoughness` past the last objects, so a forest seen
from high up goes on to the horizon and up to orbit instead of ending at `distance`. The terrain shader
(`engine_assets/shaders/planet/planet_layers.slangh`) applies the limits that place the objects: altitude, slope, the
sea and the dominant ground layer, which carries the latitude, the regional noise and the facing. The cover grows by the
area the objects lose as they shrink over the last tenth of `distance`, and is whole in scaled space, where no object is
drawn. Its edges are softened over a pixel, and where two layers meet. `density` does not scale it: set `groundCover`
to the share of the ground the objects hide seen from above (near 1 for a closed forest, a few tenths for scattered
rocks) and `groundColor` to their mean colour from afar. A rule that places nothing covers nothing; several rules lay
over each other in order. At 0 on every rule the shader reads nothing more. A Web export, whose planets keep the default
surface, draws no cover, and the maps of `planetmap.request` do not show it.

The objects are drawn by the first mesh layer of the stack (`mesh_world` in the templates), so a scene with scattered
objects enables one. On a coarse level of detail of the terrain they may seem to float or sink a little, as the
collision patches do. In scaled space a planet places none. In Owl Nest the **Surface Objects** group of the Planet
inspector adds, edits and removes the rules (a dropped `.glb`, `.gltf` or `.obj`); the export packs their meshes.

With `collide: true` the objects of a rule collide, from `collideScale` up (0 for all; smaller ones stay drawn only):
each collision patch of the planet holds, as static convex parts of its body, the hull of the mesh of every object whose
direction falls in it (`physics::findPlanetPatchObjects`), scaled and turned as drawn and taken from the same cells and
seed, so a body meets them where they are seen whatever the level of detail. They come and go with their patch, move
with the planet and report `on_collision(planet_id)` like its ground. `scene.get_planet_objects(planet_id, x, y, z,
radius, filter)` ([reference](lua-api-scene.md)) lists the objects within a distance of a world position, drawn or not,
with their place, up, radius and rule (`component::getPlanetObjects`), so a script steers a lander around them; the
filter `{solid = true}` keeps those that collide, `{rules = {1, 3}}` those of some rules. The cells are kept between
calls, so a script may ask at every frame. The ground
queries (`scene.get_planet_ground`, the ray casts) read the height function and do not see them. On Pebble of the far
orbit the rocks from scale 0.8 collide, among pebbles that are drawn only.

## Night lights {#planets-night-lights}

`nightLights` is an image of the lights of the night side (cities, lava), mapped on the sphere as the clouds are
(equirectangular, in the frame of the planet, so it turns with it), and `nightIntensity` the luminance in nits of a
white texel. The surface block of the terrain emits it where the sun is below the horizon, fading in over the dusk; the
lit side shows none. Either empty or at 0 draws nothing, and a planet coloured by its ramp draws through
`engine_assets/shaders/planet/planet_ramp.slangh` with it on. In Owl Nest the **Colours and Atmosphere** group takes
the dropped image and the intensity.

## Overlay {#planets-overlay}

`overlay` is an image laid over the ground, equirectangular in the frame of the planet as the night lights: a resource
map, the coverage a probe scanned, the lights of the colonies. `overlayBlend` says how: `Mix` lays its colour over the
ground by `overlayOpacity` times the alpha of the image, `Multiply` darkens the ground with it, `Emit` makes it glow at
`overlayEmission` nits by day and night, `EmitNight` on the night side only, faded in over the dusk. The image may be a
runtime texture: Lua `texture.create(name, width, height, pixels)` builds one from bytes (red, green, blue, alpha per
texel, top row first) and returns its reference (`runtime://<name>`), `texture.update(name, pixels)` rewrites it, and
`entity.set_field(id, "Planet", "overlay", reference)` lays it on the planet. The overlay takes the texture slot of
the night lights: a planet with an overlay draws no `nightLights`, `EmitNight` stands for them. Owl Nest edits it in the
**Colours and Atmosphere** group; the map of the far orbit lays a scan grid over Cinder.

## Eclipses {#planets-eclipses}

With `eclipses` on, a planet hides the sun from the camera: every directional light of the scene, and the sunlight of
the atmospheres, is multiplied by the share of the sun disc the camera still sees past such planets; a `Star` is
dimmed as each receiver sees it instead, a planet far from the camera from its centre
(`renderer::computeSunVisibility`). Each planet covers a circle of the sky of its angular size; the overlap with the sun
disc of `angularRadius` (the light's, a point at 0) is the area of two intersecting circles, the planets added up. A
moon passing in front of the sun gives a partial eclipse, then the umbra; on the night side of a planet with
`eclipses` on, its own sphere stands between the camera and the sun, so the sunlight is gone there too (a craft in the
shadow of the planet is unlit). The sphere is the sea surface (`radius`), not the relief. Every planet with
`eclipses` on counts, whatever their number (`component::collectSunOccluders`): the cost is one overlap test per such
planet for each sun seen. Off (the default), the
planets let the sun through as they always drew.

## Scaled space {#planets-scaled-space}

Beyond `scaledSpaceDistance` from its centre (at least twice the radius when set) the planet is drawn shrunk toward the
camera, so that it keeps its angular size and stays within the depth range, with the level-0 chunks only. Nearer, it is
drawn at full scale and the detail takes over as the eye approaches.

Every planet in scaled space is shrunk by the same factor for a camera (`renderer::getScaledSpaceScale`): that of the
nearest one past its distance, raised so that it stays behind the nearer planets drawn at full scale. A moon behind a
planet stays behind it whatever their distances. A planet at full scale between two planets in scaled space can still
be drawn out of order.

## Planets drawn at once {#planets-count}

Each planet is its own quadtree, chunk cache and draw list: the cost grows with the chunks drawn, not with a limit on
the planets. A planet far from the eye draws its six level-0 chunks and its atmosphere (seven draws); one the eye
stands on draws several hundred chunks. Measured with `OwlRunner --frame-bench` (Release, 1920 × 1080, 300 frames
after 200 of warm-up, medians: the CPU preparation of the render, the GPU busy time from the timestamps), planets of 1 km with an atmosphere in a square
grid in front of the camera:

| Planets            | Draws | Vulkan, RTX 5000 Ada: CPU prep / GPU (ms) | OpenGL, Intel Raptor Lake-S (Mesa): CPU prep / GPU (ms) |
|--------------------|-------|-------------------------------------------|---------------------------------------------------------|
| 1                  | 11    | 0.13 / 0.09                               | 0.27 / 2.79                                             |
| 4                  | 29    | 0.19 / 0.24                               | 0.48 / 9.64                                             |
| 16                 | 113   | 0.30 / 0.29                               | 1.41 / 13.33                                            |
| 64                 | 449   | 0.80 / 0.40                               | 4.61 / 21.04                                            |
| 128                | 897   | 1.54 / 0.66                               | 9.98 / 26.21                                            |
| 1, from the ground | 818   | 1.48 / 0.44                               |                                                         |

On a discrete GPU a hundred planets in view fit in a frame of 60 Hz with room to spare; the CPU preparation (the
quadtree walk and one mesh draw per chunk) grows linearly, about 11 µs per far planet on that machine. On an integrated
GPU the atmosphere shells, blended over the whole planet disc, dominate: keep the planets in view to a few dozen
there, or turn the atmosphere of the far ones off. The scenes are generated (a grid of `Planet` entities with no
graph, `maxLevel` 7); with `scaledSpaceDistance` set, a far planet costs the same seven draws at any distance.

The surface of a planet (its heights, shape, rivers and settings) is shared: planets with the same graph, seed, height
resolutions, sides, shape mesh, settings and rivers hold the same one, in one scene or in two scenes loaded at once. The
last four surfaces made are kept, within 64 MiB of heights, so that going back to a scene does not build its planet again;
a graph or a mesh edited on disk makes a new surface.

## Far bodies {#planets-residency}

A body far from every view keeps only what its far drawing needs. With `QualitySettings::farBodyPixels` above 0 (64 on
`low`, 32 on `medium`, `quality_far_body_pixels`), a planet whose sphere covers fewer pixels than that on the screen of
every view that draws it (the main camera and the enabled render targets), or that no view draws, for three seconds
gives back its relief map down to `g_planetReliefFarSide` (64) texels a face, its chunks but the six level-0 ones (it
draws those, as in scaled space), its layer atlases (the layer textures fade out a few kilometres from the ground) and
its scattered objects; a planet first seen that small never loads them. Above one and a half times that size it comes
back, one planet a frame, the largest first: the full relief map is baked again on the workers while the small one is
drawn, the atlases are decoded and built on the workers, the chunks stream back from the level-0 ones, so nothing pops.
`QualitySettings::bodyMemoryMb` (256 on `low`, 512 on `medium`, `quality_body_memory_mb`, 0 for none) caps what the
planets of a scene hold together: over it, the planet least recently seen above the far size goes first, never one
covering more than the near size. The height map stays on the CPU: the ground queries and the collision read it. The
shell, night and overlay textures, shared through the texture cache, stay loaded.

`renderer::ResidencyManager` (one per scene, `renderer/Residency.h`) takes the sizes and the bytes and decides
(`ResidencyPolicy`); another streamed resource with a far stand-in reports to it under its own id to share the budget.
`Scene::getResidencyStatistics`, `Scene::getPlanetMemory`, Lua `scene.get_residency([planet])` and the Stats panel of
Owl Nest give the bodies resident and far and the megabytes they hold; each change is logged once settled
(`Residency: 'Cinder' far, ...`). On the far orbit (Vulkan), from the sizes of
the maps and meshes, a body seen from the station then from the relay, 400 000 km away:

| Body (megabytes)              | Relief    | Chunks    | Atlases  | Height map (CPU) | Total      |
|-------------------------------|-----------|-----------|----------|------------------|------------|
| Cinder, whole / far           | 7.0 / 0.1 | 0.8 / 0.2 | 16.0 / 0 | 0.2 / 0.2        | 24.1 / 0.5 |
| Pebble, whole / far           | 0.8 / 0.1 | 0.2 / 0.2 | 8.0 / 0  | 0.1 / 0.1        | 9.0 / 0.3  |

## Collision {#planets-collision}

With `collision` on, the ground (the sea surface over the sea, the sea floor with a `seabed`) is solid for the physics: dynamic bodies land and rest
on the relief, get `on_collision` with the planet entity, and physics rays stop on it. The colliders are patches built
from the height function around each dynamic body near the ground, in the frame of the planet entity, independent of
the camera and of the drawn chunks ([Physics](physics.md#planet-terrain)). The drawn chunks and the patches sample the
same heights at different spacings: on a coarse level of detail a body may seem to float or sink by the difference;
raise `maxLevel` near the ground.

Gravity is not part of the planet: put a `GravitySource` (`Point`, `radius` the planet radius, a `range`) on the
entity, or use the world gravity on a small planet.

## Precision {#planets-precision}

Model matrices are in the float space of the scene: keep a floating origin ([World positions](scene.md#world-positions))
when the planet is large or far from zero, so that the camera and the chunks stay near the origin. A render target
camera far from that origin draws relative to its own eye in double, so the planets near it keep their precision too.

A chunk side is `π / 2 × radius / 2^level`, its quads that divided by `chunkResolution`: on a planet of 600 km, 230 m
quads at the default `maxLevel` 8, 1.8 m at level 15, 6 cm at the deepest level 20. The chunks are meshed in double
around their centre, so the deepest level keeps its precision; the height function reads its direction in single
precision, which steps the relief by a few centimetres at that radius.

## In Owl Nest {#planets-in-owl-nest}

- **Scene Hierarchy > Effects > Planet** creates the entity (`entity.create_planet`: `name`, `radius`, `graph`,
  `translation`, `parent`).
- The Planet inspector groups **Shape** (with the **Base Shape**: its kind, the ellipsoid axes, the spheres with
  **Add Sphere** and **Remove**, the smoothness, a dropped shape mesh, the bumps), **Detail and Distance**, **Colours and Atmosphere**, **Terrain Layers** (the
  switch, a **Biome Preset** menu replacing the layers, then each layer in its own node: name, colour, dropped texture
  and normal map, tiling, roughness, the five bands with the facing axis, the polar drop and the noise shift, **Move Up**, **Move Down**,
  **Remove**; **Add Layer** below, the regional noise and the fade distances), **Landforms** (kind, axis, angle, width
  and height of each, **Remove**, **Add Landform**), **Surface Objects** (a checkbox per
  named layer for the layers a rule targets), then the **Height Graph**
  (a dropped `.owlpcg`), the **Seed**, the **Height Resolution**, **Eclipses** and the **Sun** picker (any directional
  light of the scene, none for the brightest); every edit is an undo step.
- The **Sea and Liquids** group switches the sea, picks the liquid of the sea (or none: dry), switches the ocean, the
  waves (height, length, foam depth) and the seabed, edits every field of each liquid, adds one from a preset
  (water, lava, methane, acid, mercury, oil, plasma) and removes one.
- On a planet entity, **Scene Hierarchy > Effects > Planet River** (`entity.create_planet_river`: `planet`, `name`, `length`,
  `liquid`, `lake`) adds a river child, five spline points across the +Y pole of the planet, and **Planet Lake** a round
  lake there; its points are moved in the
  viewport like the points of any spline, its bed edited in the **Planet River** inspector (also in the World category
  of the Add Component menu).
- A planet is picked in the viewport like a mesh.
- The **Collision** group switches the collision and sets the patch size and resolution; with the planet selected, the
  viewport outlines its collider patches: the live ones in Play, those the dynamic bodies of the scene would ask for
  in Edit.

## Lua {#planets-lua}

`scene.get_planet_altitude(planet_id, entity_id)` gives the height of an entity above the ground (the sea surface over
the sea) of a planet, in metres ([Lua API](lua-api-scene.md)). The Engine Demo far orbit shows it in its HUD.
`scene.get_planet_ground(planet_id, x, y, z)` gives the ground under a world position: the point, its normal and its
height above the sea. In the far orbit, L flies to a landing site of Cinder where three probes drop onto the relief; P
drops them on the tip of Pebble, a small body of three joined spheres with the airless layers.
