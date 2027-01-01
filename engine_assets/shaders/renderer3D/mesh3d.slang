// Renderer3D forward mesh shader: the surface of common/mesh_surface.slangh (one material per draw, PBR, Toon or
// Unlit, the shadow-pass depth). The model, tint and entity id come from the draw (`gScene`) or, when
// `gScene.ids.w >= 0`, from the instance list: instance i of the draw reads `gInstances[gVisible[ids.w + i].index]`.
// An instance with `ids.z != 0` (a merged assembly) takes the entity id of each vertex from its tile rect, and with
// 2 in `ids.z` the look of its part from `gPartLooks`, by the index the tile rect carries too; 4 more, and the vertex is
// moved by the bend of its part from `gPartBends`. One with `ids.w != 0` (the card of an impostor) shows the tile `ids.w`
// (column + 65536 * row) away from that of its vertices.
// A surface block defining `OWL_MATERIAL_INSTANCE_VERTEX` places the vertices of its instances itself, from four values
// each instance carries in place of its tint (the sea patches of a planet).

#include "mesh_surface.slangh"

struct VertexInput {
	[[vk::location(0)]] float3 position : POSITION;
	[[vk::location(1)]] float3 normal : NORMAL;
	[[vk::location(2)]] float2 uv : TEXCOORD0;
	[[vk::location(3)]] int texIndex : TEXCOORD1;
	[[vk::location(4)]] float4 tileRect : TEXCOORD2;// (uMin, vMin, uSize, vSize): the uv maps into this sub-rect.
	[[vk::location(5)]] float ao : TEXCOORD3;
};

// One instance of an instanced draw (must match `renderer::MeshInstance`).
struct MeshInstance {
	column_major float4x4 model;
	float4 tint;
	int4 ids;// x: entity id; y: bit 0 flat in depth, look from bit 1; z: 1 the vertices carry the id, 2 and their look, +4 their bend; w: tile.
};

// Index of a visible instance, wrapped in a struct of its own (one element type per storage buffer).
struct VisibleInstance {
	uint index;
};

[[vk::binding(5)]]
StructuredBuffer<MeshInstance> gInstances;

[[vk::binding(6)]]
StructuredBuffer<VisibleInstance> gVisible;

// Look of one part of a merged assembly (`renderer::packPartLook`).
struct PartLook {
	uint bits;
};

[[vk::binding(8)]]
StructuredBuffer<PartLook> gPartLooks;

// What moves one part of a merged assembly to its bent place (`renderer::PartBend`).
struct PartBend {
	float4 rotation;// quaternion.
	float4 offset;
};

[[vk::binding(9)]]
StructuredBuffer<PartBend> gPartBends;

float3 turnBy(float4 rotation, float3 v) {
	float3 t = 2.0f * cross(rotation.xyz, v);
	return v + rotation.w * t + cross(rotation.xyz, t);
}

struct VertexOutput {
	FragmentInput frag;
	float4 svPosition : SV_Position;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input, uint instanceId : SV_InstanceID) {
	VertexOutput output;
	float4x4 model = gScene.model;
	output.frag.tint = gScene.tint;
	output.frag.entityId = gScene.ids.x;
	output.frag.partLook = uint(gScene.flags.y);
	bool flat = gScene.flags.x != 0;
	float4 tileRect = input.tileRect;
	float3 localPosition = input.position;
	float3 localNormal = input.normal;
	float2 localUv = input.uv;
	if (gScene.ids.w >= 0) {
		const MeshInstance instance = gInstances[gVisible[uint(gScene.ids.w) + instanceId].index];
		model = instance.model;
		output.frag.tint = instance.tint;
		output.frag.entityId = instance.ids.x;
		flat = (instance.ids.y & 1) != 0;
		output.frag.partLook = uint(instance.ids.y) >> 1u;
		if (instance.ids.z != 0) {
			// The two exact 16-bit halves of `renderer::packVertexEntityId`; the uv of a merged vertex is final.
			output.frag.entityId = int(uint(tileRect.x) | (uint(tileRect.y) << 16u));
			if ((instance.ids.z & 3) == 2)
				output.frag.partLook = gPartLooks[uint(tileRect.z)].bits;
			if ((instance.ids.z & 4) != 0) {
				const PartBend bend = gPartBends[uint(tileRect.z)];
				localPosition = turnBy(bend.rotation, localPosition) + bend.offset.xyz;
				localNormal = turnBy(bend.rotation, localNormal);
			}
			tileRect = float4(0.0f, 0.0f, 1.0f, 1.0f);
		}
		if (instance.ids.w != 0) {
			const uint tile = uint(instance.ids.w);
			tileRect.xy += float2(float(tile & 0xffffu), float(tile >> 16u)) * tileRect.zw;
		}
#ifdef OWL_MATERIAL_INSTANCE_VERTEX
		evaluateInstanceVertex(instance.tint, localPosition, localNormal, localUv);
		output.frag.tint = float4(1.0f, 1.0f, 1.0f, 1.0f);
#endif
	}
	float3 worldNormal = normalize(mul((float3x3) model, localNormal));
	float2 uv = tileRect.xy + localUv * tileRect.zw;
	float3 relative = relativePosition(model, localPosition);
#ifdef OWL_MATERIAL_VERTEX_MORPH
	evaluateVertexMorph(relative, mul((float3x3) model, tileRect.xyz), tileRect.w, localUv, worldNormal, uv);
#endif
	float3 position = offsetVertex(relative, worldNormal, uv);
	output.svPosition = mul(gScene.viewProjection, float4(position, 1.0f));
	if (flat)
		output.svPosition = flattenDepth(output.svPosition, model);
	output.frag.position = position;
	output.frag.clipDepth = output.svPosition.zw;
	output.frag.normal = worldNormal;
	output.frag.uv = uv;
	output.frag.texIndex = input.texIndex;
	output.frag.ao = input.ao;
	return output;
}

[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input, bool frontFace : SV_IsFrontFace, float4 pixel : SV_Position) {
	return shadeMeshSurface(input, frontFace, pixel);
}
