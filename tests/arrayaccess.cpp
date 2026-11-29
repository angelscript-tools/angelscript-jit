// SPDX-License-Identifier: BSD-2-Clause

#include "arraylayout.hpp"
#include "common.hpp"

#include <cstdio>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#ifndef ASEA_NO_MIR
#include <as_context.h>
#include <as_scriptfunction.h>
#endif

namespace {

constexpr const char* primitive_script = "scripts/array_primitives.as";
constexpr const char* access_script = "scripts/array_access.as";
constexpr const char* read_array = "int readConstArray(const array<int>@, uint)";
constexpr const char* write_array = "void setArrayValue(array<int>@, uint, int)";

auto prepare_context(EngineContext& host, asIScriptFunction* function) {
	REQUIRE(function != nullptr);
	const auto release = [](asIScriptContext* ctx) { ctx->Release(); };
	std::unique_ptr<asIScriptContext, decltype(release)> ctx{host.engine->CreateContext(), release};
	REQUIRE(ctx != nullptr);
	REQUIRE(ctx->Prepare(function) >= 0);
	return ctx;
}

#ifndef ASEA_NO_MIR
auto make_int_array(EngineContext& host) {
	auto* type = host.engine->GetTypeInfoByDecl("array<int>");
	REQUIRE(type != nullptr);
	const auto release = [](CScriptArray* array) { array->Release(); };
	std::unique_ptr<CScriptArray, decltype(release)> values{CScriptArray::Create(type, asUINT{1}), release};
	REQUIRE(values != nullptr);
	return values;
}

asJITFunction jit_entry(asIScriptFunction& function) {
	return static_cast<asCScriptFunction&>(function).scriptData->jitFunction;
}

void require_native_entry(asIScriptFunction& function, asJITFunction pending) {
	const auto native = jit_entry(function);
	REQUIRE(native != nullptr);
	REQUIRE(native != pending);
}

asUINT suspend_and_get_index() {
	asGetActiveContext()->Suspend();
	return 0;
}

struct SuspendHandle {
	int refs = 1;
	bool suspend_on_copy = false;
};

void addref_suspend_handle(SuspendHandle* handle) {
	++handle->refs;
	if (std::exchange(handle->suspend_on_copy, false)) {
		asGetActiveContext()->Suspend();
	}
}

void release_suspend_handle(SuspendHandle* handle) { --handle->refs; }

const asDWORD* resume_pc_after_call(asIScriptFunction& function, std::string_view name) {
	asUINT length = 0;
	auto* bytecode = function.GetByteCode(&length);
	for (asUINT offset = 0; offset < length;) {
		auto* instruction = bytecode + offset;
		const auto opcode = *reinterpret_cast<const asBYTE*>(instruction);
		offset += static_cast<asUINT>(asBCTypeSize[asBCInfo[opcode].type]);
		if (opcode == asBC_CALLSYS || opcode == asBC_Thiscall1) {
			const auto* target = function.GetEngine()->GetFunctionById(asBC_INTARG(instruction));
			if (target != nullptr && name == target->GetName()) {
				return bytecode + offset;
			}
		}
	}
	FAIL("Expected a call to " << name);
	return nullptr;
}

void observe_index_call(asIScriptContext* ctx, void* data) {
	*static_cast<asIScriptFunction**>(data) = ctx->GetSystemFunction();
}

#ifndef ASEA_NO_DEBUG
auto open_c_dump(angelsea::JitConfig& config) {
	std::FILE* file = nullptr;
#ifdef _MSC_VER
	REQUIRE(tmpfile_s(&file) == 0);
#else
	file = std::tmpfile();
#endif
	std::unique_ptr<std::FILE, decltype(&std::fclose)> dump{file, std::fclose};
	REQUIRE(dump != nullptr);
	config.debug.dump_c_code = true;
	config.debug.dump_c_code_file = dump.get();
	return dump;
}

std::string read_c_dump(std::FILE* dump) {
	std::rewind(dump);
	std::string source;
	for (char line[512]; std::fgets(line, sizeof(line), dump) != nullptr;) {
		source += line;
	}
	return source;
}

bool has_array_fast_path(std::FILE* dump, const asIScriptFunction& function) {
	const auto source = read_c_dump(dump);
	const auto declaration = std::string{function.GetDeclaration(true, true, true)} + " */\n";
	const auto comment = source.find(declaration);
	REQUIRE(comment != std::string::npos);
	const auto begin = source.find("\nvoid ", comment);
	REQUIRE(begin != std::string::npos);
	const auto end = source.find("\n}", begin);
	REQUIRE(end != std::string::npos);
	const auto body = std::string_view{source}.substr(begin, end - begin);
	return body.find("array_index >= array_count") != std::string_view::npos;
}
#endif
#endif

} // namespace

TEST_CASE("primitive array accesses match the interpreter", "[array][jit]") {
	const auto [path, entry, expected] = GENERATE(table<const char*, const char*, const char*>({
	    {primitive_script, "void testPrimitiveArrays()", "1\n-103\n223\n-30003\n60003\n"
	                                                    "-2000000003\n4000000003\n-5000000003\n17000000000\n-11\n41\n"},
	    {access_script, "void testArrayArguments()", "83\n"},
	    {access_script, "void testNestedPrimitiveArrays()", "138\n"},
	    {access_script, "void testArrayResize()", "166\n"},
	}));
	CAPTURE(entry);
	EngineContext vm{get_interpreter_test_config()};
	const auto vm_result = run(vm, path, entry);
	REQUIRE(vm_result == expected);

	auto config = get_test_jit_config();
	EngineContext jit{config};
	REQUIRE(run(jit, path, entry) == vm_result);

	config.array_access = {};
	EngineContext disabled{config};
	REQUIRE(run(disabled, path, entry) == vm_result);
}

TEST_CASE("array access exceptions match the interpreter", "[array][jit]") {
	const auto [entry, fault_decl, message] = GENERATE(table<const char*, const char*, const char*>({
	    {"void testArrayReadOutOfRange()", read_array, "Index out of bounds"},
	    {"void testArrayWriteOutOfRange()", write_array, "Index out of bounds"},
	    {"void testNullArray()", read_array, "Null pointer access"},
	}));
	const bool stack_elision = GENERATE(false, true);
	CAPTURE(entry, stack_elision);

	const auto execute = [&](EngineContext& host, asIScriptModule& module) {
		const auto ctx = prepare_context(host, module.GetFunctionByDecl(entry));
		REQUIRE(ctx->Execute() == asEXECUTION_EXCEPTION);
		const auto* exception = ctx->GetExceptionString();
		const auto* location = ctx->GetExceptionFunction();
		REQUIRE(exception != nullptr);
		REQUIRE(location != nullptr);
		REQUIRE(location == module.GetFunctionByDecl(fault_decl));
		const int line = ctx->GetExceptionLineNumber();
		return std::tuple{std::string{exception}, std::string{location->GetDeclaration()}, line};
	};

	EngineContext vm{get_interpreter_test_config()};
	const auto expected = execute(vm, vm.build(access_script, access_script));
	REQUIRE(std::get<0>(expected) == message);
	REQUIRE(std::get<2>(expected) > 0);
	auto config = get_test_jit_config();
	config.experimental_stack_elision = stack_elision;
#if !defined(ASEA_NO_DEBUG) && !defined(ASEA_NO_MIR)
	const auto dump = open_c_dump(config);
#endif
	EngineContext jit{config};
	auto& module = jit.build(access_script, access_script);
#ifndef ASEA_NO_MIR
	auto* fault = module.GetFunctionByDecl(fault_decl);
	REQUIRE(fault != nullptr);
	const auto pending = jit_entry(*fault);
#endif
	REQUIRE(execute(jit, module) == expected);
#ifndef ASEA_NO_MIR
	require_native_entry(*fault, pending);
#ifndef ASEA_NO_DEBUG
	REQUIRE(has_array_fast_path(dump.get(), *fault));
#endif
#endif
}

#ifndef ASEA_NO_MIR
TEST_CASE("strict suspension matches the interpreter before an array store", "[array][jit]") {
	const bool from_handle_copy = GENERATE(false, true);
	CAPTURE(from_handle_copy);

	const auto execute = [from_handle_copy](bool use_jit) {
		auto config = use_jit ? get_test_jit_config() : get_interpreter_test_config();
		config.hack_ignore_suspend = false;
#ifndef ASEA_NO_DEBUG
		const auto dump = open_c_dump(config);
#endif
		EngineContext host{config};
		REQUIRE(host.engine->RegisterObjectType("SuspendHandle", 0, asOBJ_REF) >= 0);
		REQUIRE(
		    host.engine->RegisterObjectBehaviour(
		        "SuspendHandle", asBEHAVE_ADDREF, "void f()", asFUNCTION(addref_suspend_handle), asCALL_CDECL_OBJLAST
		    ) >= 0
		);
		REQUIRE(
		    host.engine->RegisterObjectBehaviour(
		        "SuspendHandle", asBEHAVE_RELEASE, "void f()", asFUNCTION(release_suspend_handle), asCALL_CDECL_OBJLAST
		    ) >= 0
		);
		REQUIRE(
		    host.engine->RegisterGlobalFunction(
		        "uint suspendAndGetIndex()", asFUNCTION(suspend_and_get_index), asCALL_CDECL
		    )
		    >= 0
		);
		auto* module = host.engine->GetModule("array_suspend", asGM_ALWAYS_CREATE);
		REQUIRE(module != nullptr);
		// No line cue intervenes between the handle copy and the index instruction.
		const char* script = R"(
		    int suspendFromHandleCopy(array<int>@ values, SuspendHandle@ handle) {
		        SuspendHandle@ copy = handle;
		        values[0] = 42;
		        return copy is null ? 0 : 42;
		    }
		    int suspendFromHostIndex(array<int>@ values) {
		        int value = 42;
		        values[suspendAndGetIndex()] = value;
		        return value;
		    }
		)";
		REQUIRE(module->AddScriptSection("array_suspend", script) >= 0);
		REQUIRE(module->Build() >= 0);
		auto values = make_int_array(host);
		auto* element = static_cast<std::int32_t*>(values->At(0));
		REQUIRE(element != nullptr);
		*element = 7;
		SuspendHandle handle;
		auto* function = module->GetFunctionByName(from_handle_copy ? "suspendFromHandleCopy" : "suspendFromHostIndex");
		const auto ctx = prepare_context(host, function);
		REQUIRE(ctx->SetArgObject(0, values.get()) >= 0);
		if (from_handle_copy) {
			REQUIRE(ctx->SetArgObject(1, &handle) >= 0);
			handle.suspend_on_copy = true;
		}
		const auto pending = jit_entry(*function);
		const auto* expected_pc = resume_pc_after_call(*function, from_handle_copy ? "opIndex" : "suspendAndGetIndex");

		REQUIRE(ctx->Execute() == asEXECUTION_SUSPENDED);
		REQUIRE_FALSE(handle.suspend_on_copy);
		REQUIRE(*element == 7);
		REQUIRE(ctx->GetFunction() == function);
		const auto* suspended_pc = static_cast<const asCContext&>(*ctx).m_regs.programPointer;
		REQUIRE(suspended_pc == expected_pc);
		const auto suspended_offset = suspended_pc - function->GetByteCode();
		if (use_jit) {
			require_native_entry(*function, pending);
#ifndef ASEA_NO_DEBUG
			REQUIRE_FALSE(has_array_fast_path(dump.get(), *function));
#endif
		}
		REQUIRE(ctx->Execute() == asEXECUTION_FINISHED);
		REQUIRE(*element == 42);
		REQUIRE(ctx->GetReturnDWord() == 42);
		return suspended_offset;
	};
	const auto expected = execute(false);
	REQUIRE(execute(true) == expected);
}

TEST_CASE("an inline access with a null buffer replays the registered index method", "[array][jit]") {
	const auto execute = [](bool use_jit) {
		auto config = use_jit ? get_test_jit_config() : get_interpreter_test_config();
#ifndef ASEA_NO_DEBUG
		const auto dump = open_c_dump(config);
#endif
		EngineContext host{config};
		auto& module = host.build(access_script, access_script);
		auto* function = module.GetFunctionByDecl(read_array);
		auto values = make_int_array(host);
		asIScriptFunction* index_callback = nullptr;
		const auto ctx = prepare_context(host, function);
		REQUIRE(ctx->SetArgObject(0, values.get()) >= 0);
		REQUIRE(ctx->SetArgDWord(1, 0) >= 0);
		REQUIRE(ctx->SetExceptionCallback(asFUNCTION(observe_index_call), &index_callback, asCALL_CDECL) >= 0);
		const auto pending = jit_entry(*function);

		{
			auto& buffer = (*values).*array_fixture::ArrayLayoutProbe::buffer_member();
			REQUIRE(buffer != nullptr);
			const auto restore = [&buffer](SArrayBuffer* saved) { buffer = saved; };
			const std::unique_ptr<SArrayBuffer, decltype(restore)> saved{std::exchange(buffer, nullptr), restore};
			REQUIRE(ctx->Execute() == asEXECUTION_EXCEPTION);
		}
		REQUIRE(index_callback != nullptr);
		REQUIRE(std::string{index_callback->GetName()} == "opIndex");
		REQUIRE(index_callback->GetObjectType() == values->GetArrayObjectType());
		REQUIRE(ctx->GetExceptionFunction() == function);
		REQUIRE(ctx->GetExceptionString() != nullptr);
		if (use_jit) {
			require_native_entry(*function, pending);
#ifndef ASEA_NO_DEBUG
			REQUIRE(has_array_fast_path(dump.get(), *function));
#endif
		}
		return std::tuple{std::string{ctx->GetExceptionString()}, ctx->GetExceptionLineNumber()};
	};
	const auto expected = execute(false);
	REQUIRE(std::get<0>(expected) == "Index out of bounds");
	REQUIRE(std::get<1>(expected) > 0);
	REQUIRE(execute(true) == expected);
}

#ifndef ASEA_NO_DEBUG
TEST_CASE("only a matching array descriptor changes generated C", "[array][jit]") {
	const auto dump_c = [](angelsea::JitConfig config) {
		config.c.human_readable = false;
		const auto dump = open_c_dump(config);
		EngineContext host{config};
		run(host, primitive_script, "void testPrimitiveArrays()");
		return read_c_dump(dump.get());
	};

	auto config = get_test_jit_config();
	config.hack_ignore_suspend = true;
	const auto matching = dump_c(config);
	REQUIRE(matching.find("array_index >= array_count") != std::string::npos);
	REQUIRE(matching.find("if (regs->do_suspend)") == std::string::npos);
	config.array_access.index_method = "unregisteredIndex";
	const auto unmatched = dump_c(config);
	REQUIRE_FALSE(unmatched.empty());
	REQUIRE(unmatched.find("array_index >= array_count") == std::string::npos);
	config.array_access = {};
	REQUIRE(dump_c(config) == unmatched);
}
#endif
#endif
