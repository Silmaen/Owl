/**
 * @file DataTableLibrary.h
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "data/assets/AssetCache.h"
#include "data/table/DataTable.h"

namespace owl::data::table {

/**
 * @brief
 *  The `.owltable` data tables of an engine context, each read once.
 */
class OWL_API DataTableLibrary final : public data::assets::AssetCache<DataTable> {};

}// namespace owl::data::table
