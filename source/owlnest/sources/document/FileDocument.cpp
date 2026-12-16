/**
 * @file FileDocument.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "FileDocument.h"

#include "core/Log.h"

#include <platform/AtomicFile.h>

namespace owl::nest {

FileDocument::~FileDocument() = default;

auto FileDocument::save() -> bool {
	if (m_path.empty())
		return false;
	return saveAs(m_path);
}

auto FileDocument::saveAs(const std::filesystem::path& iPath) -> bool {
	beforeSave();
	const auto content = fileContent();
	if (!content)
		return false;
	if (const auto written = platform::writeFileAtomic(iPath, *content); !written) {
		OWL_CORE_ERROR("{}: Cannot write '{}': {}.", title(), iPath.string(), platform::describe(written.error()))
		return false;
	}
	m_path = iPath;
	onSaved(iPath);
	return true;
}

}// namespace owl::nest
