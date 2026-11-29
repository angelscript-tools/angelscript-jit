// SPDX-License-Identifier: BSD-2-Clause

#include "common.hpp"

#include <cstdio>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if !defined(ASEA_NO_MIR)
#include <as_scriptfunction.h>
#endif

namespace {
void edit_caller_local() {
	auto& ctx = *asGetActiveContext();
	if (auto* caller = ctx.GetFunction(1); caller != nullptr) {
		for (asUINT i = 0; i < caller->GetVarCount(); ++i) {
			const char* name = nullptr;
			if (caller->GetVar(i, &name) >= 0 && name != nullptr && std::string_view{name} == "preserved") {
				if (auto* value = static_cast<std::int32_t*>(ctx.GetAddressOfVar(i, 1)); value != nullptr) {
					out << *value << '\n';
					*value += 20;
					return;
				}
			}
		}
	}
	ctx.SetException("caller local is unavailable");
}

void suspend_execution() { asGetActiveContext()->Suspend(); }
} // namespace

TEST_CASE("indirect calls preserve live register locals", "[reglocals]") {
	const auto [entry, expected] = GENERATE(table<const char*, const char*>({
	    {"void testInterface()", "48\n14\n11\n15\n"},
	    {"void testHandle()", "26\n31\n8\n18\n"},
	    {"void testDelegate()", "37\n42\n8\n18\n"},
	    {"void testException()", "caught handle\n11\n16\n8\n18\n"},
	    {"void testNullInterface()", "caught interface\n15\n14\n11\n10\n"},
	    {"void testNullHandle()", "caught handle\n11\n16\n8\n18\n"},
	}));
	CAPTURE(entry);

	const char* path = "scripts/reglocals_indirect.as";
	EngineContext vm{get_interpreter_test_config()};
	const auto vm_output = run(vm, path, entry);
	REQUIRE(vm_output == expected);
	REQUIRE(run(path, entry) == vm_output);
}

TEST_CASE("indirect script calls prepare callee frames", "[scriptcalls]") {
	const auto [entry, expected] = GENERATE(table<const char*, const char*>({
	    {"void testInterface()", "14\n"},
	    {"void testFuncdefLoop()", "27\n"},
	    {"void testDelegate()", "10\n"},
	    {"void testStackGrowth()", "2048\n"},
	    {"void testException()", "caught\n12\n"},
	}));
	CAPTURE(entry);

	const char* path = "scripts/indirect_call_frames.as";
	EngineContext vm{get_interpreter_test_config()};
	const auto vm_output = run(vm, path, entry);
	REQUIRE(vm_output == expected);
	REQUIRE(run(path, entry) == vm_output);
}

TEST_CASE("direct script calls agree with the interpreter", "[scriptcalls]") {
	const auto [entry, expected] = GENERATE(table<const char*, const char*>({
	    {"void testMutualRecursion()", "even\neven\n"},
	    {"void testDeepMutualRecursion()", "odd\n"},
	    {"void testThreeFunctionChain()", "39\n"},
	    {"void testDirectObjects()", "12\n"},
	    {"void testDirectException()", "caught\n12\n20\n"},
	}));
	CAPTURE(entry);

	const char* path = "scripts/direct_call_frames.as";
	EngineContext vm{get_interpreter_test_config()};
	const auto vm_output = run(vm, path, entry);
	REQUIRE(vm_output == expected);
	REQUIRE(run(path, entry) == vm_output);
}

#if !defined(ASEA_NO_MIR)
namespace {
constexpr char direct_chain[] = R"(
    int chainLeaf(int value) { return value * value + 3; }
    int chainMiddle(int value) { return value + 5 + chainLeaf(value); }
    int chainTop(int value) { return value + 7 + chainMiddle(value); }
    void main() { print(int64(chainTop(4))); }
)";

asIScriptModule& build_script(EngineContext& context, const char* name, const char* script) {
	auto* module = context.engine->GetModule(name, asGM_ALWAYS_CREATE);
	REQUIRE(module != nullptr);
	REQUIRE(module->AddScriptSection(name, script) >= 0);
	REQUIRE(module->Build() >= 0);
	return *module;
}

asCScriptFunction& script_function(asIScriptModule& module, const char* decl) {
	auto* function = static_cast<asCScriptFunction*>(module.GetFunctionByDecl(decl));
	REQUIRE(function != nullptr);
	return *function;
}
} // namespace

TEST_CASE("eager direct callees can fall back inside a batch", "[scriptcalls]") {
	const char* entry = "void main()";
	EngineContext vm{get_interpreter_test_config()};
	auto& vm_module = build_script(vm, "vm_chain", direct_chain);
	out = {};
	vm.run(vm_module, entry);
	const auto vm_output = out.str();
	REQUIRE(vm_output == "39\n");

	auto config = get_test_jit_config();
#ifndef ASEA_NO_DEBUG
	// Only the leaf multiplies two variables. Its callers must yield with their frames available to the VM.
	config.debug.fallback_after_instruction = asBC_MULi;
	std::FILE* dump_file = nullptr;
#ifdef _MSC_VER
	REQUIRE(tmpfile_s(&dump_file) == 0);
#else
	dump_file = std::tmpfile();
#endif
	const std::unique_ptr<std::FILE, decltype(&std::fclose)> dump{dump_file, std::fclose};
	REQUIRE(dump != nullptr);
	config.debug.dump_c_code = true;
	config.debug.dump_c_code_file = dump.get();
#endif
	int compile_jobs = 0;
	EngineContext jit{config};
	jit.jit.SetCompileCallback([&](auto* compile, void* data) {
		++compile_jobs;
		compile(data);
	});
	auto& module = build_script(jit, "jit_chain", direct_chain);
	REQUIRE(compile_jobs == 1);
#ifndef ASEA_NO_DEBUG
	std::rewind(dump.get());
	std::string c_source;
	for (char line[512]; std::fgets(line, sizeof(line), dump.get()) != nullptr;) {
		c_source += line;
	}
	const auto definition = [&](std::string_view decl) {
		const auto comment = c_source.find(std::string{decl} + " */");
		REQUIRE(comment != std::string::npos);
		const auto begin = c_source.find("\nvoid ", comment);
		REQUIRE(begin != std::string::npos);
		return begin + std::string_view{"\nvoid "}.size();
	};
	const auto leaf = definition("int chainLeaf(int value)");
	const auto caller = definition("int chainMiddle(int value)");
	const auto caller_end = c_source.find("\n}", caller);
	REQUIRE(caller_end != std::string::npos);
	const auto leaf_end = c_source.find('(', leaf);
	REQUIRE(leaf_end != std::string::npos);
	const auto leaf_call = c_source.substr(leaf, leaf_end - leaf) + "(_regs, 1);";
	REQUIRE(c_source.substr(caller, caller_end - caller).find(leaf_call) != std::string::npos);
#endif
	const auto get_entry = [&](const char* decl) {
		const auto fn = script_function(module, decl).scriptData->jitFunction;
		REQUIRE(fn != nullptr);
		return fn;
	};
	const auto pending = get_entry(entry);
	out = {};
	jit.run(module, entry);
	REQUIRE(out.str() == vm_output);
	REQUIRE(compile_jobs == 1);
	REQUIRE(get_entry(entry) != pending);
	REQUIRE(get_entry("int chainTop(int)") != pending);
	REQUIRE(get_entry("int chainMiddle(int)") != pending);
	REQUIRE(get_entry("int chainLeaf(int)") != pending);
}

#if ANGELSCRIPT_VERSION >= 23501
TEST_CASE("standalone eager compilation submits a function with a lambda", "[scriptcalls]") {
	EngineContext jit;
	auto& module = build_script(jit, "standalone", "funcdef int Operation(int);");
	int compile_jobs = 0;
	jit.jit.SetCompileCallback([&](auto* compile, void* data) {
		++compile_jobs;
		compile(data);
	});
	const char* script = R"(
	    void main() {
	        Operation@ add = function(value) { return value + 1; };
	        print(int64(add(4)));
	    }
	)";
	REQUIRE(module.CompileFunction("standalone", script, 0, asCOMP_ADD_TO_MODULE, nullptr) >= 0);
	REQUIRE(compile_jobs == 1);
	out = {};
	jit.run(module, "void main()");
	REQUIRE(out.str() == "5\n");
}
#endif

#if ASEA_JIT_INTERFACE_V2
TEST_CASE("disabling a callee invalidates its direct batch", "[scriptcalls]") {
	const bool installed = GENERATE(false, true);
	EngineContext jit;
	auto& module = build_script(jit, "disable_chain", direct_chain);
	auto& caller = script_function(module, "void main()");
	auto& callee = script_function(module, "int chainLeaf(int)");
	const auto pending = caller.scriptData->jitFunction;
	REQUIRE(pending != nullptr);
	if (installed) {
		jit.run(module, "void main()");
		REQUIRE(caller.scriptData->jitFunction != nullptr);
		REQUIRE(caller.scriptData->jitFunction != pending);
		REQUIRE(callee.scriptData->jitFunction != nullptr);
	}
	REQUIRE(callee.SetJITFunction(nullptr) >= 0);
	REQUIRE(caller.scriptData->jitFunction == nullptr);
	out = {};
	jit.run(module, "void main()");
	REQUIRE(out.str() == "39\n");
	REQUIRE(callee.scriptData->jitFunction == nullptr);
	REQUIRE(caller.scriptData->jitFunction == nullptr);
}
#endif

TEST_CASE("manual discovery keeps shared callees outside direct batches", "[scriptcalls]") {
	int compile_jobs = 0;
	bool disable_leaf = false;
	EngineContext jit;
	jit.jit.SetCompileCallback([&](auto* compile, void* data) {
		++compile_jobs;
		compile(data);
	});
	jit.jit.SetFnConfigRequestCallback([&](asIScriptFunction& fn) {
		angelsea::FnConfig config{};
		config.disable_jit = disable_leaf && std::string_view{fn.GetName()} == "sharedLeaf";
		return config;
	}, true);
	auto& module = build_script(jit, "shared_calls", R"(
	    shared int sharedLeaf(int value) { return value + 1; }
	    shared void sharedCaller() { print(int64(sharedLeaf(4))); }
	)");
	jit.jit.DiscoverFnConfig();
	REQUIRE(compile_jobs == 2);
	out = {};
	jit.run(module, "void sharedCaller()");
	REQUIRE(out.str() == "5\n");
	auto& caller = script_function(module, "void sharedCaller()");
	auto& callee = script_function(module, "int sharedLeaf(int)");
	const auto native_caller = caller.scriptData->jitFunction;
	REQUIRE(native_caller != nullptr);
	REQUIRE(callee.scriptData->jitFunction != nullptr);

	disable_leaf = true;
	build_script(jit, "reuse_shared_leaf", "shared int sharedLeaf(int value) { return value + 1; }");
	jit.jit.DiscoverFnConfig();
	REQUIRE(compile_jobs == 2);
	REQUIRE(callee.scriptData->jitFunction == nullptr);
	REQUIRE(caller.scriptData->jitFunction == native_caller);
	out = {};
	jit.run(module, "void sharedCaller()");
	REQUIRE(out.str() == "5\n");
}

TEST_CASE("discarding a module retires its pending native entries", "[scriptcalls]") {
	EngineContext jit;
	struct Jobs {
		std::vector<std::pair<angelsea::Jit::CompileFunc*, void*>> pending;
		void finish() {
			for (const auto& [compile, data] : pending) {
				compile(data);
			}
			pending.clear();
		}
		~Jobs() { finish(); }
	} jobs;
	jit.jit.SetCompileCallback([&](auto* compile, void* data) { jobs.pending.emplace_back(compile, data); });
	auto& discarded = build_script(jit, "discarded", direct_chain);
	auto& active = build_script(jit, "active", direct_chain);
	REQUIRE(jobs.pending.size() == 2);
	discarded.Discard();
	jobs.finish();
	out = {};
	jit.run(active, "void main()");
	REQUIRE(out.str() == "39\n");
}

#if !ASEA_JIT_INTERFACE_V2
TEST_CASE("V1 module discard tolerates a detached and destroyed JIT", "[scriptcalls]") {
	const bool disable_jit = GENERATE(false, true);
	bool function_destroyed = false;
	const auto release_engine = [](asIScriptEngine* engine) { engine->ShutDownAndRelease(); };
	std::unique_ptr<asIScriptEngine, decltype(release_engine)> engine{asCreateScriptEngine(), release_engine};
	REQUIRE(engine != nullptr);
	REQUIRE(engine->SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, true) >= 0);
	auto config = get_test_jit_config();
	config.triggers.eager = false;
	const auto detach_jit = [&](angelsea::Jit* jit) {
		engine->SetJITCompiler(nullptr);
		delete jit;
	};
	std::unique_ptr<angelsea::Jit, decltype(detach_jit)> jit{new angelsea::Jit(config, *engine), detach_jit};
	jit->SetFnConfigRequestCallback([disable_jit](asIScriptFunction&) {
		angelsea::FnConfig fn_config{};
		fn_config.disable_jit = disable_jit;
		return fn_config;
	}, false);
	REQUIRE(engine->SetJITCompiler(jit.get()) >= 0);
	auto* module = engine->GetModule("detach_v1", asGM_ALWAYS_CREATE);
	REQUIRE(module != nullptr);
	REQUIRE(module->AddScriptSection("detach_v1", "int probe() { return 7; }") >= 0);
	REQUIRE(module->Build() >= 0);
	auto& probe = script_function(*module, "int probe()");
	engine->SetFunctionUserDataCleanupCallback(+[](asIScriptFunction* fn) {
		*static_cast<bool*>(fn->GetUserData()) = true;
	});
	probe.SetUserData(&function_destroyed);
	auto& entry = probe.scriptData->jitFunction;
	const bool had_entry = entry != nullptr;
	// V1 needs an attached compiler to release a non-null entry. Clear it while leaving the cleanup data registered.
	entry = nullptr;
	REQUIRE(had_entry == !disable_jit);
	jit.reset();
	module->Discard();
	REQUIRE(function_destroyed);
}
#endif

TEST_CASE("a lazy caller leaves its cold callee outside the JIT batch", "[scriptcalls]") {
	const auto run_caller = [](EngineContext& context, bool caller_compiles) {
		const char* path = "scripts/direct_call_frames.as";
		auto& module = context.build(path, path);
		auto* caller = static_cast<asCScriptFunction*>(module.GetFunctionByDecl("int coldCaller(int)"));
		auto* target = static_cast<asCScriptFunction*>(module.GetFunctionByDecl("int coldTarget(int)"));
		REQUIRE(caller != nullptr);
		REQUIRE(target != nullptr);
		const auto initial_caller = caller->scriptData->jitFunction;
		const auto initial_target = target->scriptData->jitFunction;
		const auto release = [](asIScriptContext* ctx) { ctx->Release(); };
		std::unique_ptr<asIScriptContext, decltype(release)> script_context(context.engine->CreateContext(), release);
		REQUIRE(script_context != nullptr);
		std::vector<asDWORD> results;
		for (const asDWORD input : {0u, 0u, 7u}) {
			REQUIRE(script_context->Prepare(caller) >= 0);
			REQUIRE(script_context->SetArgDWord(0, input) >= 0);
			REQUIRE(script_context->Execute() == asEXECUTION_FINISHED);
			results.push_back(script_context->GetReturnDWord());
		}
		if (caller_compiles) {
			REQUIRE(caller->scriptData->jitFunction != nullptr);
			REQUIRE(caller->scriptData->jitFunction != initial_caller);
		}
		REQUIRE(target->scriptData->jitFunction == initial_target);
		return results;
	};

	EngineContext vm{get_interpreter_test_config()};
	const auto vm_results = run_caller(vm, false);
	REQUIRE(vm_results == std::vector<asDWORD>{3, 3, 14});

	auto config = get_test_jit_config();
	config.triggers.eager = false;
	config.triggers.hits_before_func_compile = 1;
	int compile_jobs = 0;
	EngineContext jit{config};
	jit.jit.SetCompileCallback([&](auto* compile, void* data) {
		++compile_jobs;
		compile(data);
	});
	REQUIRE(run_caller(jit, true) == vm_results);
	REQUIRE(compile_jobs == 1);
}
#endif

#if !defined(ASEA_NO_MIR) && ANGELSCRIPT_VERSION >= 23300
TEST_CASE("known script calls stop when the frame cannot be pushed", "[scriptcalls]") {
	const auto run_bounded = [](EngineContext& context) {
		REQUIRE(context.engine->SetEngineProperty(asEP_INIT_CALL_STACK_SIZE, 10) >= 0);
		REQUIRE(context.engine->SetEngineProperty(asEP_MAX_CALL_STACK_SIZE, 10) >= 0);
		return run(context, "scripts/direct_call_frames.as", "void testDirectStackLimit()");
	};

	EngineContext vm{get_interpreter_test_config()};
	const auto vm_output = run_bounded(vm);
	REQUIRE(vm_output == "34\n");
	EngineContext jit;
	REQUIRE(run_bounded(jit) == vm_output);
}
#endif

#if !defined(ASEA_NO_MIR) && ANGELSCRIPT_VERSION >= 23300
TEST_CASE("script call stack overflows report the failing frame", "[scriptcalls]") {
	const auto [entry, function, caller_line, callee_line] = GENERATE(table<const char*, const char*, int, int>({
	    {"void testStackGrowth()", "int RecursiveOperation::apply(int)", 19, 17},
	}));
	const bool exhaust_call_stack = GENERATE(true, false);
	CAPTURE(entry, exhaust_call_stack);

	const auto run_bounded = [&](EngineContext& context) {
		// Make the initial data block the only block, with room for ten frames when testing the call stack.
		const asPWORD stack_size = exhaust_call_stack ? 1024 : 192;
		REQUIRE(context.engine->SetEngineProperty(asEP_INIT_STACK_SIZE, stack_size) >= 0);
		REQUIRE(context.engine->SetEngineProperty(asEP_MAX_STACK_SIZE, stack_size) >= 0);
		REQUIRE(context.engine->SetEngineProperty(asEP_INIT_CALL_STACK_SIZE, 10) >= 0);
		REQUIRE(context.engine->SetEngineProperty(asEP_MAX_CALL_STACK_SIZE, exhaust_call_stack ? 10 : 64) >= 0);

		const char* path = "scripts/indirect_call_frames.as";
		auto& module = context.build(path, path);
		auto* entry_function = module.GetFunctionByDecl(entry);
		REQUIRE(entry_function != nullptr);
		const auto release = [](asIScriptContext* ctx) { ctx->Release(); };
		std::unique_ptr<asIScriptContext, decltype(release)> script_context(context.engine->CreateContext(), release);
		REQUIRE(script_context != nullptr);
		REQUIRE(script_context->Prepare(entry_function) >= 0);
		if (entry_function->GetParamCount() != 0) {
			REQUIRE(script_context->SetArgDWord(0, 2048) >= 0);
		}
		REQUIRE(script_context->Execute() == asEXECUTION_EXCEPTION);
		REQUIRE(std::string{script_context->GetExceptionString()} == "Stack overflow");

		const auto* exception_function = script_context->GetExceptionFunction();
		REQUIRE(exception_function != nullptr);
		return std::pair{std::string{exception_function->GetDeclaration()}, script_context->GetExceptionLineNumber()};
	};

	EngineContext vm{get_interpreter_test_config()};
	const auto vm_exception = run_bounded(vm);
	REQUIRE(vm_exception.first == function);
	REQUIRE(vm_exception.second == (exhaust_call_stack ? caller_line : callee_line));

	EngineContext jit;
	REQUIRE(run_bounded(jit) == vm_exception);
}
#endif

TEST_CASE("bound imports preserve live register locals", "[reglocals]") {
	const auto run_import = [](EngineContext& context) {
		context.build("reglocals_provider", "scripts/reglocals_indirect.as");
		auto& module = context.build("reglocals_import", "scripts/reglocals/import.as");
		REQUIRE(module.BindAllImportedFunctions() >= 0);
		out = {};
		context.run(module, "void main()");
		return out.str();
	};

	EngineContext vm{get_interpreter_test_config()};
	const auto vm_output = run_import(vm);
	REQUIRE(vm_output == "26\n31\n8\n18\n");

	EngineContext jit;
	REQUIRE(run_import(jit) == vm_output);
}

TEST_CASE("indirect calls publish and reload caller locals", "[reglocals]") {
	const bool suspend = GENERATE(false, true);
	CAPTURE(suspend);

	const auto run_call = [suspend](bool use_jit) {
		auto config = use_jit ? get_test_jit_config() : get_interpreter_test_config();
		config.hack_ignore_suspend = !suspend;
		EngineContext context(config);
		if (suspend) {
			// The generated system-call helper relies on the next suspend opcode to yield to the VM.
			REQUIRE(context.engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES, false) >= 0);
		}
		REQUIRE(
		    context.engine->RegisterGlobalFunction(
		        "void editCallerLocal()", asFUNCTION(edit_caller_local), asCALL_CDECL
		    )
		    >= 0
		);
		REQUIRE(
		    context.engine->RegisterGlobalFunction(
		        "void suspendExecution()", asFUNCTION(suspend_execution), asCALL_CDECL
		    )
		    >= 0
		);

		auto& module = context.build("reglocals_context", "scripts/reglocals/context.as");
		auto* entry = module.GetFunctionByDecl(suspend ? "void testSuspend()" : "void testEdit()");
		REQUIRE(entry != nullptr);
		const auto release = [](asIScriptContext* ctx) { ctx->Release(); };
		std::unique_ptr<asIScriptContext, decltype(release)> script_context(context.engine->CreateContext(), release);
		REQUIRE(script_context != nullptr);
		REQUIRE(script_context->Prepare(entry) >= 0);

		out = {};
		if (suspend) {
			REQUIRE(script_context->Execute() == asEXECUTION_SUSPENDED);
			REQUIRE(out.str().empty());
		}
		REQUIRE(script_context->Execute() == asEXECUTION_FINISHED);
		return out.str();
	};

	const auto vm_output = run_call(false);
	REQUIRE(vm_output == (suspend ? "30\n13\n" : "11\n50\n13\n"));
	REQUIRE(run_call(true) == vm_output);
}
