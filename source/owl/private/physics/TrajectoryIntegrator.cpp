/**
 * @file TrajectoryIntegrator.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "TrajectoryIntegrator.h"

#include "VectorPrecision.h"
#include "core/Log.h"
#include "core/task/Scheduler.h"
#include "core/task/Task.h"
#include "debug/Profiler.h"
#include "math/elementaryFunctions.h"
#include "math/orbitThrust.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/Orbit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <ranges>
#include <span>
#include <utility>

namespace owl::physics {

namespace {

constexpr size_t g_Stages = 7;
using Slopes = std::array<math::OrbitState, g_Stages>;
using Weights = std::array<double, g_Stages>;

// The Dormand-Prince pair: the times of the stages, their weights, and the weights of the error (order 5 minus 4).
constexpr Weights g_StageTimes{0.0, 1.0 / 5.0, 3.0 / 10.0, 4.0 / 5.0, 8.0 / 9.0, 1.0, 1.0};
constexpr std::array<Weights, g_Stages> g_StageWeights{{
		{},
		{1.0 / 5.0},
		{3.0 / 40.0, 9.0 / 40.0},
		{44.0 / 45.0, -56.0 / 15.0, 32.0 / 9.0},
		{19372.0 / 6561.0, -25360.0 / 2187.0, 64448.0 / 6561.0, -212.0 / 729.0},
		{9017.0 / 3168.0, -355.0 / 33.0, 46732.0 / 5247.0, 49.0 / 176.0, -5103.0 / 18656.0},
		{35.0 / 384.0, 0.0, 500.0 / 1113.0, 125.0 / 192.0, -2187.0 / 6784.0, 11.0 / 84.0},
}};
constexpr Weights g_ErrorWeights{71.0 / 57600.0,      0.0,          -71.0 / 16695.0, 71.0 / 1920.0,
								 -17253.0 / 339200.0, 22.0 / 525.0, -1.0 / 40.0};
// Weights of the fourth-order interpolation inside a step.
constexpr Weights g_DenseWeights{-12715105075.0 / 11282082432.0,  0.0,
								 87487479700.0 / 32700410799.0,   -10690763975.0 / 1880347072.0,
								 701980252875.0 / 199316789632.0, -1453857185.0 / 822651844.0,
								 69997945.0 / 29380423.0};

// Most steps tried by a prediction: a few months of a low orbit.
constexpr uint32_t g_MaxSteps = 500'000;
constexpr size_t g_MaxEvents = 4096;
// Parts of a step the events are looked for in, and near a ground or a top of the relief.
constexpr uint32_t g_Slices = 4;
constexpr uint32_t g_SlicesNearGround = 16;
constexpr uint32_t g_EventHalvings = 48;
// Under this eccentricity the apsides of an orbit mean nothing.
constexpr double g_CircularEccentricity = 1e-6;
// Cosine of the angle between position and velocity taken as a start on an apsis.
constexpr double g_ApsisCosine = 1e-9;
// Share of the start mass a body keeps whatever its burns ask.
constexpr double g_MinMassShare = 1e-3;
// Most requests kept until they are read.
constexpr size_t g_MaxRequests = 64;
// Deeper chains of orbiting sources are cut, as the `owl.orbits` system does.
constexpr uint32_t g_MaxOrbitDepth = 16;

auto weighted(const Slopes& iSlopes, const Weights& iWeights, const size_t iCount) -> math::OrbitState {
	math::OrbitState sum;
	for (size_t stage = 0; stage < iCount; ++stage) {
		sum.position += iSlopes[stage].position * iWeights[stage];
		sum.velocity += iSlopes[stage].velocity * iWeights[stage];
	}
	return sum;
}

// Pull of a field at an offset from its entity: `GravitySource::getAcceleration` in double.
auto pullAt(const scene::component::GravitySource& iField, const math::vec3d& iOffset) -> math::vec3d {
	using Type = scene::component::GravitySource::Type;
	const double distance = iOffset.norm();
	const auto strength = static_cast<double>(iField.strength);
	const auto surface = static_cast<double>(std::max(iField.radius, scene::component::GravitySource::minRadius));
	if (iField.range > 0.f && distance > static_cast<double>(iField.range))
		return {0.0, 0.0, 0.0};
	if (iField.type == Type::Uniform || iField.type == Type::Axial) {
		const math::vec3d direction = toDouble(iField.direction);
		const double length = direction.norm();
		if (length <= 0.0)
			return {0.0, 0.0, 0.0};
		const math::vec3d axis = direction / length;
		if (iField.type == Type::Uniform)
			return axis * strength;
		return (iOffset - axis * (iOffset * axis)) * (strength / surface);
	}
	if (distance <= 0.0)
		return {0.0, 0.0, 0.0};
	if (distance >= surface)
		return iOffset * (-strength * surface * surface / (distance * distance * distance));
	return iOffset * (-strength / (iField.type == Type::Spherical ? surface : distance));
}

// Something whose change of sign along the trajectory is an event.
struct Gauge {
	enum struct Kind : uint8_t { Apsis, Influence, Air, Ground };
	Kind kind = Kind::Apsis;
	size_t index = 0;
};

// What the change of sign of a gauge means, none when it is no event.
auto eventOf(const Gauge::Kind iKind, const bool iRising) -> std::optional<TrajectoryEvent::Type> {
	using Type = TrajectoryEvent::Type;
	switch (iKind) {
		case Gauge::Kind::Apsis:
			return iRising ? Type::Periapsis : Type::Apoapsis;
		case Gauge::Kind::Influence:
			return iRising ? Type::LeaveInfluence : Type::EnterInfluence;
		case Gauge::Kind::Air:
			return iRising ? Type::LeaveAir : Type::EnterAir;
		case Gauge::Kind::Ground:
			return iRising ? std::nullopt : std::optional{Type::GroundHit};
	}
	return std::nullopt;
}

// A burn with its times counted from the start of the prediction and its direction a unit vector.
struct Burn {
	double start = 0.0;
	double end = 0.0;
	TrajectoryThrust thrust;
};

// The times are seconds from the start of the prediction; the sources and the air stand where `place` put them last.
class Integrator final {
public:
	Integrator(const TrajectorySnapshot& iSnapshot, const std::atomic<bool>& iCancelled)
		: m_snapshot{iSnapshot}, m_cancelled{iCancelled}, m_duration{iSnapshot.settings.duration},
		  m_tolerance{std::clamp(iSnapshot.settings.tolerance, 1e-13, 1e-3)},
		  m_minStep{std::max(1e-9 * iSnapshot.settings.duration, 1e-6)}, m_sources{iSnapshot.sources},
		  m_air{iSnapshot.air}, m_state{iSnapshot.start} {
		for (const auto& thrust: iSnapshot.settings.thrusts) {
			const double length = thrust.direction.norm();
			if (length <= 0.0 || thrust.end <= thrust.start)
				continue;
			m_burns.push_back({.start = thrust.start - iSnapshot.startTime,
							   .end = thrust.end - iSnapshot.startTime,
							   .thrust = thrust});
			m_burns.back().thrust.direction = thrust.direction / length;
		}
		if (m_snapshot.plane)
			m_state.velocity.z() = 0.0;
		m_gauges.push_back({.kind = Gauge::Kind::Apsis, .index = 0});
		for (size_t index = 0; index < m_sources.size(); ++index) {
			if (!isFelt(index) || !isCentral(m_sources[index]))
				continue;
			if (std::isfinite(m_sources[index].influence))
				m_gauges.push_back({.kind = Gauge::Kind::Influence, .index = index});
			m_gauges.push_back({.kind = Gauge::Kind::Ground, .index = index});
		}
		for (size_t index = 0; index < m_air.size(); ++index)
			m_gauges.push_back({.kind = Gauge::Kind::Air, .index = index});
	}

	auto run() -> Trajectory {
		const uint32_t samples = std::clamp(m_snapshot.settings.samples, 2u, TrajectorySettings::maxSamples);
		m_lastSample = samples - 1;
		m_result.samples.reserve(samples);
		addSample(0.0, m_state);
		place(0.0);
		m_centre = dominantSource(m_sources, m_state.position, m_snapshot.self);
		for (const auto& gauge: m_gauges) m_values.push_back(valueOf(gauge, 0.0, m_state));
		// A start on an apsis is not a passage: no sign until the next look.
		if (std::abs(m_values.front()) < g_ApsisCosine)
			m_values.front() = std::numeric_limits<double>::quiet_NaN();
		m_step = firstStep();
		// The integration stops at each start and end of a burn: the thrust is smooth inside a step.
		std::vector<double> stops{m_duration};
		for (const auto& burn: m_burns)
			for (const double time: {burn.start, burn.end})
				if (time > 0.0 && time < m_duration)
					stops.push_back(time);
		std::ranges::sort(stops);
		m_result.complete = std::ranges::all_of(
				stops, [this](const double iStop) -> bool { return m_landed || m_time >= iStop || advanceTo(iStop); });
		return std::move(m_result);
	}

private:
	[[nodiscard]] auto isFelt(const size_t iSource) const -> bool {
		return m_sources[iSource].owner != m_snapshot.self;
	}

	// Moves the sources and the atmospheres to where they are at a time.
	void place(const double iTime) {
		for (const size_t index: m_snapshot.order) {
			const auto& origin = m_snapshot.sources[index];
			const auto& motion = m_snapshot.motions[index];
			auto& source = m_sources[index];
			if (!motion.parent) {
				source.position = origin.position + origin.velocity * iTime;
				continue;
			}
			const auto state =
					math::toOrbitState(math::advanceOrbit(motion.elements, motion.gravitationalParameter, iTime),
									   motion.gravitationalParameter);
			source.position = m_sources[*motion.parent].position + state.position;
			source.velocity = m_sources[*motion.parent].velocity + state.velocity;
		}
		for (size_t index = 0; index < m_air.size(); ++index) {
			auto& air = m_air[index];
			const auto& origin = m_snapshot.air[index];
			air.seconds = origin.seconds + iTime;
			if (const auto carrier = m_snapshot.airCarriers[index]; carrier) {
				air.position = m_sources[*carrier].position;
				air.velocity = m_sources[*carrier].velocity;
			} else
				air.position = origin.position + origin.velocity * iTime;
		}
	}

	[[nodiscard]] auto relativeTo(const size_t iSource, const math::OrbitState& iState) const -> math::OrbitState {
		return {.position = iState.position - m_sources[iSource].position,
				.velocity = iState.velocity - m_sources[iSource].velocity};
	}

	[[nodiscard]] auto massAt(const double iTime) const -> double {
		double mass = m_snapshot.mass;
		for (const auto& burn: m_burns)
			mass -= burn.thrust.massFlow * std::max(std::min(iTime, burn.end) - std::max(burn.start, 0.0), 0.0);
		return std::max(mass, g_MinMassShare * m_snapshot.mass);
	}

	[[nodiscard]] auto dragAreaAt(const double iMach) const -> double {
		const auto& table = m_snapshot.settings.dragByMach;
		if (table.empty())
			return m_snapshot.dragArea;
		const auto above = std::ranges::lower_bound(table, iMach, {}, &std::pair<double, double>::first);
		if (above == table.begin())
			return table.front().second;
		if (above == table.end())
			return table.back().second;
		const auto& below = *(above - 1);
		return below.second + (above->second - below.second) * (iMach - below.first) / (above->first - below.first);
	}

	// Push of the air, for the atmospheres placed at the time of the state.
	[[nodiscard]] auto dragOn(const math::OrbitState& iState, const double iMass) const -> math::vec3d {
		if (iMass <= 0.0 || (m_snapshot.dragArea <= 0.0 && m_snapshot.settings.dragByMach.empty()))
			return {0.0, 0.0, 0.0};
		const auto found = airAt(m_air, iState.position);
		if (!found)
			return {0.0, 0.0, 0.0};
		const auto& [air, altitude] = *found;
		const double density = m_air[air].air.getDensity(altitude);
		const math::vec3d relative = iState.velocity - m_air[air].windAt(iState.position);
		const double speed = relative.norm();
		const double sound = m_air[air].air.getSpeedOfSound(altitude);
		const double area = dragAreaAt(sound > 0.0 ? speed / sound : 0.0);
		return relative * (-0.5 * density * speed * area / iMass);
	}

	[[nodiscard]] auto thrustOn(const math::OrbitState& iState, const std::optional<size_t> iCentre,
								const double iMass) const -> math::vec3d {
		math::vec3d total{0.0, 0.0, 0.0};
		for (const size_t index: m_burning) {
			const auto& thrust = m_burns[index].thrust;
			const double size = thrust.acceleration + (iMass > 0.0 ? thrust.force / iMass : 0.0);
			if (thrust.frame == TrajectoryThrust::Frame::Inertial)
				total += thrust.direction * size;
			else {
				// Without a source the velocity alone gives a direction.
				const auto relative =
						iCentre ? relativeTo(*iCentre, iState)
								: math::OrbitState{.position = {0.0, 0.0, 0.0}, .velocity = iState.velocity};
				total += math::fromOrbitAxes(relative, thrust.direction) * size;
			}
		}
		return total;
	}

	// Velocity and acceleration of a state.
	auto slopeAt(const double iTime, const math::OrbitState& iState) -> math::OrbitState {
		place(iTime);
		math::vec3d pull = m_snapshot.worldGravity;
		const auto centre = dominantSource(m_sources, iState.position, m_snapshot.self);
		for (size_t index = 0; m_snapshot.fields && index < m_sources.size(); ++index)
			if (isFelt(index) && (!m_snapshot.patched || !isCentral(m_sources[index]) || centre == index))
				pull += pullAt(m_sources[index].field, iState.position - m_sources[index].position);
		const double mass = massAt(iTime);
		math::OrbitState slope{.position = iState.velocity,
							   .velocity = pull * m_snapshot.gravityScale + thrustOn(iState, centre, mass) +
										   dragOn(iState, mass)};
		if (m_snapshot.plane)
			slope.velocity.z() = 0.0;
		return slope;
	}

	// Sizes the error of a step is measured against, and the longest step that cannot jump over a sphere of influence.
	struct StepBounds {
		double position = 1.0;
		double velocity = 1.0;
		double longest = 0.0;
	};

	auto boundsAt(const double iTime, const math::OrbitState& iState, const math::vec3d& iAcceleration) -> StepBounds {
		place(iTime);
		const auto centre = dominantSource(m_sources, iState.position, m_snapshot.self);
		const auto relative = centre ? relativeTo(*centre, iState)
									 : math::OrbitState{.position = {1.0, 0.0, 0.0}, .velocity = iState.velocity};
		StepBounds bounds{.position = relative.position.norm(),
						  .velocity = relative.velocity.norm(),
						  .longest = std::numeric_limits<double>::infinity()};
		bounds.velocity = std::max({bounds.velocity, std::sqrt(iAcceleration.norm() * bounds.position), 1e-9});
		bounds.position = std::max(bounds.position, 1e-6);
		for (size_t index = 0; index < m_sources.size(); ++index) {
			const double influence = m_sources[index].influence;
			if (!isFelt(index) || !isCentral(m_sources[index]) || !std::isfinite(influence) || influence <= 0.0)
				continue;
			const auto apart = relativeTo(index, iState);
			if (const double speed = apart.velocity.norm(); speed > 0.0)
				bounds.longest = std::min(bounds.longest,
										  (std::max(apart.position.norm() - influence, 0.0) + 0.5 * influence) / speed);
		}
		return bounds;
	}

	auto firstStep() -> double {
		const auto slope = slopeAt(0.0, m_state);
		const auto bounds = boundsAt(0.0, m_state, slope.velocity);
		const double acceleration = slope.velocity.norm();
		return acceleration > 0.0 ? 0.01 * std::sqrt(bounds.position / acceleration) : 0.01 * m_duration;
	}

	// Integrates up to a time; false when cancelled or out of steps.
	auto advanceTo(const double iEnd) -> bool {
		const double middle = 0.5 * (m_time + iEnd);
		m_burning.clear();
		for (size_t index = 0; index < m_burns.size(); ++index)
			if (m_burns[index].start <= middle && middle < m_burns[index].end)
				m_burning.push_back(index);
		m_slopes.front() = slopeAt(m_time, m_state);
		auto bounds = boundsAt(m_time, m_state, m_slopes.front().velocity);
		while (m_time < iEnd && !m_landed) {
			if (m_cancelled.load(std::memory_order_relaxed) || ++m_tried > g_MaxSteps)
				return false;
			const double wanted = std::max(m_step, m_minStep);
			double step = std::min(wanted, std::max(bounds.longest, m_minStep));
			const bool last = step >= iEnd - m_time;
			if (last)
				step = iEnd - m_time;
			const auto next = tryStep(step);
			const auto error = weighted(m_slopes, g_ErrorWeights, g_Stages);
			const double ratio = std::max(error.position.norm() * step / (m_tolerance * bounds.position),
										  error.velocity.norm() * step / (m_tolerance * bounds.velocity));
			if (!std::isfinite(ratio) && step <= m_minStep)
				return false;
			if (!(ratio <= 1.0) && step > m_minStep) {
				m_step = step * (std::isfinite(ratio) ? scaleOf(ratio) : 0.2);
				continue;
			}
			// A step cut short by a burn or a sphere does not slow the next ones down.
			m_step = step < wanted ? std::max(wanted, step * scaleOf(ratio)) : step * scaleOf(ratio);
			accept(step, last ? iEnd : m_time + step, next);
			bounds = boundsAt(m_time, m_state, m_slopes.front().velocity);
		}
		return true;
	}

	// Change of step keeping the error under the tolerance.
	[[nodiscard]] static auto scaleOf(const double iRatio) -> double {
		return iRatio > 0.0 ? std::clamp(0.9 * math::pow(iRatio, -0.2), 0.2, 5.0) : 5.0;
	}

	auto tryStep(const double iStep) -> math::OrbitState {
		math::OrbitState reached = m_state;
		for (size_t stage = 1; stage < g_Stages; ++stage) {
			const auto slope = weighted(m_slopes, g_StageWeights[stage], stage);
			reached = {.position = m_state.position + slope.position * iStep,
					   .velocity = m_state.velocity + slope.velocity * iStep};
			m_slopes[stage] = slopeAt(m_time + g_StageTimes[stage] * iStep, reached);
		}
		return reached;
	}

	// The state inside the step being accepted, at a share of it.
	[[nodiscard]] auto inside(const double iShare) const -> math::OrbitState {
		const double back = 1.0 - iShare;
		const auto blend = [&](const math::vec3d& iFrom, const math::vec3d& iTo, const math::vec3d& iFirst,
							   const math::vec3d& iLast, const math::vec3d& iDense) -> math::vec3d {
			const math::vec3d change = iTo - iFrom;
			const math::vec3d bend = iFirst * m_length - change;
			return iFrom +
				   (change + (bend + (change - iLast * m_length - bend + iDense * (m_length * back)) * iShare) * back) *
						   iShare;
		};
		const auto& first = m_slopes.front();
		const auto& last = m_slopes.back();
		return {.position = blend(m_state.position, m_next.position, first.position, last.position, m_dense.position),
				.velocity = blend(m_state.velocity, m_next.velocity, first.velocity, last.velocity, m_dense.velocity)};
	}

	void accept(const double iStep, const double iEnd, const math::OrbitState& iNext) {
		m_length = iStep;
		m_next = iNext;
		m_dense = weighted(m_slopes, g_DenseWeights, g_Stages);
		const double end = findEvents().value_or(iEnd);
		while (m_nextSample <= m_lastSample) {
			const double time = m_nextSample == m_lastSample ? m_duration
															 : m_duration * static_cast<double>(m_nextSample) /
																	   static_cast<double>(m_lastSample);
			if (time > end)
				break;
			addSample(time, time < iEnd ? inside((time - m_time) / iStep) : iNext);
			++m_nextSample;
		}
		if (m_landed)
			addSample(end, inside((end - m_time) / iStep));
		m_state = iNext;
		m_time = iEnd;
		m_slopes.front() = m_slopes.back();
	}

	void addSample(const double iTime, const math::OrbitState& iState) {
		auto state = iState;
		if (m_snapshot.reference) {
			place(iTime);
			state = relativeTo(*m_snapshot.reference, iState);
		}
		m_result.samples.push_back({.time = m_snapshot.startTime + iTime, .state = state, .mass = massAt(iTime)});
	}

	// The value of a gauge, for the sources and the air placed at the time.
	[[nodiscard]] auto valueOf(const Gauge& iGauge, const double iTime, const math::OrbitState& iState) const
			-> double {
		switch (iGauge.kind) {
			case Gauge::Kind::Apsis:
				{
					if (!m_centre)
						return std::numeric_limits<double>::quiet_NaN();
					const auto relative = relativeTo(*m_centre, iState);
					const double size = relative.position.norm() * relative.velocity.norm();
					return size > 0.0 ? relative.position * relative.velocity / size : 0.0;
				}
			case Gauge::Kind::Influence:
				return (iState.position - m_sources[iGauge.index].position).norm() - m_sources[iGauge.index].influence;
			case Gauge::Kind::Air:
				{
					const auto& air = m_air[iGauge.index];
					return (iState.position - air.position).norm() - air.radius - static_cast<double>(air.air.height);
				}
			case Gauge::Kind::Ground:
				{
					const auto& ground = m_snapshot.grounds[iGauge.index];
					const math::vec3d relative = iState.position - m_sources[iGauge.index].position;
					const double distance = relative.norm();
					// The relief is read only where the body can touch it.
					return distance > ground.highest ? distance - ground.highest
													 : distance - ground.radiusAt(ground.toLocal(relative, -iTime));
				}
		}
		return 0.0;
	}

	// The step goes as low as the top of a relief, or may.
	[[nodiscard]] auto isNearGround() const -> bool {
		const double reach = m_length * std::max(m_state.velocity.norm(), m_next.velocity.norm());
		for (size_t index = 0; index < m_sources.size(); ++index)
			if (isFelt(index) && isCentral(m_sources[index]) &&
				(m_next.position - m_sources[index].position).norm() < m_snapshot.grounds[index].highest + reach)
				return true;
		return false;
	}

	// Writes the events of the step being accepted; gives the time of the ground when it is met.
	auto findEvents() -> std::optional<double> {
		place(m_time + m_length);
		const uint32_t slices = isNearGround() ? g_SlicesNearGround : g_Slices;
		std::vector<TrajectoryEvent> events;
		for (uint32_t slice = 1; slice <= slices && !m_landed; ++slice)
			findEventsIn(static_cast<double>(slice - 1) / slices, static_cast<double>(slice) / slices, events);
		std::ranges::stable_sort(events, {}, &TrajectoryEvent::time);
		std::optional<double> hit;
		for (const auto& event: events) {
			if (m_result.events.size() < g_MaxEvents || event.type == TrajectoryEvent::Type::GroundHit)
				m_result.events.push_back(event);
			if (event.type == TrajectoryEvent::Type::GroundHit) {
				hit = event.time - m_snapshot.startTime;
				break;
			}
		}
		// The start time added and taken off again may leave the step by a rounding.
		return hit ? std::optional{std::clamp(*hit, m_time, m_time + m_length)} : std::nullopt;
	}

	void findEventsIn(const double iFrom, const double iTo, std::vector<TrajectoryEvent>& ioEvents) {
		const double time = m_time + iTo * m_length;
		const auto state = inside(iTo);
		place(time);
		std::vector<double> values;
		values.reserve(m_gauges.size());
		for (const auto& gauge: m_gauges) values.push_back(valueOf(gauge, time, state));
		// A body starting on the ground without leaving it has landed already.
		const bool first = m_time <= 0.0 && iFrom <= 0.0;
		for (size_t index = 0; index < m_gauges.size(); ++index) {
			const double before = m_values[index];
			const double after = values[index];
			const bool rising = before <= 0.0 && after > 0.0;
			const bool falling = before > 0.0 && after <= 0.0;
			const bool buried = first && m_gauges[index].kind == Gauge::Kind::Ground && before <= 0.0 && after < before;
			if (!rising && !falling && !buried)
				continue;
			if (const auto type = eventOf(m_gauges[index].kind, rising); type)
				addEvent(*type, m_gauges[index], buried ? 0.0 : crossingOf(m_gauges[index], iFrom, iTo, rising),
						 ioEvents);
		}
		// The next slice is measured around the source that holds the body now.
		place(time);
		m_centre = dominantSource(m_sources, state.position, m_snapshot.self);
		values.front() = valueOf(m_gauges.front(), time, state);
		m_values = std::move(values);
	}

	// Share of the step where a gauge changes sign.
	auto crossingOf(const Gauge& iGauge, double iFrom, double iTo, const bool iRising) -> double {
		for (uint32_t halving = 0; halving < g_EventHalvings; ++halving) {
			const double middle = 0.5 * (iFrom + iTo);
			const double time = m_time + middle * m_length;
			place(time);
			if ((valueOf(iGauge, time, inside(middle)) > 0.0) == iRising)
				iTo = middle;
			else
				iFrom = middle;
		}
		return iTo;
	}

	void addEvent(const TrajectoryEvent::Type iType, const Gauge& iGauge, const double iShare,
				  std::vector<TrajectoryEvent>& ioEvents) {
		const double time = m_time + iShare * m_length;
		const auto state = inside(iShare);
		place(time);
		TrajectoryEvent event{.type = iType, .time = m_snapshot.startTime + time, .body = core::UUID{0}, .state = {}};
		if (iGauge.kind == Gauge::Kind::Air) {
			const auto& air = m_air[iGauge.index];
			event.body = air.owner;
			event.state = {.position = state.position - air.position, .velocity = state.velocity - air.velocity};
		} else {
			const size_t source = iGauge.kind == Gauge::Kind::Apsis ? m_centre.value_or(0) : iGauge.index;
			event.body = m_sources[source].owner;
			event.state = relativeTo(source, state);
			const double mu = m_sources[source].field.getGravitationalParameter() * m_snapshot.gravityScale;
			if (iGauge.kind == Gauge::Kind::Apsis &&
				(mu <= 0.0 || math::toOrbitElements(event.state, mu).eccentricity < g_CircularEccentricity))
				return;
		}
		m_landed = m_landed || iType == TrajectoryEvent::Type::GroundHit;
		ioEvents.push_back(event);
	}

	const TrajectorySnapshot& m_snapshot;
	const std::atomic<bool>& m_cancelled;
	double m_duration;
	double m_tolerance;
	double m_minStep;
	std::vector<FieldSource> m_sources;
	std::vector<AirSource> m_air;
	std::vector<Burn> m_burns;
	// Indices of the burns on between the two stops being joined.
	std::vector<size_t> m_burning;
	std::vector<Gauge> m_gauges;
	// Values of the gauges at the last look.
	std::vector<double> m_values;
	// The source holding the body at the last look.
	std::optional<size_t> m_centre;
	double m_time = 0.0;
	math::OrbitState m_state;
	double m_step = 0.0;
	uint32_t m_tried = 0;
	// Slopes of the step: the first one is the one of the present state.
	Slopes m_slopes{};
	// The step being accepted: its duration, its end and the term of its interpolation.
	double m_length = 0.0;
	math::OrbitState m_next;
	math::OrbitState m_dense;
	uint32_t m_nextSample = 1;
	uint32_t m_lastSample = 1;
	bool m_landed = false;
	Trajectory m_result;
};

// The motion of each source: its `Orbit` around another source, else a straight line.
void captureMotions(const scene::Scene& iScene, TrajectorySnapshot& ioSnapshot) {
	auto& sources = ioSnapshot.sources;
	std::vector<uint32_t> depths(sources.size(), 0);
	ioSnapshot.motions.resize(sources.size());
	for (size_t index = 0; index < sources.size(); ++index) {
		const scene::Entity entity = iScene.findEntityByUUID(sources[index].owner);
		if (!entity || !entity.hasComponent<scene::component::Orbit>())
			continue;
		const auto& orbit = entity.getComponent<scene::component::Orbit>();
		if (!orbit.enabled)
			continue;
		const auto parent = std::ranges::find(sources, orbit.parent, &FieldSource::owner);
		// An orbit around no source leaves its entity where it is.
		sources[index].velocity = {0.0, 0.0, 0.0};
		if (parent == sources.end() || !isCentral(*parent) || parent->field.getGravitationalParameter() <= 0.0)
			continue;
		ioSnapshot.motions[index] = {.parent = static_cast<size_t>(parent - sources.begin()),
									 .gravitationalParameter = parent->field.getGravitationalParameter(),
									 .elements = orbit.getElements()};
	}
	for (size_t index = 0; index < sources.size(); ++index)
		for (auto parent = ioSnapshot.motions[index].parent; parent && depths[index] < g_MaxOrbitDepth;
			 parent = ioSnapshot.motions[*parent].parent)
			++depths[index];
	for (size_t index = 0; index < sources.size(); ++index) ioSnapshot.order.push_back(index);
	std::ranges::stable_sort(ioSnapshot.order, {},
							 [&depths](const size_t iIndex) -> uint32_t { return depths[iIndex]; });
}

}// namespace

auto captureTrajectory(const scene::Scene& iScene, std::vector<FieldSource> iSources,
					   const TrajectorySettings& iSettings) -> std::optional<TrajectorySnapshot> {
	if (!std::isfinite(iSettings.duration) || iSettings.duration <= 0.0) {
		OWL_CORE_WARN("Physics: Trajectory of {} s refused, a duration above 0 is needed.", iSettings.duration)
		return std::nullopt;
	}
	TrajectorySnapshot snapshot;
	snapshot.settings = iSettings;
	std::ranges::stable_sort(snapshot.settings.dragByMach, {}, &std::pair<double, double>::first);
	snapshot.sources = std::move(iSources);
	snapshot.startTime = iScene.getRailsTime();
	captureMotions(iScene, snapshot);
	gatherRailsGrounds(iScene, snapshot.sources, snapshot.grounds);
	gatherAirSources(iScene, snapshot.air);
	const auto indexOf = [&snapshot](const core::UUID iOwner) -> std::optional<size_t> {
		const auto found = std::ranges::find(snapshot.sources, iOwner, &FieldSource::owner);
		if (found == snapshot.sources.end())
			return std::nullopt;
		return static_cast<size_t>(found - snapshot.sources.begin());
	};
	for (const auto& air: snapshot.air) snapshot.airCarriers.push_back(indexOf(air.owner));
	if (iSettings.reference != core::UUID{0}) {
		snapshot.reference = indexOf(iSettings.reference);
		if (!snapshot.reference) {
			OWL_CORE_WARN("Physics: Trajectory refused, its reference is no gravity source.")
			return std::nullopt;
		}
	}
	return snapshot;
}

auto integrateTrajectory(const TrajectorySnapshot& iSnapshot, const std::atomic<bool>& iCancelled) -> Trajectory {
	OWL_PROFILE_FUNCTION()

	return Integrator{iSnapshot, iCancelled}.run();
}

struct TrajectoryQueue::Job {
	TrajectorySnapshot snapshot;
	Trajectory trajectory;
	std::atomic<bool> cancelled{false};
	std::atomic<bool> done{false};

	void compute() {
		trajectory = integrateTrajectory(snapshot, cancelled);
		done.store(true, std::memory_order_release);
	}
};

TrajectoryQueue::~TrajectoryQueue() {
	for (const auto& job: m_jobs | std::views::values) job->cancelled.store(true, std::memory_order_relaxed);
}

auto TrajectoryQueue::push(TrajectorySnapshot&& iSnapshot, core::task::Scheduler* ioScheduler) -> uint64_t {
	if (m_jobs.size() >= g_MaxRequests) {
		OWL_CORE_WARN("Physics: Trajectory refused, {} requests wait to be read.", m_jobs.size())
		return 0;
	}
	const auto job = mkShared<Job>();
	job->snapshot = std::move(iSnapshot);
	if (ioScheduler != nullptr)
		ioScheduler->pushTask(core::task::Task{[job]() -> void { job->compute(); }});
	else
		job->compute();
	m_jobs.emplace(m_nextId, job);
	return m_nextId++;
}

auto TrajectoryQueue::take(const uint64_t iId, Trajectory& oTrajectory) -> TrajectoryStatus {
	const auto found = m_jobs.find(iId);
	if (found == m_jobs.end())
		return TrajectoryStatus::Unknown;
	if (!found->second->done.load(std::memory_order_acquire))
		return TrajectoryStatus::Pending;
	oTrajectory = std::move(found->second->trajectory);
	m_jobs.erase(found);
	return TrajectoryStatus::Ready;
}

auto TrajectoryQueue::cancel(const uint64_t iId) -> bool {
	const auto found = m_jobs.find(iId);
	if (found == m_jobs.end())
		return false;
	found->second->cancelled.store(true, std::memory_order_relaxed);
	m_jobs.erase(found);
	return true;
}

}// namespace owl::physics
