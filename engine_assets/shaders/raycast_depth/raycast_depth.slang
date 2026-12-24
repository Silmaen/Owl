// Depth of the raycast walls, one instance per opaque wall stripe: a pixel-space quad at the depth buffer value of its
// distance (`raycast::deviceDepth`), drawn with the colour writes off, so the meshes of the raycast projection drawn
// after the raycaster hide behind the walls.
//
// Layout contract (must match `renderer::RendererRaycast`'s `RendererRaycastDepth` block):
//   binding 0 : UBO  - DepthParams
//   binding 2 : SSBO - spans[i] (DepthSpan)

struct DepthParams {
	column_major float4x4 viewProjection;
};

[[vk::binding(0)]]
ConstantBuffer<DepthParams> gParams;

struct DepthSpan {
	float4 rect;// Pixel space: centre x, centre y, width, height.
	float depth;// Depth buffer value.
	float pad0;
	float pad1;
	float pad2;
};

[[vk::binding(2)]]
StructuredBuffer<DepthSpan> gSpans;

struct VertexInput {
	[[vk::location(0)]] int cornerIndex : POSITION;
};

struct FragmentOutput {
	float4 color : SV_Target0;
	int entityID : SV_Target1;
};

struct VertexOutput {
	float4 svPosition : SV_Position;
};

// Unit-quad corners: BL, BR, TR, TL, matching the {0,1,2, 2,3,0} index buffer.
static const float2 kCorners[4] = {
	float2(0.0f, 0.0f),
	float2(1.0f, 0.0f),
	float2(1.0f, 1.0f),
	float2(0.0f, 1.0f),
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input, uint instanceId : SV_InstanceID) {
	VertexOutput output;
	const DepthSpan span = gSpans[instanceId];
	const float2 corner = kCorners[input.cornerIndex] - 0.5f;
	const float2 position = span.rect.xy + corner * span.rect.zw;
	output.svPosition = mul(gParams.viewProjection, float4(position, 0.0f, 1.0f));
	output.svPosition.z = span.depth * output.svPosition.w;
	return output;
}

[shader("fragment")]
FragmentOutput fragmentMain() {
	// The colour writes are off: only the depth of the fragment is kept.
	FragmentOutput output;
	output.color = float4(0.0f, 0.0f, 0.0f, 0.0f);
	output.entityID = 0;
	return output;
}
