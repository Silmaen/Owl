/**
 * @file UUID.cpp
 * @author Silmaen
 * @date 14/01/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/UUID.h"

#include <array>
#include <cstdint>
#include <random>

namespace owl::core {

namespace {
// One engine per thread: identifiers are drawn on the workers too. Seeded wide, so that two threads never share one.
auto threadEngine() -> std::mt19937_64& {
	thread_local std::mt19937_64 engine = []() -> std::mt19937_64 {
		std::random_device device;
		std::array<uint32_t, 8> words{};
		for (auto& word: words) word = device();
		std::seed_seq seed(words.begin(), words.end());
		return std::mt19937_64{seed};
	}();
	return engine;
}
}// namespace

UUID::UUID() : m_uuid{threadEngine()()} {}

}// namespace owl::core
