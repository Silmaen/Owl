/**
 * @file FrameBenchStats.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "FrameBenchStats.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <utility>

namespace owl::nest::runner {

auto percentile(const std::vector<double>& iSorted, const double iFraction) -> double {
	if (iSorted.empty())
		return 0.0;
	const double rank = std::clamp(iFraction, 0.0, 1.0) * static_cast<double>(iSorted.size() - 1);
	const auto low = static_cast<size_t>(std::floor(rank));
	const size_t high = std::min(low + 1, iSorted.size() - 1);
	const double weight = rank - static_cast<double>(low);
	return iSorted[low] + (iSorted[high] - iSorted[low]) * weight;
}

auto summarize(std::vector<double> iSamples) -> SeriesSummary {
	SeriesSummary summary;
	if (iSamples.empty())
		return summary;
	std::ranges::sort(iSamples);
	summary.count = iSamples.size();
	summary.median = percentile(iSamples, 0.5);
	summary.p95 = percentile(iSamples, 0.95);
	summary.p99 = percentile(iSamples, 0.99);
	summary.iqr = percentile(iSamples, 0.75) - percentile(iSamples, 0.25);
	summary.mean = std::accumulate(iSamples.begin(), iSamples.end(), 0.0) / static_cast<double>(iSamples.size());
	summary.min = iSamples.front();
	summary.max = iSamples.back();
	return summary;
}

auto rankCosts(const std::vector<CostEntry>& iEntries, const size_t iFrames, const size_t iLimit)
		-> std::vector<CostLine> {
	std::map<std::pair<std::string, std::string>, CostLine> sums;
	for (const auto& entry: iEntries) {
		auto& line = sums[{entry.name, entry.detail}];
		line.name = entry.name;
		line.detail = entry.detail;
		line.meanMs += entry.ms;
		line.meanDraws += entry.draws;
	}
	const auto frames = static_cast<double>(std::max<size_t>(iFrames, 1));
	std::vector<CostLine> lines;
	lines.reserve(sums.size());
	for (auto& [key, line]: sums) {
		line.meanMs /= frames;
		line.meanDraws /= frames;
		lines.push_back(std::move(line));
	}
	std::ranges::stable_sort(lines,
							 [](const CostLine& iA, const CostLine& iB) -> bool { return iA.meanMs > iB.meanMs; });
	if (lines.size() > iLimit)
		lines.resize(iLimit);
	return lines;
}

}// namespace owl::nest::runner
