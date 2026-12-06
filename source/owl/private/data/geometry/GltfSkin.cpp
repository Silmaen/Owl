/**
 * @file GltfSkin.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "GltfSkin.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <iterator>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::data::geometry::gltf {

namespace {

constexpr std::string_view g_socketPrefix{"socket_"};

auto toMatrix(const std::span<const double, 16> iColumnMajor) -> math::mat4 {
	math::mat4 matrix;
	for (size_t col = 0; col < 4; ++col)
		for (size_t row = 0; row < 4; ++row) matrix(row, col) = static_cast<float>(iColumnMajor[col * 4 + row]);
	return matrix;
}

// Rotation of an orthonormal 3x3 block (Shepperd's method).
auto toQuaternion(const math::mat4& iM) -> math::quat {
	const float trace = iM(0, 0) + iM(1, 1) + iM(2, 2);
	math::quat q;
	if (trace > 0.f) {
		const float s = std::sqrt(trace + 1.f) * 2.f;
		q = {0.25f * s, (iM(2, 1) - iM(1, 2)) / s, (iM(0, 2) - iM(2, 0)) / s, (iM(1, 0) - iM(0, 1)) / s};
	} else if (iM(0, 0) > iM(1, 1) && iM(0, 0) > iM(2, 2)) {
		const float s = std::sqrt(1.f + iM(0, 0) - iM(1, 1) - iM(2, 2)) * 2.f;
		q = {(iM(2, 1) - iM(1, 2)) / s, 0.25f * s, (iM(0, 1) + iM(1, 0)) / s, (iM(0, 2) + iM(2, 0)) / s};
	} else if (iM(1, 1) > iM(2, 2)) {
		const float s = std::sqrt(1.f + iM(1, 1) - iM(0, 0) - iM(2, 2)) * 2.f;
		q = {(iM(0, 2) - iM(2, 0)) / s, (iM(0, 1) + iM(1, 0)) / s, 0.25f * s, (iM(1, 2) + iM(2, 1)) / s};
	} else {
		const float s = std::sqrt(1.f + iM(2, 2) - iM(0, 0) - iM(1, 1)) * 2.f;
		q = {(iM(1, 0) - iM(0, 1)) / s, (iM(0, 2) + iM(2, 0)) / s, (iM(1, 2) + iM(2, 1)) / s, 0.25f * s};
	}
	return q.normalized();
}

auto localTransform(const tg3_node& iNode) -> animation::BoneTransform {
	animation::BoneTransform result;
	if (iNode.has_matrix != 0) {
		math::mat4 matrix = toMatrix(iNode.matrix);
		result.translation = {matrix(0, 3), matrix(1, 3), matrix(2, 3)};
		for (size_t col = 0; col < 3; ++col) {
			const math::vec3 axis{matrix(0, col), matrix(1, col), matrix(2, col)};
			const float length = axis.norm();
			result.scale[col] = length;
			if (length > 0.f) {
				for (size_t row = 0; row < 3; ++row) matrix(row, col) /= length;
			}
		}
		result.rotation = toQuaternion(matrix);
		return result;
	}
	result.translation = {static_cast<float>(iNode.translation[0]), static_cast<float>(iNode.translation[1]),
						  static_cast<float>(iNode.translation[2])};
	result.rotation = math::quat{static_cast<float>(iNode.rotation[3]), static_cast<float>(iNode.rotation[0]),
								 static_cast<float>(iNode.rotation[1]), static_cast<float>(iNode.rotation[2])};
	result.scale = {static_cast<float>(iNode.scale[0]), static_cast<float>(iNode.scale[1]),
					static_cast<float>(iNode.scale[2])};
	return result;
}

auto parentsOf(const tg3_model& iModel) -> std::vector<int32_t> {
	const auto nodes = items(iModel.nodes, iModel.nodes_count);
	std::vector<int32_t> parents(nodes.size(), -1);
	for (size_t node = 0; node < nodes.size(); ++node) {
		for (const int32_t child: items(nodes[node].children, nodes[node].children_count)) {
			if (child >= 0 && static_cast<size_t>(child) < parents.size())
				parents[static_cast<size_t>(child)] = static_cast<int32_t>(node);
		}
	}
	return parents;
}

// World matrix of a node: the chain of the local matrices from its root, the depth bounded by the node count.
auto worldMatrix(const tg3_model& iModel, const std::vector<int32_t>& iParents, const int32_t iNode) -> math::mat4 {
	const auto nodes = items(iModel.nodes, iModel.nodes_count);
	math::mat4 world = math::identity<float, 4>();
	int32_t node = iNode;
	for (size_t depth = 0; node >= 0 && depth <= nodes.size(); ++depth) {
		world = localTransform(nodes[static_cast<size_t>(node)]).toMatrix() * world;
		node = iParents[static_cast<size_t>(node)];
	}
	return world;
}

// Elements of an accessor as floats: float components as is, integer ones normalized or not.
template<size_t N>
auto readComponents(const tg3_model& iModel, const int32_t iAccessor, const bool iNormalize)
		-> std::vector<std::array<float, N>> {
	if (iAccessor < 0 || static_cast<size_t>(iAccessor) >= iModel.accessors_count)
		return {};
	const auto& accessor = iModel.accessors[static_cast<size_t>(iAccessor)];
	if (accessor.buffer_view < 0 || static_cast<size_t>(accessor.buffer_view) >= iModel.buffer_views_count)
		return {};
	const auto& view = iModel.buffer_views[static_cast<size_t>(accessor.buffer_view)];
	if (view.buffer < 0 || static_cast<size_t>(view.buffer) >= iModel.buffers_count)
		return {};
	const auto& data = iModel.buffers[static_cast<size_t>(view.buffer)].data;
	const auto buffer = items(data.data, data.count);
	const int32_t componentSize = tg3_component_size(accessor.component_type);
	const int32_t stride = tg3_accessor_byte_stride(&accessor, &view);
	// Offsets and counts are 64-bit in the file: checked as such, so that a 32-bit size_t (Web) cannot wrap.
	const uint64_t offset = view.byte_offset + accessor.byte_offset;
	if (componentSize <= 0 || stride <= 0 || accessor.count == 0 ||
		offset + static_cast<uint64_t>(stride) * (accessor.count - 1) + N * static_cast<uint64_t>(componentSize) >
				buffer.size()) {
		OWL_CORE_WARN("MeshLoader: glTF accessor {} overflows its buffer, ignored.", iAccessor)
		return {};
	}
	const auto start = static_cast<size_t>(offset);
	const auto count = static_cast<size_t>(accessor.count);
	std::vector<std::array<float, N>> values(count);
	for (size_t i = 0; i < count; ++i) {
		const uint8_t* element = &buffer[start + i * static_cast<size_t>(stride)];
		for (size_t c = 0; c < N; ++c) {
			const uint8_t* at = element + c * static_cast<size_t>(componentSize);
			float value = 0.f;
			switch (accessor.component_type) {
				case TG3_COMPONENT_TYPE_FLOAT:
					std::memcpy(&value, at, sizeof(float));
					break;
				case TG3_COMPONENT_TYPE_UNSIGNED_BYTE:
					value = static_cast<float>(*at) / (iNormalize ? 255.f : 1.f);
					break;
				case TG3_COMPONENT_TYPE_UNSIGNED_SHORT:
					{
						uint16_t raw = 0;
						std::memcpy(&raw, at, sizeof(uint16_t));
						value = static_cast<float>(raw) / (iNormalize ? 65535.f : 1.f);
						break;
					}
				default:
					OWL_CORE_WARN("MeshLoader: glTF accessor {} has an unsupported component type, ignored.", iAccessor)
					return {};
			}
			values[i][c] = value;
		}
	}
	return values;
}

// Bones in depth-first order from their roots, so that every parent comes before its children.
void orderBones(const std::vector<int32_t>& iJoints, const std::vector<int32_t>& iBoneParentJoint,
				std::vector<size_t>& oOrder) {
	std::vector<std::vector<size_t>> children(iJoints.size());
	std::vector<size_t> roots;
	for (size_t joint = 0; joint < iJoints.size(); ++joint) {
		if (iBoneParentJoint[joint] < 0)
			roots.push_back(joint);
		else
			children[static_cast<size_t>(iBoneParentJoint[joint])].push_back(joint);
	}
	std::vector<size_t> stack;
	for (const size_t root: std::views::reverse(roots)) stack.push_back(root);
	while (!stack.empty() && oOrder.size() <= iJoints.size()) {
		const size_t joint = stack.back();
		stack.pop_back();
		oOrder.push_back(joint);
		for (const size_t child: std::views::reverse(children[joint])) stack.push_back(child);
	}
}

}// namespace

auto importSkin(const tg3_model& iModel, const std::string& iName) -> SkinImport {
	SkinImport result;
	const auto nodes = items(iModel.nodes, iModel.nodes_count);
	const auto skins = items(iModel.skins, iModel.skins_count);
	result.nodeToBone.assign(nodes.size(), -1);
	if (skins.empty())
		return result;
	const auto& skin = skins.front();
	const auto skinJoints = items(skin.joints, skin.joints_count);
	std::vector<int32_t> joints;
	for (const int32_t joint: skinJoints) {
		if (joint < 0 || static_cast<size_t>(joint) >= nodes.size()) {
			OWL_CORE_WARN("MeshLoader: Skin of '{}' names an unknown node, skin ignored.", iName)
			return result;
		}
		joints.push_back(joint);
	}
	if (joints.empty() || joints.size() > animation::Skeleton::g_maxBones) {
		OWL_CORE_WARN("MeshLoader: Skin of '{}' has {} joints (1 to {} drawn), skin ignored.", iName, joints.size(),
					  animation::Skeleton::g_maxBones)
		return result;
	}
	const auto parents = parentsOf(iModel);
	std::vector<int32_t> nodeToJoint(nodes.size(), -1);
	for (size_t joint = 0; joint < joints.size(); ++joint)
		nodeToJoint[static_cast<size_t>(joints[joint])] = static_cast<int32_t>(joint);
	// The parent bone of a joint is its nearest ancestor that is a joint; the nodes in between are its anchor.
	std::vector<int32_t> parentJoint(joints.size(), -1);
	std::vector<int32_t> anchorNode(joints.size(), -1);
	for (size_t joint = 0; joint < joints.size(); ++joint) {
		int32_t node = parents[static_cast<size_t>(joints[joint])];
		anchorNode[joint] = node;
		for (size_t depth = 0; node >= 0 && depth <= nodes.size(); ++depth) {
			if (nodeToJoint[static_cast<size_t>(node)] >= 0) {
				parentJoint[joint] = nodeToJoint[static_cast<size_t>(node)];
				break;
			}
			node = parents[static_cast<size_t>(node)];
		}
	}
	std::vector<size_t> order;
	orderBones(joints, parentJoint, order);
	if (order.size() != joints.size()) {
		OWL_CORE_WARN("MeshLoader: Skin of '{}' is not a tree, skin ignored.", iName)
		return result;
	}
	const auto inverseBinds = readComponents<16>(iModel, skin.inverse_bind_matrices, false);
	// The other skins: the same joints in the same order with the same inverse binds share the skeleton.
	result.sameAsFirst.assign(skins.size(), false);
	result.sameAsFirst.front() = true;
	size_t different = 0;
	for (size_t other = 1; other < skins.size(); ++other) {
		const auto& candidate = skins[other];
		bool same = std::ranges::equal(items(candidate.joints, candidate.joints_count), skinJoints);
		if (same) {
			const auto binds = readComponents<16>(iModel, candidate.inverse_bind_matrices, false);
			same = binds.size() == inverseBinds.size();
			for (size_t joint = 0; same && joint < binds.size(); ++joint) {
				for (size_t value = 0; same && value < 16; ++value)
					same = std::abs(binds[joint][value] - inverseBinds[joint][value]) <= 1e-4f;
			}
		}
		result.sameAsFirst[other] = same;
		different += same ? 0 : 1;
	}
	if (different > 0)
		OWL_CORE_WARN("MeshLoader: '{}' has {} skins unlike the first one, only the first one is read.", iName,
					  different)
	result.jointToBone.resize(joints.size());
	for (size_t bone = 0; bone < order.size(); ++bone) result.jointToBone[order[bone]] = static_cast<uint16_t>(bone);
	std::vector<animation::Bone> bones;
	bones.reserve(order.size());
	for (const size_t joint: order) {
		const auto& node = nodes[static_cast<size_t>(joints[joint])];
		animation::Bone bone;
		bone.name = node.name.len == 0 ? std::format("bone_{}", joints[joint]) : std::string{text(node.name)};
		bone.rest = localTransform(node);
		if (parentJoint[joint] >= 0) {
			bone.parent = result.jointToBone[static_cast<size_t>(parentJoint[joint])];
			bone.anchor = math::identity<float, 4>();
		} else if (anchorNode[joint] >= 0) {
			bone.anchor = worldMatrix(iModel, parents, anchorNode[joint]);
		}
		if (joint < inverseBinds.size()) {
			std::array<double, 16> values{};
			std::ranges::copy(inverseBinds[joint], values.begin());
			bone.inverseBind = toMatrix(values);
		}
		result.nodeToBone[static_cast<size_t>(joints[joint])] = static_cast<int32_t>(bones.size());
		bones.push_back(std::move(bone));
	}
	result.skeleton = mkShared<const animation::Skeleton>(std::move(bones));
	return result;
}

auto readPrimitiveSkin(const tg3_model& iModel, const tg3_primitive& iPrimitive, const SkinImport& iSkin,
					   const size_t iVertexCount) -> std::vector<VertexSkin> {
	std::vector<VertexSkin> skin(iVertexCount);
	if (attribute(iPrimitive, "JOINTS_1") >= 0)
		OWL_CORE_WARN("MeshLoader: glTF attribute JOINTS_1 ignored, four joints per vertex at most.")
	const auto joints = readComponents<4>(iModel, attribute(iPrimitive, "JOINTS_0"), false);
	const auto weights = readComponents<4>(iModel, attribute(iPrimitive, "WEIGHTS_0"), true);
	const size_t count = std::min({iVertexCount, joints.size(), weights.size()});
	for (size_t vertex = 0; vertex < count; ++vertex) {
		float sum = 0.f;
		for (size_t slot = 0; slot < 4; ++slot) {
			const auto joint = static_cast<size_t>(joints[vertex][slot]);
			const float weight = std::max(weights[vertex][slot], 0.f);
			if (joint >= iSkin.jointToBone.size() || weight <= 0.f)
				continue;
			skin[vertex].joints[slot] = iSkin.jointToBone[joint];
			skin[vertex].weights[slot] = weight;
			sum += weight;
		}
		if (sum > 0.f)
			skin[vertex].weights = skin[vertex].weights * (1.f / sum);
	}
	return skin;
}

static void importChannel(const tg3_model& iModel, const SkinImport& iSkin, const tg3_animation& iAnimation,
						  const tg3_animation_channel& iChannel, animation::SkeletalClip& ioClip) {
	const int32_t targetNode = iChannel.target.node;
	if (targetNode < 0 || static_cast<size_t>(targetNode) >= iSkin.nodeToBone.size() || iChannel.sampler < 0 ||
		static_cast<size_t>(iChannel.sampler) >= iAnimation.samplers_count)
		return;
	const int32_t bone = iSkin.nodeToBone[static_cast<size_t>(targetNode)];
	if (bone < 0)
		return;
	const auto& sampler = iAnimation.samplers[static_cast<size_t>(iChannel.sampler)];
	const auto times = readComponents<1>(iModel, sampler.input, false);
	if (times.empty())
		return;
	const auto samplerInterpolation = text(sampler.interpolation);
	const bool cubic = samplerInterpolation == "CUBICSPLINE";
	const auto interpolation =
			samplerInterpolation == "STEP" ? animation::Interpolation::Step : animation::Interpolation::Linear;
	const auto targetPath = text(iChannel.target.path);
	const size_t stride = cubic ? 3 : 1;
	auto track = std::ranges::find(ioClip.tracks, static_cast<uint32_t>(bone), &animation::BoneTrack::bone);
	if (track == ioClip.tracks.end()) {
		ioClip.tracks.push_back({.bone = static_cast<uint32_t>(bone), .translation = {}, .rotation = {}, .scale = {}});
		track = std::prev(ioClip.tracks.end());
	}
	std::vector<float> keyTimes;
	keyTimes.reserve(times.size());
	for (const auto& time: times) keyTimes.push_back(time[0]);
	ioClip.duration = std::max(ioClip.duration, keyTimes.back());
	if (targetPath == "rotation") {
		const auto values = readComponents<4>(iModel, sampler.output, true);
		if (values.size() < keyTimes.size() * stride)
			return;
		track->rotation.times = keyTimes;
		track->rotation.interpolation = interpolation;
		for (size_t key = 0; key < keyTimes.size(); ++key) {
			const auto& v = values[key * stride + (cubic ? 1 : 0)];
			track->rotation.values.push_back(math::quat{v[3], v[0], v[1], v[2]}.normalized());
		}
	} else if (targetPath == "translation" || targetPath == "scale") {
		const auto values = readComponents<3>(iModel, sampler.output, false);
		if (values.size() < keyTimes.size() * stride)
			return;
		auto& vectorTrack = targetPath == "translation" ? track->translation : track->scale;
		vectorTrack.times = keyTimes;
		vectorTrack.interpolation = interpolation;
		for (size_t key = 0; key < keyTimes.size(); ++key) {
			const auto& v = values[key * stride + (cubic ? 1 : 0)];
			vectorTrack.values.emplace_back(v[0], v[1], v[2]);
		}
	}
}

auto importClips(const tg3_model& iModel, const SkinImport& iSkin, const std::string& iName)
		-> std::vector<animation::SkeletalClip> {
	std::vector<animation::SkeletalClip> clips;
	if (!iSkin.skeleton)
		return clips;
	const auto animations = items(iModel.animations, iModel.animations_count);
	for (size_t index = 0; index < animations.size(); ++index) {
		const auto& animation = animations[index];
		animation::SkeletalClip clip;
		clip.name = animation.name.len == 0 ? std::format("animation_{}", index) : std::string{text(animation.name)};
		for (const auto& channel: items(animation.channels, animation.channels_count))
			importChannel(iModel, iSkin, animation, channel, clip);
		if (clip.tracks.empty()) {
			OWL_CORE_WARN("MeshLoader: Animation '{}' of '{}' moves no bone, ignored.", clip.name, iName)
			continue;
		}
		clips.push_back(std::move(clip));
	}
	return clips;
}

auto importSockets(const tg3_model& iModel, const SkinImport& iSkin) -> std::vector<MeshSocket> {
	std::vector<MeshSocket> sockets;
	const auto nodes = items(iModel.nodes, iModel.nodes_count);
	const auto parents = parentsOf(iModel);
	for (size_t node = 0; node < nodes.size(); ++node) {
		const auto name = text(nodes[node].name);
		if (name.size() <= g_socketPrefix.size() ||
			!std::ranges::equal(name.substr(0, g_socketPrefix.size()), g_socketPrefix,
								[](const char iA, const char iB) -> bool {
									return std::tolower(static_cast<unsigned char>(iA)) == iB;
								}))
			continue;
		MeshSocket socket;
		socket.name = std::string{name.substr(g_socketPrefix.size())};
		math::mat4 offset = math::identity<float, 4>();
		auto current = static_cast<int32_t>(node);
		for (size_t depth = 0; current >= 0 && depth <= nodes.size(); ++depth) {
			if (const int32_t bone = iSkin.nodeToBone[static_cast<size_t>(current)]; bone >= 0 && iSkin.skeleton) {
				socket.bone = iSkin.skeleton->getBones()[static_cast<size_t>(bone)].name;
				break;
			}
			offset = localTransform(nodes[static_cast<size_t>(current)]).toMatrix() * offset;
			current = parents[static_cast<size_t>(current)];
		}
		socket.offset = offset;
		sockets.push_back(std::move(socket));
	}
	return sockets;
}

}// namespace owl::data::geometry::gltf
