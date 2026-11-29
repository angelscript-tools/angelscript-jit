// SPDX-License-Identifier: BSD-2-Clause

#if !defined(ASEA_NO_MIR)

#include "common.hpp"
#include "listvalue.hpp"

#include <as_scriptfunction.h>
#include <string_view>

namespace {

std::string run_list_test(EngineContext& context, const char* path, const char* entry, bool with_jit) {
	asIScriptModule& module = context.build(path, path);
	auto*            function = static_cast<asCScriptFunction*>(module.GetFunctionByDecl(entry));
	REQUIRE(function != nullptr);
	const auto initial_entry = function->scriptData->jitFunction;
	if (with_jit) {
		REQUIRE(initial_entry != nullptr);
	}
	out = {};
	context.run(module, entry);
	if (with_jit) {
		REQUIRE(function->scriptData->jitFunction != nullptr);
		REQUIRE(function->scriptData->jitFunction != initial_entry);
	}
	return out.str();
}

} // namespace

TEST_CASE("array list initialization agrees with the VM", "[array][factory][list]") {
	const auto  entry = GENERATE("void arrays()", "void nested_arrays()");
	const auto* path  = "scripts/list_arrays.as";
	EngineContext vm{get_interpreter_test_config()};
	const auto    expected = run_list_test(vm, path, entry, false);
	const auto* output =
	    std::string_view{entry} == "void arrays()" ? "3\n-2\n9\nfirst\nsecond\n" : "3\n0\n4\n8\n15\n";
	REQUIRE(expected == output);

	EngineContext jit;
	REQUIRE(run_list_test(jit, path, entry, true) == expected);

#ifndef ASEA_NO_DEBUG
	SECTION("return to the VM after pushing a list element") {
		auto config = get_test_jit_config();
		config.debug.fallback_after_instruction = asBC_PshListElmnt;
		EngineContext fallback{config};
		REQUIRE(run_list_test(fallback, path, entry, true) == expected);
	}
#endif
}

TEST_CASE("user value class list construction agrees with the VM", "[userclass][factory][list]") {
	const auto* path  = "scripts/arrays/list_value.as";
	const auto* entry = "void main()";
	EngineContext vm{get_interpreter_test_config()};
	REQUIRE(list_fixture::register_list_value(*vm.engine));
	const auto expected = run_list_test(vm, path, entry, false);
	REQUIRE(expected == "37\n");

	EngineContext jit;
	REQUIRE(list_fixture::register_list_value(*jit.engine));
	REQUIRE(run_list_test(jit, path, entry, true) == expected);
}

#endif
