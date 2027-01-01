// Instance culling of the mesh layer: one thread per instance. A visible instance takes a slot in the indirect
// command of its group (atomic instance count) and writes its index in the visible list at the group's base.
// Layout contract (must match `renderer::utils::MeshCullingPass`):
//   binding 0 : items[i]    instance i: world box and group
//   binding 1 : groups[g]   first entry of group g in the visible list
//   binding 2 : params[0]   frustum planes and item count
//   binding 3 : commands[g] DrawIndexedIndirectCommand of group g, instance count zeroed by the caller
//   binding 4 : visible[]   indices of the visible instances, grouped
//   binding 5 : pyramid[]   occlusion pyramid (`hiz_build`), read when params.hizLevels > 0
// Bindings 2 to 5 and the tests of a box are those of `culling.slangh`.
// Padding is spelled as scalars: a `uint3` aligns on 16 bytes in std430 and would grow the structs.

struct CullItem {
	float4 boxMin;// xyz: world min corner.
	float4 boxMax;// xyz: world max corner.
	uint group;
	uint pad0;
	uint pad1;
	uint pad2;
};

struct CullGroup {
	uint visibleBase;
	uint pad0;
	uint pad1;
	uint pad2;
};

#include "culling.slangh"

[[vk::binding(0)]]
StructuredBuffer<CullItem> items;

[[vk::binding(1)]]
StructuredBuffer<CullGroup> groups;

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 dispatchId : SV_DispatchThreadID) {
	const uint index = dispatchId.x;
	const CullParams p = params[0];
	if (index >= p.itemCount)
		return;
	const CullItem item = items[index];
	if (!isInView(p, item.boxMin.xyz, item.boxMax.xyz))
		return;
	const uint slot = takeInstance(item.group);
	visible[groups[item.group].visibleBase + slot].index = index;
}
