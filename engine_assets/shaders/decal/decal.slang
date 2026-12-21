// Decal projected onto the 3D scene: a box (the unit cube of `toLocal`, centred, edges one unit) projects an image along
// its -Z axis onto whatever the scene depth holds inside it. The draw covers the whole frame; each pixel rebuilds the
// world position of the scene depth (reversed-Z device depth, `inverseViewProjection`), takes it into the box, and
// discards what falls outside. Texture 0 is the image (white when none), texture 1 the scene depth, both read at the
// pixel centres.

struct DecalParams {
	column_major float4x4 inverseViewProjection;
	column_major float4x4 toLocal;// world to the unit box.
	float4 tint;                  // rgba as authored (sRGB).
	float4 frame;                 // xy: frame size in pixels, z: 1 when the target stores linear colour.
	float4 fade;                  // x: fraction of the box depth the decal fades over at its faces, y: angle fade.
	int4 ids;                     // x: entity id written for picking, y: 1 when textured.
};

[[vk::binding(0)]]
ConstantBuffer<DecalParams> gParams;

#if defined(BACKEND_WEBGPU)
#include "webgpu_textures.slangh"
OWL_WEBGPU_TEXTURE_TABLE(gTextures)// 0 image, 1 scene depth.
#else
#ifdef BACKEND_VULKAN
[[vk::binding(1)]]
#else
[[vk::binding(0)]]
#endif
Sampler2D gTextures[2];// 0 image, 1 scene depth.
#endif

struct VertexInput {
	[[vk::location(0)]] float2 position : POSITION;
};

struct VertexOutput {
	float4 svPosition : SV_Position;
};

struct FragmentOutput {
	float4 color    : SV_Target0;
	int    entityID : SV_Target1;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
	VertexOutput output;
	output.svPosition = float4(input.position, 0.0, 1.0);
	return output;
}

float3 srgbToLinear(float3 c) {
	return select(c <= 0.04045f, c / 12.92f, pow((c + 0.055f) / 1.055f, 2.4f));
}

float3 worldAt(float2 pixel, float depth) {
	float2 ndc = pixel / gParams.frame.xy * 2.0f - 1.0f;
	float4 world = mul(gParams.inverseViewProjection, float4(ndc, depth, 1.0f));
	return world.xyz / world.w;
}

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input) {
	FragmentOutput output;
	float2 pixel = input.svPosition.xy;
	float depth = gTextures[1].SampleLevel((floor(pixel) + 0.5f) / gParams.frame.xy, 0.0f).r;
	float3 world = worldAt(pixel, depth);
	// The derivatives are taken before any discard, while the whole quad is still running.
	float3 slopeX = ddx(world);
	float3 slopeY = ddy(world);
	if (depth <= 1e-7f)
		discard;
	float3 local = mul(gParams.toLocal, float4(world, 1.0f)).xyz;
	if (any(abs(local) > float3(0.5f, 0.5f, 0.5f)))
		discard;
	float fade = 1.0f;
	if (gParams.fade.x > 0.0f)
		fade *= saturate((0.5f - abs(local.z)) / (0.5f * gParams.fade.x));
	if (gParams.fade.y > 0.0f) {
		float3 normal = normalize(cross(slopeX, slopeY));
		float3 axis = normalize(gParams.toLocal[2].xyz);
		float facing = abs(dot(normal, axis));
		fade *= saturate((facing - (1.0f - gParams.fade.y)) / max(gParams.fade.y, 1e-3f));
	}
	float4 color = gParams.tint;
	if (gParams.ids.y != 0)
		color *= gTextures[0].SampleLevel(float2(local.x + 0.5f, 0.5f - local.y), 0.0f);
	color.a *= fade;
	if (color.a < 0.004f)
		discard;
	if (gParams.frame.z != 0.0f)
		color.rgb = srgbToLinear(color.rgb);
	output.color = color;
	output.entityID = gParams.ids.x;
	return output;
}
