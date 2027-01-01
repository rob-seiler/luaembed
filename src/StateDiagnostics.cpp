#include <detail/StateDiagnostics.hpp>
#include <lua/lua.hpp>

#include "Limits.hpp"

#include <stdexcept>

namespace Lua {

void Diagnostics::setLogger(std::unique_ptr<ErrorLogger> logger) {
	m_context->policy.logger = std::move(logger);
}

void Diagnostics::setErrorHandler(std::unique_ptr<ErrorHandler> handler) {
	m_context->policy.handler = std::move(handler);
}

void Diagnostics::setWarningLogger(std::unique_ptr<WarningLogger> logger) {
	auto& w = m_context->warning;
	w.logger = std::move(logger);
	w.buffer.clear();
	w.inProgress = false;
	w.currentIsSingle = false;
	if (w.logger) {
		// Installing a logger is the opt-in that enables warnings — Lua
		// starts the system disabled. Scripts can still flip via @off.
		w.enabled = true;
		lua_setwarnf(m_context->state, &detail::warningTrampoline, &w);
	} else {
		w.enabled = false;
		lua_setwarnf(m_context->state, nullptr, nullptr);
	}
}

void Diagnostics::setTracebackEnabled(bool enabled) noexcept {
	m_context->tracebackEnabled = enabled;
}

bool Diagnostics::tracebackEnabled() const noexcept {
	return m_context->tracebackEnabled;
}

void Diagnostics::registerDebugHook(detail::DebugHook hook, int mask, int count) {
	// Owner-only so the hook is tied to a clear lifetime: that State's
	// destructor tears it down before any captured references can dangle.
	if (!m_isMain) {
		throw std::logic_error(
			"diagnostics.registerDebugHook requires the main State for this lua_State — the "
			"wrapper that first registered the context. Subsequent wrappers around the same "
			"VM share its state but cannot register per-instance callbacks.");
	}
	m_context->debugHook = std::move(hook);
	m_context->debugMask = m_context->debugHook ? mask : 0;
	m_context->debugCount = count;
	m_context->debugCountLeft = count;
	// One VM hook serves the user hook, instruction budget and interrupt.
	detail::applyHook(m_context);
}

} // namespace Lua
