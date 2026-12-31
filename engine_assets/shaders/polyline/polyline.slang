// World-space polylines of the 3D layer (block `polyline`): one instance per segment, a quad facing the camera between
// two points. The points are relative to the camera (`viewProjection` holds no translation), so a line far from the
// world origin keeps its precision. Each point of `gPoints` is padded with its neighbours (the point before the first,
// the one after the last), so a corner reads both sides of its tangent and two segments share their corner vertices.
//
// Layout contract (must match `renderer::utils::PolylinePass`):
//   binding 0 : UBO  - PolylineParams
//   binding 2 : SSBO - points of every polyline of the frame (xyz camera-relative position,
//               w distance along a dashed line, in periods of a dash and its gap)

struct PolylineParams {
	column_major float4x4 viewProjection;// projection * view rotation: camera-relative positions.
	float4 color;   // sRGB, alpha in w.
	float4 forward; // xyz view direction, w 1 for a perspective camera.
	float4 params;  // x width, y world size of a pixel at unit depth (0: unknown, hard edges), z pre-exposed emissive,
	                // w 1 when the target stores linear colour.
	int4 ids;       // x first point of the line in gPoints, y entity id, z 1 when the width is in pixels,
	                // w share of a dash in its period, in 65536ths (0: solid line).
};

[[vk::binding(0)]]
ConstantBuffer<PolylineParams> gParams;

struct PolylinePoint {
	float4 position;// xyz camera-relative position, w distance along the line in dash periods.
};

[[vk::binding(2)]]
StructuredBuffer<PolylinePoint> gPoints;

struct VertexInput {
	[[vk::location(0)]] int corner : POSITION;
};

struct FragmentInput {
	[[vk::location(0)]] float4 color : COLOR;
	// Across the ribbon: 0 on the line, 1 on its edge, beyond it on the antialiased margin.
	[[vk::location(1)]] float edge : TEXCOORD0;
	// Distance along the line in dash periods times a weight, and that weight: their ratio is linear on screen for a
	// weight of the clip w, linear in the world for a weight of 1.
	[[vk::location(2)]] float2 dash : TEXCOORD1;
};

struct VertexOutput {
	FragmentInput frag;
	float4 svPosition : SV_Position;
};

struct FragmentOutput {
	float4 color : SV_Target0;
	int entityID : SV_Target1;
};

float3 srgbToLinear(float3 c) {
	return select(c <= 0.04045f, c / 12.92f, pow((c + 0.055f) / 1.055f, 2.4f));
}

// A vector divided by its length, zero for a zero vector.
float3 safeNormalize(float3 v) {
	float vectorLength = length(v);
	return vectorLength > 0.0f ? v / vectorLength : float3(0.0f, 0.0f, 0.0f);
}

[shader("vertex")]
VertexOutput vertexMain(VertexInput input, uint segment : SV_InstanceID) {
	VertexOutput output;
	uint corner = uint(input.corner);
	// The padded index of the point: the first point of the line sits after its leading neighbour.
	uint index = uint(gParams.ids.x) + 1u + segment + corner / 2u;
	float sideSign = (corner % 2u) == 0u ? -1.0f : 1.0f;
	float3 position = gPoints[index].position.xyz;
	float3 tangent = gPoints[index + 1u].position.xyz - gPoints[index - 1u].position.xyz;
	bool perspective = gParams.forward.w != 0.0f;
	float3 toEye = perspective ? -position : -gParams.forward.xyz;
	// Both are unit length before the cross: the product of two lengths past 1e19 m would overflow a float.
	float3 side = cross(safeNormalize(tangent), safeNormalize(toEye));
	float sideLength = length(side);
	side = sideLength > 1e-12f ? side / sideLength : float3(0.0f, 1.0f, 0.0f);
	// World size of a pixel at the point.
	float pixel = gParams.params.y * (perspective ? max(dot(position, gParams.forward.xyz), 0.0f) : 1.0f);
	float width = gParams.params.x * (gParams.ids.z != 0 ? pixel : 1.0f);
	// A line thinner than a pixel is drawn one pixel wide and fainter, so it neither flickers nor vanishes.
	float drawn = max(width, pixel);
	float coverage = drawn > 0.0f ? width / drawn : 1.0f;
	float halfWidth = 0.5f * drawn;
	// One more pixel on each side holds the soft edge.
	float reach = halfWidth + pixel;
	output.svPosition = mul(gParams.viewProjection, float4(position + side * (reach * sideSign), 1.0f));
	output.frag.color = float4(gParams.color.rgb, gParams.color.a * coverage);
	// Dashes in pixels follow the screen, unless the segment goes behind the eye.
	uint start = uint(gParams.ids.x) + 1u + segment;
	float nearest = perspective ? min(dot(gPoints[start].position.xyz, gParams.forward.xyz),
									  dot(gPoints[start + 1u].position.xyz, gParams.forward.xyz))
								: 0.0f;
	float weight = gParams.ids.z != 0 && nearest > 0.0f ? output.svPosition.w : 1.0f;
	output.frag.dash = float2(gPoints[index].position.w * weight, weight);
	output.frag.edge = sideSign * (halfWidth > 0.0f ? reach / halfWidth : 1.0f);
	return output;
}

// Coverage of a pixel by the dashes, `along` in periods: soft over a pixel, their average once they are too fine to see.
float dashCoverage(float along, float share) {
	float footprint = max(fwidth(along), 1e-6f);
	float phase = frac(along);
	float inside = 0.5f * share - min(abs(phase - 0.5f * share), abs(phase - 1.0f - 0.5f * share));
	float sharp = saturate(inside / footprint + 0.5f);
	return lerp(sharp, share, saturate(footprint * 2.0f - 0.5f));
}

[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input) {
	FragmentOutput output;
	float4 color = input.color;
	// Coverage of the pixel by the ribbon: a ramp one pixel wide centred on its edge.
	float distance = abs(input.edge);
	float ramp = max(fwidth(input.edge), 1e-6f);
	color.a *= saturate((1.0f - distance) / ramp + 0.5f);
	if (gParams.ids.w != 0)
		color.a *= dashCoverage(input.dash.x / input.dash.y, float(gParams.ids.w) / 65536.0f);
	if (color.a <= 0.0f)
		discard;
	if (gParams.params.w != 0.0f)
		color.rgb = srgbToLinear(color.rgb) * (1.0f + gParams.params.z);
	output.color = color;
	output.entityID = gParams.ids.y;
	return output;
}
