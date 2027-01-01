// Scattered objects of the planets: one workgroup per page of 64 objects of a cell, one thread per object. An object
// within reach of the eye and in view gets its matrix from the pose of its planet, a slot in each command of its level
// of detail (one per submesh) and an entry in the visible list of that level.
// Layout contract (must match `renderer::utils::ScatterCullingPass`), bindings 2 to 5 in `culling.slangh`:
//   binding 0 : objects[]   the objects of every cell, in the frame of their planet, from the centre of their cell
//   binding 1 : pages[g]    the objects of workgroup g, the place of their cell and the levels they may take
//   binding 6 : rules[]     pose of the planet, distances, box and levels of the mesh
//   binding 7 : instances[] `MeshInstance` of mesh3d.slang, one slot per object of the pages
// Past the impostor distance of its rule an object is one card of an atlas (`renderer::utils::ImpostorAtlas`), counted
// in a command of its own.
// The same maths as `scene::render::ScatterModels`, its fallback without compute.

#include "culling.slangh"

// Groups of a row of the dispatch (`ScatterCullingPass::g_dispatchRow`).
static const uint DISPATCH_ROW = 1024;

// Directions the atlas of a mesh is captured from (`renderer::utils::ImpostorAtlas`): columns around Y, three rows.
static const uint CARD_COLUMNS = 8;
static const float CARD_STEP = 0.78539816f;
static const float CARD_ELEVATION = 0.7f;

// Spelled as scalars: tightly packed, as `renderer::PlanetScatterInstance`.
struct ScatterObject {
	float xx;
	float xy;
	float xz;
	float yx;
	float yy;
	float yz;
	float zx;
	float zy;
	float zz;
	float offsetX;
	float offsetY;
	float offsetZ;
	float scale;
};

struct ScatterPage {
	float4 centre;// xyz: centre of the cell, from the view origin, on the world axes.
	float4 eye;   // xyz: the eye from that centre, in the planet frame.
	uint first;   // first object.
	uint count;
	uint rule;
	uint slot;    // first instance.
	uint firstLevel;// levels of detail the objects may take, both included.
	uint lastLevel;
	uint pad0;
	uint pad1;
};

struct ScatterLevel {
	float screenSize;// size under which the level is drawn.
	uint visibleBase;
	uint firstCommand;
	uint commandCount;
};

struct ScatterRule {
	float4 axisX;   // xyz: world X axis of the planet; w: reach of the pass.
	float4 axisY;   // w: reach of the rule.
	float4 axisZ;   // w: radius of the mesh.
	float4 depthRow;// depth of a point in the view of the levels of detail.
	float4 boxMin;  // xyz: box of the mesh; w: screen size of a unit sphere at depth 1.
	float4 boxMax;  // w: distance past which an object is a card.
	ScatterLevel levels[8];
	ScatterLevel card;// command of the cards.
	int entityId;
	uint pad0;
	uint pad1;
	uint pad2;
};

struct ScatterInstance {
	float4 column0;
	float4 column1;
	float4 column2;
	float4 column3;
	float4 tint;
	int4 ids;
};

[[vk::binding(0)]]
StructuredBuffer<ScatterObject> objects;

[[vk::binding(1)]]
StructuredBuffer<ScatterPage> pages;

[[vk::binding(6)]]
StructuredBuffer<ScatterRule> rules;

[[vk::binding(7)]]
RWStructuredBuffer<ScatterInstance> instances;

float3 turn(ScatterRule rule, float3 v) {
	return rule.axisX.xyz * v.x + rule.axisY.xyz * v.y + rule.axisZ.xyz * v.z;
}

// Size of an object at a distance: whole, then shrinking to nothing over the last tenth of its reach.
float fadeAt(float range, float reach) { return saturate((reach - range) / (reach * 0.1f)); }

// The cell of the atlas captured nearest to a direction of the frame of an object: x column, y row.
uint2 cardCell(float3 direction) {
	const uint column = uint(int(floor(atan2(direction.x, direction.z) / CARD_STEP + 0.5f)) + int(CARD_COLUMNS)) %
						CARD_COLUMNS;
	const float height = direction.y / max(length(direction), 1e-6f);
	const float between = sin(CARD_ELEVATION * 0.5f);
	uint row = 1;
	if (height > between)
		row = 2;
	else if (height < -between)
		row = 0;
	return uint2(column, row);
}

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 groupId : SV_GroupID, uint thread : SV_GroupIndex) {
	const CullParams p = params[0];
	const uint pageIndex = groupId.y * DISPATCH_ROW + groupId.x;
	if (pageIndex >= p.itemCount)
		return;
	const ScatterPage page = pages[pageIndex];
	if (thread >= page.count)
		return;
	const ScatterObject placed = objects[page.first + thread];
	const ScatterRule rule = rules[page.rule];
	const float3 offset = float3(placed.offsetX, placed.offsetY, placed.offsetZ);
	const float range = length(offset - page.eye.xyz);
	if (range >= rule.axisX.w)
		return;
	const float fade = min(fadeAt(range, rule.axisX.w), fadeAt(range, rule.axisY.w));
	if (fade <= 0.0f)
		return;
	const float3 place = page.centre.xyz + turn(rule, offset);
	const float3 axisX = turn(rule, float3(placed.xx, placed.xy, placed.xz)) * fade;
	const float3 axisY = turn(rule, float3(placed.yx, placed.yy, placed.yz)) * fade;
	const float3 axisZ = turn(rule, float3(placed.zx, placed.zy, placed.zz)) * fade;
	const float3 middle = (rule.boxMin.xyz + rule.boxMax.xyz) * 0.5f;
	const float3 extent = (rule.boxMax.xyz - rule.boxMin.xyz) * 0.5f;
	const float3 boxCentre = place + axisX * middle.x + axisY * middle.y + axisZ * middle.z;
	const float3 boxExtent = abs(axisX) * extent.x + abs(axisY) * extent.y + abs(axisZ) * extent.z;
	if (!isInView(p, boxCentre - boxExtent, boxCentre + boxExtent))
		return;
	const bool isCard = range >= rule.boxMax.w;
	uint level = page.firstLevel;
	if (!isCard && page.firstLevel != page.lastLevel) {
		const float depth = dot(rule.depthRow.xyz, place) + rule.depthRow.w;
		const float size = rule.axisZ.w * placed.scale * fade * rule.boxMin.w / max(depth, 1e-4f);
		for (uint candidate = page.firstLevel + 1; candidate <= page.lastLevel; ++candidate) {
			if (size < rules[page.rule].levels[candidate].screenSize)
				level = candidate;
		}
	}
	const uint index = page.slot + thread;
	ScatterInstance drawn;
	drawn.column0 = float4(axisX, 0.0f);
	drawn.column1 = float4(axisY, 0.0f);
	drawn.column2 = float4(axisZ, 0.0f);
	drawn.column3 = float4(place, 1.0f);
	drawn.tint = float4(1.0f, 1.0f, 1.0f, 1.0f);
	drawn.ids = int4(rule.entityId, 0, 0, 0);
	if (isCard) {
		const float3 localX = float3(placed.xx, placed.xy, placed.xz);
		const float3 localY = float3(placed.yx, placed.yy, placed.yz);
		const float3 localZ = float3(placed.zx, placed.zy, placed.zz);
		const float3 toEye = page.eye.xyz - offset - (localX * middle.x + localY * middle.y + localZ * middle.z) * fade;
		const uint2 cell = cardCell(float3(dot(toEye, localX), dot(toEye, localY), dot(toEye, localZ)));
		const float azimuth = float(cell.x) * CARD_STEP;
		const float elevation = (float(cell.y) - 1.0f) * CARD_ELEVATION;
		const float3 back = float3(sin(azimuth) * cos(elevation), sin(elevation), cos(azimuth) * cos(elevation));
		const float3 right = float3(cos(azimuth), 0.0f, -sin(azimuth));
		const float3 up = cross(back, right);
		const float radius = rule.axisZ.w;
		drawn.column0 = float4((axisX * right.x + axisY * right.y + axisZ * right.z) * radius, 0.0f);
		drawn.column1 = float4((axisX * up.x + axisY * up.y + axisZ * up.z) * radius, 0.0f);
		drawn.column2 = float4((axisX * back.x + axisY * back.y + axisZ * back.z) * radius, 0.0f);
		drawn.column3 = float4(boxCentre, 1.0f);
		drawn.ids.w = int(cell.x | (cell.y << 16u));
	}
	instances[index] = drawn;
	// The submeshes of a level share its visible list: every command counts the same objects.
	ScatterLevel target = rules[page.rule].card;
	if (!isCard)
		target = rules[page.rule].levels[level];
	for (uint command = 0; command < target.commandCount; ++command) {
		const uint slot = takeInstance(target.firstCommand + command);
		if (command == 0)
			visible[target.visibleBase + slot].index = index;
	}
}
