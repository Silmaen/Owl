// Volume of participating medium ray marched over the 3D scene: the draw covers the frame, each pixel rebuilds its ray
// from the eye (`inverseViewProjection`), clips it to the shape (unit box or sphere of `toLocal`) and to the opaque
// depth, and marches it. A step scatters the sun, attenuated by a short march towards it, through a Henyey-Greenstein
// phase function and the sky ambient, then attenuates what lies behind. Texture 0 is the 3D texture of the density
// (slices side by side), texture 1 the scene depth; storage buffer 2 the density grid written at run time.

#include "volume_noise.slangh"

struct VolumeParams {
	column_major float4x4 inverseViewProjection;
	column_major float4x4 toLocal;// world to the unit shape.
	column_major float4x4 toWorld;// unit shape to world.
	float4 eye;                   // xyz eye, w steps of the march.
	float4 frame;                 // xy frame size in pixels, z 1 on a linear target, w 1 with a scene depth.
	float4 medium;                // x extinction, y anisotropy, z coverage, w edge fade.
	float4 albedo;                // rgb albedo (sRGB as authored), w size of the noise.
	float4 noise;                 // xyz offset of the noise, w shape (0 box, 1 sphere).
	float4 sun;                   // rgb pre-exposed sun, w steps towards it.
	float4 sunTravel;             // xyz direction the sun light travels.
	float4 ambient;               // rgb ambient.
	float4 atlas;                 // x columns of the slices, y slices, zw texel size of the 3D texture.
	int4 ids;                     // x entity id, y source (0 noise, 1 texture, 2 grid), z grid resolution, w 1 in a shadow pass.
};

[[vk::binding(0)]]
ConstantBuffer<VolumeParams> gParams;

#if defined(BACKEND_WEBGPU)
#include "webgpu_textures.slangh"
OWL_WEBGPU_TEXTURE_TABLE(gTextures)// 0 density slices, 1 scene depth.
#else
#ifdef BACKEND_VULKAN
[[vk::binding(1)]]
#else
[[vk::binding(0)]]
#endif
Sampler2D gTextures[2];// 0 density slices, 1 scene depth.
#endif

struct GridCell {
	float density;
};

[[vk::binding(2)]]
StructuredBuffer<GridCell> gGrid;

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

float3 worldAt(float2 pixel, float depth) {
	float2 ndc = pixel / gParams.frame.xy * 2.0f - 1.0f;
	float4 world = mul(gParams.inverseViewProjection, float4(ndc, depth, 1.0f));
	return world.xyz / world.w;
}

float sliceAt(float2 uv, float slice) {
	float columns = gParams.atlas.x;
	float2 cell = float2(fmod(slice, columns), floor(slice / columns));
	float rows = ceil(gParams.atlas.y / columns);
	float2 inset = clamp(uv, 0.5f * gParams.atlas.zw * float2(columns, rows), 1.0f - 0.5f * gParams.atlas.zw * float2(columns, rows));
	return gTextures[0].SampleLevel((cell + inset) / float2(columns, rows), 0.0f).r;
}

float textureDensity(float3 uvw) {
	float slices = gParams.atlas.y;
	float z = clamp(uvw.z * slices - 0.5f, 0.0f, slices - 1.0f);
	float low = floor(z);
	float high = min(low + 1.0f, slices - 1.0f);
	return lerp(sliceAt(uvw.xy, low), sliceAt(uvw.xy, high), z - low);
}

float gridAt(int3 cell, int resolution) {
	if (any(cell < 0) || any(cell >= resolution))
		return 0.0f;
	return gGrid[(cell.z * resolution + cell.y) * resolution + cell.x].density;
}

float gridDensity(float3 uvw) {
	int resolution = gParams.ids.z;
	float3 p = uvw * float(resolution) - 0.5f;
	int3 i = int3(floor(p));
	float3 f = p - floor(p);
	float x00 = lerp(gridAt(i, resolution), gridAt(i + int3(1, 0, 0), resolution), f.x);
	float x10 = lerp(gridAt(i + int3(0, 1, 0), resolution), gridAt(i + int3(1, 1, 0), resolution), f.x);
	float x01 = lerp(gridAt(i + int3(0, 0, 1), resolution), gridAt(i + int3(1, 0, 1), resolution), f.x);
	float x11 = lerp(gridAt(i + int3(0, 1, 1), resolution), gridAt(i + int3(1, 1, 1), resolution), f.x);
	return lerp(lerp(x00, x10, f.y), lerp(x01, x11, f.y), f.z);
}

// Distance to the surface of the unit shape, positive inside, in its unit space.
float insideDistance(float3 local) {
	if (gParams.noise.w > 0.5f)
		return 0.5f - length(local);
	float3 a = abs(local);
	return 0.5f - max(a.x, max(a.y, a.z));
}

// Extinction coefficient at a point of the unit shape, per world unit.
float extinctionAt(float3 local) {
	float inside = insideDistance(local);
	if (inside <= 0.0f)
		return 0.0f;
	float fade = gParams.medium.w > 0.0f ? saturate(inside / (0.5f * gParams.medium.w)) : 1.0f;
	float value = 0.0f;
	if (gParams.ids.y == 1) {
		value = textureDensity(local + 0.5f);
	} else if (gParams.ids.y == 2) {
		value = gridDensity(local + 0.5f);
	} else {
		float3 world = mul(gParams.toWorld, float4(local, 1.0f)).xyz;
		float n = fbm((world - gParams.noise.xyz) / gParams.albedo.w);
		float coverage = gParams.medium.z;
		value = saturate((n - (1.0f - coverage)) / max(coverage, 0.05f));
	}
	return value * fade * gParams.medium.x;
}

// Entry and exit distances of a ray through the unit shape, in the units of the ray direction.
float2 shapeRange(float3 origin, float3 direction) {
	if (gParams.noise.w > 0.5f) {
		float a = dot(direction, direction);
		float b = dot(origin, direction);
		float c = dot(origin, origin) - 0.25f;
		float disc = b * b - a * c;
		if (disc <= 0.0f || a <= 0.0f)
			return float2(1.0f, 0.0f);
		float root = sqrt(disc);
		return float2((-b - root) / a, (-b + root) / a);
	}
	float3 inv = 1.0f / select(abs(direction) < 1e-8f, float3(1e-8f, 1e-8f, 1e-8f), direction);
	float3 t0 = (-0.5f - origin) * inv;
	float3 t1 = (0.5f - origin) * inv;
	float3 near = min(t0, t1);
	float3 far = max(t0, t1);
	return float2(max(near.x, max(near.y, near.z)), min(far.x, min(far.y, far.z)));
}

float phase(float cosine) {
	float g = gParams.medium.y;
	float denominator = 1.0f + g * g - 2.0f * g * cosine;
	return (1.0f - g * g) / (4.0f * PI * denominator * sqrt(max(denominator, 1e-6f)));
}

// Transmittance from a point of the unit shape to the sun, through the shape.
float sunTransmittance(float3 local, float3 lightLocal, float lightScale) {
	float2 range = shapeRange(local, lightLocal);
	float distance = max(range.y, 0.0f);
	if (distance <= 0.0f)
		return 1.0f;
	float steps = gParams.sun.w;
	float stepLength = distance / steps;
	float depth = 0.0f;
	for (float index = 0.5f; index < steps; index += 1.0f)
		depth += extinctionAt(local + lightLocal * (stepLength * index));
	return exp(-depth * stepLength * lightScale);
}

// Shadow pass: the pixel of a sun cascade (orthographic, reversed-Z depth) marches the medium from the near to the far
// plane and keeps the depth where the optical depth first passes a per-pixel threshold, so the opacity of the volume
// is the coverage of its shadow. The depth goes in the red channel like the other casters.
FragmentOutput shadowMain(float2 pixel) {
	FragmentOutput output;
	output.color = float4(0.0f, 0.0f, 0.0f, 0.0f);
	output.entityID = -1;
	float3 nearPoint = worldAt(pixel, 1.0f);
	float3 farPoint = worldAt(pixel, 0.0f);
	float span = distance(nearPoint, farPoint);
	float3 rayDir = (farPoint - nearPoint) / max(span, 1e-6f);
	float3 origin = mul(gParams.toLocal, float4(nearPoint, 1.0f)).xyz;
	float3 direction = mul(gParams.toLocal, float4(rayDir, 0.0f)).xyz;
	float2 range = shapeRange(origin, direction);
	range.x = max(range.x, 0.0f);
	range.y = min(range.y, span);
	if (range.y <= range.x)
		discard;
	float steps = gParams.eye.w;
	float stepLength = (range.y - range.x) / steps;
	float threshold = max(frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f)))), 0.05f);
	float depth = 0.0f;
	for (float index = 0.0f; index < steps; index += 1.0f) {
		float t = range.x + stepLength * (index + 0.5f);
		depth += extinctionAt(origin + direction * t) * stepLength;
		if (1.0f - exp(-depth) >= threshold) {
			output.color = float4(1.0f - t / span, 0.0f, 0.0f, 1.0f);
			output.entityID = -1;
			return output;
		}
	}
	discard;
	return output;
}

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input) {
	FragmentOutput output;
	output.color = float4(0.0f, 0.0f, 0.0f, 0.0f);
	output.entityID = -1;
	float2 pixel = input.svPosition.xy;
	if (gParams.ids.w == 1)
		return shadowMain(pixel);
	float3 eye = gParams.eye.xyz;
	float3 nearPoint = worldAt(pixel, 1.0f);
	float3 rayDir = normalize(nearPoint - eye);
	float maxDistance = 1e30f;
	if (gParams.frame.w > 0.5f) {
		float depth = gTextures[1].SampleLevel((floor(pixel) + 0.5f) / gParams.frame.xy, 0.0f).r;
		if (depth > 1e-7f)
			maxDistance = length(worldAt(pixel, depth) - eye);
	}
	float3 origin = mul(gParams.toLocal, float4(eye, 1.0f)).xyz;
	float3 direction = mul(gParams.toLocal, float4(rayDir, 0.0f)).xyz;
	float2 range = shapeRange(origin, direction);
	range.x = max(range.x, 0.0f);
	range.y = min(range.y, maxDistance);
	if (range.y <= range.x)
		discard;
	float steps = gParams.eye.w;
	float stepLength = (range.y - range.x) / steps;
	float jitter = frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
	float3 lightLocal = mul(gParams.toLocal, float4(-gParams.sunTravel.xyz, 0.0f)).xyz;
	float lightLength = length(lightLocal);
	lightLocal = lightLength > 0.0f ? lightLocal / lightLength : float3(0.0f, 1.0f, 0.0f);
	float lightScale = lightLength > 0.0f ? 1.0f / lightLength : 1.0f;
	float3 albedo = gParams.frame.z != 0.0f ? srgbToLinear(gParams.albedo.rgb) : gParams.albedo.rgb;
	float sunPhase = phase(-dot(rayDir, gParams.sunTravel.xyz));
	float3 scattered = float3(0.0f, 0.0f, 0.0f);
	float transmittance = 1.0f;
	for (float index = 0.0f; index < steps; index += 1.0f) {
		float t = range.x + stepLength * (index + jitter);
		float3 local = origin + direction * t;
		float sigma = extinctionAt(local);
		if (sigma <= 0.0f)
			continue;
		float3 light = gParams.sun.rgb * (sunPhase * sunTransmittance(local, lightLocal, lightScale)) +
					   gParams.ambient.rgb;
		float stepTransmittance = exp(-sigma * stepLength);
		scattered += transmittance * albedo * light * (1.0f - stepTransmittance);
		transmittance *= stepTransmittance;
		if (transmittance < 0.005f)
			break;
	}
	float alpha = 1.0f - transmittance;
	if (alpha < 0.002f)
		discard;
	output.color = float4(scattered / alpha, alpha);
	output.entityID = gParams.ids.x;
	return output;
}
