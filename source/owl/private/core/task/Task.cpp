/**
 * @file Task.cpp
 * @author Silmaen
 * @date 01/12/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/task/Task.h"

#include "core/Log.h"

#include <exception>
#include <future>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <utility>

namespace owl::core::task {

namespace {

// What an exception says, for the log.
auto describe(const std::exception_ptr& iError) -> std::string {
	try {
		std::rethrow_exception(iError);
	} catch (const std::exception& error) { return error.what(); } catch (...) {
		return "unknown exception";
	}
}

}// namespace

Task::Task(Action iExec, Action iEnds, Failure iFailed)
	: m_action{[exec = std::move(iExec)](const std::stop_token&) -> void { exec(); }}, m_termination{std::move(iEnds)},
	  m_failure{std::move(iFailed)} {}

Task::Task(CancellableAction iExec, Action iEnds, Failure iFailed)
	: m_action{std::move(iExec)}, m_termination{std::move(iEnds)}, m_failure{std::move(iFailed)} {}

Task::Task(Task&& iOther) noexcept
	: m_state(iOther.m_state), m_priority(iOther.m_priority), m_future(std::move(iOther.m_future)),
	  m_action(std::move(iOther.m_action)), m_termination(std::move(iOther.m_termination)),
	  m_failure(std::move(iOther.m_failure)), m_error(std::move(iOther.m_error)), m_stop(std::move(iOther.m_stop)),
	  m_taskId(iOther.m_taskId) {
	iOther.m_state = State::Waiting;
}

Task::~Task() {
	if (m_state == State::Running)
		m_future.wait();
}

void Task::poll() {
	if (m_state != State::Running || m_future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
		return;
	try {
		m_future.get();
	} catch (...) { m_error = std::current_exception(); }
	if (m_error) {
		m_state = State::Failed;
		if (m_failure)
			m_failure(m_error);
		else
			OWL_CORE_ERROR("Task {}: the action failed: {}.", m_taskId, describe(m_error))
		return;
	}
	if (m_stop.stop_requested()) {
		m_state = State::Cancelled;
		return;
	}
	m_termination();
	m_state = State::Terminated;
}

}// namespace owl::core::task
