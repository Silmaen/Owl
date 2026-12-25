// Volumetric clouds of a planet: a layer between two spheres around the planet, ray marched from the eye, the density
// from a fractal noise shaped by the height in the layer (stratus to cumulus) and by a weather map, lit by the sun
// (attenuated by a short march towards it, Henyey-Greenstein phase) and the ambient, faded into the haze with the
// distance. The draw covers the frame; everything is relative to the eye, at the drawn scale. Into the cloud target of
// the frame, the march stops at the depth of the scene and writes a premultiplied colour.
//
// Layout contract (must match `renderer::RendererPlanet`):
//   binding 0 : UBO - CloudParams
//   binding 1 : Sampler2D[2] - 0 the weather map, equirectangular like the shells (white when none), 1 the scene depth

#include "volume_noise.slangh"

struct CloudParams {
	column_major float4x4 inverseViewProjection;// eye-relative.
	float4 centre;   // xyz planet centre relative to the eye, w radius of the sea surface.
	float4 layer;    // x radius of the base, y radius of the top, z extinction per unit, w march steps.
	float4 shape;    // x coverage, y type (0 stratus, 1 cumulus), z size of the noise, w anisotropy.
	float4 albedo;   // rgb tint (sRGB as authored), w 1 on a linear target.
	float4 sun;      // rgb pre-exposed sun, w 1 when a weather map is bound.
	float4 sunTravel;// xyz direction the sun light travels.
	float4 ambient;  // rgb ambient, w distance over which the haze takes the colour.
	float4 frame;    // xy frame size in pixels.
	float4 axisX;    // xyz planet axes turned by the rotation of the layer; w opacity.
	float4 axisY;
	float4 axisZ;
	int4 ids;        // x entity id, y 1 into the cloud target (scene depth, premultiplied colour).
};

[[vk::binding(0)]]
ConstantBuffer<CloudParams> gParams;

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

float remap(float value, float lowIn, float highIn, float lowOut, float highOut) {
	return lowOut + (value - lowIn) / max(highIn - lowIn, 1e-5f) * (highOut - lowOut);
}

// Distances where a ray from the eye crosses the sphere around the planet; (1, 0) when it misses.
float2 sphereRange(float3 direction, float radius) {
	float3 centre = gParams.centre.xyz;
	float b = dot(direction, centre);
	float c = dot(centre, centre) - radius * radius;
	float disc = b * b - c;
	if (disc <= 0.0f)
		return float2(1.0f, 0.0f);
	float root = sqrt(disc);
	return float2(b - root, b + root);
}

// Distance from the eye to the scene behind a pixel, from its reversed-Z depth; far when nothing is drawn there.
float sceneDistance(float2 pixel) {
	float depth = gTextures[1].SampleLevel((floor(pixel) + 0.5f) / gParams.frame.xy, 0.0f).r;
	if (depth <= 1e-7f)
		return 1e30f;
	float2 ndc = pixel / gParams.frame.xy * 2.0f - 1.0f;
	float4 world = mul(gParams.inverseViewProjection, float4(ndc, depth, 1.0f));
	return length(world.xyz / world.w);
}

float density(float3 position) {
	float3 fromCentre = position - gParams.centre.xyz;
	float radius = length(fromCentre);
	float height = (radius - gParams.layer.x) / max(gParams.layer.y - gParams.layer.x, 1e-3f);
	if (height <= 0.0f || height >= 1.0f)
		return 0.0f;
	float3 up = fromCentre / radius;
	float3 local = float3(dot(up, gParams.axisX.xyz), dot(up, gParams.axisY.xyz), dot(up, gParams.axisZ.xyz));
	float coverage = gParams.shape.x;
	if (gParams.sun.w > 0.5f) {
		float2 uv = float2(atan2(local.x, local.z) / (2.0f * PI) + 0.5f, 0.5f - asin(clamp(local.y, -1.0f, 1.0f)) / PI);
		float4 texel = gTextures[0].SampleLevel(uv, 0.0f);
		float map = texel.a < 0.999f ? texel.a : dot(texel.rgb, float3(0.2126f, 0.7152f, 0.0722f));
		coverage = saturate(coverage * 2.0f * map);
	}
	float rise = saturate(remap(height, 0.0f, 0.1f, 0.0f, 1.0f));
	float stratus = rise * saturate(remap(height, 0.2f, 0.3f, 1.0f, 0.0f));
	float cumulus = rise * saturate(remap(height, 0.6f, 1.0f, 1.0f, 0.0f));
	float profile = lerp(stratus, cumulus, gParams.shape.y);
	float3 cell = float3(local.x, local.y, local.z) * radius / gParams.shape.z;
	float noise = fbm(cell);
	float shaped = saturate((noise - (1.0f - coverage)) / max(coverage, 0.05f));
	return shaped * profile * gParams.layer.z;
}

float phase(float cosine) {
	float g = gParams.shape.w;
	float denominator = 1.0f + g * g - 2.0f * g * cosine;
	return (1.0f - g * g) / (4.0f * PI * denominator * sqrt(max(denominator, 1e-6f)));
}

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input) {
	FragmentOutput output;
	output.color = float4(0.0f, 0.0f, 0.0f, 0.0f);
	output.entityID = -1;
	float2 pixel = input.svPosition.xy;
	float2 ndc = pixel / gParams.frame.xy * 2.0f - 1.0f;
	float4 nearWorld = mul(gParams.inverseViewProjection, float4(ndc, 1.0f, 1.0f));
	float3 direction = normalize(nearWorld.xyz / nearWorld.w);
	float baseRadius = gParams.layer.x;
	float topRadius = gParams.layer.y;
	float2 top = sphereRange(direction, topRadius);
	if (top.y <= max(top.x, 0.0f))
		discard;
	float2 base = sphereRange(direction, baseRadius);
	float2 ground = sphereRange(direction, gParams.centre.w);
	float eyeRadius = length(gParams.centre.xyz);
	float start = max(top.x, 0.0f);
	float end = top.y;
	bool hitsBase = base.y > base.x && base.y > 0.0f;
	if (eyeRadius < baseRadius) {
		start = base.y;
	} else if (hitsBase && base.x > start) {
		end = base.x;
	}
	if (ground.y > ground.x && ground.x > 0.0f)
		end = min(end, ground.x);
	bool intoTarget = gParams.ids.y == 1;
	if (intoTarget)
		end = min(end, sceneDistance(pixel));
	float thickness = topRadius - baseRadius;
	end = min(end, start + thickness * 40.0f);
	if (end <= start)
		discard;
	float steps = gParams.layer.w;
	float stepLength = (end - start) / steps;
	float jitter = frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
	float3 toSun = -gParams.sunTravel.xyz;
	float lightSteps = 6.0f;
	float lightStep = thickness * 0.25f / lightSteps;
	float3 albedo = gParams.albedo.w > 0.5f ? srgbToLinear(gParams.albedo.rgb) : gParams.albedo.rgb;
	float sunPhase = phase(-dot(direction, gParams.sunTravel.xyz));
	float3 scattered = float3(0.0f, 0.0f, 0.0f);
	float transmittance = 1.0f;
	float weight = 0.0f;
	float travelled = 0.0f;
	for (float index = 0.0f; index < steps; index += 1.0f) {
		float t = start + stepLength * (index + jitter);
		float3 position = direction * t;
		float sigma = density(position);
		if (sigma <= 0.0f)
			continue;
		float shade = 0.0f;
		for (float light = 0.5f; light < lightSteps; light += 1.0f)
			shade += density(position + toSun * (lightStep * light));
		float3 lit = gParams.sun.rgb * (sunPhase * 2.0f * exp(-shade * lightStep)) + gParams.ambient.rgb;
		float stepTransmittance = exp(-sigma * stepLength);
		float contribution = transmittance * (1.0f - stepTransmittance);
		scattered += albedo * lit * contribution;
		travelled += t * contribution;
		weight += contribution;
		transmittance *= stepTransmittance;
		if (transmittance < 0.01f)
			break;
	}
	float alpha = (1.0f - transmittance) * gParams.axisX.w;
	if (alpha < 0.002f)
		discard;
	float3 colour = scattered / max(1.0f - transmittance, 1e-4f);
	float fog = 1.0f - exp(-(travelled / max(weight, 1e-4f)) / max(gParams.ambient.w, 1.0f));
	colour = lerp(colour, gParams.ambient.rgb * albedo, fog * 0.8f);
	output.color = intoTarget ? float4(colour * alpha, alpha) : float4(colour, alpha);
	output.entityID = gParams.ids.x;
	return output;
}
