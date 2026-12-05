/**
 * @file Download.cpp
 * @author Silmaen
 * @date 05/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "Download.h"

#include <core/Core.h>
#include <core/Log.h>

#include <httplib.h>
#include <openssl/evp.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace owl::nest::packaging {

namespace {

constexpr std::string_view g_fileScheme = "file://";
constexpr time_t g_connectTimeout = 10;
constexpr time_t g_readTimeout = 60;

auto isHttp(const std::string_view iUrl) -> bool { return iUrl.starts_with("http://") || iUrl.starts_with("https://"); }

// Receives the bytes of a download, wherever they go.
using Sink = std::function<bool(const char*, size_t)>;

auto copyLocalFile(const std::string_view iUrl, const Sink& iSink, const DownloadProgress& iProgress)
		-> expected<void, DownloadError> {
	const std::filesystem::path source{std::string{iUrl.substr(g_fileScheme.size())}};
	std::ifstream in(source, std::ios::binary);
	std::error_code ec;
	const auto total = std::filesystem::file_size(source, ec);
	if (!in || ec) {
		OWL_CORE_WARN("Download: Cannot read '{}'.", source.string())
		return unexpected{DownloadError::Unreachable};
	}
	std::vector<char> buffer(size_t{1} << 16u);
	uint64_t received = 0;
	while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount() > 0) {
		const auto count = static_cast<size_t>(in.gcount());
		if (!iSink(buffer.data(), count)) {
			OWL_CORE_WARN("Download: Cannot keep the content of '{}'.", source.string())
			return unexpected{DownloadError::Write};
		}
		received += count;
		if (iProgress && !iProgress(received, total)) {
			OWL_CORE_WARN("Download: '{}' cancelled.", source.string())
			return unexpected{DownloadError::Cancelled};
		}
	}
	return {};
}

auto fetchHttp(const std::string_view iUrl, const Sink& iSink, const DownloadProgress& iProgress)
		-> expected<void, DownloadError> {
	const std::string url{iUrl};
	const auto schemeEnd = url.find("://");
	const auto pathStart = url.find('/', schemeEnd + 3);
	httplib::Client client{url.substr(0, pathStart)};
	client.set_follow_location(true);
	client.set_connection_timeout(g_connectTimeout);
	client.set_read_timeout(g_readTimeout);
	client.set_default_headers({{"User-Agent", getUserAgent()}});
	bool written = true;
	bool cancelled = false;
	const auto result = client.Get(
			pathStart == std::string::npos ? std::string{"/"} : url.substr(pathStart),
			[&iSink, &written](const char* iData, const size_t iLength) -> bool {
				written = iSink(iData, iLength);
				return written;
			},
			[&iProgress, &cancelled](const size_t iReceived, const size_t iTotal) -> bool {
				cancelled = iProgress && !iProgress(iReceived, iTotal);
				return !cancelled;
			});
	if (cancelled) {
		OWL_CORE_WARN("Download: '{}' cancelled.", url)
		return unexpected{DownloadError::Cancelled};
	}
	if (!written) {
		OWL_CORE_WARN("Download: Cannot keep the content of '{}'.", url)
		return unexpected{DownloadError::Write};
	}
	if (!result) {
		OWL_CORE_WARN("Download: Cannot reach '{}' ({}).", url, httplib::to_string(result.error()))
		return unexpected{DownloadError::Unreachable};
	}
	if (result->status != 200) {
		OWL_CORE_WARN("Download: '{}' answered HTTP {}.", url, result->status)
		return unexpected{DownloadError::Status};
	}
	return {};
}

auto fetch(const std::string_view iUrl, const Sink& iSink, const DownloadProgress& iProgress)
		-> expected<void, DownloadError> {
	if (iUrl.starts_with(g_fileScheme))
		return copyLocalFile(iUrl, iSink, iProgress);
	if (isHttp(iUrl))
		return fetchHttp(iUrl, iSink, iProgress);
	OWL_CORE_WARN("Download: '{}' is no http, https or file address.", iUrl)
	return unexpected{DownloadError::BadUrl};
}

}// namespace

auto getErrorMessage(const DownloadError iError) -> std::string_view {
	switch (iError) {
		case DownloadError::BadUrl:
			return "The address is not an http, https or file address";
		case DownloadError::Unreachable:
			return "The server could not be reached (offline?)";
		case DownloadError::Status:
			return "The server does not have this file";
		case DownloadError::Cancelled:
			return "The download was cancelled";
		case DownloadError::Write:
			return "The file could not be written";
	}
	return "Unknown error";
}

auto getUserAgent() -> std::string { return "OwlNest/" + getVersionString(); }

auto sha256OfFile(const std::filesystem::path& iFile) -> std::string {
	std::ifstream in(iFile, std::ios::binary);
	if (!in)
		return {};
	auto* context = EVP_MD_CTX_new();
	EVP_DigestInit_ex(context, EVP_sha256(), nullptr);
	std::vector<char> buffer(size_t{1} << 16u);
	while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount() > 0)
		EVP_DigestUpdate(context, buffer.data(), static_cast<size_t>(in.gcount()));
	std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
	unsigned int length = 0;
	EVP_DigestFinal_ex(context, digest.data(), &length);
	EVP_MD_CTX_free(context);
	std::string hex;
	for (unsigned int i = 0; i < length; ++i) hex += std::format("{:02x}", digest[i]);
	return hex;
}

auto resolveUrl(const std::string_view iBase, const std::string_view iReference) -> std::string {
	if (iReference.find("://") != std::string_view::npos)
		return std::string{iReference};
	const auto schemeEnd = iBase.find("://");
	const auto hostStart = schemeEnd == std::string_view::npos ? 0 : schemeEnd + 3;
	if (iReference.starts_with('/')) {
		const auto pathStart = iBase.find('/', hostStart);
		return std::format("{}{}", iBase.substr(0, pathStart), iReference);
	}
	const auto lastSlash = iBase.rfind('/');
	if (lastSlash == std::string_view::npos || lastSlash < hostStart)
		return std::format("{}/{}", iBase, iReference);
	return std::format("{}{}", iBase.substr(0, lastSlash + 1), iReference);
}

auto downloadToFile(const std::string_view iUrl, const std::filesystem::path& iFile, const DownloadProgress& iProgress)
		-> expected<void, DownloadError> {
	std::error_code ec;
	if (iFile.has_parent_path())
		std::filesystem::create_directories(iFile.parent_path(), ec);
	auto partial = iFile;
	partial += ".part";
	expected<void, DownloadError> result;
	{
		std::ofstream out(partial, std::ios::binary);
		if (!out) {
			OWL_CORE_WARN("Download: Cannot write '{}'.", partial.string())
			return unexpected{DownloadError::Write};
		}
		result = fetch(
				iUrl,
				[&out](const char* iData, const size_t iLength) -> bool {
					out.write(iData, static_cast<std::streamsize>(iLength));
					return out.good();
				},
				iProgress);
	}
	if (!result) {
		std::filesystem::remove(partial, ec);
		return result;
	}
	std::filesystem::rename(partial, iFile, ec);
	if (ec) {
		OWL_CORE_WARN("Download: Cannot move '{}' to '{}' ({}).", partial.string(), iFile.string(), ec.message())
		std::filesystem::remove(partial, ec);
		return unexpected{DownloadError::Write};
	}
	return {};
}

auto downloadToString(const std::string_view iUrl, const uint64_t iMaxSize, const DownloadProgress& iProgress)
		-> expected<std::string, DownloadError> {
	std::string content;
	const auto result = fetch(
			iUrl,
			[&content, iMaxSize](const char* iData, const size_t iLength) -> bool {
				if (content.size() + iLength > iMaxSize)
					return false;
				content.append(iData, iLength);
				return true;
			},
			iProgress);
	if (!result)
		return unexpected{result.error()};
	return content;
}

}// namespace owl::nest::packaging
