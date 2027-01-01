/**
 * @file RailsLedger.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/RailsLedger.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace owl::scene {

auto RailsResource::getAmountAt(const double iTime) const -> double {
	const double elapsed = std::max(iTime - epoch, 0.0);
	return std::clamp(amount + rate * elapsed, 0.0, std::max(capacity, 0.0));
}

auto RailsResource::getLimitTime() const -> std::optional<double> {
	double left = 0.0;
	if (rate < 0.0)
		left = amount;
	else if (rate > 0.0)
		left = capacity - amount;
	const double time = left > 0.0 ? epoch + left / std::abs(rate) : std::numeric_limits<double>::infinity();
	return std::isfinite(time) ? std::optional{time} : std::nullopt;
}

}// namespace owl::scene
