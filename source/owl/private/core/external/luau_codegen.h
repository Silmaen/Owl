/**
 * @file luau_codegen.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Macros.h"

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Weverything")
OWL_DIAG_DISABLE_GCC("-Wshadow")
OWL_DIAG_DISABLE_GCC("-Wuseless-cast")
OWL_DIAG_DISABLE_GCC("-Wconversion")
OWL_DIAG_DISABLE_GCC("-Wsign-conversion")
OWL_DIAG_DISABLE_GCC("-Wpedantic")
OWL_DIAG_DISABLE_GCC("-Wold-style-cast")
#include <Luau/CodeGen.h>
OWL_DIAG_POP
