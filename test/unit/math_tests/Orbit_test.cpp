/**
 * @file Orbit_test.cpp
 * @author Silmaen
 * @date 06/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/Orbit.h>

#include <cmath>
#include <numbers>

using namespace owl::math;

namespace {

constexpr double g_Mu = 4000.0;

auto energy(const OrbitState& iState, const double iMu) -> double {
	return 0.5 * iState.velocity.normSq() - iMu / iState.position.norm();
}

auto circular(const double iRadius) -> OrbitState {
	return {.position = {iRadius, 0.0, 0.0}, .velocity = {0.0, std::sqrt(g_Mu / iRadius), 0.0}};
}

auto period(const double iSemiMajorAxis) -> double {
	return 2.0 * std::numbers::pi * std::sqrt(iSemiMajorAxis * iSemiMajorAxis * iSemiMajorAxis / g_Mu);
}

}// namespace

TEST(Orbit, CircularOrbitTurnsAQuarterInAQuarterPeriod) {
	const auto state = propagateKepler(circular(100.0), g_Mu, period(100.0) * 0.25);
	EXPECT_NEAR(state.position.x(), 0.0, 1e-6);
	EXPECT_NEAR(state.position.y(), 100.0, 1e-6);
	EXPECT_NEAR(state.velocity.x(), -std::sqrt(g_Mu / 100.0), 1e-8);
	EXPECT_NEAR(state.velocity.y(), 0.0, 1e-8);
}

TEST(Orbit, EllipseComesBackAfterManyPeriods) {
	const OrbitState start{.position = {80.0, 10.0, 5.0}, .velocity = {-1.5, 7.0, 0.5}};
	const double alpha = 2.0 / start.position.norm() - start.velocity.normSq() / g_Mu;
	ASSERT_GT(alpha, 0.0);
	const auto state = propagateKepler(start, g_Mu, period(1.0 / alpha) * 1000.0);
	EXPECT_NEAR(state.position.x(), start.position.x(), 1e-5);
	EXPECT_NEAR(state.position.y(), start.position.y(), 1e-5);
	EXPECT_NEAR(state.position.z(), start.position.z(), 1e-5);
	EXPECT_NEAR(energy(state, g_Mu), energy(start, g_Mu), 1e-9);
}

TEST(Orbit, HyperbolaKeepsItsEnergyAndAngularMomentum) {
	const OrbitState start{.position = {50.0, 0.0, 0.0}, .velocity = {2.0, 20.0, 0.0}};
	ASSERT_GT(energy(start, g_Mu), 0.0);
	const auto state = propagateKepler(start, g_Mu, 30.0);
	EXPECT_NEAR(energy(state, g_Mu), energy(start, g_Mu), 1e-9);
	const auto momentum = [](const OrbitState& iState) -> double {
		return iState.position.x() * iState.velocity.y() - iState.position.y() * iState.velocity.x();
	};
	EXPECT_NEAR(momentum(state), momentum(start), 1e-8);
	EXPECT_GT(state.position.norm(), start.position.norm());
}

TEST(Orbit, GoingBackInTimeReturnsToTheStart) {
	const OrbitState start{.position = {60.0, 20.0, 0.0}, .velocity = {-3.0, 6.0, 1.0}};
	const auto back = propagateKepler(propagateKepler(start, g_Mu, 12.5), g_Mu, -12.5);
	EXPECT_NEAR(back.position.x(), start.position.x(), 1e-7);
	EXPECT_NEAR(back.position.y(), start.position.y(), 1e-7);
	EXPECT_NEAR(back.velocity.z(), start.velocity.z(), 1e-9);
}

TEST(Orbit, WithoutAttractorTheBodyGoesStraight) {
	const OrbitState start{.position = {1.0, 2.0, 3.0}, .velocity = {1.0, 0.0, -1.0}};
	const auto state = propagateKepler(start, 0.0, 2.0);
	EXPECT_DOUBLE_EQ(state.position.x(), 3.0);
	EXPECT_DOUBLE_EQ(state.position.z(), 1.0);
	const auto centred = propagateKepler({.position = {0.0, 0.0, 0.0}, .velocity = {1.0, 0.0, 0.0}}, g_Mu, 1.0);
	EXPECT_DOUBLE_EQ(centred.position.x(), 1.0);
}

TEST(Orbit, UniformPullDrawsAParabola) {
	const auto state =
			propagateUniform({.position = {0.0, 0.0, 0.0}, .velocity = {2.0, 10.0, 0.0}}, {0.0, -10.0, 0.0}, 2.0);
	EXPECT_DOUBLE_EQ(state.position.x(), 4.0);
	EXPECT_DOUBLE_EQ(state.position.y(), 0.0);
	EXPECT_DOUBLE_EQ(state.velocity.y(), -10.0);
}

TEST(Orbit, SameInputsGiveTheSameBits) {
	const OrbitState start{.position = {70.0, -15.0, 3.0}, .velocity = {2.5, 6.5, -0.25}};
	const auto first = propagateKepler(start, g_Mu, 123.456);
	const auto second = propagateKepler(start, g_Mu, 123.456);
	EXPECT_EQ(first.position.x(), second.position.x());
	EXPECT_EQ(first.velocity.y(), second.velocity.y());
}

namespace {

void expectSameState(const OrbitState& iA, const OrbitState& iB, const double iPositionTolerance,
					 const double iVelocityTolerance) {
	EXPECT_NEAR(iA.position.x(), iB.position.x(), iPositionTolerance);
	EXPECT_NEAR(iA.position.y(), iB.position.y(), iPositionTolerance);
	EXPECT_NEAR(iA.position.z(), iB.position.z(), iPositionTolerance);
	EXPECT_NEAR(iA.velocity.x(), iB.velocity.x(), iVelocityTolerance);
	EXPECT_NEAR(iA.velocity.y(), iB.velocity.y(), iVelocityTolerance);
	EXPECT_NEAR(iA.velocity.z(), iB.velocity.z(), iVelocityTolerance);
}

}// namespace

TEST(OrbitElements, CircularEquatorialOrbitOfTheYUpWorld) {
	// On XZ, turning counter-clockwise seen from +Y: from +X toward -Z.
	const double radius = 100.0;
	const OrbitState state{.position = {radius, 0.0, 0.0}, .velocity = {0.0, 0.0, -std::sqrt(g_Mu / radius)}};
	const auto elements = toOrbitElements(state, g_Mu);
	EXPECT_NEAR(elements.semiMajorAxis, radius, 1e-9);
	EXPECT_NEAR(elements.eccentricity, 0.0, 1e-9);
	EXPECT_NEAR(elements.inclination, 0.0, 1e-12);
	EXPECT_NEAR(elements.meanAnomaly, 0.0, 1e-12);
	EXPECT_TRUE(elements.isClosed());
	EXPECT_NEAR(elements.getPeriapsis(), radius, 1e-9);
	EXPECT_NEAR(elements.getApoapsis(), radius, 1e-9);
	EXPECT_NEAR(elements.getPeriod(g_Mu), period(radius), 1e-9);
	expectSameState(toOrbitState(elements, g_Mu), state, 1e-9, 1e-12);
}

TEST(OrbitElements, RetrogradeOrbitHasInclinationAbovePiOverTwo) {
	const double radius = 100.0;
	const OrbitState state{.position = {radius, 0.0, 0.0}, .velocity = {0.0, 0.0, std::sqrt(g_Mu / radius)}};
	const auto elements = toOrbitElements(state, g_Mu);
	EXPECT_NEAR(elements.inclination, std::numbers::pi, 1e-9);
	expectSameState(toOrbitState(elements, g_Mu), state, 1e-9, 1e-12);
}

TEST(OrbitElements, InclinedEllipseRoundTrips) {
	const OrbitState state{.position = {80.0, 10.0, 5.0}, .velocity = {-1.5, 7.0, 0.5}};
	const auto elements = toOrbitElements(state, g_Mu);
	EXPECT_TRUE(elements.isClosed());
	EXPECT_GT(elements.eccentricity, 0.0);
	EXPECT_GT(elements.inclination, 0.0);
	EXPECT_LT(elements.getPeriapsis(), elements.getApoapsis());
	expectSameState(toOrbitState(elements, g_Mu), state, 1e-8, 1e-10);
}

TEST(OrbitElements, ElementsRoundTrip) {
	const OrbitElements elements{.semiMajorAxis = 250.0,
								 .eccentricity = 0.3,
								 .inclination = 0.7,
								 .ascendingNode = 1.1,
								 .periapsisArgument = 2.3,
								 .meanAnomaly = 4.0};
	const auto back = toOrbitElements(toOrbitState(elements, g_Mu), g_Mu);
	EXPECT_NEAR(back.semiMajorAxis, elements.semiMajorAxis, 1e-8);
	EXPECT_NEAR(back.eccentricity, elements.eccentricity, 1e-12);
	EXPECT_NEAR(back.inclination, elements.inclination, 1e-12);
	EXPECT_NEAR(back.ascendingNode, elements.ascendingNode, 1e-12);
	EXPECT_NEAR(back.periapsisArgument, elements.periapsisArgument, 1e-10);
	EXPECT_NEAR(back.meanAnomaly, elements.meanAnomaly, 1e-10);
}

TEST(OrbitElements, HyperbolaRoundTrips) {
	const OrbitState state{.position = {50.0, 0.0, 3.0}, .velocity = {2.0, 1.0, -20.0}};
	const auto elements = toOrbitElements(state, g_Mu);
	EXPECT_FALSE(elements.isClosed());
	EXPECT_LT(elements.semiMajorAxis, 0.0);
	EXPECT_TRUE(std::isinf(elements.getApoapsis()));
	EXPECT_TRUE(std::isinf(elements.getPeriod(g_Mu)));
	EXPECT_GT(elements.getPeriapsis(), 0.0);
	expectSameState(toOrbitState(elements, g_Mu), state, 1e-8, 1e-10);
}

TEST(OrbitElements, AdvanceMatchesThePropagation) {
	const OrbitState state{.position = {80.0, 10.0, 5.0}, .velocity = {-1.5, 7.0, 0.5}};
	const auto elements = toOrbitElements(state, g_Mu);
	for (const double seconds: {0.5, 17.0, 1234.5, -40.0}) {
		const auto advanced = toOrbitState(advanceOrbit(elements, g_Mu, seconds), g_Mu);
		expectSameState(advanced, propagateKepler(state, g_Mu, seconds), 1e-6, 1e-8);
	}
	const auto hyperbola = OrbitState{.position = {50.0, 0.0, 3.0}, .velocity = {2.0, 1.0, -20.0}};
	const auto open = toOrbitElements(hyperbola, g_Mu);
	expectSameState(toOrbitState(advanceOrbit(open, g_Mu, 12.0), g_Mu), propagateKepler(hyperbola, g_Mu, 12.0), 1e-6,
					1e-8);
}

TEST(OrbitElements, TrueAnomalyIsZeroAtPeriapsisAndPiAtApoapsis) {
	OrbitElements elements{.semiMajorAxis = 200.0, .eccentricity = 0.5};
	EXPECT_NEAR(elements.getTrueAnomaly(), 0.0, 1e-12);
	elements.meanAnomaly = std::numbers::pi;
	EXPECT_NEAR(std::abs(elements.getTrueAnomaly()), std::numbers::pi, 1e-9);
	EXPECT_NEAR(toOrbitState(elements, g_Mu).position.norm(), elements.getApoapsis(), 1e-8);
}

TEST(OrbitElements, TwoDimensionalFrame) {
	const OrbitFrame plane{.reference = {1.0, 0.0, 0.0}, .pole = {0.0, 0.0, 1.0}};
	const OrbitState state = circular(100.0);
	const auto elements = toOrbitElements(state, g_Mu, plane);
	EXPECT_NEAR(elements.inclination, 0.0, 1e-12);
	expectSameState(toOrbitState(elements, g_Mu, plane), state, 1e-9, 1e-12);
}

TEST(OrbitElements, DegenerateInputs) {
	const auto none = toOrbitElements({}, g_Mu);
	EXPECT_EQ(none.eccentricity, 0.0);
	const auto radial = toOrbitElements({.position = {10.0, 0.0, 0.0}, .velocity = {1.0, 0.0, 0.0}}, g_Mu);
	EXPECT_TRUE(std::isfinite(radial.eccentricity));
	const auto state = toOrbitState({}, 0.0);
	EXPECT_EQ(state.position.norm(), 0.0);
	EXPECT_EQ(OrbitElements{}.getMeanMotion(0.0), 0.0);
}

TEST(OrbitElements, SphereOfInfluence) {
	// Earth and Moon: about 66 000 km.
	const double soi = sphereOfInfluence(384'400'000.0, 4.9048695e12, 3.986004418e14);
	EXPECT_NEAR(soi / 1000.0, 66'100.0, 200.0);
	EXPECT_TRUE(std::isinf(sphereOfInfluence(1.0, 1.0, 0.0)));
	EXPECT_EQ(sphereOfInfluence(1.0, 0.0, 1.0), 0.0);
}
