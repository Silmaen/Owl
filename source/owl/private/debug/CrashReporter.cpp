/**
 * @file CrashReporter.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "CrashReporterState.h"
#include "debug/CrashReporter.h"

#include <core/Log.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <tuple>

namespace owl::debug {

namespace {

constexpr size_t g_maxHeader = 4096;
constexpr const char* g_reportFile = "report.txt";
constexpr const char* g_logCopy = "Owl.log";
constexpr const char* g_acknowledged = "acknowledged";
#ifndef OWL_PLATFORM_WEB
constexpr size_t g_keptReports = 20;
#endif
constexpr size_t g_issueBodyLimit = 5000;

// The report root, the log file and the header, prepared outside a crash; the header is double buffered.
std::array<char, detail::g_maxPath> g_root{};
std::array<char, detail::g_maxPath> g_log{};
std::array<char, detail::g_maxPath> g_folder{};
std::array<std::array<char, g_maxHeader>, 2> g_header{};
std::array<size_t, 2> g_headerLength{};
std::atomic<size_t> g_headerIndex{0};
std::atomic<bool> g_installed{false};
std::atomic_flag g_crashed = ATOMIC_FLAG_INIT;
std::terminate_handler g_previousTerminate = nullptr;

std::mutex g_detailsMutex;
std::map<std::string, std::string, std::less<>> g_details;

// The files the report being written goes to.
detail::FileHandle g_reportOut = detail::g_noFile;
detail::FileHandle g_logOut = detail::g_noFile;

// The browser has no crash handler: the reporter is installed on the other platforms only.
#ifndef OWL_PLATFORM_WEB
auto copyPath(const std::filesystem::path& iPath, std::array<char, detail::g_maxPath>& oBuffer) -> bool {
	const auto text = iPath.empty() ? std::string{} : iPath.string();
	if (text.size() >= oBuffer.size())
		return false;
	std::ranges::copy(text, oBuffer.begin());
	oBuffer[text.size()] = '\0';
	return true;
}
#endif

auto length(const char* iText) -> size_t {
	size_t count = 0;
	while (iText != nullptr && iText[count] != '\0') ++count;
	return count;
}

auto append(std::array<char, detail::g_maxPath>& ioBuffer, size_t iAt, const char* iText) -> size_t {
	for (size_t i = 0; iText[i] != '\0' && iAt + 1 < ioBuffer.size(); ++i) ioBuffer[iAt++] = iText[i];
	ioBuffer[iAt] = '\0';
	return iAt;
}

auto digits(uint64_t iValue, std::array<char, 24>& oText) -> const char* {
	size_t at = oText.size() - 1;
	oText[at] = '\0';
	do {
		oText[--at] = static_cast<char>('0' + iValue % 10);
		iValue /= 10;
	} while (iValue != 0 && at > 0);
	return oText.data() + at;
}

void composeHeader() {
	std::string text = "Owl crash report\n";
	{
		const std::scoped_lock<std::mutex> lock{g_detailsMutex};
		for (const auto& [key, value]: g_details) text += std::format("{}: {}\n", key, value);
	}
	const size_t next = 1 - g_headerIndex.load(std::memory_order_acquire);
	const size_t size = std::min(text.size(), g_maxHeader);
	std::copy_n(text.begin(), size, g_header[next].begin());
	g_headerLength[next] = size;
	g_headerIndex.store(next, std::memory_order_release);
}

#ifndef OWL_PLATFORM_WEB
[[noreturn]] void onTerminate() {
	std::string reason = "uncaught exception";
	if (const auto current = std::current_exception(); current) {
		try {
			std::rethrow_exception(current);
		} catch (const std::exception& error) {
			reason = std::format("uncaught exception: {}", error.what());
		} catch (...) { reason = "uncaught exception of an unknown type"; }
	} else {
		reason = "std::terminate without an exception";
	}
	if (detail::claimCrash())
		std::ignore = detail::writeReport(reason.c_str(), nullptr);
	if (g_previousTerminate != nullptr)
		g_previousTerminate();
	std::abort();
}
#endif

auto readText(const std::filesystem::path& iFile) -> std::string {
	std::ifstream stream{iFile, std::ios::binary};
	return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

auto fieldOf(const std::string& iText, const std::string_view iKey) -> std::string {
	const auto prefix = std::format("{}: ", iKey);
	size_t at = 0;
	while (at < iText.size()) {
		const auto end = std::min(iText.find('\n', at), iText.size());
		std::string_view line{iText.data() + at, end - at};
		// A report written in text mode on Windows ends its lines with CRLF.
		if (line.ends_with('\r'))
			line.remove_suffix(1);
		if (line.starts_with(prefix))
			return std::string{line.substr(prefix.size())};
		at = end + 1;
	}
	return {};
}

auto timeOfFolder(const std::filesystem::path& iFolder) -> int64_t {
	const auto name = iFolder.filename().string();
	int64_t time = 0;
	std::from_chars(name.data(), name.data() + name.size(), time);
	return time;
}

auto encodeQuery(const std::string_view iText) -> std::string {
	std::string out;
	out.reserve(iText.size() * 3);
	for (const char c: iText) {
		if (const auto u = static_cast<unsigned char>(c);
			std::isalnum(u) != 0 || c == '-' || c == '_' || c == '.' || c == '~')
			out += c;
		else
			out += std::format("%{:02X}", u);
	}
	return out;
}

}// namespace

namespace detail {

auto claimCrash() -> bool { return !g_crashed.test_and_set(); }

auto lastFolder() -> const char* { return g_folder.data(); }

void put(const char* iText) {
	const size_t size = length(iText);
	if (g_reportOut != g_noFile)
		writeFile(g_reportOut, iText, size);
	if (g_logOut != g_noFile)
		writeFile(g_logOut, iText, size);
}

void putNumber(const uint64_t iValue, const uint32_t iBase) {
	std::array<char, 24> text{};
	size_t at = text.size() - 1;
	text[at] = '\0';
	uint64_t rest = iValue;
	do {
		text[--at] = "0123456789abcdef"[rest % iBase];
		rest /= iBase;
	} while (rest != 0 && at > 2);
	if (iBase == 16) {
		text[--at] = 'x';
		text[--at] = '0';
	}
	put(text.data() + at);
}

void putFrame(const int iIndex, const uintptr_t iAddress) {
	put("  #");
	putNumber(static_cast<uint64_t>(iIndex), 10);
	put(" ");
	uintptr_t base = 0;
	const char* symbol = nullptr;
	if (const char* module = describeAddress(iAddress, base, symbol); module != nullptr) {
		putNumber(iAddress - base, 16);
		put(" ");
		put(module);
		if (symbol != nullptr) {
			put(" (");
			put(symbol);
			put(")");
		}
	} else {
		putNumber(iAddress, 16);
	}
	put("\n");
}

auto writeReport(const char* iReason, const void* iContext) -> bool {
	if (!g_installed.load() || g_root[0] == '\0')
		return false;
	std::array<char, 24> number{};
	size_t at = append(g_folder, 0, g_root.data());
	at = append(g_folder, at, "/");
	at = append(g_folder, at, digits(static_cast<uint64_t>(currentTime()), number));
	at = append(g_folder, at, "-");
	append(g_folder, at, digits(currentProcess(), number));
	if (!makeFolder(g_root.data()) || !makeFolder(g_folder.data()))
		return false;
	std::array<char, g_maxPath> file{};
	const size_t inFolder = append(file, append(file, 0, g_folder.data()), "/");
	append(file, inFolder, g_reportFile);
	g_reportOut = openWrite(file.data());
	if (g_reportOut == g_noFile)
		return false;
	const size_t index = g_headerIndex.load(std::memory_order_acquire);
	writeFile(g_reportOut, g_header[index].data(), g_headerLength[index]);
	if (g_log[0] != '\0')
		g_logOut = openAppend(g_log.data());
	put("reason: ");
	put(iReason);
	put("\nstack:\n");
	writeStack(iContext);
	closeFile(g_reportOut);
	g_reportOut = g_noFile;
	if (g_logOut != g_noFile) {
		closeFile(g_logOut);
		g_logOut = g_noFile;
		const FileHandle source = openRead(g_log.data());
		append(file, inFolder, g_logCopy);
		const FileHandle copy = source == g_noFile ? g_noFile : openWrite(file.data());
		static std::array<char, 16384> buffer{};
		for (size_t count = 0; copy != g_noFile && (count = readFile(source, buffer.data(), buffer.size())) > 0;)
			writeFile(copy, buffer.data(), count);
		if (copy != g_noFile)
			closeFile(copy);
		if (source != g_noFile)
			closeFile(source);
	}
	return true;
}

}// namespace detail

void installCrashReporter(const std::filesystem::path& iReportRoot, const std::filesystem::path& iLogFile) {
#ifdef OWL_PLATFORM_WEB
	static_cast<void>(iReportRoot);
	static_cast<void>(iLogFile);
#else
	if (!copyPath(iReportRoot, g_root) || !copyPath(iLogFile, g_log)) {
		OWL_CORE_WARN("CrashReporter: Path too long, no crash report ({}).", iReportRoot.string())
		return;
	}
	std::error_code error;
	std::filesystem::create_directories(iReportRoot, error);
	{
		const std::scoped_lock<std::mutex> lock{g_detailsMutex};
		g_details.try_emplace("engine", getVersionFullString());
		g_details.try_emplace("system", detail::describeSystem());
	}
	composeHeader();
	pruneCrashReports(iReportRoot, g_keptReports);
	if (g_installed.exchange(true))
		return;
	detail::installHandlers();
	g_previousTerminate = std::set_terminate(onTerminate);
	OWL_CORE_DEBUG("CrashReporter: Reports go to '{}'.", iReportRoot.string())
#endif
}

void uninstallCrashReporter() {
	if (!g_installed.exchange(false))
		return;
	std::set_terminate(g_previousTerminate);
	g_previousTerminate = nullptr;
	detail::uninstallHandlers();
}

auto isCrashReporterInstalled() -> bool { return g_installed.load(); }

void setCrashDetail(const std::string_view iKey, const std::string_view iValue) {
	{
		const std::scoped_lock<std::mutex> lock{g_detailsMutex};
		if (iValue.empty()) {
			if (const auto found = g_details.find(iKey); found != g_details.end())
				g_details.erase(found);
		} else {
			std::string line{iValue};
			std::ranges::replace(line, '\n', ' ');
			g_details.insert_or_assign(std::string{iKey}, std::move(line));
		}
	}
	composeHeader();
}

auto writeCrashReport(const std::string_view iReason) -> std::filesystem::path {
	static std::mutex writing;
	const std::scoped_lock<std::mutex> lock{writing};
	const std::string reason{iReason};
	if (!detail::writeReport(reason.c_str(), nullptr)) {
		OWL_CORE_WARN("CrashReporter: No report written ({}).", reason)
		return {};
	}
	return std::filesystem::path{detail::lastFolder()};
}

auto pendingCrashReports(const std::filesystem::path& iReportRoot) -> std::vector<CrashReport> {
	std::vector<CrashReport> reports;
	std::error_code error;
	for (const auto& entry: std::filesystem::directory_iterator{iReportRoot, error}) {
		const auto& folder = entry.path();
		if (!entry.is_directory() || !exists(folder / g_reportFile) || exists(folder / g_acknowledged))
			continue;
		const auto text = readText(folder / g_reportFile);
		reports.push_back({.folder = folder,
						   .reason = fieldOf(text, "reason"),
						   .application = fieldOf(text, "application"),
						   .time = timeOfFolder(folder)});
	}
	std::ranges::sort(reports, [](const CrashReport& iA, const CrashReport& iB) -> bool {
		return iA.time != iB.time ? iA.time > iB.time : iA.folder > iB.folder;
	});
	return reports;
}

void acknowledgeCrashReport(const CrashReport& iReport) {
	const std::ofstream marker{iReport.folder / g_acknowledged};
	if (!marker)
		OWL_CORE_WARN("CrashReporter: Cannot mark '{}' as seen.", iReport.folder.string())
}

void pruneCrashReports(const std::filesystem::path& iReportRoot, const size_t iKept) {
	std::vector<std::filesystem::path> folders;
	std::error_code error;
	for (const auto& entry: std::filesystem::directory_iterator{iReportRoot, error})
		if (entry.is_directory() && exists(entry.path() / g_reportFile))
			folders.push_back(entry.path());
	if (folders.size() <= iKept)
		return;
	std::ranges::sort(folders, [](const std::filesystem::path& iA, const std::filesystem::path& iB) -> bool {
		return timeOfFolder(iA) > timeOfFolder(iB);
	});
	for (size_t i = iKept; i < folders.size(); ++i) std::filesystem::remove_all(folders[i], error);
}

auto crashIssueUrl(const CrashReport& iReport, const std::string_view iNewIssueUrl) -> std::string {
	auto report = readText(iReport.folder / g_reportFile);
	if (report.size() > g_issueBodyLimit)
		report = report.substr(0, report.rfind('\n', g_issueBodyLimit)) + "\n...";
	const auto title = std::format("Crash: {}", iReport.reason.empty() ? "unknown reason" : iReport.reason);
	const auto body = std::format("```\n{}\n```\n\nThe full report and the log are in `{}`: zip this folder and "
								  "attach it to this issue.\n",
								  report, iReport.folder.string());
	return std::format("{}?title={}&body={}", iNewIssueUrl, encodeQuery(title), encodeQuery(body));
}

}// namespace owl::debug
