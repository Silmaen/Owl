/**
 * @file RailsEvents.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "RailsEvents.h"

#include "GravityField.h"
#include "core/Log.h"
#include "core/UUID.h"
#include "math/Orbit.h"
#include "math/orbitThrust.h"
#include "physics/PhysicCommand.h"
#include "scene/Entity.h"
#include "scene/RailsLedger.h"
#include "scene/RailsSchedule.h"
#include "scene/Scene.h"
#include "scene/component/GravitySource.h"
#include "scene/component/Light.h"
#include "scene/component/Orbit.h"
#include "scene/component/Planet.h"
#include "scene/component/Star.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::physics {

namespace {

using Event = scene::RailsEvent;
using Schedule = scene::RailsSchedule;

// Places looked at by one search before it stops, to go on when the clock gets there.
constexpr uint32_t g_SearchSteps = 256;
// Farthest date of a search, in seconds: about thirty years.
constexpr double g_SearchSeconds = 1e9;
// Shortest step of a search, as a share of the time to cover the distance to the centre: a shorter passage is missed.
constexpr double g_ShortestStep = 1.0 / 1024.0;
constexpr double g_ShortestSeconds = 1e-6;
constexpr uint32_t g_Halvings = 60;
// Deeper chains of orbiting bodies are cut, as the `owl.orbits` system does.
constexpr uint32_t g_MaxOrbitDepth = 16;

constexpr double g_Never = std::numeric_limits<double>::infinity();

// Highest speed on a conic, the one at its periapsis.
auto highestSpeed(const math::OrbitElements& iElements, const double iMu) -> double {
	const double periapsis = std::max(iElements.getPeriapsis(), std::numeric_limits<double>::min());
	return std::sqrt(iMu * (1.0 + iElements.eccentricity) / periapsis);
}

// An entity moved by its `Orbit`, the elements holding at the present time.
struct Link {
	core::UUID owner{0};
	math::OrbitElements elements;
	double mu = 0.0;
};

// The `Orbit`s carrying an entity, its own first, and the entity at rest at their end.
struct Chain {
	std::vector<Link> links;
	scene::Entity root;
};

auto chainOf(const scene::Scene& iScene, const scene::Entity& iEntity) -> Chain {
	Chain chain{.links = {}, .root = iEntity};
	while (chain.links.size() < g_MaxOrbitDepth && chain.root.hasComponent<scene::component::Orbit>()) {
		const auto& orbit = chain.root.getComponent<scene::component::Orbit>();
		const scene::Entity parent = iScene.findEntityByUUID(orbit.parent);
		const double mu = railsParameterOf(parent);
		if (!orbit.enabled || mu <= 0.0)
			break;
		chain.links.push_back({.owner = chain.root.getUUID(), .elements = orbit.getElements(), .mu = mu});
		chain.root = parent;
	}
	return chain;
}

// Where an entity is relative to another at any time, without the orbits that carry both.
class Place final {
public:
	Place(const scene::Scene& iScene, const scene::Entity& iEntity, const scene::Entity& iFrom) {
		auto ahead = chainOf(iScene, iEntity);
		auto behind = chainOf(iScene, iFrom);
		while (!ahead.links.empty() && !behind.links.empty() && ahead.links.back().owner == behind.links.back().owner) {
			ahead.links.pop_back();
			behind.links.pop_back();
		}
		if (ahead.root != behind.root)
			m_offset = iScene.getEntityWorldPosition(ahead.root) - iScene.getEntityWorldPosition(behind.root);
		m_ahead = std::move(ahead.links);
		m_behind = std::move(behind.links);
		for (const auto& link: m_ahead) m_speed += highestSpeed(link.elements, link.mu);
		for (const auto& link: m_behind) m_speed += highestSpeed(link.elements, link.mu);
	}

	// The position some seconds after the present time of the scene.
	[[nodiscard]] auto at(const double iSeconds) const -> math::vec3d {
		math::vec3d position = m_offset;
		for (const auto& link: m_ahead) position += orbitPosition(link, iSeconds);
		for (const auto& link: m_behind) position -= orbitPosition(link, iSeconds);
		return position;
	}

	[[nodiscard]] auto getSpeed() const -> double { return m_speed; }

private:
	[[nodiscard]] static auto orbitPosition(const Link& iLink, const double iSeconds) -> math::vec3d {
		return math::toOrbitState(math::advanceOrbit(iLink.elements, iLink.mu, iSeconds), iLink.mu).position;
	}

	std::vector<Link> m_ahead;
	std::vector<Link> m_behind;
	math::vec3d m_offset{0.0, 0.0, 0.0};
	double m_speed = 0.0;
};

// The craft at one time: the bound of its speed until the longest step, which a burn limits.
struct Craft {
	math::vec3d position{0.0, 0.0, 0.0};
	double speed = 0.0;
	double longest = g_Never;
};

// Distance to the edge of a volume, below 0 inside it, and the fastest it can change.
struct Reading {
	double distance = 0.0;
	double rate = 0.0;
};

// Cone or cylinder behind a body where it hides the centre of the sun (`renderer::computeSunVisibility` of a point).
struct Shadow {
	Place body;
	// Place of a star; none for a light along one direction.
	std::optional<Place> star;
	math::vec3d toSun{0.0, 1.0, 0.0};
	double radius = 0.0;

	[[nodiscard]] auto read(const Craft& iCraft, const double iSeconds) const -> Reading {
		const math::vec3d offset = body.at(iSeconds) - iCraft.position;
		math::vec3d direction = toSun;
		double rate = iCraft.speed + body.getSpeed();
		if (star) {
			direction = star->at(iSeconds) - iCraft.position;
			const double distance = std::max(direction.norm(), std::numeric_limits<double>::min());
			direction = direction / distance;
			rate += offset.norm() * (iCraft.speed + star->getSpeed()) / distance;
		}
		const double along = offset * direction;
		const double across = (offset - direction * along).norm();
		return {.distance = std::max(across - radius, -along), .rate = rate};
	}
};

// Sphere of influence of a source, Laplace's radius following the distance to the source it is measured around.
struct Sphere {
	Place centre;
	// The heavier source, relative to this one.
	Place parent;
	double mu = 0.0;
	double parentMu = 0.0;
	double range = g_Never;

	[[nodiscard]] auto read(const Craft& iCraft, const double iSeconds) const -> Reading {
		const double radius = std::min(math::sphereOfInfluence(parent.at(iSeconds).norm(), mu, parentMu), range);
		return {.distance = (iCraft.position - centre.at(iSeconds)).norm() - radius,
				.rate = iCraft.speed + centre.getSpeed() + parent.getSpeed()};
	}
};

// A volume the craft enters and leaves.
struct Gauge {
	core::UUID body{0};
	std::optional<Shadow> shadow;
	std::optional<Sphere> sphere;
	bool inside = false;
	Reading last;

	[[nodiscard]] auto read(const Craft& iCraft, const double iSeconds) const -> Reading {
		if (shadow)
			return shadow->read(iCraft, iSeconds);
		return sphere ? sphere->read(iCraft, iSeconds) : Reading{.distance = g_Never, .rate = 1.0};
	}

	[[nodiscard]] auto getType() const -> Event::Type {
		if (shadow)
			return inside ? Event::Type::LeaveShadow : Event::Type::EnterShadow;
		return inside ? Event::Type::LeaveInfluence : Event::Type::EnterInfluence;
	}
};

// Radius of the sphere casting a shadow: the planet's, else the one of a central field.
auto shadowRadiusOf(const scene::Entity& iBody) -> double {
	if (!iBody)
		return 0.0;
	if (iBody.hasComponent<scene::component::Planet>())
		return static_cast<double>(iBody.getComponent<scene::component::Planet>().settings.clamped().radius);
	return railsParameterOf(iBody) > 0.0
				   ? static_cast<double>(iBody.getComponent<scene::component::GravitySource>().radius)
				   : 0.0;
}

// The light casting the shadow of a body: the chosen one, else the sun of the body.
auto shadowSunOf(const scene::Scene& iScene, const scene::Entity& iBody, const core::UUID iSun) -> scene::Entity {
	const scene::Entity sun =
			iSun != core::UUID{0} ? iScene.findEntityByUUID(iSun) : scene::component::getPlanetSun(iBody);
	return sun && sun.hasComponent<scene::component::Light>() ? sun : scene::Entity{};
}

// Looks along an arc for the first volume entered or left: a step never goes farther than the nearest edge can be.
class WatchSearch final {
public:
	WatchSearch(const scene::Scene& iScene, scene::RailsLedger& ioLedger)
		: m_scene{iScene}, m_ledger{ioLedger}, m_reference{iScene.findEntityByUUID(ioLedger.arc.reference)},
		  m_mu{railsParameterOf(m_reference)}, m_now{iScene.getRailsTime()} {}

	auto run(const uint64_t iId) -> Schedule::Found {
		if (m_mu <= 0.0)
			return {.date = g_Never, .event = std::nullopt};
		scene::RailsOrbit arc = m_ledger.arc;
		double time = m_ledger.watchedTo;
		auto craft = craftAt(arc, time);
		addShadow(craft, time);
		addSpheres(craft, time);
		if (m_gauges.empty())
			return {.date = g_Never, .event = std::nullopt};
		for (auto& gauge: m_gauges) gauge.last = gauge.read(craft, time - m_now);
		const double end = time + g_SearchSeconds;
		for (uint32_t count = 0; count < g_SearchSteps; ++count) {
			const double next = time + stepFrom(craft, time);
			if (next >= end || std::isnan(next))
				return {.date = end, .event = std::nullopt};
			craft = craftAt(arc, next);
			if (auto event = crossingIn(arc, craft, time, next); event) {
				event->id = iId;
				return {.date = event->time, .event = std::move(event)};
			}
			arc.advanceThrust(m_mu, next);
			time = next;
		}
		return {.date = time, .event = std::nullopt};
	}

private:
	[[nodiscard]] auto craftAt(const scene::RailsOrbit& iArc, const double iTime) const -> Craft {
		const auto elements = iArc.getElementsAt(m_mu, iTime);
		const auto state = math::toOrbitState(elements, m_mu);
		Craft craft{.position = state.position, .speed = highestSpeed(elements, m_mu), .longest = g_Never};
		if (iArc.isThrusting() && iTime < iArc.thrustEnd && state.position.normSq() > 0.0) {
			craft.longest = math::getThrustStep(state, m_mu, iArc.thrust);
			craft.speed += iArc.thrust.norm() * craft.longest;
		}
		return craft;
	}

	[[nodiscard]] auto stepFrom(const Craft& iCraft, const double iTime) const -> double {
		double step = g_Never;
		for (const auto& gauge: m_gauges) {
			const double left = gauge.inside ? -gauge.last.distance : gauge.last.distance;
			step = std::min(step, std::max(left, 0.0) / gauge.last.rate);
		}
		const double shortest = std::max(
				{g_ShortestStep * iCraft.position.norm() / iCraft.speed, g_ShortestSeconds, 1e-14 * std::abs(iTime)});
		return std::min(std::max(step, shortest), std::max(iCraft.longest, g_ShortestSeconds));
	}

	// The first change of a gauge between two times, the craft being given at the second one.
	auto crossingIn(const scene::RailsOrbit& iArc, const Craft& iCraft, const double iFrom, const double iTo)
			-> std::optional<Event> {
		std::optional<Event> first;
		for (auto& gauge: m_gauges) {
			gauge.last = gauge.read(iCraft, iTo - m_now);
			if ((gauge.last.distance < 0.0) == gauge.inside)
				continue;
			if (const double time = bisect(iArc, gauge, iFrom, iTo); !first || time < first->time)
				first = Event{.id = 0, .type = gauge.getType(), .time = time, .resource = {}, .body = gauge.body};
		}
		return first;
	}

	[[nodiscard]] auto bisect(const scene::RailsOrbit& iArc, const Gauge& iGauge, double iFrom, double iTo) const
			-> double {
		for (uint32_t halving = 0; halving < g_Halvings; ++halving) {
			const double middle = 0.5 * (iFrom + iTo);
			if (middle <= iFrom || middle >= iTo)
				break;
			const bool inside = iGauge.read(craftAt(iArc, middle), middle - m_now).distance < 0.0;
			(inside == iGauge.inside ? iFrom : iTo) = middle;
		}
		return iTo;
	}

	void addShadow(const Craft& iCraft, const double iTime) {
		const scene::Entity body = m_scene.findEntityByUUID(m_ledger.shadowBody);
		const double radius = shadowRadiusOf(body);
		if (radius <= 0.0)
			return;
		const scene::Entity sun = shadowSunOf(m_scene, body, m_ledger.shadowSun);
		if (!sun)
			return;
		Shadow shadow{.body = Place{m_scene, body, m_reference},
					  .star = std::nullopt,
					  .toSun = {0.0, 1.0, 0.0},
					  .radius = radius};
		if (sun.hasComponent<scene::component::Star>())
			shadow.star.emplace(m_scene, sun, m_reference);
		else
			shadow.toSun = scene::component::getStarLight(sun, {0.0, 0.0, 0.0}).toLight;
		if (!m_ledger.shadowed)
			m_ledger.shadowed = shadow.read(iCraft, iTime - m_now).distance < 0.0;
		m_gauges.push_back({.body = m_ledger.shadowBody,
							.shadow = std::move(shadow),
							.sphere = std::nullopt,
							.inside = *m_ledger.shadowed,
							.last = {}});
	}

	[[nodiscard]] auto sphereOf(const std::span<const FieldSource> iSources, const size_t iIndex) const -> Gauge {
		const auto& source = iSources[iIndex];
		const auto& parent = iSources[source.parent.value_or(iIndex)];
		const scene::Entity centre = m_scene.findEntityByUUID(source.owner);
		const double range = source.field.range > 0.f ? static_cast<double>(source.field.range) : g_Never;
		return {.body = source.owner,
				.shadow = std::nullopt,
				.sphere = Sphere{.centre = Place{m_scene, centre, m_reference},
								 .parent = Place{m_scene, m_scene.findEntityByUUID(parent.owner), centre},
								 .mu = source.field.getGravitationalParameter(),
								 .parentMu = source.parent ? parent.field.getGravitationalParameter() : 0.0,
								 .range = range},
				.inside = false,
				.last = {}};
	}

	// The sphere the craft is in, and those it can enter from there.
	void addSpheres(const Craft& iCraft, const double iTime) {
		if (!m_ledger.influence)
			return;
		std::vector<FieldSource> sources;
		gatherFieldSources(m_scene, {}, sources);
		std::optional<Gauge> own;
		std::vector<Gauge> held;
		for (size_t index = 0; index < sources.size(); ++index) {
			if (!isCentral(sources[index]) || !std::isfinite(sources[index].influence))
				continue;
			if (sources[index].owner == m_ledger.arc.reference)
				own = sphereOf(sources, index);
			else if (sources[index].parent && sources[*sources[index].parent].owner == m_ledger.arc.reference)
				held.push_back(sphereOf(sources, index));
		}
		const auto holds = [&](const Gauge& iGauge) -> bool {
			return iGauge.read(iCraft, iTime - m_now).distance < 0.0;
		};
		auto inner = std::ranges::find_if(
				held, [this](const Gauge& iGauge) -> bool { return m_ledger.sphere == iGauge.body; });
		const bool known = m_ledger.sphere && (inner != held.end() || *m_ledger.sphere == core::UUID{0} ||
											   *m_ledger.sphere == m_ledger.arc.reference);
		if (!known) {
			inner = std::ranges::find_if(held, holds);
			m_ledger.sphere = !own || holds(*own) ? m_ledger.arc.reference : core::UUID{0};
			if (inner != held.end())
				m_ledger.sphere = inner->body;
		}
		if (inner != held.end()) {
			inner->inside = true;
			m_gauges.push_back(std::move(*inner));
			return;
		}
		const bool outside = *m_ledger.sphere == core::UUID{0};
		if (own) {
			own->inside = !outside;
			m_gauges.push_back(std::move(*own));
		}
		if (!outside)
			for (auto& gauge: held) m_gauges.push_back(std::move(gauge));
	}

	const scene::Scene& m_scene;
	scene::RailsLedger& m_ledger;
	scene::Entity m_reference;
	double m_mu;
	double m_now;
	std::vector<Gauge> m_gauges;
};

auto referenceParameter(const scene::Scene& iScene, const scene::RailsOrbit& iOrbit) -> double {
	return railsParameterOf(iScene.findEntityByUUID(iOrbit.reference));
}

// The ledger of a known record, created when missing.
auto openLedger(scene::Scene& ioScene, const uint64_t iId) -> scene::RailsLedger* {
	return ioScene.getRailsOrbits().contains(iId) ? &ioScene.getRailsLedgers()[iId] : nullptr;
}

auto findLedger(scene::Scene& ioScene, const uint64_t iId) -> scene::RailsLedger* {
	const auto it = ioScene.getRailsLedgers().find(iId);
	return it != ioScene.getRailsLedgers().end() ? &it->second : nullptr;
}

// Works the next date of a changed ledger out again, a ledger with nothing left being forgotten.
void markChanged(scene::Scene& ioScene, const uint64_t iId, const bool iSearch) {
	if (const auto* ledger = findLedger(ioScene, iId); ledger == nullptr || ledger->isEmpty())
		forgetRailsLedger(ioScene, iId);
	else
		ioScene.getRailsSchedule().invalidate(iId, iSearch);
}

// Whether the last search found nothing due: the events of the watch are all given.
auto isWatchClear(scene::Scene& ioScene, const uint64_t iId) -> bool {
	const auto& found = ioScene.getRailsSchedule().getEntry(iId).found;
	return found && found->date > ioScene.getRailsTime();
}

// Follows the arc of a watch up to a date whose events before are all given.
void moveWatch(const scene::Scene& iScene, scene::RailsLedger& ioLedger, const double iTime) {
	ioLedger.watchedTo = iTime;
	ioLedger.arc.advanceThrust(referenceParameter(iScene, ioLedger.arc), iTime);
}

// The ledger of a record about to be watched, its arc up to the present time unless an event waits.
auto openWatch(scene::Scene& ioScene, const uint64_t iId) -> scene::RailsLedger* {
	const auto record = ioScene.getRailsOrbits().find(iId);
	if (record == ioScene.getRailsOrbits().end())
		return nullptr;
	if (referenceParameter(ioScene, record->second) <= 0.0) {
		OWL_CORE_WARN("Physics: Rails orbit {} has no central field to orbit, its events are not watched.", iId)
		return nullptr;
	}
	auto& ledger = ioScene.getRailsLedgers()[iId];
	if (!ledger.isWatching())
		ledger.arc = record->second;
	if (!ledger.isWatching() || isWatchClear(ioScene, iId))
		moveWatch(ioScene, ledger, ioScene.getRailsTime());
	return &ledger;
}

// Lists a ledger at its next date; false when a search is needed and none is left for the present time.
auto listNext(scene::Scene& ioScene, const uint64_t iId, const bool iForced) -> bool {
	auto& schedule = ioScene.getRailsSchedule();
	auto* ledger = findLedger(ioScene, iId);
	if (ledger == nullptr || !ioScene.getRailsOrbits().contains(iId)) {
		schedule.erase(iId);
		ioScene.getRailsLedgers().erase(iId);
		return true;
	}
	Schedule::Found next{.date = g_Never, .event = std::nullopt};
	if (ledger->isWatching()) {
		auto& found = schedule.getEntry(iId).found;
		if (!found) {
			if (!schedule.spendSearch() && !iForced)
				return false;
			found = WatchSearch{ioScene, *ledger}.run(iId);
		}
		next = *found;
	}
	for (const auto& [name, resource]: ledger->resources) {
		const auto limit = resource.getLimitTime();
		if (!limit || *limit >= next.date)
			continue;
		next = {.date = *limit,
				.event = Event{.id = iId,
							   .type = resource.rate < 0.0 ? Event::Type::ResourceEmpty : Event::Type::ResourceFull,
							   .time = *limit,
							   .resource = name,
							   .body = core::UUID{0}}};
	}
	if (ledger->alarm && *ledger->alarm < next.date)
		next = {.date = *ledger->alarm,
				.event = Event{.id = iId,
							   .type = Event::Type::Alarm,
							   .time = *ledger->alarm,
							   .resource = {},
							   .body = core::UUID{0}}};
	schedule.list(iId, next);
	return true;
}

// Writes a given event in its ledger, so that it never comes again.
void settleEvent(scene::Scene& ioScene, scene::RailsLedger& ioLedger, const Event& iEvent) {
	const auto rest = [&](const bool iFull) -> void {
		if (const auto it = ioLedger.resources.find(iEvent.resource); it != ioLedger.resources.end()) {
			it->second.amount = iFull ? it->second.capacity : 0.0;
			it->second.epoch = iEvent.time;
		}
	};
	switch (iEvent.type) {
		case Event::Type::ResourceEmpty:
			rest(false);
			break;
		case Event::Type::ResourceFull:
			rest(true);
			break;
		case Event::Type::Alarm:
			ioLedger.alarm.reset();
			break;
		case Event::Type::EnterShadow:
			ioLedger.shadowed = true;
			moveWatch(ioScene, ioLedger, iEvent.time);
			break;
		case Event::Type::LeaveShadow:
			ioLedger.shadowed = false;
			moveWatch(ioScene, ioLedger, iEvent.time);
			break;
		case Event::Type::EnterInfluence:
			ioLedger.sphere = iEvent.body;
			moveWatch(ioScene, ioLedger, iEvent.time);
			break;
		case Event::Type::LeaveInfluence:
			ioLedger.sphere = iEvent.body == ioLedger.arc.reference ? core::UUID{0} : ioLedger.arc.reference;
			moveWatch(ioScene, ioLedger, iEvent.time);
			break;
	}
}

auto isPlaceEvent(const Event::Type iType) -> bool {
	switch (iType) {
		case Event::Type::ResourceEmpty:
		case Event::Type::ResourceFull:
		case Event::Type::Alarm:
			return false;
		case Event::Type::EnterShadow:
		case Event::Type::LeaveShadow:
		case Event::Type::EnterInfluence:
		case Event::Type::LeaveInfluence:
			return true;
	}
	return false;
}

// Counts an event of a record at a date; false when that date has given too many at the present time.
auto countAtDate(Schedule::Entry& ioEntry, const double iDate) -> bool {
	if (std::abs(ioEntry.lastDate - iDate) > 0.0) {
		ioEntry.lastDate = iDate;
		ioEntry.repeats = 0;
	}
	return ++ioEntry.repeats <= Schedule::maxEventsAtDate;
}

}// namespace

void onRailsOrbitReplaced(scene::Scene& ioScene, const uint64_t iId) {
	auto* ledger = findLedger(ioScene, iId);
	if (ledger == nullptr || !ledger->isWatching())
		return;
	const auto& record = ioScene.getRailsOrbits().at(iId);
	const double now = ioScene.getRailsTime();
	const double from = isWatchClear(ioScene, iId) ? now : std::max(ledger->watchedTo, std::min(now, record.epoch));
	ledger->arc = record;
	ledger->shadowed.reset();
	ledger->sphere.reset();
	moveWatch(ioScene, *ledger, from);
	markChanged(ioScene, iId, true);
}

void onRailsThrustChanged(scene::Scene& ioScene, const uint64_t iId) {
	auto* ledger = findLedger(ioScene, iId);
	if (ledger == nullptr || !ledger->isWatching())
		return;
	const double from = isWatchClear(ioScene, iId) ? ioScene.getRailsTime() : ledger->watchedTo;
	ledger->arc = ioScene.getRailsOrbits().at(iId);
	moveWatch(ioScene, *ledger, from);
	markChanged(ioScene, iId, true);
}

void forgetRailsLedger(scene::Scene& ioScene, const uint64_t iId) {
	if (ioScene.getRailsLedgers().erase(iId) > 0)
		ioScene.getRailsSchedule().erase(iId);
}

auto PhysicCommand::setRailsResource(scene::Scene& ioScene, const uint64_t iId, const std::string_view iName,
									 const scene::RailsResource& iResource) -> bool {
	if (iName.empty() || !std::isfinite(iResource.amount) || !std::isfinite(iResource.rate) ||
		!std::isfinite(iResource.epoch) || std::isnan(iResource.capacity) || iResource.capacity < 0.0) {
		OWL_CORE_WARN("Physics: Resource '{}' of rails orbit {} refused, a name and numbers are needed.", iName, iId)
		return false;
	}
	auto* ledger = openLedger(ioScene, iId);
	if (ledger == nullptr)
		return false;
	auto& resource = ledger->resources[std::string{iName}];
	resource = iResource;
	resource.amount = std::clamp(iResource.amount, 0.0, iResource.capacity);
	markChanged(ioScene, iId, false);
	return true;
}

auto PhysicCommand::setRailsResourceRate(scene::Scene& ioScene, const uint64_t iId, const std::string_view iName,
										 const double iRate, const std::optional<double> iTime) -> bool {
	auto* ledger = findLedger(ioScene, iId);
	const double time = iTime.value_or(ioScene.getRailsTime());
	if (ledger == nullptr || !std::isfinite(iRate) || !std::isfinite(time))
		return false;
	const auto it = ledger->resources.find(iName);
	if (it == ledger->resources.end())
		return false;
	auto& resource = it->second;
	resource.amount = resource.getAmountAt(time);
	resource.epoch = std::max(resource.epoch, time);
	resource.rate = iRate;
	markChanged(ioScene, iId, false);
	return true;
}

auto PhysicCommand::removeRailsResource(scene::Scene& ioScene, const uint64_t iId, const std::string_view iName)
		-> bool {
	auto* ledger = findLedger(ioScene, iId);
	if (ledger == nullptr)
		return false;
	const auto it = ledger->resources.find(iName);
	if (it == ledger->resources.end())
		return false;
	ledger->resources.erase(it);
	markChanged(ioScene, iId, false);
	return true;
}

void PhysicCommand::readRailsResources(const scene::Scene& iScene, const std::span<const uint64_t> iIds,
									   const std::string_view iName, const std::optional<double> iTime,
									   std::vector<std::optional<scene::RailsResource>>& oResources) {
	const double time = iTime.value_or(iScene.getRailsTime());
	const auto& ledgers = iScene.getRailsLedgers();
	oResources.assign(iIds.size(), std::nullopt);
	for (size_t index = 0; index < iIds.size(); ++index) {
		const auto ledger = ledgers.find(iIds[index]);
		if (ledger == ledgers.end())
			continue;
		const auto resource = ledger->second.resources.find(iName);
		if (resource == ledger->second.resources.end())
			continue;
		auto& read = oResources[index].emplace(resource->second);
		read.amount = resource->second.getAmountAt(time);
		read.epoch = time;
	}
}

auto PhysicCommand::setRailsAlarm(scene::Scene& ioScene, const uint64_t iId, const std::optional<double> iTime)
		-> bool {
	if (iTime && !std::isfinite(*iTime)) {
		OWL_CORE_WARN("Physics: Alarm of rails orbit {} refused, its date is no number.", iId)
		return false;
	}
	auto* ledger = openLedger(ioScene, iId);
	if (ledger == nullptr)
		return false;
	ledger->alarm = iTime;
	markChanged(ioScene, iId, false);
	return true;
}

auto PhysicCommand::watchRailsShadow(scene::Scene& ioScene, const uint64_t iId, const core::UUID iBody,
									 const core::UUID iSun) -> bool {
	if (iBody == core::UUID{0}) {
		if (!ioScene.getRailsOrbits().contains(iId))
			return false;
		if (auto* ledger = findLedger(ioScene, iId); ledger != nullptr) {
			ledger->shadowBody = core::UUID{0};
			ledger->shadowSun = core::UUID{0};
			ledger->shadowed.reset();
			markChanged(ioScene, iId, true);
		}
		return true;
	}
	const scene::Entity body = ioScene.findEntityByUUID(iBody);
	if (shadowRadiusOf(body) <= 0.0 || !shadowSunOf(ioScene, body, iSun)) {
		OWL_CORE_WARN("Physics: Shadow of rails orbit {} not watched: a body with a radius and a sun are needed.", iId)
		return false;
	}
	auto* ledger = openWatch(ioScene, iId);
	if (ledger == nullptr)
		return false;
	ledger->shadowBody = iBody;
	ledger->shadowSun = iSun;
	ledger->shadowed.reset();
	markChanged(ioScene, iId, true);
	return true;
}

auto PhysicCommand::watchRailsInfluence(scene::Scene& ioScene, const uint64_t iId, const bool iWatched) -> bool {
	if (!iWatched) {
		if (!ioScene.getRailsOrbits().contains(iId))
			return false;
		if (auto* ledger = findLedger(ioScene, iId); ledger != nullptr) {
			ledger->influence = false;
			ledger->sphere.reset();
			markChanged(ioScene, iId, true);
		}
		return true;
	}
	auto* ledger = openWatch(ioScene, iId);
	if (ledger == nullptr)
		return false;
	ledger->influence = true;
	ledger->sphere.reset();
	markChanged(ioScene, iId, true);
	return true;
}

auto PhysicCommand::takeRailsEvent(scene::Scene& ioScene) -> std::optional<scene::RailsEvent> {
	if (ioScene.getRailsLedgers().empty())
		return std::nullopt;
	auto& schedule = ioScene.getRailsSchedule();
	const double now = ioScene.getRailsTime();
	schedule.setClock(now);
	while (true) {
		// An unknown date may come before the others: nothing is given until all are known.
		while (!schedule.getChanged().empty())
			if (!listNext(ioScene, *schedule.getChanged().begin(), false))
				return std::nullopt;
		if (schedule.getDates().empty() || schedule.getDates().begin()->first > now)
			return std::nullopt;
		const auto [date, id] = *schedule.getDates().begin();
		auto& entry = schedule.getEntry(id);
		auto* ledger = findLedger(ioScene, id);
		if (ledger == nullptr) {
			schedule.erase(id);
			continue;
		}
		if (!entry.event) {
			moveWatch(ioScene, *ledger, date);
			schedule.invalidate(id, true);
			continue;
		}
		if (!schedule.spendEvent())
			return std::nullopt;
		if (!countAtDate(entry, date)) {
			OWL_CORE_WARN_ONCE("Physics: Rails orbit {} gives events without end at one date, the next ones wait.", id)
			schedule.hold(id);
			continue;
		}
		Event event = *entry.event;
		settleEvent(ioScene, *ledger, event);
		schedule.invalidate(id, isPlaceEvent(event.type));
		return event;
	}
}

auto PhysicCommand::getNextRailsEvent(scene::Scene& ioScene, const uint64_t iId) -> std::optional<scene::RailsEvent> {
	if (!ioScene.getRailsLedgers().contains(iId))
		return std::nullopt;
	auto& schedule = ioScene.getRailsSchedule();
	schedule.setClock(ioScene.getRailsTime());
	if (schedule.getChanged().contains(iId))
		std::ignore = listNext(ioScene, iId, true);
	return ioScene.getRailsLedgers().contains(iId) ? schedule.getEntry(iId).event : std::nullopt;
}

}// namespace owl::physics
