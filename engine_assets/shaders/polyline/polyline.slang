// World-space polylines of the 3D layer (block `polyline`): one instance per segment, a quad facing the camera between
// two points. The points are relative to the camera (`viewProjection` holds no translation), so a line far from the
// world origin keeps its precision. Each point of `gPoints` is padded with its neighbours (the point before the first,
// the one after the last), so a corner reads both sides of its tangent and two segments share their corner vertices.
//
// Layout contract (must match `renderer::utils::PolylinePass`):
//   binding 0 : UBO  - PolylineParams
//   binding 2 : SSBO - points of every polyline of the frame (xyz camera-relative position)

struct PolylineParams {
	column_major float4x4 viewProjection;// projection * view rotation: camera-relative positions.
	float4 color;   // sRGB, alpha in w.
	float4 forward; // xyz view direction, w 1 for a perspective camera.
	float4 params;  // x width, y world size of a pixel at unit depth (0: width in world units), z pre-exposed emissive,
	                // w 1 when the target stores linear colour.
	int4 ids;       // x first point of the line in gPoints, y entity id.
};

[[vk::binding(0)]]
ConstantBuffer<PolylineParams> gParams;

struct PolylinePoint {
	float4 position;// xyz camera-relative position.
};

[[vk::binding(2)]]
StructuredBuffer<PolylinePoint> gPoints;

struct VertexInput {
	[[vk::location(0)]] int corner : POSITION;
};

struct FragmentInput {
	[[vk::location(0)]] float4 color : COLOR;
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
	float3 side = cross(tangent, toEye);
	float sideLength = length(side);
	side = sideLength > 1e-12f ? side / sideLength : float3(0.0f, 1.0f, 0.0f);
	float width = gParams.params.x;
	if (gParams.params.y > 0.0f)
		width *= gParams.params.y * (perspective ? max(dot(position, gParams.forward.xyz), 0.0f) : 1.0f);
	output.svPosition = mul(gParams.viewProjection, float4(position + side * (0.5f * width * sideSign), 1.0f));
	output.frag.color = gParams.color;
	return output;
}

[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input) {
	FragmentOutput output;
	float4 color = input.color;
	if (gParams.params.w != 0.0f)
		color.rgb = srgbToLinear(color.rgb) * (1.0f + gParams.params.z);
	output.color = color;
	output.entityID = gParams.ids.y;
	return output;
}
