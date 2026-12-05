/**
 * @file SampleCatalog_test.cpp
 * @author Silmaen
 * @date 05/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "SampleCatalog.h"
#include "packaging/Download.h"
#include "packaging/TarGz.h"

#include <core/Core.h>
#include <httplib.h>

#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

using namespace owl;
using namespace owl::nest;

namespace {

auto makeSample(const std::string& iId) -> SampleEntry {
	SampleEntry sample;
	sample.id = iId;
	return sample;
}

auto fileUrl(const std::filesystem::path& iFile) -> std::string { return "file://" + iFile.generic_string(); }

auto readAll(const std::filesystem::path& iFile) -> std::string {
	const std::ifstream in(iFile, std::ios::binary);
	std::stringstream content;
	content << in.rdbuf();
	return content.str();
}

constexpr auto g_catalog = R"({
  "schema": 1,
  "engineVersion": "0.8.0",
  "hash": "abcdef1",
  "date": "2026-12-05T02:00:00",
  "futureKey": {"ignored": true},
  "samples": [
    {
      "id": "breakout",
      "name": "Breakout",
      "description": "Five levels on one screen.",
      "level": "Beginner",
      "thumbnail": "images/breakout/breakout_title.png",
      "screenshots": ["images/breakout/breakout.png", "https://cdn.example/shot.png"],
      "source": {"file": "OwlSample-breakout-0.8.0-abcdef1-source.tar.gz",
                 "url": "abcdef1/OwlSample-breakout-0.8.0-abcdef1-source.tar.gz", "size": 12,
                 "sha256": "0000000000000000000000000000000000000000000000000000000000000001"},
      "platforms": {
        "web": {"file": "OwlSample-breakout-0.8.0-abcdef1-web.tar.gz", "size": 34,
                "url": "/samples/0.8.0/abcdef1/OwlSample-breakout-0.8.0-abcdef1-web.tar.gz",
                "sha256": "0000000000000000000000000000000000000000000000000000000000000002"},
        "linux-x64": {"file": "no-checksum.tar.gz", "size": 10}
      }
    },
    {"name": "No identifier"},
    {"id": "../escape"},
    {"id": "sokoban", "engineVersion": "0.7.2"}
  ]
})";

constexpr auto g_catalogUrl = "https://owl.example/samples/0.8.0/catalog.json";

class SampleFileFixture : public ::testing::Test {
protected:
	void SetUp() override {
		m_root = std::filesystem::temp_directory_path() / "owl_sample_catalog";
		std::filesystem::remove_all(m_root);
		std::filesystem::create_directories(m_root / "server");
		std::filesystem::create_directories(m_root / "user");
	}

	void TearDown() override { std::filesystem::remove_all(m_root); }

	// A file of the fake server and its catalog entry.
	[[nodiscard]] auto serve(const std::string& iName, const std::string& iContent) const -> SampleFile {
		const auto file = m_root / "server" / iName;
		std::ofstream{file, std::ios::binary} << iContent;
		return {.file = iName, .url = fileUrl(file), .size = iContent.size(), .sha256 = packaging::sha256OfFile(file)};
	}

	// The source archive of a sample, written as the CI writes it: the project under a folder of its id.
	[[nodiscard]] auto serveSources(const std::string& iId, const bool iWithProject = true) const -> SampleFile {
		const auto project = m_root / "build" / iId;
		std::filesystem::create_directories(project / "scenes");
		if (iWithProject)
			std::ofstream{project / "owl_project.yml"} << "OwlProject:\n  name: Breakout\n";
		std::ofstream{project / "scenes" / "title.owl"} << "Scene: Title\n";
		const auto archive = m_root / "server" / std::format("OwlSample-{}-source.tar.gz", iId);
		EXPECT_TRUE(packaging::writeTarGz(project, archive));
		return {.file = archive.filename().string(),
				.url = fileUrl(archive),
				.size = std::filesystem::file_size(archive),
				.sha256 = packaging::sha256OfFile(archive)};
	}

	std::filesystem::path m_root;
};

}// namespace

TEST(Download, ResolvesAddressesAgainstTheCatalog) {
	EXPECT_EQ(packaging::resolveUrl(g_catalogUrl, "images/a.png"), "https://owl.example/samples/0.8.0/images/a.png");
	EXPECT_EQ(packaging::resolveUrl(g_catalogUrl, "/runners/x.tar.gz"), "https://owl.example/runners/x.tar.gz");
	EXPECT_EQ(packaging::resolveUrl(g_catalogUrl, "https://cdn.example/b.png"), "https://cdn.example/b.png");
	EXPECT_EQ(packaging::resolveUrl("https://owl.example", "c.png"), "https://owl.example/c.png");
	EXPECT_EQ(packaging::resolveUrl("file:///srv/mirror/catalog.json", "d.png"), "file:///srv/mirror/d.png");
}

TEST(Download, AnOwlNestUserAgentNamesTheEngineVersion) {
	EXPECT_EQ(packaging::getUserAgent(), "OwlNest/" + getVersionString());
}

TEST(Download, AnUnknownSchemeIsRefused) {
	const auto content = packaging::downloadToString("ftp://owl.example/catalog.json", 1024, {});
	ASSERT_FALSE(content.has_value());
	EXPECT_EQ(content.error(), packaging::DownloadError::BadUrl);
	EXPECT_FALSE(packaging::getErrorMessage(content.error()).empty());
}

TEST(SampleCatalog, TheCatalogOfAVersionHasItsOwnFolder) {
	EXPECT_EQ(getSampleCatalogUrl("https://owl.example//", "0.8.0"), "https://owl.example/samples/0.8.0/catalog.json");
}

TEST(SampleCatalog, ReadsTheSamplesAndResolvesTheirAddresses) {
	const auto catalog = parseSampleCatalog(g_catalog, g_catalogUrl);
	ASSERT_TRUE(catalog.has_value());
	EXPECT_EQ(catalog->schema, 1u);
	EXPECT_EQ(catalog->engineVersion, "0.8.0");
	EXPECT_EQ(catalog->hash, "abcdef1");
	ASSERT_EQ(catalog->samples.size(), 2u);
	const auto& breakout = catalog->samples[0];
	EXPECT_EQ(breakout.id, "breakout");
	EXPECT_EQ(breakout.name, "Breakout");
	EXPECT_EQ(breakout.level, "Beginner");
	EXPECT_EQ(breakout.engineVersion, "0.8.0");
	EXPECT_EQ(breakout.thumbnail, "https://owl.example/samples/0.8.0/images/breakout/breakout_title.png");
	ASSERT_EQ(breakout.screenshots.size(), 2u);
	EXPECT_EQ(breakout.screenshots[1], "https://cdn.example/shot.png");
	ASSERT_TRUE(breakout.source.has_value());
	EXPECT_EQ(breakout.source->url,
			  "https://owl.example/samples/0.8.0/abcdef1/OwlSample-breakout-0.8.0-abcdef1-source.tar.gz");
	EXPECT_EQ(breakout.source->size, 12u);
	ASSERT_EQ(breakout.platforms.size(), 1u);
	EXPECT_EQ(breakout.platforms.at("web").url,
			  "https://owl.example/samples/0.8.0/abcdef1/OwlSample-breakout-0.8.0-abcdef1-web.tar.gz");
	const auto& sokoban = catalog->samples[1];
	EXPECT_EQ(sokoban.name, "sokoban");
	EXPECT_EQ(sokoban.engineVersion, "0.7.2");
	EXPECT_FALSE(sokoban.source.has_value());
}

TEST(SampleCatalog, RefusesWhatItCannotRead) {
	EXPECT_EQ(parseSampleCatalog("not json", g_catalogUrl).error(), SampleCatalogError::Parse);
	EXPECT_EQ(parseSampleCatalog("[]", g_catalogUrl).error(), SampleCatalogError::Parse);
	EXPECT_EQ(parseSampleCatalog(R"({"samples": []})", g_catalogUrl).error(), SampleCatalogError::Parse);
	EXPECT_EQ(parseSampleCatalog(R"({"schema": 1})", g_catalogUrl).error(), SampleCatalogError::Parse);
	EXPECT_EQ(parseSampleCatalog(R"({"schema": 2, "samples": []})", g_catalogUrl).error(),
			  SampleCatalogError::NewerSchema);
	EXPECT_FALSE(getErrorMessage(SampleCatalogError::NewerSchema).empty());
}

TEST(SampleCatalog, SourcesOpenInTheirReleaseLineOnly) {
	EXPECT_TRUE(isSourceCompatible("0.8.0", "0.8.0"));
	EXPECT_TRUE(isSourceCompatible("0.8.0", "0.8.3"));
	EXPECT_FALSE(isSourceCompatible("0.8.4", "0.8.3"));
	EXPECT_FALSE(isSourceCompatible("0.7.0", "0.8.0"));
	EXPECT_TRUE(isSourceCompatible("1.0.0", "1.4.2"));
	EXPECT_FALSE(isSourceCompatible("1.5.0", "1.4.2"));
	EXPECT_FALSE(isSourceCompatible("1.0.0", "2.0.0"));
	EXPECT_FALSE(isSourceCompatible("0.8", "0.8.0"));
	EXPECT_FALSE(isSourceCompatible("dev", "0.8.0"));
}

TEST(SampleCatalog, TargetsHaveNamesForPeople) {
	EXPECT_EQ(getSampleTargetLabel("android-arm64"), "Android");
	EXPECT_EQ(getSampleTargetLabel("windows-x64"), "Windows x64");
	EXPECT_EQ(getSampleTargetLabel("riscv"), "riscv");
}

TEST_F(SampleFileFixture, ADownloadedFileIsChecked) {
	const auto file = serve("game.tar.gz", "THE GAME");
	const auto destination = m_root / "user" / "game.tar.gz";
	uint64_t received = 0;
	const auto downloaded =
			downloadSampleFile(file, destination, [&received](const uint64_t iReceived, uint64_t) -> bool {
				received = iReceived;
				return true;
			});
	ASSERT_TRUE(downloaded.has_value());
	EXPECT_EQ(readAll(destination), "THE GAME");
	EXPECT_EQ(received, file.size);
}

TEST_F(SampleFileFixture, AFileThatDiffersIsNotKept) {
	auto file = serve("game.tar.gz", "THE GAME");
	file.sha256 = std::string(64, 'a');
	const auto destination = m_root / "user" / "game.tar.gz";
	const auto downloaded = downloadSampleFile(file, destination, {});
	ASSERT_FALSE(downloaded.has_value());
	EXPECT_EQ(downloaded.error(), SampleCatalogError::Mismatch);
	EXPECT_FALSE(exists(destination));
	EXPECT_FALSE(exists(m_root / "user" / "game.tar.gz.part"));
}

TEST_F(SampleFileFixture, AMissingFileReadsAsOffline) {
	const SampleFile file{.file = "gone.zip",
						  .url = fileUrl(m_root / "server" / "gone.zip"),
						  .size = 1,
						  .sha256 = std::string(64, 'a')};
	const auto downloaded = downloadSampleFile(file, m_root / "user" / "gone.zip", {});
	ASSERT_FALSE(downloaded.has_value());
	EXPECT_EQ(downloaded.error(), SampleCatalogError::Offline);
}

TEST_F(SampleFileFixture, ACancelledDownloadLeavesNothingBehind) {
	const auto file = serve("game.tar.gz", "THE GAME");
	const auto destination = m_root / "user" / "game.tar.gz";
	const auto downloaded = downloadSampleFile(file, destination, [](uint64_t, uint64_t) -> bool { return false; });
	ASSERT_FALSE(downloaded.has_value());
	EXPECT_EQ(downloaded.error(), SampleCatalogError::Cancelled);
	EXPECT_FALSE(exists(destination));
	EXPECT_FALSE(exists(m_root / "user" / "game.tar.gz.part"));
}

TEST_F(SampleFileFixture, TheSourcesBecomeAProject) {
	auto sample = makeSample("breakout");
	sample.source = serveSources("breakout");
	const auto project = m_root / "user" / "MyBreakout";
	const auto installed = installSampleSource(sample, project, {});
	ASSERT_TRUE(installed.has_value());
	EXPECT_EQ(*installed, project);
	EXPECT_TRUE(exists(project / "owl_project.yml"));
	EXPECT_TRUE(exists(project / "scenes" / "title.owl"));
	EXPECT_FALSE(exists(m_root / "user" / ".MyBreakout.download"));
}

TEST_F(SampleFileFixture, TheSourcesNeverOverwriteAProject) {
	auto sample = makeSample("breakout");
	sample.source = serveSources("breakout");
	const auto project = m_root / "user" / "Taken";
	std::filesystem::create_directories(project);
	std::ofstream{project / "mine.txt"} << "keep";
	const auto installed = installSampleSource(sample, project, {});
	ASSERT_FALSE(installed.has_value());
	EXPECT_EQ(installed.error(), SampleCatalogError::Destination);
	EXPECT_EQ(readAll(project / "mine.txt"), "keep");
}

TEST_F(SampleFileFixture, AnArchiveWithoutAProjectIsRefused) {
	auto sample = makeSample("broken");
	sample.source = serveSources("broken", false);
	const auto project = m_root / "user" / "Broken";
	const auto installed = installSampleSource(sample, project, {});
	ASSERT_FALSE(installed.has_value());
	EXPECT_EQ(installed.error(), SampleCatalogError::Extract);
	EXPECT_FALSE(exists(project));
	EXPECT_FALSE(exists(m_root / "user" / ".Broken.download"));
}

TEST_F(SampleFileFixture, ASampleWithoutSourcesHasNothingToUnpack) {
	const auto installed = installSampleSource(makeSample("none"), m_root / "user" / "None", {});
	ASSERT_FALSE(installed.has_value());
	EXPECT_EQ(installed.error(), SampleCatalogError::Missing);
}

TEST(SampleCatalogServer, TheCatalogIsAskedAsOwlNest) {
	httplib::Server server;
	std::string userAgent;
	std::string path;
	server.Get(R"(/samples/.*)", [&](const httplib::Request& iRequest, httplib::Response& oResponse) -> void {
		userAgent = iRequest.get_header_value("User-Agent");
		path = iRequest.path;
		oResponse.set_content(g_catalog, "application/json");
	});
	const int port = server.bind_to_any_port("127.0.0.1");
	ASSERT_GT(port, 0);
	std::thread thread([&server]() -> void { server.listen_after_bind(); });
	server.wait_until_ready();
	const auto base = std::format("http://127.0.0.1:{}", port);
	const auto catalog = fetchSampleCatalog(base, {});
	server.stop();
	thread.join();
	ASSERT_TRUE(catalog.has_value());
	EXPECT_EQ(userAgent, "OwlNest/" + getVersionString());
	EXPECT_EQ(path, std::format("/samples/{}/catalog.json", getVersionString()));
	ASSERT_FALSE(catalog->samples.empty());
	EXPECT_EQ(catalog->samples[0].thumbnail,
			  std::format("{}/samples/{}/images/breakout/breakout_title.png", base, getVersionString()));
}

TEST(SampleCatalogServer, AVersionWithoutCatalogIsUnavailable) {
	httplib::Server server;
	server.Get(R"(/.*)", [](const httplib::Request&, httplib::Response& oResponse) -> void { oResponse.status = 404; });
	const int port = server.bind_to_any_port("127.0.0.1");
	ASSERT_GT(port, 0);
	std::thread thread([&server]() -> void { server.listen_after_bind(); });
	server.wait_until_ready();
	const auto catalog = fetchSampleCatalog(std::format("http://127.0.0.1:{}", port), {});
	server.stop();
	thread.join();
	ASSERT_FALSE(catalog.has_value());
	EXPECT_EQ(catalog.error(), SampleCatalogError::Unavailable);
}

TEST(SampleCatalogServer, AnUnreachableServerReadsAsOffline) {
	const auto catalog = fetchSampleCatalog("http://127.0.0.1:1", {});
	ASSERT_FALSE(catalog.has_value());
	EXPECT_EQ(catalog.error(), SampleCatalogError::Offline);
}

TEST(SampleCatalogServer, AnAnswerTooLargeIsRefused) {
	const auto root = std::filesystem::temp_directory_path() / "owl_sample_catalog_large";
	std::filesystem::create_directories(root);
	std::ofstream{root / "big.json"} << std::string(2048, 'x');
	const auto content = packaging::downloadToString(fileUrl(root / "big.json"), 1024, {});
	std::filesystem::remove_all(root);
	ASSERT_FALSE(content.has_value());
	EXPECT_EQ(content.error(), packaging::DownloadError::Write);
}
