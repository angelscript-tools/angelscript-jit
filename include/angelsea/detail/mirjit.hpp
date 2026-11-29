// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include <angelscript.h>
#include <angelsea/config.hpp>
#include <angelsea/detail/bytecode2c.hpp>
#include <angelsea/detail/debug.hpp>
#include <angelsea/fnconfig.hpp>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <utility>

#ifndef ASEA_NO_MIR
#define ASEA_NO_MIR 0
#endif

#if !ASEA_NO_MIR
extern "C" {
#include <c2mir/c2mir.h>
#include <mir-alloc.h>
#include <mir-code-alloc.h>
#include <mir-gen.h>
#include <mir.h>
}
#endif

namespace angelsea::detail {

#if !ASEA_NO_MIR
class Mir {
	public:
	explicit Mir(MIR_context_t ctx) : m_ctx{ctx} {}
	Mir(MIR_alloc_t alloc = nullptr, MIR_code_alloc_t code_alloc = nullptr);
	~Mir();

	Mir(const Mir&)            = delete;
	Mir& operator=(const Mir&) = delete;

	Mir(Mir&& other) : m_ctx(std::exchange(other.m_ctx, nullptr)) {}
	Mir& operator=(Mir&& other) {
		std::swap(m_ctx, other.m_ctx);
		return *this;
	}

	operator MIR_context_t() { return m_ctx; }

	private:
	MIR_context_t m_ctx;
};

class C2Mir {
	public:
	C2Mir(Mir& mir);
	~C2Mir();

	C2Mir(const C2Mir&)            = delete;
	C2Mir& operator=(const C2Mir&) = delete;

	private:
	MIR_context_t m_ctx;
};

#endif // !ASEA_NO_MIR

class MirJit;
struct AsyncMirBatch;

struct LazyMirFunction {
	MirJit*                 jit_engine;
	std::optional<FnConfig> fn_config;
	asIScriptFunction*      script_function;
	std::size_t             hits_before_compile;
};

struct AsyncMirFunction {
	AsyncMirBatch*                            batch;
	asIScriptFunction*                        script_function;
	std::vector<std::pair<asPWORD*, asPWORD>> jit_entry_args;
	std::string                               c_name;
	asJITFunction                            jit_function = nullptr;
};

struct AsyncMirBatch {
	MirJit*                                   jit_engine;
	std::vector<AsyncMirFunction>             functions;
	std::vector<std::pair<std::string, void*>> deferred_bindings;
	TranspiledCode                            c_source;
	std::string                               pretty_name;
	bool                                      compiled = false;
	std::atomic<bool>                         ready{false};
};

class MirJit {
	public:
	MirJit(const JitConfig& config, asIScriptEngine& engine);
	~MirJit();
	// TODO: unregister all methods on shutdown, or provide a method to do so at least

	MirJit(const MirJit&)            = delete;
	MirJit& operator=(const MirJit&) = delete;

	const JitConfig& config() const { return m_config; }
	asIScriptEngine& engine() { return *m_engine; }

	void register_function(asIScriptFunction& script_function);
	void unregister_function(asIScriptFunction& script_function);

	void bind_engine_globals(asIScriptEngine& engine);

	/// Translates every script function and method of \p module to one C translation unit (AOT input). Returns the C
	/// source and a manifest with one line per extern symbol: `c_name<TAB>kind<TAB>key`. Returns false when the module
	/// has no function that could be translated.
	/// Installs functions with matching bytecode, direct dependencies and externs in \p module and the engine.
	/// Returns the number of compiled entries installed.
	[[nodiscard]] std::size_t load_aot(asIScriptModule& module, const char* library_path, const char* manifest_path);

	[[nodiscard]] bool export_module_c(asIScriptModule& module, std::string& c_source, std::string& manifest);

	/// Triggers C translation of a lazily-compiled function. Returns `true` if the translation was actually triggered
	/// (as it can be skipped in certain circumstances), `false` if compilation was permanently cancelled or temporarily
	/// postponed.
	[[nodiscard]] bool translate_lazy_function(asIScriptFunction& fn);
	void               link_ready_functions();

	/// Configure a JIT entry callback to a function, where the asPWORD arg will be equal to `ud`
	void setup_jit_callback(asIScriptFunction& function, asJITFunction callback, void* ud, bool ignore_unregister);

	using CompileFunc = void(void* ud);
	void set_compile_callback(std::function<void(CompileFunc*, void*)> callback) {
		m_compile_callback = std::move(callback);
	}

	void set_fn_config_request_callback(std::function<FnConfig(asIScriptFunction&)> callback, bool manual_discovery) {
		m_request_fn_config_callback = std::move(callback);
		m_fn_config_manual_discovery = manual_discovery;
	}

	void discover_fn_config();

	private:
	void queue_eager_function(asIScriptFunction& fn);
	bool prepare_pending_function(asIScriptFunction& fn);
	void translate_pending_batch(std::vector<asIScriptFunction*> functions);
	void submit_batch(std::span<asIScriptFunction* const> functions);
	void codegen_async_batch(AsyncMirBatch& batch);
#if !ASEA_NO_MIR
	bool compile_batch(AsyncMirBatch& batch);
#endif
	void link_function(AsyncMirFunction& fn);
	void track_function(asIScriptFunction& fn);
	void forget_function(asIScriptFunction& fn);
	void track_direct_group(std::span<asIScriptFunction* const> functions);

	JitConfig        m_config;
	asIScriptEngine* m_engine;

#if !ASEA_NO_MIR
	Mir        m_mir;
#endif
	std::mutex m_mir_lock;

	BytecodeToC m_c_generator;

	std::unordered_map<asIScriptFunction*, LazyMirFunction> m_lazy_functions;

	// Each pending entry aliases its owning batch, which the worker can finish without accessing script functions.
	std::unordered_map<asIScriptFunction*, std::shared_ptr<AsyncMirFunction>> m_async_functions;
	// Native cross-function calls share a lifetime in both pending MIR batches and installed MIR/AOT code.
	std::unordered_map<asIScriptFunction*, std::shared_ptr<std::vector<asIScriptFunction*>>> m_direct_groups;
	std::mutex m_async_finalize_mutex;

#if !ASEA_JIT_INTERFACE_V2
	struct FunctionCleanup {
		std::mutex mutex;
		MirJit*    owner = nullptr;
	};
	std::shared_ptr<FunctionCleanup> m_function_cleanup = std::make_shared<FunctionCleanup>();
#endif

	std::mutex              m_termination_mutex;
	std::condition_variable m_termination_cv;
	std::atomic<int>        m_terminating_threads;

	std::function<void(CompileFunc*, void*)>    m_compile_callback;
	std::function<FnConfig(asIScriptFunction&)> m_request_fn_config_callback;
	bool                                        m_fn_config_manual_discovery = false;

	/// slight hack: when we SetJITFunction, AS calls our CleanFunction; but we do *not* want this to happen, because we
	/// use several temporary JIT functions, and we don't want to destroy any of our references to it during that time!
	asIScriptFunction* m_ignore_unregister;

	bool m_registered_engine_globals;

	// std::unordered_map<asIScriptFunction*, MirFunction> m_jit_functions;
};

} // namespace angelsea::detail
