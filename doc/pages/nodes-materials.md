# Material graph nodes {#page-nodes-materials}

[TOC]

**Level:** Confirmed. **Read first:** [Material graphs](editor_documents.md).

Every node of the palette, by palette group. This page is generated from the node catalogue (`getMaterialNodeTypes()` of `renderer/MaterialGraph.h`): do not edit it by hand. When a node changes, `owl_script_tests_unit_test` fails and writes the new pages to `node-reference/` in its working directory: copy them over `doc/pages/`.

## Inputs

| Node                                            | Inputs → outputs                                          | Settings                                              | Description                                                                   |
|-------------------------------------------------|-----------------------------------------------------------|-------------------------------------------------------|-------------------------------------------------------------------------------|
| **UV** (`input.uv`)                             |  → UV (float2) = 0                                        | —                                                     | Texture coordinates of the mesh.                                              |
| **World Position** (`input.position`)           |  → Position (float3) = 0                                  | —                                                     | World position of the fragment or vertex.                                     |
| **World Normal** (`input.normal`)               |  → Normal (float3) = 0                                    | —                                                     | Normal of the mesh, towards the eye.                                          |
| **View Direction** (`input.view`)               |  → View (float3) = 0                                      | —                                                     | Direction from the surface to the eye.                                        |
| **Time** (`input.time`)                         |  → Time (float) = 0                                       | —                                                     | Seconds of the scene.                                                         |
| **Vertex Occlusion** (`input.vertex_occlusion`) |  → Occlusion (float) = 0                                  | —                                                     | Occlusion baked in the vertices, 1 in the vertex stage.                       |
| **Number** (`const.float`)                      |  → Value (float) = 0                                      | value (number) = 0: The number.                       | A number.                                                                     |
| **Vector** (`const.vector`)                     |  → Vector (float4) = 0; XYZ (float3) = 0; XY (float2) = 0 | value (vector) = 0 0 0 0: The numbers.                | Four numbers.                                                                 |
| **Color** (`const.color`)                       |  → RGB (float3) = 0; RGBA (float4) = 0; Alpha (float) = 0 | value (colour) = 1 1 1 1: The colour.                 | An sRGB colour, decoded to linear.                                            |
| **Parameter** (`param.get`)                     |  →                                                        | parameter (name): Number, vector or colour parameter. | A value the graph exposes; a child material overrides it without a recompile. |

## Maths

| Node                               | Inputs → outputs                                                                                             | Settings | Description                                     |
|------------------------------------|--------------------------------------------------------------------------------------------------------------|----------|-------------------------------------------------|
| **Add** (`math.add`)               | A (any) = 0; B (any) = 0 → Result (any) = 0                                                                  | —        | A + B.                                          |
| **Subtract** (`math.subtract`)     | A (any) = 0; B (any) = 0 → Result (any) = 0                                                                  | —        | A - B.                                          |
| **Multiply** (`math.multiply`)     | A (any) = 0; B (any) = 1 → Result (any) = 0                                                                  | —        | A × B, component by component.                  |
| **Divide** (`math.divide`)         | A (any) = 0; B (any) = 1 → Result (any) = 0                                                                  | —        | A / B, component by component.                  |
| **Min** (`math.min`)               | A (any) = 0; B (any) = 0 → Result (any) = 0                                                                  | —        | The smaller of A and B.                         |
| **Max** (`math.max`)               | A (any) = 0; B (any) = 0 → Result (any) = 0                                                                  | —        | The larger of A and B.                          |
| **Power** (`math.power`)           | A (any) = 0; B (any) = 1 → Result (any) = 0                                                                  | —        | A raised to B.                                  |
| **Step** (`math.step`)             | A (any) = 0; B (any) = 0 → Result (any) = 0                                                                  | —        | 1 where B reaches A, else 0.                    |
| **Lerp** (`math.lerp`)             | A (any) = 0; B (any) = 1; T (any) = 0 → Result (any) = 0                                                     | —        | From A to B by T.                               |
| **Clamp** (`math.clamp`)           | Value (any) = 0; Min (any) = 0; Max (any) = 1 → Result (any) = 0                                             | —        | Value kept between Min and Max.                 |
| **Smoothstep** (`math.smoothstep`) | Min (any) = 0; Max (any) = 1; Value (any) = 0 → Result (any) = 0                                             | —        | 0 below Min, 1 above Max, smooth in between.    |
| **Remap** (`math.remap`)           | Value (any) = 0; In Min (any) = 0; In Max (any) = 1; Out Min (any) = 0; Out Max (any) = 1 → Result (any) = 0 | —        | Value moved from the In range to the Out range. |
| **Saturate** (`math.saturate`)     | Value (any) = 0 → Result (any) = 0                                                                           | —        | Value kept between 0 and 1.                     |
| **One Minus** (`math.one_minus`)   | Value (any) = 0 → Result (any) = 0                                                                           | —        | 1 - Value.                                      |
| **Negate** (`math.negate`)         | Value (any) = 0 → Result (any) = 0                                                                           | —        | -Value.                                         |
| **Abs** (`math.abs`)               | Value (any) = 0 → Result (any) = 0                                                                           | —        | Absolute value.                                 |
| **Square Root** (`math.sqrt`)      | Value (any) = 0 → Result (any) = 0                                                                           | —        | Square root.                                    |
| **Floor** (`math.floor`)           | Value (any) = 0 → Result (any) = 0                                                                           | —        | Largest whole number not above Value.           |
| **Ceil** (`math.ceil`)             | Value (any) = 0 → Result (any) = 0                                                                           | —        | Smallest whole number not below Value.          |
| **Fraction** (`math.frac`)         | Value (any) = 0 → Result (any) = 0                                                                           | —        | Value minus its floor.                          |
| **Sine** (`math.sin`)              | Value (any) = 0 → Result (any) = 0                                                                           | —        | Sine of radians.                                |
| **Cosine** (`math.cos`)            | Value (any) = 0 → Result (any) = 0                                                                           | —        | Cosine of radians.                              |
| **Normalize** (`math.normalize`)   | Value (any) = 0 → Result (any) = 0                                                                           | —        | Vector of length 1.                             |
| **Length** (`math.length`)         | Value (any) = 0 → Length (float) = 0                                                                         | —        | Length of a vector.                             |
| **Distance** (`math.distance`)     | A (any) = 0; B (any) = 0 → Distance (float) = 0                                                              | —        | Distance between two points.                    |
| **Dot** (`math.dot`)               | A (float3) = 0; B (float3) = 0 → Dot (float) = 0                                                             | —        | Dot product.                                    |
| **Cross** (`math.cross`)           | A (float3) = 0; B (float3) = 0 → Cross (float3) = 0                                                          | —        | Cross product.                                  |

## Vectors

| Node                                | Inputs → outputs                                                                                                  | Settings | Description                          |
|-------------------------------------|-------------------------------------------------------------------------------------------------------------------|----------|--------------------------------------|
| **Split** (`vector.split`)          | Vector (float4) = 0 → X (float) = 0; Y (float) = 0; Z (float) = 0; W (float) = 0                                  | —        | The components of a vector.          |
| **Combine** (`vector.combine`)      | X (float) = 0; Y (float) = 0; Z (float) = 0; W (float) = 0 → XYZW (float4) = 0; XYZ (float3) = 0; XY (float2) = 0 | —        | A vector of components.              |
| **Tiling and Offset** (`uv.tiling`) | UV (float2) = \@uv; Tiling (float2) = 1 1; Offset (float2) = 0 0 → UV (float2) = 0                                | —        | UV × Tiling + Offset.                |
| **Panner** (`uv.panner`)            | UV (float2) = \@uv; Speed (float2) = 0.1 0 → UV (float2) = 0                                                      | —        | UV scrolling with the time.          |
| **Rotate UV** (`uv.rotate`)         | UV (float2) = \@uv; Center (float2) = 0.5 0.5; Angle (float) = 0 → UV (float2) = 0                                | —        | UV turned about a centre by radians. |

## Textures

| Node                                  | Inputs → outputs                                                                                                                           | Settings                                                                                                                                                                                                      | Description                                                                  |
|---------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|------------------------------------------------------------------------------|
| **Sample Texture** (`texture.sample`) | UV (float2) = \@uv → RGBA (float4) = 0; RGB (float3) = 0; R (float) = 0; G (float) = 0; B (float) = 0; A (float) = 0                       | texture (name): Texture parameter of the graph sampled by the node.; space (one of Color; Data; Normal) = Color: Color decodes an sRGB texture, Data reads the values as stored, Normal unpacks a normal map. | A texture parameter read at a uv.                                            |
| **Triplanar** (`texture.triplanar`)   | Position (float3) = \@position; Normal (float3) = \@normal; Scale (float) = 1; Sharpness (float) = 4 → RGBA (float4) = 0; RGB (float3) = 0 | texture (name): Texture parameter of the graph sampled by the node.; space (one of Color; Data; Normal) = Color: Color decodes an sRGB texture, Data reads the values as stored, Normal unpacks a normal map. | A texture projected along the world axes, without uv seams (fragment stage). |
| **Parallax** (`texture.parallax`)     | UV (float2) = \@uv; Height (float) = 0.05 → UV (float2) = 0                                                                                | texture (name): Texture parameter of the graph sampled by the node.                                                                                                                                           | The uv shifted by a height texture towards the eye (fragment stage).         |

## Effects

| Node                                     | Inputs → outputs                                                                                                                                             | Settings                                         | Description                                                                        |
|------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------|--------------------------------------------------|------------------------------------------------------------------------------------|
| **Value Noise** (`noise.value`)          | Coordinates (float3) = \@position; Scale (float) = 1 → Value (float) = 0                                                                                     | —                                                | Smooth random values in [0, 1].                                                    |
| **Gradient Noise** (`noise.gradient`)    | Coordinates (float3) = \@position; Scale (float) = 1 → Value (float) = 0                                                                                     | —                                                | Perlin noise in [0, 1].                                                            |
| **Fractal Noise** (`noise.fbm`)          | Coordinates (float3) = \@position; Scale (float) = 1; Roughness (float) = 0.5 → Value (float) = 0                                                            | octaves (number) = 4: Number of octaves, 1 to 8. | Octaves of gradient noise in [0, 1].                                               |
| **Voronoi** (`noise.voronoi`)            | Coordinates (float3) = \@position; Scale (float) = 1 → Distance (float) = 0; Cell (float) = 0                                                                | —                                                | Distance to the nearest cell point and a random value per cell.                    |
| **Fresnel** (`effect.fresnel`)           | Power (float) = 5 → Fresnel (float) = 0                                                                                                                      | —                                                | 1 at grazing angles, 0 facing the eye.                                             |
| **Height Blend** (`effect.height_blend`) | A (any) = 0; B (any) = 1; Height A (float) = 0.5; Height B (float) = 0.5; Blend (float) = 0.5; Contrast (float) = 0.1 → Result (any) = 0; Weight (float) = 0 | —                                                | B shows where its height rises above A's: sand between stones, moss in the cracks. |
| **Detail Blend** (`effect.detail`)       | Base (float3) = 1 1 1; Detail (float3) = 0.5 0.5 0.5; Strength (float) = 1 → Color (float3) = 0                                                              | —                                                | A detail colour over a base colour, 0.5 grey leaving it unchanged.                 |
| **Blend Normals** (`normal.blend`)       | A (float3) = 0 0 1; B (float3) = 0 0 1 → Normal (float3) = 0                                                                                                 | —                                                | Two tangent-space normals combined.                                                |
| **Normal Strength** (`normal.strength`)  | Normal (float3) = 0 0 1; Strength (float) = 1 → Normal (float3) = 0                                                                                          | —                                                | A tangent-space normal flatter below 1, deeper above.                              |

## Surface

| Node                                         | Inputs → outputs                                                                                                                                                                                                                                                                                                                                                                                      | Settings | Description                                                                       |
|----------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|----------|-----------------------------------------------------------------------------------|
| **Parameter Surface** (`surface.parameters`) |  → Base Color (float3) = 0; Alpha (float) = 0; Normal (float3) = 0; Metallic (float) = 0; Roughness (float) = 0; Occlusion (float) = 0; Emissive (float3) = 0; Clearcoat (float) = 0; Clearcoat Roughness (float) = 0; Sheen Color (float3) = 0; Sheen Roughness (float) = 0; Anisotropy (float) = 0; Anisotropy Rotation (float) = 0                                                                 | —        | The surface of a parameter material: its colours, factors and maps.               |
| **Surface** (`output.surface`)               | Base Color (float3) = 0.8 0.8 0.8; Alpha (float) = 1; Normal (float3) = 0 0 1; Metallic (float) = 0; Roughness (float) = 0.5; Occlusion (float) = 1; Emissive (float3) = 0 0 0; Clearcoat (float) = 0; Clearcoat Roughness (float) = 0; Sheen Color (float3) = 0 0 0; Sheen Roughness (float) = 0; Anisotropy (float) = 0; Anisotropy Rotation (float) = 0; World Position Offset (float3) = 0 0 0 →  | —        | The result: the surface of a fragment, and the world position offset of a vertex. |

## Graph

| Node                                     | Inputs → outputs | Settings                                 | Description                                |
|------------------------------------------|------------------|------------------------------------------|--------------------------------------------|
| **Custom** (`custom`)                    |  →               | custom (name): Custom node of the graph. | A node written in Slang in the Custom tab. |
| **Function** (`function.call`)           |  →               | function (name): Function of the graph.  | A material function of the graph.          |
| **Function Inputs** (`function.input`)   |  →               | —                                        | The inputs of the function being edited.   |
| **Function Outputs** (`function.output`) |  →               | —                                        | The outputs of the function being edited.  |
