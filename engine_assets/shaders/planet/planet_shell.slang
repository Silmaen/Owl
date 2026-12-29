// Shell of a planet: clouds (a sphere above the sea, the texture wrapped equirectangularly) or a ring (a flat annulus in
// the equatorial plane, the texture running from the inner to the outer edge), lit by the sun and blended with an
// opacity, a second sun (a binary star) adding its light. Everything is relative to the eye, at the drawn scale; the
// model turns the shell about the axis of the planet.
//
// Layout contract (must match `renderer::RendererPlanet`):
//   binding 0 : UBO - ShellParams
//   binding 1 : Sampler2D[1] - the texture (white when none)

struct ShellParams {
	column_major float4x4 viewProjection; // projection * camera-relative view.
	column_major float4x4 model;          // shell space to eye-relative space, scale and turn included.
	float4 color;                         // rgb tint (sRGB as authored), a opacity.
	float4 toSun;                         // xyz unit direction toward the sun.
	float4 sunColor;                      // xyz pre-exposed illuminance of the sun.
	float4 shape;                         // x 1 for a ring, y inner / outer radius of a ring, z 1 on a linear target, w 1 when textured.
	int4 ids;                             // x entity id.
	float4 toSun2;                        // xyz unit direction toward the second sun.
	float4 sunColor2;                     // xyz pre-exposed illuminance of the second sun, 0 without one.
	float4 ring;                          // a ring: x 1 when the planet shadows it, y planet / outer radius, z thickness / outer radius.
};

[[vk::binding(0)]]
ConstantBuffer<ShellParams> gParams;

#if defined(BACKEND_WEBGPU)
#include "webgpu_textures.slangh"
OWL_WEBGPU_TEXTURE_TABLE(gTextures)
#else
#ifdef BACKEND_VULKAN
[[vk::binding(1)]]
#else
[[vk::binding(0)]]
#endif
Sampler2D gTextures[1];
#endif

struct VertexInput {
	[[vk::location(0)]] float3 position : POSITION;
};

struct FragmentInput {
	[[vk::location(0)]] float3 local : TEXCOORD0;
	[[vk::location(1)]] float3 normal : TEXCOORD1;
	[[vk::location(2)]] float3 relative : TEXCOORD2;
};

struct VertexOutput {
	FragmentInput frag;
	float4 svPosition : SV_Position;
};

struct FragmentOutput {
	float4 color : SV_Target0;
	int entityID : SV_Target1;
};

static const float kPi = 3.14159265f;

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
	VertexOutput output;
	float3 local = input.position;
	float3 up = float3(0.0f, 1.0f, 0.0f);
	if (gParams.shape.x > 0.5f) {
		float radius = lerp(gParams.shape.y, 1.0f, input.position.y);
		local = float3(input.position.x * radius, 0.0f, input.position.z * radius);
	} else {
		up = input.position;
	}
	float3 relative = mul(gParams.model, float4(local, 1.0f)).xyz;
	output.frag.local = input.position;
	output.frag.normal = normalize(mul(gParams.model, float4(up, 0.0f)).xyz);
	output.frag.relative = relative;
	output.svPosition = mul(gParams.viewProjection, float4(relative, 1.0f));
	return output;
}

float3 srgbToLinear(float3 c) {
	return select(c <= 0.04045f, c / 12.92f, pow((c + 0.055f) / 1.055f, 2.4f));
}

[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input) {
	FragmentOutput output;
	bool ring = gParams.shape.x > 0.5f;
	float3 tint = gParams.color.rgb;
	float alpha = gParams.color.a;
	float2 uv = ring ? float2(input.local.y, 0.5f)
					 : float2(atan2(input.local.x, input.local.z) / (2.0f * kPi) + 0.5f,
							  0.5f - asin(clamp(input.local.y, -1.0f, 1.0f)) / kPi);
	float3 albedo = tint;
	if (gParams.shape.w > 0.5f) {
		float4 texel = gTextures[0].SampleLevel(uv, 0.0f);
		if (ring) {
			albedo *= texel.rgb;
			alpha *= texel.a;
		} else {
			float density = texel.a < 0.999f ? texel.a : dot(texel.rgb, float3(0.2126f, 0.7152f, 0.0722f));
			alpha *= density;
		}
	}
	if (gParams.shape.z > 0.5f)
		albedo = srgbToLinear(albedo);
	float3 normal = normalize(input.normal);
	float shadow = 1.0f;
	if (ring) {
		// A thick ring is denser where the view grazes it: its optical depth over the cosine of the view.
		if (gParams.ring.z > 0.0f) {
			float grazing = max(abs(dot(normal, normalize(input.relative))), gParams.ring.z);
			alpha = 1.0f - pow(saturate(1.0f - alpha), 1.0f / grazing);
		}
		// The planet hides the sun from the point of the ring: a ray toward the sun meets its sphere.
		if (gParams.ring.x > 0.5f) {
			float radius = lerp(gParams.shape.y, 1.0f, input.local.y);
			float3 point = float3(input.local.x * radius, 0.0f, input.local.z * radius);
			float3 toSun = normalize(mul(transpose((float3x3)gParams.model), gParams.toSun.xyz));
			float b = dot(point, toSun);
			float c = dot(point, point) - gParams.ring.y * gParams.ring.y;
			if (b < 0.0f && b * b - c > 0.0f)
				shadow = 1.0f - smoothstep(0.0f, 0.02f, (b * b - c) / (gParams.ring.y * gParams.ring.y));
		}
	}
	float lit = dot(normal, gParams.toSun.xyz) * shadow;
	float lit2 = dot(normal, gParams.toSun2.xyz);
	lit = ring ? abs(lit) : saturate(lit);
	lit2 = ring ? abs(lit2) : saturate(lit2);
	float3 radiance = albedo * (gParams.sunColor.xyz * (lit + 0.02f) + gParams.sunColor2.xyz * lit2) / kPi;
	if (alpha < 0.004f)
		discard;
	output.color = float4(radiance, alpha);
	output.entityID = gParams.ids.x;
	return output;
}
