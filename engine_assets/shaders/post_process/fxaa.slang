// Post-process anti-aliasing (FXAA 3.11, quality preset): reads the display image, finds the edges by the contrast of
// the luma around each pixel, walks along an edge to its two ends and blends the pixel with its neighbour across the
// edge by its distance to the nearest end; the details thinner than a pixel blend by their contrast with the average
// around. Bilinear taps between two pixels do the blend. The entity id is copied afterwards, the id output only
// fills the slot.

struct FxaaParams {
	float4 frame;// xy: size of the frame in pixels, z: edge threshold, w: subpixel smoothing.
};

[[vk::binding(0)]]
ConstantBuffer<FxaaParams> gParams;

#if defined(BACKEND_WEBGPU)
#include "webgpu_textures.slangh"
OWL_WEBGPU_TEXTURE_TABLE(gTextures)// 0 display image.
#else
#ifdef BACKEND_VULKAN
[[vk::binding(1)]]
#else
[[vk::binding(0)]]
#endif
Sampler2D gTextures[1];// 0 display image.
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

// Contrast under which a dark pixel is never an edge, whatever the threshold.
static const float g_edgeFloor = 0.0312;
// Steps of the walk along an edge after the first one, in pixels.
static const int g_stepCount = 7;
static const float g_steps[g_stepCount] = { 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0 };

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
	VertexOutput output;
	output.svPosition = float4(input.position, 0.0, 1.0);
	return output;
}

float luma(float3 iColor) {
	return dot(iColor, float3(0.299, 0.587, 0.114));
}

float lumaAt(float2 iUv) {
	return luma(gTextures[0].SampleLevel(iUv, 0.0).rgb);
}

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input) {
	float2 texel = 1.0 / gParams.frame.xy;
	float2 uv = input.svPosition.xy * texel;
	float4 center = gTextures[0].SampleLevel(uv, 0.0);
	FragmentOutput output;
	output.color = center;
	output.entityID = -1;

	float lumaM = luma(center.rgb);
	float lumaS = lumaAt(uv + float2(0.0, -texel.y));
	float lumaN = lumaAt(uv + float2(0.0, texel.y));
	float lumaW = lumaAt(uv + float2(-texel.x, 0.0));
	float lumaE = lumaAt(uv + float2(texel.x, 0.0));
	float lumaMin = min(lumaM, min(min(lumaS, lumaN), min(lumaW, lumaE)));
	float lumaMax = max(lumaM, max(max(lumaS, lumaN), max(lumaW, lumaE)));
	float range = lumaMax - lumaMin;
	if (range < max(g_edgeFloor, lumaMax * gParams.frame.z))
		return output;

	float lumaSW = lumaAt(uv + float2(-texel.x, -texel.y));
	float lumaNE = lumaAt(uv + float2(texel.x, texel.y));
	float lumaNW = lumaAt(uv + float2(-texel.x, texel.y));
	float lumaSE = lumaAt(uv + float2(texel.x, -texel.y));
	float lumaSN = lumaS + lumaN;
	float lumaWE = lumaW + lumaE;
	float lumaWest = lumaNW + lumaSW;
	float lumaEast = lumaNE + lumaSE;
	float lumaSouth = lumaSW + lumaSE;
	float lumaNorth = lumaNW + lumaNE;
	float edgeHorizontal = abs(-2.0 * lumaW + lumaWest) + abs(-2.0 * lumaM + lumaSN) * 2.0 + abs(-2.0 * lumaE + lumaEast);
	float edgeVertical = abs(-2.0 * lumaS + lumaSouth) + abs(-2.0 * lumaM + lumaWE) * 2.0 + abs(-2.0 * lumaN + lumaNorth);
	bool horizontal = edgeHorizontal >= edgeVertical;

	// The neighbours across the edge, the negative side first.
	float luma1 = horizontal ? lumaS : lumaW;
	float luma2 = horizontal ? lumaN : lumaE;
	float gradient1 = luma1 - lumaM;
	float gradient2 = luma2 - lumaM;
	bool negativeSteepest = abs(gradient1) >= abs(gradient2);
	float gradientScaled = 0.25 * max(abs(gradient1), abs(gradient2));
	float stepLength = horizontal ? texel.y : texel.x;
	float lumaLocalAverage = 0.5 * (luma2 + lumaM);
	if (negativeSteepest) {
		stepLength = -stepLength;
		lumaLocalAverage = 0.5 * (luma1 + lumaM);
	}

	// Walk along the edge, half a pixel across it, until the luma leaves the edge on both sides.
	float2 edgeUv = uv;
	if (horizontal)
		edgeUv.y += stepLength * 0.5;
	else
		edgeUv.x += stepLength * 0.5;
	float2 offset = horizontal ? float2(texel.x, 0.0) : float2(0.0, texel.y);
	float2 uv1 = edgeUv - offset;
	float2 uv2 = edgeUv + offset;
	float lumaEnd1 = lumaAt(uv1) - lumaLocalAverage;
	float lumaEnd2 = lumaAt(uv2) - lumaLocalAverage;
	bool reached1 = abs(lumaEnd1) >= gradientScaled;
	bool reached2 = abs(lumaEnd2) >= gradientScaled;
	if (!reached1)
		uv1 -= offset;
	if (!reached2)
		uv2 += offset;
	for (int step = 0; step < g_stepCount && !(reached1 && reached2); ++step) {
		if (!reached1) {
			lumaEnd1 = lumaAt(uv1) - lumaLocalAverage;
			reached1 = abs(lumaEnd1) >= gradientScaled;
			if (!reached1)
				uv1 -= offset * g_steps[step];
		}
		if (!reached2) {
			lumaEnd2 = lumaAt(uv2) - lumaLocalAverage;
			reached2 = abs(lumaEnd2) >= gradientScaled;
			if (!reached2)
				uv2 += offset * g_steps[step];
		}
	}

	float distance1 = horizontal ? (uv.x - uv1.x) : (uv.y - uv1.y);
	float distance2 = horizontal ? (uv2.x - uv.x) : (uv2.y - uv.y);
	bool towards1 = distance1 < distance2;
	float pixelOffset = 0.5 - min(distance1, distance2) / (distance1 + distance2);
	// Only blend when the nearest end turns the same way as the centre against the local average.
	bool centerSmaller = lumaM < lumaLocalAverage;
	bool rightVariation = ((towards1 ? lumaEnd1 : lumaEnd2) < 0.0) != centerSmaller;
	float finalOffset = rightVariation ? pixelOffset : 0.0;

	float lumaAverage = (1.0 / 12.0) * (2.0 * (lumaSN + lumaWE) + lumaWest + lumaEast);
	float subpixel = saturate(abs(lumaAverage - lumaM) / range);
	subpixel = (-2.0 * subpixel + 3.0) * subpixel * subpixel;
	finalOffset = max(finalOffset, subpixel * subpixel * gParams.frame.w);

	float2 finalUv = uv;
	if (horizontal)
		finalUv.y += finalOffset * stepLength;
	else
		finalUv.x += finalOffset * stepLength;
	output.color = float4(gTextures[0].SampleLevel(finalUv, 0.0).rgb, center.a);
	return output;
}
