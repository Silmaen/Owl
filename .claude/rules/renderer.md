---
paths:
  - "source/owl/*/renderer/**"
  - "test/unit/renderer_tests/**"
  - "engine_assets/shaders/**"
---

# Renderer & GPU backends

User-facing references: `doc/pages/renderer.md`, `doc/pages/voxel.md`, `doc/pages/raycaster_method.md`.

## Instances, not singletons

- No renderer, sound or input global: `app::EngineContext` owns the `renderer::Renderer` (first member, its
  `gpu::RenderDevice` outlives every GPU resource), the `input::Input` and the `sound::SoundSystem`. Code gets them from
  the context (`getRenderer()`), from `Scene::getRenderer()` / `getSound()` (null without context) or, in Owl Nest, from
  `nest::appRenderer()`, `appInput()`, `appSound()`.
- A renderer is reached through the `Renderer` accessors (`get2D()`, `get3D()`, `getTilemap()`, `getRaycast()`, ...).
  GPU factories (`Texture2D::create`, `Framebuffer::create`, `DrawData`, `UniformBuffer`, `StorageBuffer`, `Shader`,
  `ComputeShader`, `TextureCube`, `RendererDescriptors::declare`, `ScopedActive`) take the device first.
- Layer hooks take the renderer: `onBeginFrame(Renderer&, camera)`, `onRender(Renderer&, scene)`,
  `onEndFrame(Renderer&)`. Render passes and the ImGui backend are private (`private/renderer/gpu/`).
- Cameras are neutral (NDC Y up on every backend); a matrix reaches the device clip space only at its GPU upload, through
  `renderer::toDeviceClipSpace(device, camera, matrix)`. A new upload of a camera matrix goes through it.

## Before touching a working render path

A render path that works on `main` is ground truth, even if the roadmap or a comment says otherwise. Before
changing a shipped shader, backend path or descriptor binding, state the change and why it is needed, and
get confirmation. A passing headless (Null backend) test is evidence the path works, not a lead.

## Backend invariants (each one cost a debugging session)

- **Owl RHI: a draw inherits nothing.** Fixed-function state is the `PipelineState` given to `DrawData::init`
  (topology, culling, blending, depth); there is no global toggle. Bindings belong to the renderer block: create
  UBOs, bind textures (`RenderDevice::bindTextures`) and SSBOs, and draw under the renderer's `ScopedActive{device, id}`. On
  OpenGL (global binding points, UBO 0 and units 0..n shared) `opengl::BindingTable` re-applies the block's UBOs and
  textures when another block drew in between; a bind made outside any block is not tracked.
- **2D lights: SSBO bindings 5 (lights) and 6 (shadow rows) in every 2D-family block.** `Renderer2D` owns the buffers and the
  quad, tilemap and isometric blocks declare the same two bindings, because OpenGL storage binding points are global: a
  block must never bind its own SSBO at 5 or 6. Isometric lit texture slots: albedo 0-9, normal +10, depth +20, tileset opacity map 30.
- **Vulkan barriers are synchronization2, scoped to the resource** (`VulkanHandler::recordDispatch` /
  `recordBufferTransfer` / `recordStorageBarrier`, `imageBarrier`): a dispatch goes through `recordDispatch` with its
  storage buffers, a buffer copy through `recordBufferTransfer`, an image transfer carries its own layout transitions;
  never an `ALL_COMMANDS` / `MEMORY_*` barrier. The Vulkan image tests run syncval and fail on a `SYNC-HAZARD`, but
  syncval does not see the storage buffer accesses of the shaders: check those barriers by reading.
- **Vulkan: one command buffer per frame, two frames in flight.** Batches share a render pass in it (kept
  open across batches on one framebuffer, closed by a framebuffer change, a transfer, a compute dispatch or the frame
  end), never a submission; the frame is submitted once at `endFrame`. Never wait on a queue or the device in a frame:
  a CPU read-back goes through `VulkanHandler::flushFrame` / `submitNow` (counted as `fence_wait`).
- **Vulkan: nothing the GPU may still read is written or destroyed in place.** CPU data reaches the GPU
  through the frame ring (UBO, streamed SSBO, staging) or a copy recorded in the frame; destruction goes
  through `VulkanHandler::deferRelease` (`releaseBuffer`, `TextureData::freeTexture`, framebuffers).
- **Vulkan descriptor sets are per draw.** `internal::DescriptorRing` hands a distinct set to every draw
  from pools owned by the frame slot, reset when the slot comes back. Never "fix" descriptor errors with
  `UPDATE_AFTER_BIND`: with a shared set every draw samples the last write.
- **Uniforms are versioned per draw.** A UBO set between two draws gives each its own copy (frame ring), so
  several `drawMesh` models or 2D cameras in one frame are correct on Vulkan as on OpenGL.
- **Physical units are pre-exposed on the CPU.** Lights (lux, lumens), the sun, the ambient, the environment and the
  emissive (nits) are multiplied by `exposureOf(ev100)` in `Renderer3D` before upload, so the HDR scene colour holds
  pre-exposed values; a shader never applies the camera EV100 to a light.
- **glTF node transforms are baked at load.** `MeshLoader` places every mesh of the default scene with its node chain
  (positions, cofactor matrix for normals, winding flipped by a mirror): one submesh per primitive per node.
- **Two attachment layouts**: linear (`Rgba16F`, `RedInteger`, `Depth32F`) and display (`Surface`,
  `RedInteger`, `Depth32F`, swapchain included). A draw keeps one pipeline per layout
  (`Framebuffer::getPipelineFamily`, the dedup key of `pushPipeline`), created on its first bind. Never add a third
  layout without checking `getPipelineFamily`.
- **World colour shaders read `linearOutput`** (set from `gpu::Framebuffer::isLinearTargetBound()`) and keep their
  flag-0 path bit-identical to the display-space maths.
- **Texture slots of the 3D shaders** (`mesh3d`, `voxel`, `common/pbr.slangh`): 0 white, 1 to 6 material maps (base
  colour, metallic, normal, occlusion, emissive, roughness), 7 to 12 prefiltered environment, 13 DFG table, 14 LTC
  matrices and 15 clipped sphere (area lights), 16 to 19
  shadow cascades, 20 onward spot shadows; cubes `gCubes`: point shadows, then reflection probes. OpenGL fragment
  shaders sample 32 textures at most: 24 2D slots + 8 cubes there (`g_openGlLocalShadowBudget`), larger arrays on
  Vulkan (`BACKEND_VULKAN`). Change a slot in the shaders and in `Renderer3D` together.
- **Cube faces are drawn in the OpenGL clip space on every backend** (point shadows, reflection probe captures: the
  cameras of `computePointShadowFaces`, marked `setCubeFace(true)`, which `toDeviceClipSpace` leaves alone), so a face lands in the cube as the sampling expects.
  On Vulkan those faces wind backwards: `Renderer3D::beginScene` sets `Scene3D.origin.w = -1` and `mesh3d` inverts
  `SV_IsFrontFace` with it; a new shader that reads the front face does the same.
- **The LTC table is fitted, not hand-written**: `source/owl/private/renderer/LtcTable.cpp` is the output of
  `computeLtcTable`, rewritten by `OWL_LTC_TABLE_UPDATE=1 bin/owl_renderer_tests_unit_test
  --gtest_filter=AreaLights.WriteTheStoredTable` (the file lands in the build directory, copy it over). Change the
  fit and regenerate together.
- **Voxel vertices are compact** (`VoxelMeshVertex`, 28 bytes, `Renderer3D::createVoxelMesh`): face, AO and tile UV in
  `packed`, the block surface in `surface` (`data::voxel::packSurface`), the atlas cell in 16-bit unorm pairs, all
  decoded by `voxel.slang`; the atlas is always the draw's slot 1. Change the packing on both sides together.
- **A draw's vertex buffer is sized from its index count**: each submesh gets its own compact vertex buffer, never the
  whole mesh's vertices with a sub-range of indices.
- **Colour factors are stored sRGB as authored** (material base colour, emissive, sheen, tint) and converted to linear in
  the shader (`authoredColor`); imported glTF factors are linear and are converted to sRGB at import.
- **UBOs read in the fragment stage are declared `VertexFragment`**: a Vertex-only declaration fails validation
  (VUID-VkGraphicsPipelineCreateInfo-layout-07988).
- **Shader hot reload rebuilds pipelines, not layouts.** `Shader::reload` swaps the binaries only when they compile;
  on Vulkan `DrawData::rebuildPipelines` rebuilds each live draw's pipeline with its stored state and set layout, the
  shader generation in the pipeline name keeps the dedup from returning an old pipeline. Never rebuild from the
  active renderer block at reload time (none is active then).
- **Pipelines are deduplicated** in `VulkanHandler::pushPipeline` (key = shader name, topology, culling,
  blending, set layout, attachment layout, vertex input; refcounted; depth is dynamic state set at each bind). Never build
  a pipeline per mesh.
- **Uploads close the render pass.** A buffer or texture upload in a frame is recorded outside any pass
  (the next draw reopens one that loads the attachments): build meshes and textures before the layers
  draw (`SceneRenderer::prepareVoxelRenderData()`, run by `renderWithStack` before any layer) to keep passes whole.
- **Process-static GPU holders** (e.g. `gui::IconBank`) must be cleared by their owner before device
  teardown (`EditorLayer::onDetach()`), or they leak at `vkDestroyDevice`.
- **Transparency** is alpha blending with depth test but no depth write (`Renderer3D::transparentMeshState`), the
  geometry sorted back-to-front in its own pass. Front faces are counter-clockwise on both backends (Vulkan pipelines
  use `COUNTER_CLOCKWISE` with the flipped projection); no renderer culls.
- **Vulkan flips projection Y** (`proj(1,1) *= -1`): any screen→NDC ray or picking math is backend
  dependent (`isOpenGl ? -y : y`). Iso / gizmo projections must follow the same convention.
- **Tiling an atlas cell with `frac(uv)`** needs all three: half-texel inset of the cell, self-tileable
  textures, and `SampleGrad` with the continuous (non-fract) UV derivatives. `Texture2D::setFilterMode`
  works on both backends (the old sampler is released once the frames using it are done).
- **Pixel-art atlases (`FilterMode::PixelArt`) hold mipmaps built cell by cell** (`renderer/AtlasMips.h`, never a
  GPU-generated chain): a shader samples them through `common/atlas.slangh` `clampToAtlasCell` with the cell rect, which
  returns the UV unchanged for a one-level texture so the Nearest / Linear paths stay bit-identical.
- **Tileset opacity maps are sampled only behind a flag** (tilemap `flags.z` slot + 1, isometric `ids.z` with slot 30,
  raycast stripe `maps.x` with `gTileset[1]`, voxel material bit Metallic in slot 2): a tileset without one samples
  nothing more, so the existing paths stay bit-identical.

- **Vulkan descriptors are written at draw time** (`RendererDescriptors::getDescriptorSet`, from
  `bindPipeline`), after the draw's SSBO binds; every declared binding is written, unbound ones with a default
  resource. Never write a set when the textures are bound: the storage buffers are bound after them.
- **Reversed-Z everywhere.** Build every projection through `renderer/ClipSpace.h` (`math::perspectiveReversedZ` /
  `orthoReversedZ`, `toDeviceClipSpace` at the upload), never `math::perspective` / `ortho` for rendering; compare GREATER, clear
  to `g_farDepth`, the Hi-Z pyramid keeps the minimum depth, frustum planes are near `z <= w`, far `z >= 0`.
- **Camera-relative 3D.** The mesh3d / voxel shaders work relative to `Scene3D.origin`: never upload a world
  view-projection to them (`projection * cameraRelativeView(view)` only), give lights and shadow cascades relative to the
  eye (`relativeViewProjections` + `origins`); the world view-projection is for culling.
- **Text outline is a dilation, not the distance field.** The MSDF only spans 2 px: `text.slang` takes the widest coverage on two
  tap rings inside the glyph cell (never outside it, the atlas neighbours would bleed in), the glyph quad and its UVs grown by the
  width by `Renderer2D::drawString`; `outlineUv == 0` keeps the plain path, so existing text stays pixel-identical.
- **Colour samplers never enable depth comparison**: NVIDIA ignores it, lavapipe returns the compare result.
- **OpenGL `glClear` honours the depth mask**: `RenderAPI::clear` turns it back on and forgets the applied state.
- **Vertices given in NDC** (background quad) need the Vulkan Y flip in the shader, like the projections.
- **OpenGL shader path**: SPIR-V when the driver has GL 4.6 or `GL_ARB_gl_spirv` (built-ins remapped by
  `remapBuiltinsForOpenGl`), GLSL 4.50 from spirv-cross otherwise (llvmpipe). `OWL_OPENGL_SHADERS=glsl|spirv`
  forces it; check both when touching a shader.
- **Non-blendable attachment formats.** A Vulkan pipeline turns blending off on a colour attachment whose format
  features lack blending (`RedInteger`, `RedFloat`), and data attachments get nearest samplers.
- **The surface of `mesh3d` / `skinned3d` is the material block** of `common/mesh_surface.slangh` (`evaluateSurface`,
  `evaluateVertexOffset` between the `owl:material` markers): a material graph replaces it in a variant shader drawn
  through `DrawData::setShaderVariant`. The material UBO (`MaterialData`, binding 4, 272 bytes) is read by both stages
  (world position offset): keep it `VertexFragment` and change `MaterialUbo` with it.
- **Skinned draws read their palette at binding 5**, the instance binding of `mesh3d` (a skinned draw is never
  instanced): `RendererMesh::pushSkin` fills one storage buffer per pass, `SceneUbo.ids.w` is the first matrix of the
  draw. `mesh3d` and `skinned3d` share `common/mesh_surface.slangh`: change the surface shading there, once.
- **One element type per storage buffer in a shader.** On the OpenGL SPIR-V path NVIDIA binds every SSBO sharing a
  block type to one buffer (two `StructuredBuffer<float4x4>` read the same data); wrap the element in a struct of its
  own. `SlangCompute.shippedShadersGiveEachStorageBufferItsOwnBlockType` checks it; llvmpipe (GLSL path) never shows it.

## Vulkan validation

Enabled at runtime, not by CMake: Owl Nest *Parameters → Use Debugging* (`useDebugging`), `OwlRunner
--frame-bench … --validation`. Layers come from the system or `-DOWL_ENABLE_VULKAN_LAYERS=ON`. Use a **release**
build (debug builds flood stdout with gcov `profiling:` lines). `VulkanCore::setObjectName` tags resources so leak
reports name them. **Zero validation message** on the sample scenes is the bar on NVIDIA, Intel and lavapipe
(`VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json`, no GPU needed). The image tests (`ctest -L render`) fail on
any `VUID`. Never mark a GPU issue fixed without a validation-layer run.

## Frame cost

Hot paths: `Renderer2D::flush`, tilemap/raycast/voxel passes, `Scene::onUpdateRuntime`. No per-frame
allocation, no per-draw `setData` of a UBO when a batched call exists, no log in a draw loop (use
`OWL_CORE_FRAME_TRACE`). Measure with `OWL_PROFILE_SCOPE` before and after any change.
