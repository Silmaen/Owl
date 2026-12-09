/**
 * @file SequenceLibrary.h
 * @author Silmaen
 * @date 31/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "data/assets/AssetCache.h"
#include "data/sequence/Sequence.h"

namespace owl::data::sequence {

/**
 * @brief
 *  The `.owlseq` sequences of an engine context, each read once.
 */
class OWL_API SequenceLibrary final : public data::assets::AssetCache<Sequence> {};

}// namespace owl::data::sequence
