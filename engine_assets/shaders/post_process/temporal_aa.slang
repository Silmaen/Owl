// Temporal anti-aliasing of the linear scene colour, drawn with a projection jittered by a sub-pixel offset each frame:
// each pixel blends its colour of this frame (texture 0) with the history (texture 2, the previous output) fetched where
// its surface was in the previous frame, found from the depth (texture 1, reversed-Z, the nearest of the pixel and its
// four neighbours). The history goes through a Catmull-Rom filter, then is clipped to the colour box of the 3x3
// neighbourhood (mean and variance in YCoCg), so what was hidden or changed does not ghost; a history outside the
// frame, or none (`params.yw`), leaves the colour of the frame. The weights favour the darker of the two, so a bright
// sample does not flicker. Drawn at the frame size, the history accumulates the low-resolution samples of a reduced
// render scale too. The surface is taken as still in the world, and as still relative to a moving anchor (a followed
// craft): the history nearest to the colour box is kept, judged on one texel of each.

struct TemporalParams {
	column_major float4x4 reprojection;// device clip space of this frame (unjittered) to the one of the previous frame.
	column_major float4x4 anchorReprojection;// the same for a surface moving with the anchor.
	float4 frame;         // xy: frame size in pixels, zw: one over it.
	float4 params;        // x: share of the colour of the frame, y: 1 when the world reprojection holds,
						  // z: width of the colour box in standard deviations, w: 1 when the anchor one holds.
	float4 upscale;       // xy: size of the target the 3D layers are drawn in, zw: jitter of the frame in its pixels.
};

[[vk::binding(0)]]
ConstantBuffer<TemporalParams> gParams;

#if defined(BACKEND_WEBGPU)
#include "webgpu_textures.slangh"
OWL_WEBGPU_TEXTURE_TABLE(gTextures)// 0 colour of the frame, 1 its depth, 2 history.
#else
#ifdef BACKEND_VULKAN
[[vk::binding(1)]]
#else
[[vk::binding(0)]]
#endif
Sampler2D gTextures[3];// 0 colour of the frame, 1 its depth, 2 history.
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

float3 toYCoCg(float3 iRgb) {
	return float3(dot(iRgb, float3(0.25f, 0.5f, 0.25f)), dot(iRgb, float3(0.5f, 0.0f, -0.5f)),
				  dot(iRgb, float3(-0.25f, 0.5f, -0.25f)));
}

float3 toRgb(float3 iYCoCg) {
	return float3(iYCoCg.x + iYCoCg.y - iYCoCg.z, iYCoCg.x + iYCoCg.z, iYCoCg.x - iYCoCg.y - iYCoCg.z);
}

// Texel of the frame, the uv clamped to the frame: every read is at a texel centre (exact with any filter).
float3 frameAt(float2 iUv) {
	return max(gTextures[0].SampleLevel(clamp(iUv, gParams.frame.zw * 0.5f, 1.0f - gParams.frame.zw * 0.5f), 0.0f).rgb,
			   float3(0.0f, 0.0f, 0.0f));
}

float depthAt(float2 iUv) {
	return gTextures[1].SampleLevel(clamp(iUv, gParams.frame.zw * 0.5f, 1.0f - gParams.frame.zw * 0.5f), 0.0f).r;
}

float3 historyTexel(int2 iTexel) {
	int2 size = int2(gParams.frame.xy);
	int2 texel = clamp(iTexel, int2(0, 0), size - 1);
	return gTextures[2].SampleLevel((float2(texel) + 0.5f) * gParams.frame.zw, 0.0f).rgb;
}

// Catmull-Rom weights of the four texels around a fraction.
float4 catmullRom(float iT) {
	float t2 = iT * iT;
	float t3 = t2 * iT;
	return float4(-0.5f * t3 + t2 - 0.5f * iT, 1.5f * t3 - 2.5f * t2 + 1.0f, -1.5f * t3 + 2.0f * t2 + 0.5f * iT,
				  0.5f * t3 - 0.5f * t2);
}

// The history at a uv through a 4x4 Catmull-Rom filter, from texel reads.
float3 historyAt(float2 iUv) {
	float2 position = iUv * gParams.frame.xy - 0.5f;
	float2 base = floor(position);
	float2 fraction = position - base;
	float4 wx = catmullRom(fraction.x);
	float4 wy = catmullRom(fraction.y);
	float3 sum = float3(0.0f, 0.0f, 0.0f);
	for (int y = 0; y < 4; ++y) {
		float3 row = float3(0.0f, 0.0f, 0.0f);
		for (int x = 0; x < 4; ++x) row += historyTexel(int2(base) + int2(x - 1, y - 1)) * wx[x];
		sum += row * wy[y];
	}
	return max(sum, float3(0.0f, 0.0f, 0.0f));
}

// The history moved toward the centre of the box until it lies inside.
float3 clipToBox(float3 iHistory, float3 iCentre, float3 iExtent) {
	float3 offset = iHistory - iCentre;
	float3 units = abs(offset / max(iExtent, float3(1e-5f, 1e-5f, 1e-5f)));
	float largest = max(units.x, max(units.y, units.z));
	return largest > 1.0f ? iCentre + offset / largest : iHistory;
}

// Uv of a surface in the previous frame through a reprojection; false when it was out of that frame.
bool reproject(float4x4 iMatrix, float2 iUv, float2 iSurfaceUv, float iDepth, out float2 oUv) {
	float4 previous = mul(iMatrix, float4(iSurfaceUv * 2.0f - 1.0f, max(iDepth, 1e-7f), 1.0f));
	oUv = iUv;
	if (previous.w <= 1e-7f)
		return false;
	oUv = iUv + previous.xy / previous.w * 0.5f + 0.5f - iSurfaceUv;
	return all(oUv >= float2(0.0f, 0.0f)) && all(oUv <= float2(1.0f, 1.0f));
}

// Distance of the history texel at a uv to the centre of the box, in extents of the box.
float boxDistance(float2 iUv, float3 iCentre, float3 iExtent) {
	float3 units = abs(toYCoCg(historyTexel(int2(iUv * gParams.frame.xy))) - iCentre) /
				   max(iExtent, float3(1e-3f, 1e-3f, 1e-3f));
	return max(units.x, max(units.y, units.z));
}

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input) {
	FragmentOutput output;
	output.entityID = -1;
	float2 texel = gParams.frame.zw;
	float2 uv = input.svPosition.xy * texel;
	// At a render scale each texel of the drawn target is one sample: the box spans texels, and the colour of the
	// frame weighs by the distance of the pixel to where that sample lies this frame.
	float2 step = gParams.frame.xy / gParams.upscale.xy;
	float2 drawnPixel = input.svPosition.xy / step;
	float2 sampleAt = floor(drawnPixel) + 0.5f - gParams.upscale.zw;
	float2 distance = (drawnPixel - sampleAt) * step;
	float sampleWeight = step.x > 1.01f ? exp(-dot(distance, distance) / (0.5f * step.x * step.x)) : 1.0f;
	float3 current = frameAt(uv);
	float alpha = gTextures[0].SampleLevel(uv, 0.0f).a;
	if (gParams.params.y < 0.5f && gParams.params.w < 0.5f) {
		output.color = float4(current, alpha);
		return output;
	}
	// Colour box of the neighbourhood, and the nearest depth of the pixel and its four neighbours.
	float3 mean = float3(0.0f, 0.0f, 0.0f);
	float3 square = float3(0.0f, 0.0f, 0.0f);
	float nearest = 0.0f;
	float2 nearestUv = uv;
	for (int y = -1; y <= 1; ++y) {
		for (int x = -1; x <= 1; ++x) {
			float2 tapUv = uv + float2(float(x), float(y)) * texel * step;
			float3 tap = toYCoCg(frameAt(tapUv));
			mean += tap;
			square += tap * tap;
			if (x == 0 || y == 0) {
				float depth = depthAt(tapUv);
				if (depth > nearest) {
					nearest = depth;
					nearestUv = tapUv;
				}
			}
		}
	}
	mean /= 9.0f;
	float3 deviation = sqrt(max(square / 9.0f - mean * mean, float3(0.0f, 0.0f, 0.0f)));
	// The motion of the nearest surface around the pixel moves the pixel: an edge keeps the motion of its front.
	float3 extent = deviation * gParams.params.z;
	float2 previousUv = uv;
	bool found = gParams.params.y > 0.5f && reproject(gParams.reprojection, uv, nearestUv, nearest, previousUv);
	if (gParams.params.w > 0.5f) {
		float2 anchorUv;
		if (reproject(gParams.anchorReprojection, uv, nearestUv, nearest, anchorUv) &&
			(!found || boxDistance(anchorUv, mean, extent) < boxDistance(previousUv, mean, extent))) {
			previousUv = anchorUv;
			found = true;
		}
	}
	if (!found) {
		output.color = float4(current, alpha);
		return output;
	}
	float3 history = toRgb(clipToBox(toYCoCg(historyAt(previousUv)), mean, extent));
	// Weights by the inverse luminance: a bright sample of one frame weighs less (no flicker).
	float share = gParams.params.x * sampleWeight;
	float currentWeight = share / (1.0f + toYCoCg(current).x);
	float historyWeight = (1.0f - share) / (1.0f + toYCoCg(history).x);
	output.color = float4((current * currentWeight + history * historyWeight) / (currentWeight + historyWeight), alpha);
	return output;
}
