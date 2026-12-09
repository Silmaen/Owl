/**
 * @file YamlEmitter_test.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/YamlEmitter.h>
#include <core/YamlNode.h>
#include <math/YamlSerializers.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <tuple>
#include <vector>

using namespace owl;
using namespace owl::core;

TEST(YamlEmitter, NothingWrittenGivesAnEmptyText) {
	const YamlEmitter out;
	EXPECT_TRUE(out.str().empty());
	EXPECT_FALSE(out.getRoot());
}

TEST(YamlEmitter, MapsAndSequencesReadBack) {
	YamlEmitter out;
	out << yaml::BeginMap;
	out << yaml::Key << "name" << yaml::Value << "hero";
	out << yaml::Key << "level" << yaml::Value << 7;
	out << yaml::Key << "items" << yaml::Value << yaml::BeginSeq << "sword" << "shield" << yaml::EndSeq;
	out << yaml::Key << "stats" << yaml::Value << yaml::Flow << yaml::BeginMap << yaml::Key << "hp" << yaml::Value << 12
		<< yaml::EndMap;
	out << yaml::Key << "dangling";
	out << yaml::EndMap;
	const YamlDocument document{out.str()};
	const auto root = document.getRoot();
	EXPECT_EQ(root["name"].as<std::string>(), "hero");
	EXPECT_EQ(root["level"].as<int>(), 7);
	ASSERT_EQ(root["items"].size(), 2U);
	EXPECT_EQ(root["items"][1].as<std::string>(), "shield");
	EXPECT_EQ(root["stats"]["hp"].as<int>(), 12);
	EXPECT_TRUE(root["dangling"].isNull());
	EXPECT_TRUE(out.getRoot().isSameAs(root));
	EXPECT_NE(out.str().find("{hp: 12}"), std::string::npos);
}

TEST(YamlEmitter, NumbersReadBackExactly) {
	YamlEmitter out;
	out << yaml::BeginSeq << 0.1f << 1.f / 3.f << 1e-30 << -0.f << std::numeric_limits<float>::infinity()
		<< -std::numeric_limits<double>::infinity() << std::numeric_limits<float>::quiet_NaN()
		<< std::numeric_limits<uint64_t>::max() << std::numeric_limits<int64_t>::min() << uint8_t{200} << true
		<< yaml::EndSeq;
	const YamlDocument document{out.str()};
	const auto root = document.getRoot();
	EXPECT_EQ(root[0].as<float>(), 0.1f);
	EXPECT_EQ(root[1].as<float>(), 1.f / 3.f);
	EXPECT_EQ(root[2].as<double>(), 1e-30);
	EXPECT_TRUE(std::signbit(root[3].as<float>()));
	EXPECT_EQ(root[4].as<float>(), std::numeric_limits<float>::infinity());
	EXPECT_EQ(root[5].as<double>(), -std::numeric_limits<double>::infinity());
	EXPECT_TRUE(std::isnan(root[6].as<float>()));
	EXPECT_EQ(root[7].as<uint64_t>(), std::numeric_limits<uint64_t>::max());
	EXPECT_EQ(root[8].as<int64_t>(), std::numeric_limits<int64_t>::min());
	EXPECT_EQ(root[9].as<uint8_t>(), 200U);
	EXPECT_TRUE(root[10].as<bool>());
}

TEST(YamlEmitter, StringsThatLookLikeOtherValuesStayStrings) {
	YamlEmitter out;
	out << yaml::BeginSeq << "" << "~" << "null" << "two\nlines" << " padded " << "a: b" << "- dash" << "#hash"
		<< "true" << yaml::DoubleQuoted << "quoted" << yaml::Literal << "line 1\nline 2\n"
		<< yaml::Null << yaml::EndSeq;
	const YamlDocument document{out.str()};
	const auto root = document.getRoot();
	EXPECT_EQ(root[0].as<std::string>(), "");
	EXPECT_FALSE(root[1].isNull());
	EXPECT_EQ(root[1].as<std::string>(), "~");
	EXPECT_FALSE(root[2].isNull());
	EXPECT_EQ(root[3].as<std::string>(), "two\nlines");
	EXPECT_EQ(root[4].as<std::string>(), " padded ");
	EXPECT_EQ(root[5].as<std::string>(), "a: b");
	EXPECT_EQ(root[6].as<std::string>(), "- dash");
	EXPECT_EQ(root[7].as<std::string>(), "#hash");
	EXPECT_EQ(root[8].as<std::string>(), "true");
	EXPECT_EQ(root[9].as<std::string>(), "quoted");
	EXPECT_EQ(root[10].as<std::string>(), "line 1\nline 2\n");
	EXPECT_TRUE(root[11].isNull());
}

TEST(YamlEmitter, VectorsAndContainers) {
	YamlEmitter out;
	out << yaml::BeginMap;
	out << yaml::Key << "position" << yaml::Value << math::vec3{1.f, 2.5f, -3.f};
	out << yaml::Key << "tags" << yaml::Value << std::vector<std::string>{"a", "b"};
	out << yaml::EndMap;
	const YamlDocument document{out.str()};
	const auto root = document.getRoot();
	EXPECT_EQ(root["position"].as<math::vec3>(), (math::vec3{1.f, 2.5f, -3.f}));
	EXPECT_EQ(root["tags"].as<std::vector<std::string>>(), (std::vector<std::string>{"a", "b"}));
	EXPECT_NE(out.str().find("[1, 2.5, -3]"), std::string::npos);
}

TEST(YamlEmitter, NodesAreCopiedWithoutText) {
	const YamlDocument source{"a: 1\nb: [x, y]\nc: {d: 'null'}\n"};
	YamlEmitter out;
	out << yaml::BeginMap << yaml::Key << "copy" << yaml::Value << source.getRoot() << yaml::Key << "scalar"
		<< yaml::Value << source.getRoot()["a"] << yaml::Key << "missing" << yaml::Value << source.getRoot()["zz"]
		<< yaml::EndMap;
	const auto root = out.getRoot();
	EXPECT_TRUE(root["copy"].isSameAs(source.getRoot()));
	EXPECT_EQ(root["scalar"].as<int>(), 1);
	EXPECT_TRUE(root["missing"].isNull());
	EXPECT_EQ(YamlDocument{out.str()}.getRoot()["copy"]["c"]["d"].as<std::string>(), "null");
}

TEST(YamlEmitter, BinaryRoundTrip) {
	const std::vector<std::byte> bytes{std::byte{0}, std::byte{0xFF}, std::byte{0x10}, std::byte{0x80}};
	for (size_t size = 0; size <= bytes.size(); ++size) {
		YamlEmitter out;
		out << yaml::BeginMap << yaml::Key << "data" << yaml::Value
			<< YamlBinary{.bytes = std::span{bytes.data(), size}} << yaml::EndMap;
		EXPECT_NE(out.str().find("!!binary"), std::string::npos);
		std::string decoded;
		ASSERT_TRUE(decodeBase64(YamlDocument{out.str()}.getRoot()["data"].as<std::string>(), decoded)) << size;
		ASSERT_EQ(decoded.size(), size);
		for (size_t i = 0; i < size; ++i) EXPECT_EQ(static_cast<std::byte>(decoded[i]), bytes[i]);
	}
	std::string decoded;
	EXPECT_FALSE(decodeBase64("not*base64", decoded));
	EXPECT_EQ(encodeBase64(std::as_bytes(std::span{"Man", 3})), "TWFu");
}

TEST(YamlEmitter, MisuseThrows) {
	YamlEmitter twoRoots;
	twoRoots << 1;
	EXPECT_THROW(twoRoots << 2, YamlError);
	YamlEmitter tooManyEnds;
	EXPECT_THROW(tooManyEnds << yaml::EndMap, YamlError);
	YamlEmitter mapKey;
	mapKey << yaml::BeginMap;
	EXPECT_THROW(mapKey << yaml::BeginSeq, YamlError);
}

TEST(YamlEmitter, HashingUsesTheBinaryValues) {
	const auto hashOf = [](const float iValue, const std::string& iText) -> uint64_t {
		YamlEmitter out;
		out.startHashing();
		out << yaml::BeginMap << yaml::Key << "v" << yaml::Value << iValue << yaml::Key << "t" << yaml::Value << iText
			<< yaml::EndMap;
		EXPECT_FALSE(out.getRoot());
		return out.getHash();
	};
	EXPECT_EQ(hashOf(1.f, "a"), hashOf(1.f, "a"));
	EXPECT_NE(hashOf(1.f, "a"), hashOf(1.f, "b"));
	EXPECT_NE(hashOf(0.1f, "a"), hashOf(std::nextafter(0.1f, 1.f), "a"));
	EXPECT_NE(hashOf(0.f, "a"), hashOf(-0.f, "a"));
}

TEST(YamlRef, EditsADocument) {
	YamlDocument document{"keep: 1\nlist: [1]\nmap: {a: 1}\n"};
	const auto root = document.getEditableRoot();
	root.getOrAdd("added").set("text");
	root.getOrAdd("number").set(2.5f);
	root.getOrAdd("flag").set(true);
	root["list"].append().set(uint64_t{2});
	root["map"].getOrAdd("b").set(-3);
	EXPECT_TRUE(root.remove("keep"));
	EXPECT_FALSE(root.remove("keep"));
	const auto pair = root.getOrAdd("pair");
	pair.setSequence();
	pair.append().set(1);
	pair.append().set(2);
	pair.setFlow();
	root.getOrAdd("copy").assign(root["map"]);
	root.getOrAdd("nothing").setNull();
	EXPECT_THROW(std::ignore = root["flag"].getOrAdd("x"), YamlError);
	EXPECT_THROW(std::ignore = root["flag"].append(), YamlError);
	EXPECT_THROW(std::ignore = YamlRef{}.getOrAdd("x"), YamlError);

	const YamlDocument reread{document.emit()};
	const auto out = reread.getRoot();
	EXPECT_FALSE(out["keep"]);
	EXPECT_EQ(out["added"].as<std::string>(), "text");
	EXPECT_EQ(out["number"].as<float>(), 2.5f);
	EXPECT_TRUE(out["flag"].as<bool>());
	EXPECT_EQ(out["list"].as<std::vector<int>>(), (std::vector<int>{1, 2}));
	EXPECT_EQ(out["map"]["b"].as<int>(), -3);
	EXPECT_EQ(out["copy"]["a"].as<int>(), 1);
	EXPECT_EQ(out["pair"].as<std::vector<int>>(), (std::vector<int>{1, 2}));
	EXPECT_TRUE(out["nothing"].isNull());
	EXPECT_NE(document.emit().find("[1, 2]"), std::string::npos);
	size_t count = 0;
	for (const auto child: root) count += child.isDefined() ? 1 : 0;
	EXPECT_EQ(count, root.children().size());
}

TEST(YamlRef, AssignAChildIntoItsParent) {
	YamlDocument document{"outer:\n  inner: {a: 1}\n"};
	const auto outer = document.getEditableRoot()["outer"];
	outer.assign(outer["inner"]);
	EXPECT_EQ(document.getRoot()["outer"]["a"].as<int>(), 1);
	EXPECT_FALSE(document.getRoot()["outer"]["inner"]);
}

TEST(YamlDocument, EmptyDocumentBecomesAMap) {
	YamlDocument document;
	EXPECT_TRUE(document.getRoot().isNull());
	document.getEditableRoot().getOrAdd("a").set(1);
	EXPECT_EQ(YamlDocument{document.emit()}.getRoot()["a"].as<int>(), 1);
	EXPECT_THROW((void) YamlDocument::fromFile("/nonexistent/owl.yml"), YamlError);
}

TEST(YamlNode, GetReadsOnlyPresentKeys) {
	const YamlDocument document{"a: 3\n"};
	int value = 9;
	get(document.getRoot(), "missing", value);
	EXPECT_EQ(value, 9);
	get(document.getRoot(), "a", value);
	EXPECT_EQ(value, 3);
}
