// Raycast wall stripe — one instance per (column, hit) pair, fed by
// `RaycastDDAPass` output. Each instance reads `gColumnHits[col*maxHits +
// hitIdx]` and emits a textured wall stripe at the right screen X / Y.
//
// Layout contract (must match `renderer::RendererRaycast`'s descriptor
// block):
//   binding 0 : UBO  — StripeParams (viewProjection + counts + horizon + ids)
//   binding 1 : Sampler2D[2] — tileset atlas, then its opacity map (the atlas again without one)
//   binding 2 : SSBO — hitCount[col]            (uint per column)
//   binding 3 : SSBO — columnHits[col*maxHits + k] (ColumnHit per slot)
//   binding 4 : SSBO — tileUvRects[tileIndex]   (float4: uvLeft, uvBottom, uvRight, uvTop)
//   binding 7 : SSBO — stripe instances, `col * maxHits + localK` per drawn instance
//
// The draw is indirect: one instance per hit the DDA pass found, listed by it.
// Painter's order: `localK` indexes the hit list back-to-front, so `localK=0`
// picks the FARTHEST hit (rendered first) and the closest hit ends up on top;
// a column's instances are listed together and in that order.

struct StripeParams {
	column_major float4x4 viewProjection;
	// (viewportY, horizonY, stripePxWidth, yDarken)
	float4 floats;
	uint numRays;
	uint maxHits;
	int entityId;
	// 1 when the target stores linear colour (the fragment colour is decoded from sRGB).
	int linearOutput;
	// x: 1 when gTileset[1] holds the opacity map of the tileset; yzw unused.
	int4 maps;
};

[[vk::binding(0)]]
ConstantBuffer<StripeParams> gParams;

#if defined(BACKEND_WEBGPU)
#include "webgpu_textures.slangh"
OWL_WEBGPU_TEXTURE_TABLE(gTileset)
#else
#ifdef BACKEND_VULKAN
[[vk::binding(1)]]
#else
[[vk::binding(0)]]
#endif
Sampler2D gTileset[2];
#endif

#include "atlas.slangh"

struct ColumnHit {
	int tileIndex;
	float perpDist;
	float wallX;
	float wallHeight;
	uint side;
	uint transparent;
	uint _pad0;
	uint _pad1;
};

[[vk::binding(2)]]
StructuredBuffer<uint> gHitCount;

[[vk::binding(3)]]
StructuredBuffer<ColumnHit> gColumnHits;

[[vk::binding(4)]]
StructuredBuffer<float4> gTileUvRects;

// Each storage buffer has an element type of its own (NVIDIA binds the buffers sharing one to the same data).
struct StripeInstance {
	uint packed;
};

[[vk::binding(7)]]
StructuredBuffer<StripeInstance> gStripeInstances;

struct VertexInput {
	[[vk::location(0)]] int cornerIndex : POSITION;
};

struct FragmentInput {
	[[vk::location(0)]] float4 color : COLOR;
	[[vk::location(1)]] float2 texCoord : TEXCOORD0;
	[[vk::location(2)]] nointerpolation int entityID : TEXCOORD1;
	// Atlas cell of the wall tile: min u, v, max u, v.
	[[vk::location(3)]] nointerpolation float4 cellRect : TEXCOORD2;
};

struct FragmentOutput {
	float4 color : SV_Target0;
	int entityID : SV_Target1;
};

struct VertexOutput {
	FragmentInput frag;
	float4 svPosition : SV_Position;
};

static const float2 kCorners[4] = {
	float2(-0.5f, -0.5f),
	float2( 0.5f, -0.5f),
	float2( 0.5f,  0.5f),
	float2(-0.5f,  0.5f),
};

// Exact piecewise sRGB decode, used when the target stores linear colour.
float3 srgbToLinear(float3 c) {
	return select(c <= 0.04045f, c / 12.92f, pow((c + 0.055f) / 1.055f, 2.4f));
}

[shader("vertex")]
VertexOutput vertexMain(VertexInput input, uint iid : SV_InstanceID) {
	VertexOutput output;
	const uint packed = gStripeInstances[iid].packed;
	const uint col = packed / gParams.maxHits;
	const uint localK = packed % gParams.maxHits;

	bool degenerate = (col >= gParams.numRays);
	uint hits = 0u;
	if (!degenerate) {
		hits = gHitCount[col];
		degenerate = (localK >= hits);
	}
	if (degenerate) {
		output.svPosition = float4(2.0f, 2.0f, 0.0f, 1.0f);
		output.frag.color = float4(0.0f, 0.0f, 0.0f, 0.0f);
		output.frag.texCoord = float2(0.0f, 0.0f);
		output.frag.entityID = 0;
		output.frag.cellRect = float4(0.0f, 0.0f, 1.0f, 1.0f);
		return output;
	}

	const uint hitIdx = hits - 1u - localK;
	const ColumnHit hit = gColumnHits[col * gParams.maxHits + hitIdx];

	const float viewportY = gParams.floats.x;
	const float horizonY = gParams.floats.y;
	const float stripePxWidth = gParams.floats.z;
	const float yDarken = gParams.floats.w;

	const float stripeX = (float(col) + 0.5f) * stripePxWidth;
	const float lineHeightUnit = floor((viewportY / hit.perpDist) * 0.5f) * 2.0f;
	const float lineHeight = lineHeightUnit * hit.wallHeight;
	const float screenCenterY = horizonY + lineHeightUnit * (hit.wallHeight - 1.0f) * 0.5f;

	const float4 uvRect = gTileUvRects[uint(hit.tileIndex)];
	const float uHit = uvRect.x + hit.wallX * (uvRect.z - uvRect.x);

	const float2 corner = kCorners[input.cornerIndex];
	const float2 screenPos = float2(stripeX + corner.x * stripePxWidth,
									screenCenterY + corner.y * lineHeight);
	output.svPosition = mul(gParams.viewProjection, float4(screenPos, 0.0f, 1.0f));

	const float v = (corner.y < 0.0f) ? uvRect.y : uvRect.w;
	output.frag.texCoord = float2(uHit, v);
	const float darken = (hit.side == 1u) ? yDarken : 1.0f;
	output.frag.color = float4(darken, darken, darken, 1.0f);
	output.frag.entityID = gParams.entityId;
	output.frag.cellRect = float4(min(uvRect.xy, uvRect.zw), max(uvRect.xy, uvRect.zw));
	return output;
}

[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input) {
	FragmentOutput output;
	const float2 uvDdx = ddx(input.texCoord);
	const float2 uvDdy = ddy(input.texCoord);
	const float2 uv =
			clampToAtlasCell(gTileset[0], input.texCoord, input.cellRect.xy, input.cellRect.zw, uvDdx, uvDdy);
	float4 texColor = input.color * gTileset[0].SampleGrad(uv, uvDdx, uvDdy);
	if (gParams.maps.x != 0)
		texColor.a *= gTileset[1].SampleGrad(uv, uvDdx, uvDdy).r;
	if (texColor.a < 0.001f)
		discard;
	if (gParams.linearOutput != 0)
		texColor.rgb = srgbToLinear(texColor.rgb);
	output.color = texColor;
	output.entityID = input.entityID;
	return output;
}
