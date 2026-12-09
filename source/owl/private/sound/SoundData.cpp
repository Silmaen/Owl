/**
 * @file SoundData.cpp
 * @author Silmaen
 * @date 11/5/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "sound/SoundData.h"


namespace owl::sound {

SoundData::SoundData(const Specification& iSpec) : m_specification{iSpec} {}

SoundData::SoundData(Specification&& iSpec) : m_specification{std::move(iSpec)} {}

SoundData::~SoundData() = default;

}// namespace owl::sound
