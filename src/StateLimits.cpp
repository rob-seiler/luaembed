#include <detail/StateLimits.hpp>
#include <lua/lua.hpp>

#include "Limits.hpp"

namespace Lua {

void Limits::setInstructionBudget(std::uint64_t instructions) {
	m_context->instructionBudget = instructions;
	m_context->budgetLeft = instructions;
	detail::applyHook(m_context, m_state);
}

std::uint64_t Limits::instructionBudget() const noexcept {
	return m_context->instructionBudget;
}

void Limits::setMemoryLimit(std::size_t bytes) {
	detail::trackMemory(m_context); // no-op for owned States (tracked from the start)
	m_context->memory->limit = bytes;
}

std::size_t Limits::memoryLimit() const noexcept {
	const detail::MemoryTracker* mem = m_context->memory;
	return mem != nullptr ? mem->limit : 0;
}

std::size_t Limits::memoryUsed() const noexcept {
	if (m_context->memory != nullptr) return m_context->memory->used;
	lua_State* L = m_context->state;
	// A tracker an earlier wrapper of this VM left behind (detached) still
	// counts every block: the count setMemoryLimit will adopt.
	void* ud = nullptr;
	if (lua_getallocf(L, &ud) == &detail::limitedAlloc) {
		return static_cast<const detail::MemoryTracker*>(ud)->used;
	}
	// A wrapped foreign VM before setMemoryLimit: Lua's count (without
	// external strings, which Lua 5.5's string buffers make).
	return static_cast<std::size_t>(lua_gc(L, LUA_GCCOUNT)) * 1024 +
	       static_cast<std::size_t>(lua_gc(L, LUA_GCCOUNTB));
}

void Limits::setInterruptible(bool on) {
	m_context->interruptible = on;
	detail::applyHook(m_context, m_state);
}

bool Limits::interruptible() const noexcept {
	return m_context->interruptible;
}

void Limits::interrupt() noexcept {
	// Only the flag: lua_sethook from another thread races with the running VM
	// (it walks and writes the thread's CallInfo chain). The count hook the
	// executing thread installed (setInterruptible) picks the flag up.
	m_context->interruptRequested.store(true, std::memory_order_relaxed);
}

} // namespace Lua
