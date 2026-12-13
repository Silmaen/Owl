/**
 * @file OutputFile.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "OutputFile.h"

#include <core/Log.h>
#include <core/UUID.h>

#include <format>
#include <ios>
#include <system_error>

namespace owl::nest::packaging {

OutputFile::OutputFile(const std::filesystem::path& iTarget)
	: m_target{iTarget},
	  m_temporary{iTarget.parent_path() /
				  std::format(".{}.{:016x}.part", iTarget.filename().string(), static_cast<uint64_t>(core::UUID{}))} {
	std::error_code ec;
	if (iTarget.has_parent_path())
		std::filesystem::create_directories(iTarget.parent_path(), ec);
	m_stream.open(m_temporary, std::ios::in | std::ios::out | std::ios::binary | std::ios::trunc);
	if (!m_stream)
		OWL_CORE_WARN("Packaging: Cannot create '{}'.", m_temporary.string())
}

OutputFile::~OutputFile() {
	if (m_committed)
		return;
	m_stream.close();
	std::error_code ec;
	std::filesystem::remove(m_temporary, ec);
}

auto OutputFile::write(const std::span<const uint8_t> iData) -> bool {
	m_stream.write(reinterpret_cast<const char*>(iData.data()), static_cast<std::streamsize>(iData.size()));
	m_size += iData.size();
	return m_stream.good();
}

auto OutputFile::writeAt(const uint64_t iOffset, const std::span<const uint8_t> iData) -> bool {
	m_stream.seekp(static_cast<std::streamoff>(iOffset));
	m_stream.write(reinterpret_cast<const char*>(iData.data()), static_cast<std::streamsize>(iData.size()));
	m_stream.seekp(static_cast<std::streamoff>(m_size));
	return m_stream.good();
}

auto OutputFile::flush() -> bool {
	m_stream.flush();
	return m_stream.good();
}

auto OutputFile::commit() -> bool {
	m_stream.close();
	if (m_stream.fail()) {
		OWL_CORE_WARN("Packaging: Cannot write '{}'.", m_temporary.string())
		return false;
	}
	std::error_code ec;
	std::filesystem::rename(m_temporary, m_target, ec);
	if (ec) {
		OWL_CORE_WARN("Packaging: Cannot replace '{}': {}.", m_target.string(), ec.message())
		return false;
	}
	m_committed = true;
	return true;
}

}// namespace owl::nest::packaging
