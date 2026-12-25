// Volumetric clouds of a planet, filtered up from the cloud target of the frame into the layer: each of the four
// nearest texels is weighted by its bilinear share and by how close the depth it was marched against is to the depth
// of the pixel, so a cloud does not bleed over the edge of a mountain. The colour is premultiplied by its alpha.
//
// Layout contract (must match `renderer::RendererPlanet`):
//   binding 0 : UBO - CompositeParams
//   binding 1 : Sampler2D[2] - 0 the cloud target (premultiplied), 1 the scene depth the clouds were marched against

struct CompositeParams {
	column_major float4x4 inverseViewProjection;// eye-relative.
	float4 frame;                               // xy size of the target drawn into, zw size of the cloud target.
	int4 ids;                                   // x entity id.
};

[[vk::binding(0)]]
ConstantBuffer<CompositeParams> gParams;

#if defined(BACKEND_WEBGPU)
#include "webgpu_textures.slangh"
OWL_WEBGPU_TEXTURE_TABLE(gTextures)
#else
#ifdef BACKEND_VULKAN
[[vk::binding(1)]]
#else
[[vk::binding(0)]]
#endif
Sampler2D gTextures[2];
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

// Logarithm of the distance from the eye to the scene at a texture coordinate; the far plane when nothing is drawn.
float logDistanceAt(float2 uv) {
	float depth = gTextures[1].SampleLevel(uv, 0.0f).r;
	if (depth <= 1e-7f)
		return 30.0f;
	float4 world = mul(gParams.inverseViewProjection, float4(uv * 2.0f - 1.0f, depth, 1.0f));
	return log(max(length(world.xyz / world.w), 1e-6f));
}

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input) {
	FragmentOutput output;
	float2 uv = input.svPosition.xy / gParams.frame.xy;
	float own = logDistanceAt(uv);
	float2 size = gParams.frame.zw;
	float2 position = uv * size - 0.5f;
	float2 base = floor(position);
	float2 fraction = position - base;
	float4 sum = float4(0.0f, 0.0f, 0.0f, 0.0f);
	float total = 0.0f;
	for (float row = 0.0f; row < 2.0f; row += 1.0f) {
		for (float column = 0.0f; column < 2.0f; column += 1.0f) {
			float2 texel = clamp(base + float2(column, row), float2(0.0f, 0.0f), size - 1.0f);
			float2 texelUv = (texel + 0.5f) / size;
			float share = lerp(1.0f - fraction.x, fraction.x, column) * lerp(1.0f - fraction.y, fraction.y, row);
			float weight = share * (exp(-abs(logDistanceAt(texelUv) - own) * 8.0f) + 1e-4f);
			sum += gTextures[0].SampleLevel(texelUv, 0.0f) * weight;
			total += weight;
		}
	}
	float4 clouds = sum / max(total, 1e-6f);
	if (clouds.a < 0.002f)
		discard;
	output.color = clouds;
	output.entityID = gParams.ids.x;
	return output;
}
