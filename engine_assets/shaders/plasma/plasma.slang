// Glow of a craft in a hot flow, from the depth of the craft seen along the flow. Lengths are in sizes of the craft, in
// the flow coordinates: x and y across the flow, z along it from the foremost point of the craft. Two stages turn the
// depth map into the shape of the flow (`filterShape`), then the view rays march through it (`march`).

#include "volume_noise.slangh"

struct PlasmaParams {
	column_major float4x4 inverseViewProjection;// device to the world, relative to the eye.
	column_major float4x4 toFlow;               // world relative to the eye, to the flow.
	float4 bounds;                              // device bounds of the draw.
	float4 frame;                               // xy frame size, z 1 on a linear target, w steps of the march.
	float4 flow;  // x half width of the map, y sign of its rows, z length of the craft, w of the wake.
	float4 map;   // x range of the depth map, y its margin, z width of a texel, w texels on a side.
	float4 front; // rgb colour (sRGB as authored), w strength.
	float4 wake;  // rgb colour (sRGB as authored), w standoff.
	float4 detail;// x turbulence, y seconds.
	int4 ids;     // x entity id, y stage (0 march, 1 rows, 2 columns).
};

[[vk::binding(0)]]
ConstantBuffer<PlasmaParams> gParams;

#if defined(BACKEND_WEBGPU)
#include "webgpu_textures.slangh"
OWL_WEBGPU_TEXTURE_TABLE(gTextures)// 0 depth map, rows or shape, 1 scene depth.
#else
#ifdef BACKEND_VULKAN
[[vk::binding(1)]]
#else
[[vk::binding(0)]]
#endif
Sampler2D gTextures[2];// 0 depth map, rows or shape, 1 scene depth.
#endif

// Distance of a place no part of the craft is found from.
static const float NOWHERE = 10000.0f;
// Half width of the search, in texels.
static const int REACH = 48;
// How fast the layer falls back beside the craft: z = SWEEP * distance squared.
static const float SWEEP = 1.2f;
// Light given per size of the craft, by the layer and by the wake.
static const float FRONT_LIGHT = 4.0f;
static const float WAKE_LIGHT = 0.7f;
// Light under which a pixel is left alone.
static const float FAINTEST = 0.003f;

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
	float2 place = input.position * 0.5f + 0.5f;
	output.svPosition = float4(lerp(gParams.bounds.xy, gParams.bounds.zw, place), 0.0f, 1.0f);
	return output;
}

// The shape of the flow: x where the layer stands (the surface swept back by a paraboloid around each of its points), y
// the squared distance to the outline from outside, z the same from inside, w the squared distance to the point the
// layer hangs on. A minimum over the whole map, taken along the rows then along the columns.
float4 rowShape(float2 uv, float aside) {
	float depth = gTextures[0].SampleLevel(uv, 0.0f).r;
	if (depth <= 1e-6f)
		return float4(NOWHERE, NOWHERE, aside, 0.0f);
	float surface = (1.0f - depth) * gParams.map.x - gParams.map.y;
	return float4(surface + SWEEP * aside, aside, NOWHERE, aside);
}

float4 columnShape(float2 uv, float aside) {
	float4 row = gTextures[0].SampleLevel(uv, 0.0f);
	return float4(row.x + SWEEP * aside, row.yz + aside, row.w + aside);
}

float4 filterShape(float2 pixel, bool rows) {
	float side = gParams.map.w;
	float2 axis = rows ? float2(1.0f, 0.0f) : float2(0.0f, 1.0f);
	float4 best = float4(NOWHERE, NOWHERE, NOWHERE, 0.0f);
	for (int tap = -REACH; tap <= REACH; ++tap) {
		float2 at = floor(pixel) + 0.5f + axis * float(tap);
		if (any(at < 0.0f) || any(at > side))
			continue;
		float offset = float(tap) * gParams.map.z;
		float4 found = rows ? rowShape(at / side, offset * offset) : columnShape(at / side, offset * offset);
		if (found.x < best.x)
			best.xw = found.xw;
		best.yz = min(best.yz, found.yz);
	}
	return best;
}

// What the march reads at one point of its ray.
struct FlowPoint {
	float3 place;
	float ahead;// distance past the front of the layer, along the flow.
	float front;// share of the light of the layer, for the lean and the distance of the layer.
	float wake; // share of the light of the wake.
	float age;  // 0 at the craft, 1 at the end of the wake.
};

FlowPoint readFlow(float3 place) {
	FlowPoint here;
	here.place = place;
	float2 across = place.xy / gParams.flow.x;
	float4 shape = gTextures[0].SampleLevel(float2(across.x, across.y * gParams.flow.y) * 0.5f + 0.5f, 0.0f);
	float standoff = gParams.wake.w;
	float behind = place.z - shape.x;
	here.ahead = behind + standoff;
	float room = 1.0f - smoothstep(gParams.flow.x - 0.5f, gParams.flow.x, max(abs(place.x), abs(place.y)));
	float slope = 2.0f * SWEEP * sqrt(max(shape.w, 0.0f));
	here.front = room / (1.0f + slope * slope);
	here.age = saturate(behind / max(gParams.flow.z + gParams.flow.w, 0.01f));
	// The wake narrows from the outline of the craft, brighter at its rim near the craft.
	float beside = sqrt(max(shape.y, 0.0f)) - sqrt(max(shape.z, 0.0f));
	float outside = max(beside + 0.6f * here.age, 0.0f) / (0.16f + 0.25f * here.age);
	float rim = beside / 0.35f;
	float hollow = lerp(lerp(0.3f, 1.0f, exp(-rim * rim)), 1.0f, smoothstep(0.1f, 0.5f, here.age));
	float fade = 1.0f - here.age;
	here.wake = gParams.flow.w > 0.0f
						 ? room * hollow * exp(-outside * outside) * fade * fade * smoothstep(0.0f, 0.3f, behind)
						 : 0.0f;
	return here;
}

// Light of the layer at a distance past its front, and its sum from far ahead.
float layerAt(float ahead, float rise, float decay) {
	return ahead < 0.0f ? exp(ahead / rise) : exp(-ahead / decay);
}

float layerSum(float ahead, float rise, float decay) {
	return ahead < 0.0f ? rise * exp(ahead / rise) : rise + decay * (1.0f - exp(-ahead / decay));
}

float streaks(float3 place, float seconds) {
	return valueNoise(float3(place.xy * 4.0f + 37.0f, place.z * 0.8f - seconds * 5.0f));
}

float3 eyeRelative(float2 pixel, float depth) {
	float2 ndc = pixel / gParams.frame.xy * 2.0f - 1.0f;
	float4 world = mul(gParams.inverseViewProjection, float4(ndc, depth, 1.0f));
	return world.xyz / world.w;
}

// Light along the ray, up to the scene depth. The layer is integrated in closed form between two steps: thin as it is,
// it never falls between them.
float3 march(float2 pixel) {
	float3 start = mul(gParams.toFlow, float4(eyeRelative(pixel, 1.0f), 1.0f)).xyz;
	float3 further = mul(gParams.toFlow, float4(eyeRelative(pixel, 0.5f), 1.0f)).xyz;
	float3 direction = normalize(further - start);
	float depth = gTextures[1].SampleLevel((floor(pixel) + 0.5f) / gParams.frame.xy, 0.0f).r;
	float last = 1e9f;
	if (depth > 1e-7f)
		last = dot(mul(gParams.toFlow, float4(eyeRelative(pixel, depth), 1.0f)).xyz - start, direction);

	float standoff = gParams.wake.w;
	float3 low = float3(-gParams.flow.x, -gParams.flow.x, -3.0f * standoff);
	float3 high = float3(gParams.flow.x, gParams.flow.x, gParams.flow.z + gParams.flow.w);
	float3 safe = select(abs(direction) < 1e-6f, float3(1e-6f, 1e-6f, 1e-6f), direction);
	float3 toLow = (low - start) / safe;
	float3 toHigh = (high - start) / safe;
	float3 enter = min(toLow, toHigh);
	float3 leave = max(toLow, toHigh);
	float first = max(max(enter.x, enter.y), max(enter.z, 0.0f));
	last = min(last, min(leave.x, min(leave.y, leave.z)));
	if (last <= first)
		return float3(0.0f, 0.0f, 0.0f);

	// Half the steps go to each side of the back of the craft, all of them when the ray stays on one side.
	float back = clamp((gParams.flow.z + 0.5f - start.z) / safe.z, first, last);
	int steps = int(gParams.frame.w);
	int nearSteps = steps / 2;
	if (back - first < 1e-4f || last - back < 1e-4f) {
		back = last;
		nearSteps = steps;
	}
	float rise = 0.35f * standoff;
	float decay = 1.2f * standoff;
	float turbulence = gParams.detail.x;
	float grain = frac(52.9829189f * frac(dot(floor(pixel), float2(0.06711056f, 0.00583715f))));
	float3 frontColor = srgbToLinear(gParams.front.rgb);
	float3 wakeColor = srgbToLinear(gParams.wake.rgb);
	float3 light = float3(0.0f, 0.0f, 0.0f);
	FlowPoint previous = readFlow(start + direction * first);
	float from = first;
	for (int index = 1; index <= steps; ++index) {
		float to = index <= nearSteps ? lerp(first, back, float(index) / float(nearSteps))
								 : lerp(back, last, float(index - nearSteps) / float(steps - nearSteps));
		FlowPoint current = readFlow(start + direction * to);
		float crossed = current.ahead - previous.ahead;
		float layer = abs(crossed) > 1e-3f
							  ? (layerSum(current.ahead, rise, decay) - layerSum(previous.ahead, rise, decay)) / crossed
							  : layerAt(current.ahead, rise, decay);
		float3 middle = lerp(previous.place, current.place, grain);
		float streak = lerp(1.0f, 2.0f * streaks(middle, gParams.detail.y), turbulence);
		float front = FRONT_LIGHT * layer * 0.5f * (previous.front + current.front) * lerp(1.0f, streak, 0.35f);
		float wake = WAKE_LIGHT * 0.5f * (previous.wake + current.wake) * streak;
		light += (frontColor * front + lerp(frontColor, wakeColor, saturate(current.age * 3.0f)) * wake) * (to - from);
		previous = current;
		from = to;
	}
	return light * gParams.front.w;
}

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input) {
	FragmentOutput output;
	float2 pixel = input.svPosition.xy;
	if (gParams.ids.y != 0) {
		output.color = filterShape(pixel, gParams.ids.y == 1);
		output.entityID = -1;
		return output;
	}
	float3 light = march(pixel);
	if (max(light.r, max(light.g, light.b)) < FAINTEST)
		discard;
	if (gParams.frame.z < 0.5f)
		light = pow(saturate(light), float3(1.0f / 2.2f));
	output.color = float4(light, 1.0f);
	output.entityID = gParams.ids.x;
	return output;
}
