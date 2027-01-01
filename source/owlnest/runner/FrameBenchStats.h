/**
 * @file FrameBenchStats.h
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace owl::nest::runner {

/**
 * @brief
 *  Order statistics of one per-frame series.
 */
struct SeriesSummary {
	/// Number of samples.
	size_t count{0};
	/// Median (p50).
	double median{0.0};
	/// 95th percentile.
	double p95{0.0};
	/// 99th percentile.
	double p99{0.0};
	/// Interquartile range (p75 - p25).
	double iqr{0.0};
	/// Arithmetic mean.
	double mean{0.0};
	/// Smallest sample.
	double min{0.0};
	/// Largest sample.
	double max{0.0};
};

/**
 * @brief
 *  Percentile of a sorted series, linear interpolation between the closest ranks.
 * @param[in] iSorted The samples, sorted in ascending order.
 * @param[in] iFraction The percentile as a fraction in [0, 1].
 * @return The percentile, 0 for an empty series.
 */
[[nodiscard]] auto percentile(const std::vector<double>& iSorted, double iFraction) -> double;

/**
 * @brief
 *  Summarise a series.
 * @param[in] iSamples The samples, in any order.
 * @return The order statistics, all zero for an empty series.
 */
[[nodiscard]] auto summarize(std::vector<double> iSamples) -> SeriesSummary;

/**
 * @brief
 *  One cost of one frame: a render pass, or a script callback.
 */
struct CostEntry {
	/// Name of the cost: the pass, or the script file of the callback.
	std::string name;
	/// Detail of the cost: empty for a pass, the callback name for a script.
	std::string detail;
	/// CPU time in milliseconds.
	double ms{0.0};
	/// Draw calls (zero for a callback).
	double draws{0.0};
};

/**
 * @brief
 *  A cost averaged over the measured frames.
 */
struct CostLine {
	/// Name of the cost, as in `CostEntry::name`.
	std::string name;
	/// Detail of the cost, as in `CostEntry::detail`.
	std::string detail;
	/// Mean CPU time per frame, in milliseconds.
	double meanMs{0.0};
	/// Mean draw calls per frame.
	double meanDraws{0.0};
};

/**
 * @brief
 *  Sum the costs by name and detail, average them over the frames and rank them by time.
 * @param[in] iEntries The costs of every frame, in any order; a cost absent from a frame counts as zero there.
 * @param[in] iFrames The number of measured frames the entries come from.
 * @param[in] iLimit The most lines returned.
 * @return The costliest lines first, ties in name order; empty for no entry.
 */
[[nodiscard]] auto rankCosts(const std::vector<CostEntry>& iEntries, size_t iFrames, size_t iLimit)
		-> std::vector<CostLine>;

}// namespace owl::nest::runner
