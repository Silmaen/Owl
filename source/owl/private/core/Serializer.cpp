/**
 * @file Serializer.cpp
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/Serializer.h"
#include "core/SerializerImpl.h"

namespace owl::core {

Serializer::Serializer() { mp_impl = mkShared<SerializerImpl>(); }

auto Serializer::getImpl() const -> const shared<SerializerImpl>& { return mp_impl; }

void Serializer::setEngineContext(app::EngineContext* iContext) const { mp_impl->engineContext = iContext; }

auto Serializer::getEngineContext() const -> app::EngineContext* { return mp_impl->engineContext; }

}// namespace owl::core
