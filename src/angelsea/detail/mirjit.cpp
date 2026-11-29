// SPDX-License-Identifier: BSD-2-Clause

#include <algorithm>
#include <array>
#include <cstdint>
#include <angelscript.h>
#include <angelsea/detail/aot.hpp>
#include <angelsea/detail/bytecode2c.hpp>
#include <angelsea/detail/bytecodeinstruction.hpp>
#include <angelsea/detail/bytecodetools.hpp>
#include <angelsea/detail/debug.hpp>
#include <angelsea/detail/log.hpp>
#include <angelsea/detail/mirjit.hpp>
#include <angelsea/detail/runtime.hpp>
#include <as_callfunc.h>
#include <as_generic.h>
#include <as_module.h>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#if !ASEA_NO_MIR
#include <mir-gen.h>
#include <mir.h>
#endif
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace angelsea::detail {

#if !ASEA_NO_MIR
Mir::Mir(MIR_alloc_t alloc, MIR_code_alloc_t code_alloc) : m_ctx(MIR_init2(alloc, code_alloc)) {}
Mir::~Mir() { MIR_finish(m_ctx); }
#endif

static bool has_script_data(asIScriptFunction& function) {
	const auto& script_function = static_cast<const asCScriptFunction&>(function);
	return script_function.funcType == asFUNC_SCRIPT && script_function.scriptData != nullptr;
}

#if !ASEA_JIT_INTERFACE_V2
static asPWORD function_cleanup_key() {
	static char key;
	return std::bit_cast<asPWORD>(&key);
}
#endif

/// Installs callback as the function-level JIT entry point. Releases before 2.37 have no SetJITFunction; the engine
/// reads scriptData->jitFunction directly in asBC_JitEntry, so writing it is equivalent.
static int set_jit_function(asIScriptFunction& function, asJITFunction callback) {
	if (!has_script_data(function)) {
		return asERROR;
	}
#if ASEA_JIT_INTERFACE_V2
	return function.SetJITFunction(callback);
#else
	static_cast<asCScriptFunction&>(function).scriptData->jitFunction = callback;
	return asSUCCESS;
#endif
}

#if !ASEA_NO_MIR
C2Mir::C2Mir(Mir& mir) : m_ctx(mir) { c2mir_init(m_ctx); }
C2Mir::~C2Mir() { c2mir_finish(m_ctx); }

static void bind_runtime(Mir& mir) {
#define ASEA_BIND_MIR(name) MIR_load_external(mir, #name, std::bit_cast<void*>(&(name)))
	ASEA_BIND_MIR(asea_call_script_function);
	ASEA_BIND_MIR(asea_call_system_function);
	ASEA_BIND_MIR(asea_call_object_method);
	ASEA_BIND_MIR(asea_prepare_script_stack);
	ASEA_BIND_MIR(asea_prepare_script_stack_and_vars);
	ASEA_BIND_MIR(asea_debug_message);
	ASEA_BIND_MIR(asea_debug_int);
	ASEA_BIND_MIR(asea_set_internal_exception);
	ASEA_BIND_MIR(asea_clean_args);
	ASEA_BIND_MIR(asea_cast);
	ASEA_BIND_MIR(asea_resolve_virtual_function);
	ASEA_BIND_MIR(asea_alloc);
	ASEA_BIND_MIR(asea_free);
	ASEA_BIND_MIR(asea_alloc_list);
	ASEA_BIND_MIR(asea_set_list_entry);
	ASEA_BIND_MIR(asea_list_element);
	ASEA_BIND_MIR(asea_free_list);
	ASEA_BIND_MIR(asea_new_script_object);
	ASEA_BIND_MIR(asea_powi);
	ASEA_BIND_MIR(asea_powu);
	ASEA_BIND_MIR(asea_powi64);
	ASEA_BIND_MIR(asea_powu64);
	MIR_load_external(mir, "pow", std::bit_cast<void*>(+[](double a, double b) { return pow(a, b); }));
	MIR_load_external(mir, "powf", std::bit_cast<void*>(+[](float a, float b) { return powf(a, b); }));
	MIR_load_external(mir, "memcpy", std::bit_cast<void*>(+[](void* dst, const void* src, std::size_t size) {
		                  return std::memcpy(dst, src, size);
	                  }));
	ASEA_BIND_MIR(memset);
	MIR_load_external(mir, "fmod", std::bit_cast<void*>(+[](double a, double b) { return fmod(a, b); }));
	MIR_load_external(mir, "fmodf", std::bit_cast<void*>(+[](float a, float b) { return fmodf(a, b); }));
#undef ASEA_BIND_MIR
}
#endif // !ASEA_NO_MIR

void jit_entry_function_counter(asSVMRegisters* regs, asPWORD lazy_fn_raw) {
	if (lazy_fn_raw > 1) { // 0 has no entry data, and 1 is reserved for direct JIT calls.
		auto& lazy_fn = *std::bit_cast<LazyMirFunction*>(lazy_fn_raw);

		if (lazy_fn.hits_before_compile == 0) {
			if (lazy_fn.jit_engine->translate_lazy_function(*lazy_fn.script_function)) {
				// let jitentry rerun in case compilation updated the jit function
				return;
			}
		} else {
			--lazy_fn.hits_before_compile;
		}
	}

	regs->programPointer += 1 + AS_PTR_SIZE; // skip the jitentry
}

void jit_entry_await_async(asSVMRegisters* regs, asPWORD pending_fn_raw) {
	if (pending_fn_raw > 1) { // 0 has no entry data, and 1 is reserved for direct JIT calls.
		auto& pending = *std::bit_cast<AsyncMirFunction*>(pending_fn_raw);

		if (pending.batch->ready.load()) {
			pending.batch->jit_engine->link_ready_functions();
			return; // let jitentry rerun
		}
	}

	regs->programPointer += 1 + AS_PTR_SIZE; // skip the jitentry
}

MirJit::MirJit(const JitConfig& config, asIScriptEngine& engine) :
    m_config(config),
    m_engine(&engine),
    m_c_generator{m_config, *m_engine},
    m_ignore_unregister{nullptr},
    m_registered_engine_globals{false} {
#if !ASEA_NO_MIR
	bind_runtime(m_mir);
#endif
#if !ASEA_JIT_INTERFACE_V2
	m_function_cleanup->owner = this;
	engine.SetFunctionUserDataCleanupCallback(
	    +[](asIScriptFunction* fn) {
		    std::unique_ptr<std::shared_ptr<FunctionCleanup>> data{
		        static_cast<std::shared_ptr<FunctionCleanup>*>(fn->GetUserData(function_cleanup_key()))
		    };
		    if (data == nullptr) {
			    return;
		    }
		    std::lock_guard lk{(*data)->mutex};
		    if (auto* owner = (*data)->owner) {
			    owner->unregister_function(*fn);
		    }
	    },
	    function_cleanup_key()
	);
#endif
}

MirJit::~MirJit() {
#if !ASEA_JIT_INTERFACE_V2
	{
		std::lock_guard lk{m_function_cleanup->mutex};
		m_function_cleanup->owner = nullptr;
	}
#endif
	std::unique_lock lk{m_termination_mutex};
	while (m_terminating_threads > 0) {
		m_termination_cv.wait(lk);
	}
}

void MirJit::register_function(asIScriptFunction& script_function) {
#if ASEA_NO_MIR
	// No runtime compiler on this target: functions stay in the VM until load_aot installs library code.
	(void)script_function;
	return;
#else
	if (!m_registered_engine_globals) {
		bind_engine_globals(*script_function.GetEngine());
		m_registered_engine_globals = true;
	}
	if (!has_script_data(script_function)) {
		return;
	}

#if !ASEA_JIT_INTERFACE_V2
	// The engine has cleared any former entry. V1's release callback cannot identify which function it cleared.
	unregister_function(script_function);
#endif
	auto [lazy_mir_it, not_already_registered] = m_lazy_functions.emplace(
	    &script_function,
	    LazyMirFunction{
	        .jit_engine          = this,
	        .fn_config           = std::nullopt,
	        .script_function     = &script_function,
	        .hits_before_compile = config().triggers.hits_before_func_compile
	    }
	);

	if (!not_already_registered) {
		return;
	}

	LazyMirFunction* lazy_fn = &lazy_mir_it->second;

	if (!m_fn_config_manual_discovery && m_request_fn_config_callback) {
		lazy_fn->fn_config = m_request_fn_config_callback(*lazy_fn->script_function);
	}

	if (lazy_fn->fn_config && lazy_fn->fn_config->disable_jit) {
		m_lazy_functions.erase(&script_function);
	} else {
		track_function(script_function);
		if (m_config.triggers.eager) {
			lazy_fn->hits_before_compile = 0;
		}
		setup_jit_callback(script_function, jit_entry_function_counter, lazy_fn, true);
	}
	if (!m_fn_config_manual_discovery && m_config.triggers.eager) {
		queue_eager_function(script_function);
	}
#endif
}

void MirJit::unregister_function(asIScriptFunction& script_function) {
	if (&script_function == m_ignore_unregister) {
		return;
	}

	std::lock_guard lk{m_async_finalize_mutex};
	forget_function(script_function);
}

void MirJit::track_function([[maybe_unused]] asIScriptFunction& fn) {
#if !ASEA_JIT_INTERFACE_V2
	using CleanupData = std::shared_ptr<FunctionCleanup>;
	const auto key = function_cleanup_key();
	const auto* current = static_cast<const CleanupData*>(fn.GetUserData(key));
	if (current == nullptr || *current != m_function_cleanup) {
		auto data = std::make_unique<CleanupData>(m_function_cleanup);
		delete static_cast<CleanupData*>(fn.SetUserData(data.get(), key));
		data.release();
	}
#endif
}

// Called under the finalize lock. The entry that triggered cleanup can already be in engine teardown.
void MirJit::forget_function(asIScriptFunction& fn) {
	const auto found = m_direct_groups.find(&fn);
	if (found != m_direct_groups.end()) {
		const auto group = found->second;
		for (auto* member : *group) {
			if (member != &fn) {
				setup_jit_callback(*member, nullptr, nullptr, true);
			}
			m_async_functions.erase(member);
			m_direct_groups.erase(member);
		}
	}
	m_lazy_functions.erase(&fn);
	m_async_functions.erase(&fn);
}

void MirJit::track_direct_group(std::span<asIScriptFunction* const> functions) {
	const auto group = std::make_shared<std::vector<asIScriptFunction*>>(functions.begin(), functions.end());
	for (auto* fn : functions) {
		m_direct_groups.emplace(fn, group);
	}
}

// AngelScript notifies the JIT in module function order after building the bytecode.
template<class Module> static const asCArray<asCScriptFunction*>* module_script_functions(const Module& module) {
	if constexpr (requires { module.m_scriptFunctions; }) {
		return &module.m_scriptFunctions;
	} else if constexpr (requires { module.scriptFunctions; }) {
		return &module.scriptFunctions;
	}
	return nullptr;
}

void MirJit::queue_eager_function(asIScriptFunction& fn) {
	auto* module = static_cast<asCModule*>(fn.GetModule());
	if (module == nullptr || static_cast<asCScriptFunction&>(fn).IsShared()) {
		// A shared function can be reported during another module's build.
		translate_pending_batch({&fn});
		return;
	}

	const auto* functions = module_script_functions(*module);
	if (functions == nullptr) {
		translate_pending_batch({&fn});
		return;
	}
	const auto is_local = [module](asCScriptFunction* candidate) {
		return candidate != nullptr && has_script_data(*candidate) && candidate->GetModule() == module
		    && !candidate->IsShared();
	};
	bool lambda_tail = false;
	for (asUINT i = functions->GetLength(); i > 0; --i) {
		auto* candidate = (*functions)[i - 1];
		if (!is_local(candidate)) {
			continue;
		}
		if (candidate == &fn) {
			if (lambda_tail) {
				// CompileFunction with asCOMP_ADD_TO_MODULE only reports the outer function.
				translate_pending_batch({&fn});
			} else {
				std::vector<asIScriptFunction*> batch;
				for (asUINT j = 0; j < functions->GetLength(); ++j) {
					auto* member = (*functions)[j];
					if (is_local(member) && m_lazy_functions.contains(member)) {
						batch.push_back(member);
					}
				}
				translate_pending_batch(std::move(batch));
			}
			return;
		}
		if (!std::string_view{candidate->GetName()}.starts_with('$')) {
			break;
		}
		lambda_tail = true;
	}
	if (!functions->Exists(static_cast<asCScriptFunction*>(&fn))) {
		// CompileFunction can create a standalone function with a module pointer but no module entry.
		translate_pending_batch({&fn});
	}
}

void MirJit::bind_engine_globals([[maybe_unused]] asIScriptEngine& engine) {
#if !ASEA_NO_MIR
	MIR_load_external(m_mir, "asea_engine", &engine);

	if (m_config.experimental_direct_generic_call) {
		// gross hack to initialize the vtable ptr of asCGeneric properly in JITted functions
		// unsure how to support that for AOT from the C side
		asCGeneric generic{nullptr, nullptr, nullptr, nullptr};
		void*      generic_vtable = *std::bit_cast<void**>(&generic);
		MIR_load_external(m_mir, "asea_generic_vtable", generic_vtable);
	}
#endif
}

#if !ASEA_NO_MIR
struct InputData {
	TranspiledCode* code;
	std::size_t     current_block = 0;
	const char*     current_ptr;

	explicit InputData(TranspiledCode& code) : code{&code}, current_ptr{code.source_bits[0]} {}
};

static int c2mir_getc_callback(void* user_data) {
	InputData& info = *static_cast<InputData*>(user_data);
	while (*info.current_ptr == '\0') {
		if (info.current_block >= info.code->source_bits.size() - 1) {
			return EOF;
		}

		++info.current_block;
		info.current_ptr = info.code->source_bits[info.current_block];
	}

	std::int8_t c = *info.current_ptr;
	++info.current_ptr;
	return c;
}
#endif

static std::optional<unsigned long long> bytecode_fingerprint(asIScriptFunction& fn, const JitConfig& config) {
	auto& engine = static_cast<asCScriptEngine&>(*fn.GetEngine());
	std::string stream;
	const auto append = [&](std::string_view value) {
		stream += std::to_string(value.size()) + ':';
		stream += value;
	};
	const auto number = [&](auto value) { append(std::to_string(value)); };
	const auto function = [&](asIScriptFunction* target) {
		if (target == nullptr) {
			append("");
			return;
		}
		number(int(target->GetFuncType()));
		const auto* module = target->GetModule();
		append(module != nullptr && module != fn.GetModule() ? module->GetName() : "");
		append(target->GetDeclaration(true, true, true));
	};
	const auto type_id = [&](int id) {
		if (id <= asTYPEID_DOUBLE) {
			number(id);
		} else {
			append(engine.GetTypeDeclaration(id, true));
		}
	};
	const auto type_pointer = [&](const asCObjectType* type) {
		if (type != nullptr) {
			// GetTypeId assigns an ID to an engine-internal type, such as the function handle type, the first time it
			// is asked, and an engine that still holds such an ID at shutdown can fail. The declaration is the same
			// text without registering anything.
			append(asCDataType::CreateType(const_cast<asCObjectType*>(type), false).Format(nullptr, true).AddressOf());
		} else {
			append("");
		}
	};
	const auto frame_layout = [&](const asCScriptFunction& target) {
		number(target.scriptData->stackNeeded);
		number(target.scriptData->variableSpace);
		const auto offsets = heap_object_offsets(target);
		number(offsets.size());
		for (int offset : offsets) {
			number(offset);
		}
	};
	const auto script_call = [&](int id) {
		auto* target = engine.GetScriptFunction(id);
		function(target);
		const bool has_frame = target != nullptr && has_script_data(*target);
		number(has_frame);
		if (has_frame) {
			// Known callees can have an inline frame even when no native call to their symbol is emitted.
			frame_layout(*target);
			number(target->GetSpaceNeededForArguments());
		}
	};
	std::unordered_set<int> system_ids;
	const auto system_call = [&](const auto& self, int id) -> void {
		// Any ABI branch may fall back to a call with the raw ID, including argument cleanup calls.
		number(id);
		if (id == 0 || !system_ids.insert(id).second) {
			return;
		}
		auto* target = engine.GetScriptFunction(id);
		function(target);
		if (target == nullptr || target->sysFuncIntf == nullptr) {
			return;
		}
		const auto& system = *target->sysFuncIntf;
		number(int(system.callConv));
		number(system.returnAutoHandle);
		if (system.callConv == ICC_GENERIC_FUNC || system.callConv == ICC_GENERIC_METHOD) {
			number(ASEA_GENERIC_CALL_MODE(engine));
		}
		number(system.baseOffset);
		number(system.paramSize);
		number(system.cleanArgs.GetLength());
		for (asUINT i = 0; i < system.cleanArgs.GetLength(); ++i) {
			const auto& clean = system.cleanArgs[i];
			number(clean.op);
			number(clean.off);
			if (clean.op == 0 || clean.op == 2) {
				self(self, clean.op == 0 ? clean.ot->beh.release : clean.ot->beh.destruct);
			}
		}
	};
#if ANGELSCRIPT_VERSION >= 23200
	auto* const factory = engine.stringFactory;
#endif
	const auto globals = [&](void* address, bool allows_string) {
		asSMapNode<void*, asCGlobalProperty*>* cursor = nullptr;
		if (engine.varAddressMap.MoveTo(&cursor, address)) {
			const auto* property = engine.varAddressMap.GetValue(cursor);
			number(engine.registeredGlobalProps.GetFirst(property->nameSpace, property->name) == property);
			append(property->nameSpace != nullptr ? property->nameSpace->name.AddressOf() : "");
			append(property->name.AddressOf());
			return true;
		}
#if ANGELSCRIPT_VERSION >= 23200
		if (allows_string && factory != nullptr) {
			asUINT length = 0;
			if (factory->GetRawStringData(address, nullptr, &length) >= 0) {
				std::string data(length, '\0');
				if (factory->GetRawStringData(address, data.data(), &length) >= 0) {
					append("string");
					append(data);
					return true;
				}
			}
		}
#else
		(void)allows_string;
#endif
		return false;
	};

	const auto& script_fn = static_cast<const asCScriptFunction&>(fn);
	append(config.hack_ignore_suspend ? "ignore suspension" : "strict suspension");
	frame_layout(script_fn);
#if ANGELSCRIPT_VERSION >= 23300
	const auto& script = *script_fn.scriptData;
	number(script.tryCatchInfo.GetLength());
	for (asUINT i = 0; i < script.tryCatchInfo.GetLength(); ++i) {
		number(script.tryCatchInfo[i].tryPos);
		number(script.tryCatchInfo[i].catchPos);
	}
#endif
	for (const InsRef ins : get_bytecode(fn)) {
		const auto op = ins.opcode();
		number(int(op));
		if (op == asBC_JitEntry) {
			continue; // The interpreter, pending JIT, and installed code all use different arguments.
		}

		// Use the instruction layout to leave unused bytes out of the fingerprint.
		std::size_t dword = 1;
		switch (ins.info().type) {
		case asBCTYPE_NO_ARG:
		case asBCTYPE_DW_ARG:
		case asBCTYPE_QW_ARG:
		case asBCTYPE_DW_DW_ARG:
		case asBCTYPE_QW_DW_ARG:
			break;
		default:
			number(ins.word0());
			break;
		}
		switch (ins.info().type) {
		case asBCTYPE_wW_rW_rW_ARG:
			number(ins.sword2());
			[[fallthrough]];
		case asBCTYPE_wW_rW_ARG:
		case asBCTYPE_wW_rW_DW_ARG:
		case asBCTYPE_rW_rW_ARG:
		case asBCTYPE_wW_W_ARG:
		case asBCTYPE_rW_W_DW_ARG:
#if ANGELSCRIPT_VERSION >= 23900
		case asBCTYPE_W_rW_ARG:
#endif
			number(ins.word1());
			++dword;
			break;
		default:
			break;
		}

		switch (op) {
		case asBC_ALLOC: {
			const auto* type = std::bit_cast<asCObjectType*>(ins.pword0());
			type_pointer(type);
			number(type->flags);
			if ((type->flags & asOBJ_SCRIPT_OBJECT) != 0) {
				script_call(ins.int0(AS_PTR_SIZE));
			} else {
				number(type->size);
				system_call(system_call, ins.int0(AS_PTR_SIZE));
			}
			continue;
		}
		case asBC_OBJTYPE:
			type_pointer(std::bit_cast<asCObjectType*>(ins.pword0()));
			continue;
		case asBC_REFCPY:
		case asBC_RefCpyV: {
			const auto* type = std::bit_cast<asCObjectType*>(ins.pword0());
			type_pointer(type);
			const auto flags = type->flags & (asOBJ_NOCOUNT | asOBJ_VALUE);
			number(flags);
			if (flags == 0) {
				system_call(system_call, type->beh.release);
				system_call(system_call, type->beh.addref);
			}
			continue;
		}
		case asBC_FREE: {
			const auto* type = std::bit_cast<asCObjectType*>(ins.pword0());
			type_pointer(type);
			const auto flags = type->flags & (asOBJ_LIST_PATTERN | asOBJ_REF);
			number(flags);
			if ((flags & asOBJ_LIST_PATTERN) == 0) {
				system_call(system_call, (flags & asOBJ_REF) != 0 ? type->beh.release : type->beh.destruct);
			}
			continue;
		}
		case asBC_FuncPtr:
			function(std::bit_cast<asCScriptFunction*>(ins.pword0()));
			continue;
		case asBC_CALL:
			script_call(ins.int0());
			continue;
		case asBC_CALLSYS:
		case asBC_Thiscall1:
			system_call(system_call, ins.int0());
			if (const int size = array_index_element_size(config, engine, ins); size != 0) {
				const auto& access = config.array_access;
				append("array access layout 1");
				append(access.template_namespace);
				append(access.template_name);
				append(access.index_method);
				number(access.buffer_offset);
				number(access.count_offset);
				number(access.data_offset);
				number(sizeof(asPWORD));
				number(sizeof(asUINT));
				number(size);
			}
			continue;
		case asBC_CALLINTF: {
			auto* target = engine.GetScriptFunction(ins.int0());
			function(target);
			if (target != nullptr && target->funcType != asFUNC_INTERFACE) {
				number(target->vfTableIdx);
			}
			continue;
		}
		case asBC_CALLBND: {
			const auto* binding = engine.importedFunctions[ins.int0() & ~FUNC_IMPORTED];
			function(binding->importedFunctionSignature);
			append(binding->importFromModule.AddressOf());
			continue;
		}
		case asBC_TYPEID:
		case asBC_Cast:
			// These type IDs appear as literal operands in the generated C.
			number(ins.dword0());
			type_id(ins.int0());
			continue;
		case asBC_COPY:
		case asBC_ADDSi:
		case asBC_LoadThisR:
		case asBC_LoadRObjR:
		case asBC_LoadVObjR:
			type_id(ins.int0(dword - 1));
			continue;
		case asBC_SetListType:
			number(ins.dword0());
			type_id(ins.int0(1));
			continue;
		case asBC_STR:
			// A legacy string-pool index has no stable meaning across engine runs.
			return std::nullopt;
		case asBC_PGA:
		case asBC_PshGPtr:
		case asBC_LDG:
		case asBC_PshG4:
		case asBC_LdGRdR4:
		case asBC_CpyGtoV4:
		case asBC_CpyVtoG4:
		case asBC_SetG4:
			if (!globals(std::bit_cast<void*>(ins.pword0()), op == asBC_PGA || op == asBC_PshGPtr)) {
				return std::nullopt;
			}
			dword += AS_PTR_SIZE;
			break;
		default:
			break;
		}
		for (; dword < ins.size(); ++dword) {
			number(ins.pointer[dword]);
		}
	}
	return aot_hash(stream);
}

static std::vector<std::string> split_tabs(const std::string& line) {
	std::vector<std::string> columns;
	std::size_t              begin = 0;
	for (;;) {
		const auto end = line.find('\t', begin);
		columns.push_back(line.substr(begin, end == std::string::npos ? std::string::npos : end - begin));
		if (end == std::string::npos) {
			break;
		}
		begin = end + 1;
	}
	return columns;
}

std::size_t MirJit::load_aot(asIScriptModule& module, const char* library_path, const char* manifest_path) {
	struct ManifestExtern {
		std::string kind, key, id;
	};
	struct ManifestFunction {
		std::string decl, hash, entries;
	};
	std::unordered_map<std::string, ManifestExtern>   externs;
	std::unordered_map<std::string, ManifestFunction> manifest_functions;
	std::unordered_map<std::string, std::vector<std::string>> direct_callers;
	std::unordered_map<std::string, std::vector<std::string>> extern_users;
	unsigned long long manifest_id;
	{
		std::ifstream file(manifest_path, std::ios::binary);
		if (!file) {
			return 0;
		}
		const std::string manifest{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
		manifest_id = aot_hash(manifest);
		std::istringstream in{manifest};
		std::string line;
		const auto header = "version\tversion\t" + std::to_string(ANGELSCRIPT_VERSION) + '\t'
		                  + std::to_string(AOT_FINGERPRINT_VERSION);
		if (!std::getline(in, line) || line != header) {
			return 0;
		}
		while (std::getline(in, line)) {
			const auto columns = split_tabs(line);
			if (columns.size() < 3) {
				continue;
			}
			if (columns[1] == "function") {
				manifest_functions[columns[0]]
				    = {columns[2], columns.size() > 3 ? columns[3] : "", columns.size() > 4 ? columns[4] : ""};
			} else if (columns[1] == "dependency") {
				direct_callers[columns[2]].push_back(columns[0]);
			} else if (columns[1] == "uses") {
				extern_users[columns[2]].push_back(columns[0]);
			} else if (columns[1] != "version") {
				externs[columns[0]] = {columns[1], columns[2], columns.size() > 3 ? columns[3] : ""};
			}
		}
	}

	std::unique_ptr<void, decltype(&aot_close_library)> library{aot_open_library(library_path), aot_close_library};
	if (library == nullptr) {
		return 0;
	}
	void*       handle              = library.get();
	const auto* version             = static_cast<const int*>(aot_symbol(handle, "asea_aot_version"));
	const auto* fingerprint_version = static_cast<const int*>(aot_symbol(handle, "asea_aot_fingerprint_version"));
	const auto* library_export_id   =
	    static_cast<const unsigned long long*>(aot_symbol(handle, "asea_aot_export_id"));
	void**      ext                 = static_cast<void**>(aot_symbol(handle, "asea_aot_ext"));
	const auto* ext_names           = static_cast<const char* const*>(aot_symbol(handle, "asea_aot_ext_names"));
	const auto* ext_count           = static_cast<const unsigned*>(aot_symbol(handle, "asea_aot_ext_count"));
	const auto* fn_table            = static_cast<const AotFunctionEntry*>(aot_symbol(handle, "asea_aot_functions"));
	const auto* fn_count            = static_cast<const unsigned*>(aot_symbol(handle, "asea_aot_function_count"));
	if (version == nullptr || *version != ANGELSCRIPT_VERSION || fingerprint_version == nullptr
	    || *fingerprint_version != AOT_FINGERPRINT_VERSION || library_export_id == nullptr
	    || *library_export_id != manifest_id || ext == nullptr || ext_names == nullptr
	    || ext_count == nullptr || fn_table == nullptr || fn_count == nullptr) {
		return 0;
	}

	// every function and method of the module, by declaration
	std::unordered_map<std::string, asIScriptFunction*> module_functions;
	for (asUINT i = 0; i < module.GetFunctionCount(); ++i) {
		asIScriptFunction* f = module.GetFunctionByIndex(i);
		module_functions[f->GetDeclaration(true, true, true)] = f;
	}
	for (asUINT t = 0; t < module.GetObjectTypeCount(); ++t) {
		asITypeInfo* type = module.GetObjectTypeByIndex(t);
		for (asUINT m = 0; m < type->GetMethodCount(); ++m) {
			asIScriptFunction* f = type->GetMethodByIndex(m, false);
			module_functions[f->GetDeclaration(true, true, true)] = f;
		}
	}

	// Validate the bytecode and prune the direct call graph before resolving any function-specific externs.
	struct Install {
		std::string_view     name;
		asIScriptFunction*   fn;
		void*                entry;
		std::vector<asPWORD> entries;
	};
	std::vector<Install> installs;
	std::unordered_set<std::string_view> installable;
	for (unsigned i = 0; i < *fn_count; ++i) {
		const auto m = manifest_functions.find(fn_table[i].name);
		if (m == manifest_functions.end() || fn_table[i].fn == nullptr) {
			continue;
		}
		const auto f = module_functions.find(m->second.decl);
		if (f == module_functions.end() || !has_script_data(*f->second)) {
			continue;
		}
		const auto fingerprint = bytecode_fingerprint(*f->second, m_config);
		if (!fingerprint || std::to_string(*fingerprint) != m->second.hash) {
			continue;
		}
		if (const char* only = std::getenv("ASEA_AOT_ONLY");
		    only != nullptr && m->second.decl.find(only) == std::string::npos) {
			continue; // diagnosis: install only the functions whose declaration contains this text
		}
		Install install{fn_table[i].name, f->second, fn_table[i].fn, {}};
		auto entries = std::string_view{m->second.entries};
		bool valid = true;
		for (const InsRef ins : get_bytecode(*install.fn)) {
			if (ins.opcode() != asBC_JitEntry) {
				continue;
			}
			const auto arg = entries.substr(0, entries.find(','));
			asPWORD entry = 0;
			const auto end = arg.data() + arg.size();
			const auto parsed = std::from_chars(arg.data(), end, entry);
			if (parsed.ec != std::errc{} || parsed.ptr != end) {
				valid = false;
				break;
			}
			install.entries.push_back(entry);
			entries.remove_prefix(arg.size() + (arg.size() < entries.size()));
		}
		if (!valid || !entries.empty()) {
			continue;
		}
		installable.insert(install.name);
		installs.push_back(std::move(install));
	}

	const auto prune_callers = [&] {
		std::vector<const std::vector<std::string>*> rejected_callers;
		for (const auto& [callee, callers] : direct_callers) {
			if (!installable.contains(callee)) {
				rejected_callers.push_back(&callers);
			}
		}
		for (std::size_t i = 0; i < rejected_callers.size(); ++i) {
			for (const auto& caller : *rejected_callers[i]) {
				if (installable.erase(caller) != 0) {
					if (const auto found = direct_callers.find(caller); found != direct_callers.end()) {
						rejected_callers.push_back(&found->second);
					}
				}
			}
		}
	};
	prune_callers();
	if (installable.empty()) {
		return 0;
	}

	// A declaration can identify different live functions across modules, including shared class factories.
	// Reject ambiguous externs instead of choosing a target by module or engine order.
	auto* engine = static_cast<asCScriptEngine*>(m_engine);
	std::unordered_map<std::string, asCScriptFunction*> engine_functions;
	std::unordered_map<std::string, asCScriptFunction*> engine_bytecode;
	const auto index_function = [](auto& index, const std::string& decl, asCScriptFunction* fn) {
		auto [found, inserted] = index.try_emplace(decl, fn);
		if (!inserted && found->second != fn) {
			found->second = nullptr;
		}
	};
	for (asUINT i = 0; i < engine->scriptFunctions.GetLength(); ++i) {
		asCScriptFunction* f = engine->scriptFunctions[i];
		if (f == nullptr) {
			continue;
		}
		const std::string decl = f->GetDeclaration(true, true, true);
		index_function(engine_functions, decl, f);
		// Virtual dispatch stubs can share a method declaration but cannot supply its bytecode.
		if (has_script_data(*f)) {
			index_function(engine_bytecode, decl, f);
		}
	}

	void* generic_vtable = nullptr;
	{
		asCGeneric generic{nullptr, nullptr, nullptr, nullptr};
		generic_vtable = *std::bit_cast<void**>(&generic);
	}
	const std::unordered_map<std::string, void*> builtins = {
	    {"asea_call_script_function", std::bit_cast<void*>(&asea_call_script_function)},
	    {"asea_call_system_function", std::bit_cast<void*>(&asea_call_system_function)},
	    {"asea_call_object_method", std::bit_cast<void*>(&asea_call_object_method)},
	    {"asea_prepare_script_stack", std::bit_cast<void*>(&asea_prepare_script_stack)},
	    {"asea_prepare_script_stack_and_vars", std::bit_cast<void*>(&asea_prepare_script_stack_and_vars)},
	    {"asea_debug_message", std::bit_cast<void*>(&asea_debug_message)},
	    {"asea_debug_int", std::bit_cast<void*>(&asea_debug_int)},
	    {"asea_set_internal_exception", std::bit_cast<void*>(&asea_set_internal_exception)},
	    {"asea_clean_args", std::bit_cast<void*>(&asea_clean_args)},
	    {"asea_cast", std::bit_cast<void*>(&asea_cast)},
	    {"asea_resolve_virtual_function", std::bit_cast<void*>(&asea_resolve_virtual_function)},
	    {"asea_alloc", std::bit_cast<void*>(&asea_alloc)},
	    {"asea_free", std::bit_cast<void*>(&asea_free)},
	    {"asea_alloc_list", std::bit_cast<void*>(&asea_alloc_list)},
	    {"asea_set_list_entry", std::bit_cast<void*>(&asea_set_list_entry)},
	    {"asea_list_element", std::bit_cast<void*>(&asea_list_element)},
	    {"asea_free_list", std::bit_cast<void*>(&asea_free_list)},
	    {"asea_new_script_object", std::bit_cast<void*>(&asea_new_script_object)},
	    {"asea_powi", std::bit_cast<void*>(&asea_powi)},
	    {"asea_powu", std::bit_cast<void*>(&asea_powu)},
	    {"asea_powi64", std::bit_cast<void*>(&asea_powi64)},
	    {"asea_powu64", std::bit_cast<void*>(&asea_powu64)},
	    {"asea_generic_vtable", generic_vtable},
	    {"asea_engine", m_engine},
	};

	// Resolve into a scratch table. A missing extern rejects its remaining users and their direct callers.
	std::vector<void*> resolved(*ext_count, nullptr);
	for (unsigned i = 0; i < *ext_count; ++i) {
		const std::string name = ext_names[i];
		if (auto b = builtins.find(name); b != builtins.end()) {
			resolved[i] = b->second;
			continue;
		}
		const auto users = extern_users.find(name);
		if (users == extern_users.end()) {
			return 0; // missing usage information in a versioned manifest
		}
		if (std::ranges::none_of(users->second, [&](const auto& fn) { return installable.contains(fn); })) {
			continue;
		}
		const auto m = externs.find(name);
		if (m == externs.end()) {
			return 0;
		}
		const auto& [kind, key, export_id] = m->second;
		void* value             = nullptr;
		if (kind == "global" || kind == "registered_global") {
			const auto separator = key.rfind("::");
			if (separator != std::string::npos) {
				const auto* name_space = engine->FindNameSpace(key.substr(0, separator).c_str());
				if (name_space != nullptr) {
					auto& properties = kind == "global" ? ASEA_MODULE_GLOBALS(static_cast<asCModule&>(module))
					                                    : engine->registeredGlobalProps;
					if (auto* property = properties.GetFirst(name_space, key.c_str() + separator + 2)) {
						// Use the engine storage slot, which holds a pointer for object variables.
						value = property->GetAddressOfValue();
					}
				}
			}
		} else if (kind == "string") {
#if ANGELSCRIPT_VERSION >= 23200 // asIStringFactory appeared in 2.32; before it string constants cannot be exported
			asIStringFactory* factory = engine->stringFactory;
			if (factory != nullptr) {
				std::string data;
				for (std::size_t c = 0; c + 1 < key.size(); c += 2) {
					data += char(std::stoi(key.substr(c, 2), nullptr, 16));
				}
				value = const_cast<void*>(factory->GetStringConstant(data.data(), asUINT(data.size())));
			}
#endif
		} else if (kind == "bytecode" || kind == "script_function" || kind == "system_function") {
			const auto& index = kind == "bytecode" ? engine_bytecode : engine_functions;
			if (auto f = index.find(key); f != index.end() && f->second != nullptr) {
				if (std::getenv("ASEA_AOT_DEBUG") != nullptr) {
					std::fprintf(stderr, "aot %s %s export_id=%s id=%d\n", name.c_str(), key.c_str(),
					             export_id.c_str(), f->second->id);
				}
				if (kind == "bytecode") {
					value = f->second->GetByteCode();
				} else if (kind == "script_function") {
					value = f->second;
				} else if (f->second->sysFuncIntf != nullptr) {
					value = std::bit_cast<void*>(f->second->sysFuncIntf->func);
				}
			}
		} else if (kind == "type") {
			value = m_engine->GetTypeInfoByDecl(key.c_str());
		}
		if (value == nullptr) {
			for (const auto& fn : users->second) {
				installable.erase(fn);
			}
			prune_callers();
			if (installable.empty()) {
				return 0;
			}
		}
		resolved[i] = value;
	}

	// Separate engines can open the same library image. Rebinding its table would change previously installed code.
	static std::mutex aot_bind_mutex;
	std::lock_guard bind_lock{aot_bind_mutex};
	if (std::ranges::any_of(std::span{ext, *ext_count}, [](void* value) { return value != nullptr; })) {
		return 0;
	}
	std::lock_guard lk{m_async_finalize_mutex};
	std::vector<asIScriptFunction*> direct_group;
	const bool has_direct_calls = std::ranges::any_of(direct_callers, [&](const auto& edge) {
		return installable.contains(edge.first) && std::ranges::any_of(edge.second, [&](const auto& caller) {
			return installable.contains(caller);
		});
	});
	for (const auto& install : installs) {
		if (installable.contains(install.name)) {
			forget_function(*install.fn);
			track_function(*install.fn);
			if (has_direct_calls && !static_cast<asCScriptFunction*>(install.fn)->IsShared()) {
				direct_group.push_back(install.fn);
			}
		}
	}
	if (direct_group.size() > 1) {
		track_direct_group(direct_group);
	}
	// Installed entries keep using this image for the life of the process.
	(void)library.release();
	for (unsigned i = 0; i < *ext_count; ++i) {
		ext[i] = resolved[i];
	}
	for (const auto& install : installs) {
		if (!installable.contains(install.name)) {
			continue;
		}
		std::size_t k = 0;
		for (InsRef ins : get_bytecode(*install.fn)) {
			if (ins.opcode() == asBC_JitEntry && k < install.entries.size()) {
				ins.pword0() = install.entries[k++];
			}
		}
		m_ignore_unregister = install.fn;
		set_jit_function(*install.fn, std::bit_cast<asJITFunction>(install.entry));
		m_ignore_unregister = nullptr;
	}
	return installable.size();
}

bool MirJit::export_module_c(asIScriptModule& module, std::string& c_source, std::string& manifest) {
	std::vector<asIScriptFunction*> functions;
	for (asUINT i = 0; i < module.GetFunctionCount(); ++i) {
		functions.push_back(module.GetFunctionByIndex(i));
	}
	for (asUINT t = 0; t < module.GetObjectTypeCount(); ++t) {
		asITypeInfo* type = module.GetObjectTypeByIndex(t);
		for (asUINT m = 0; m < type->GetMethodCount(); ++m) {
			functions.push_back(type->GetMethodByIndex(m, false));
		}
	}

	std::unordered_set<asIScriptFunction*> seen_functions;
	std::erase_if(functions, [&](asIScriptFunction* fn) {
		if (fn == nullptr || fn->GetFuncType() != asFUNC_SCRIPT) {
			return true;
		}
		asUINT bytecode_length = 0;
		fn->GetByteCode(&bytecode_length);
		return bytecode_length == 0 || bytecode_length * sizeof(asDWORD) > m_config.max_bytecode_bytes
		    || !seen_functions.insert(fn).second;
	});
	if (functions.empty()) {
		return false;
	}

	BytecodeToC                           generator{m_config, *m_engine, "asea_aot"};
	std::unordered_map<std::string, bool> seen_externs;
	std::string                           functions_manifest;
	std::string                           externs_manifest;
	std::unordered_set<std::string>        function_externs;
	std::vector<AotFunction>              exported;

	generator.prepare_new_context(functions);
	generator.set_map_extern_callback([&](const char* c_name, const BytecodeToC::ExternMapping& mapping, void*) {
		function_externs.emplace(c_name);
		if (!seen_externs.emplace(c_name, true).second) {
			return;
		}
		const char* kind = "";
		std::string key;
		std::string id; // engine function id at export time, only to diagnose a wrong resolution
		std::visit(
		    [&](const auto& m) {
			    using T = std::decay_t<decltype(m)>;
			    if constexpr (std::is_same_v<T, BytecodeToC::ExternBytecodeDefinition>) {
				    kind = "bytecode";
				    key  = m.fn->GetDeclaration(true, true, true);
			    } else if constexpr (std::is_same_v<T, BytecodeToC::ExternGlobalVariable>) {
				    kind = "global";
				    if (m.property != nullptr) {
					    auto* engine = static_cast<asCScriptEngine*>(m_engine);
					    const auto* first =
					        engine->registeredGlobalProps.GetFirst(m.property->nameSpace, m.property->name);
					    if (first == m.property) {
						    kind = "registered_global";
					    }
					    key = std::string{m.property->nameSpace != nullptr ? m.property->nameSpace->name.AddressOf() : ""}
					          + "::" + m.property->name.AddressOf();
				    }
			    } else if constexpr (std::is_same_v<T, BytecodeToC::ExternStringConstant>) {
				    kind = "string";
				    // hex of the characters, read back through the registered string factory
#if ANGELSCRIPT_VERSION >= 23200
				    asIStringFactory* factory = static_cast<asCScriptEngine*>(m_engine)->stringFactory;
				    if (factory != nullptr) {
					    asUINT length = 0;
					    factory->GetRawStringData(m.ptr, nullptr, &length);
					    std::string data(length, '\0');
					    factory->GetRawStringData(m.ptr, data.data(), &length);
					    static constexpr char digits[] = "0123456789abcdef";
					    for (const unsigned char c : data) {
						    key += digits[c >> 4];
						    key += digits[c & 15];
					    }
				    }
#else
				    std::ignore = m;
#endif
			    } else if constexpr (std::is_same_v<T, BytecodeToC::ExternScriptFunction>) {
				    kind = "script_function";
				    id   = std::to_string(m.id);
				    if (asIScriptFunction* f = m_engine->GetFunctionById(m.id)) {
					    key = f->GetDeclaration(true, true, true);
				    }
			    } else if constexpr (std::is_same_v<T, BytecodeToC::ExternSystemFunction>) {
				    kind = "system_function";
				    id   = std::to_string(m.id);
				    if (asIScriptFunction* f = m_engine->GetFunctionById(m.id)) {
					    key = f->GetDeclaration(true, true, true);
				    }
			    } else if constexpr (std::is_same_v<T, BytecodeToC::ExternTypeInfo>) {
				    kind = "type";
				    if (m.object_type != nullptr) {
					    key = m_engine->GetTypeDeclaration(m.object_type->GetTypeId(), true);
				    }
			    }
		    },
		    mapping
		);
		externs_manifest += std::string{c_name} + '\t' + kind + '\t' + key + '\t' + id + '\n';
	});

	for (asIScriptFunction* fn : functions) {
		function_externs.clear();
		std::vector<std::string> direct_callees;
		// translation renumbers the JitEntry arguments of the live bytecode: put them back so the function still runs
		std::vector<std::pair<asPWORD*, asPWORD>> jit_entry_args;
		for (InsRef ins : get_bytecode(*fn)) {
			if (ins.opcode() == asBC_JitEntry) {
				jit_entry_args.emplace_back(&ins.pword0(), ins.pword0());
			}
		}
		auto c_name = generator.translate_function(module.GetName(), *fn, FnConfig{}, &module, &direct_callees);
		// the numbers the translator gave to the entries, which the loader writes back in the same order
		std::string entries;
		for (InsRef ins : get_bytecode(*fn)) {
			if (ins.opcode() == asBC_JitEntry) {
				entries += (entries.empty() ? "" : ",") + std::to_string(ins.pword0());
			}
		}
		for (const auto& [slot, value] : jit_entry_args) {
			*slot = value;
		}
		const auto fingerprint = bytecode_fingerprint(*fn, m_config);
		functions_manifest += c_name + "\tfunction\t" + fn->GetDeclaration(true, true, true) + '\t'
		                      + (fingerprint ? std::to_string(*fingerprint) : "") + '\t' + entries + '\n';
		for (const auto& callee : direct_callees) {
			functions_manifest += c_name + "\tdependency\t" + callee + '\n';
		}
		for (const auto& symbol : function_externs) {
			functions_manifest += c_name + "\tuses\t" + symbol + '\n';
		}
		exported.push_back(AotFunction{std::move(c_name)});
	}

	TranspiledCode code = generator.finalize_context();
	std::string    raw;
	for (const char* block : code.source_bits) {
		raw += block;
	}

	std::vector<std::string> table_symbols = {
	    "asea_call_script_function", "asea_call_system_function", "asea_call_object_method",
	    "asea_prepare_script_stack", "asea_prepare_script_stack_and_vars", "asea_debug_message", "asea_debug_int",
	    "asea_set_internal_exception", "asea_clean_args", "asea_cast", "asea_resolve_virtual_function", "asea_alloc",
	    "asea_alloc_list", "asea_set_list_entry", "asea_list_element", "asea_free_list",
	    "asea_free", "asea_new_script_object", "asea_powi", "asea_powu", "asea_powi64", "asea_powu64",
	    "asea_generic_vtable", "asea_engine",
	};
	for (const auto& [name, unused] : seen_externs) {
		table_symbols.push_back(name);
	}
	// Include the C source so exports with different code generation settings also have distinct IDs.
	manifest = "version\tversion\t" + std::to_string(ANGELSCRIPT_VERSION) + '\t'
	           + std::to_string(AOT_FINGERPRINT_VERSION) + "\nsource\tversion\t" + std::to_string(aot_hash(raw))
	           + '\n' + functions_manifest + externs_manifest;
	std::vector<std::string> used;
	c_source = aot_redirect_externs(raw, table_symbols, exported, ANGELSCRIPT_VERSION, aot_hash(manifest), used);
	return true;
}

bool MirJit::translate_lazy_function(asIScriptFunction& fn) {
	if (!prepare_pending_function(fn)) {
		return false;
	}
	const std::array functions{&fn};
	submit_batch(functions);
	return true;
}

bool MirJit::prepare_pending_function(asIScriptFunction& fn) {
	const auto pending = m_lazy_functions.find(&fn);
	if (pending == m_lazy_functions.end() || (m_fn_config_manual_discovery && !pending->second.fn_config)) {
		return false;
	}

	const auto fn_config = pending->second.fn_config.value_or(FnConfig{});
	asUINT     bytecode_length = 0;
	if (!fn_config.disable_jit && has_script_data(fn) && fn.GetByteCode(&bytecode_length) != nullptr) {
		if (bytecode_length * sizeof(asDWORD) <= m_config.max_bytecode_bytes) {
			return true;
		}
		if (!fn_config.ignore_perf_warnings) {
			log(m_config,
			    *m_engine,
			    fn,
			    LogSeverity::ASEA_WARNING,
			    "Function not considered for JIT compilation because it is too complex");
		}
	}
	setup_jit_callback(fn, nullptr, nullptr, true);
	m_lazy_functions.erase(&fn);
	return false;
}

void MirJit::translate_pending_batch(std::vector<asIScriptFunction*> functions) {
	std::erase_if(functions, [&](asIScriptFunction* fn) { return !prepare_pending_function(*fn); });
	if (!functions.empty()) {
		submit_batch(functions);
	}
}

void MirJit::submit_batch(std::span<asIScriptFunction* const> functions) {
	auto batch = std::make_shared<AsyncMirBatch>();
	batch->jit_engine = this;
	batch->functions.reserve(functions.size());
	const auto* module = functions.front()->GetModule();
	batch->pretty_name = module != nullptr ? module->GetName() : "<anon>";
	bool dump_c = config().debug.dump_c_code;

	m_c_generator.prepare_new_context(functions);
	m_c_generator.set_map_extern_callback([&](const char* c_name, const BytecodeToC::ExternMapping&, void* raw_value) {
		batch->deferred_bindings.emplace_back(c_name, raw_value);
	});
	std::vector<std::string> direct_callees;
	for (auto* fn : functions) {
		const auto fn_config = m_lazy_functions.at(fn).fn_config.value_or(FnConfig{});
		auto c_name = m_c_generator.translate_function(batch->pretty_name, *fn, fn_config, nullptr, &direct_callees);
		std::vector<std::pair<asPWORD*, asPWORD>> jit_entry_args;
		for (InsRef ins : get_bytecode(*fn)) {
			if (ins.opcode() == asBC_JitEntry) {
				jit_entry_args.emplace_back(&ins.pword0(), ins.pword0());
			}
		}
		batch->functions.push_back({batch.get(), fn, std::move(jit_entry_args), std::move(c_name)});
		dump_c |= config().debug.allow_function_metadata_debug && fn_config.dump_c;
	}
	batch->c_source = m_c_generator.finalize_context();
	m_c_generator.set_map_extern_callback({});

	if (m_c_generator.get_fallback_count() > 0) {
		log(config(),
		    engine(),
		    LogSeverity::ASEA_PERF_HINT,
		    "Number of fallbacks for module \"{}\": {}",
		    batch->pretty_name,
		    m_c_generator.get_fallback_count());
	}

	if (dump_c) {
		angelsea_assert(config().debug.dump_c_code_file != nullptr);
		for (const char* block : batch->c_source.source_bits) {
			std::ignore = fputs(block, config().debug.dump_c_code_file);
		}
		std::ignore = fflush(config().debug.dump_c_code_file);
	}
	{
		std::lock_guard lk{m_async_finalize_mutex};
		if (!direct_callees.empty()) {
			track_direct_group(functions);
		}
		for (auto& fn : batch->functions) {
			m_async_functions.insert_or_assign(fn.script_function, std::shared_ptr<AsyncMirFunction>{batch, &fn});
			setup_jit_callback(*fn.script_function, jit_entry_await_async, &fn, true);
			m_lazy_functions.erase(fn.script_function);
		}
	}

	{
		std::unique_lock lk{m_termination_mutex};
		++m_terminating_threads;
	}
	if (m_compile_callback) {
		m_compile_callback(
		    +[](void* ud) {
			    const std::unique_ptr<std::shared_ptr<AsyncMirBatch>> owner{
			        static_cast<std::shared_ptr<AsyncMirBatch>*>(ud)};
			    auto& batch = **owner;
			    batch.jit_engine->codegen_async_batch(batch);
		    },
		    new std::shared_ptr<AsyncMirBatch>{std::move(batch)}
		);
	} else {
		codegen_async_batch(*batch);
	}
}

void MirJit::codegen_async_batch(AsyncMirBatch& batch) {
#if !ASEA_NO_MIR
	batch.compiled = compile_batch(batch);
#endif
	{
		std::lock_guard lk{m_async_finalize_mutex};
		batch.ready.store(true);
	}

	std::unique_lock lk{m_termination_mutex};
	--m_terminating_threads;
	m_termination_cv.notify_one();
}

#if !ASEA_NO_MIR
bool MirJit::compile_batch(AsyncMirBatch& batch) {
	Mir compile_mir;
	{
		C2Mir c2mir{compile_mir};

		std::array macros{
		    // Trigger the various definitions and macros of the generated header
		    c2mir_macro_command{.def_p = int(true), .name = "ASEA_SUPPORT", .def = "1"},
#ifdef _MSC_VER
		    c2mir_macro_command{.def_p = int(true), .name = "ASEA_ABI_MSVC", .def = "1"},
#endif
		};

		c2mir_options c_options{
		    .message_file       = config().debug.c2mir_diagnostic_file,
		    .debug_p            = int(false),
		    .verbose_p          = int(false),
		    .ignore_warnings_p  = int(false),
		    .no_prepro_p        = int(false),
		    .prepro_only_p      = int(false),
		    .syntax_only_p      = int(false),
		    .pedantic_p         = int(false), // seems to break compile..?
		    .asm_p              = int(false),
		    .object_p           = int(false),
		    .module_num         = 0, // ?
		    .prepro_output_file = nullptr,
		    .output_file_name   = nullptr,
		    .macro_commands_num = macros.size(),
		    .include_dirs_num   = 0,
		    .macro_commands     = macros.data(),
		    .include_dirs       = nullptr,
		};

		InputData input_data(batch.c_source);
		if (c2mir_compile(compile_mir, &c_options, c2mir_getc_callback, &input_data, batch.pretty_name.c_str(), nullptr)
		    == 0) {
			log(config(), engine(), LogSeverity::ASEA_ERROR, "Failed to compile C for \"{}\"", batch.pretty_name);
			return false;
		}

		const auto module = DLIST_TAIL(MIR_module_t, *MIR_get_module_list(compile_mir));
		if (module == nullptr) {
			log(config(), engine(), LogSeverity::ASEA_ERROR, "Missing MIR module for \"{}\"", batch.pretty_name);
			return false;
		}
		std::unordered_map<std::string_view, MIR_item_t> definitions;
		for (auto item = DLIST_HEAD(MIR_item_t, module->items); item != nullptr; item = DLIST_NEXT(MIR_item_t, item)) {
			if (item->item_type == MIR_func_item) {
				definitions.emplace(item->u.func->name, item);
			}
		}
		std::vector<MIR_item_t> entries;
		entries.reserve(batch.functions.size());
		for (const auto& fn : batch.functions) {
			const auto found = definitions.find(fn.c_name);
			if (found == definitions.end()) {
				log(config(), engine(), LogSeverity::ASEA_ERROR, "Missing MIR entry for \"{}\"", fn.c_name);
				return false;
			}
			entries.push_back(found->second);
		}

		// trigger MIR linking and codegen
		//
		// this MUST in all circumstances be a full compile as the called code should never ever call into MIR code from
		// thunks, which would not be thread safe!
		//
		// this code is on the edge of reasonableness, because I don't think MIR really intends you to execute code in a
		// context that is having new stuff generated for it. at the same time, it doesn't seem like MIR ever
		// manipulates data actively pointed at by already generated code.
		// so long as lazy generation thunks are not being used, it looks like it should be ok, and it doesn't cause
		// issues with a commercial app.
		//
		// TODO: move this to its own task in a way that allows more threading
		// TODO: pool of MIR contexts to allow parallelizing further?
		// TODO: moving parts of the opt pipeline so more stuff can be done in the original context in MIR? might be
		// easy, might be complicated.
		{
			std::lock_guard lk{m_mir_lock};
			MIR_change_module_ctx(compile_mir, module, m_mir);
			MIR_load_module(m_mir, module);

			MIR_gen_init(m_mir);

			MIR_gen_set_debug_file(m_mir, config().debug.mir_diagnostic_file);
			MIR_gen_set_debug_level(m_mir, config().debug.mir_debug_level);

			MIR_gen_set_optimize_level(m_mir, config().mir_optimization_level);

			for (const auto& [c_name, raw_value] : batch.deferred_bindings) {
				MIR_load_external(m_mir, c_name.c_str(), raw_value);
			}

			MIR_link(m_mir, MIR_set_gen_interface, nullptr);

			for (std::size_t i = 0; i < entries.size(); ++i) {
				batch.functions[i].jit_function = std::bit_cast<asJITFunction>(MIR_gen(m_mir, entries[i]));
			}

			if (config().debug.dump_mir_code) {
				angelsea_assert(config().debug.dump_mir_code_file != nullptr);
				MIR_output(m_mir, config().debug.dump_mir_code_file);
			}

			MIR_gen_finish(m_mir);

			if (config().hack_mir_minimize) {
				MIR_minimize_module(m_mir, module);
				MIR_minimize(m_mir);
			}
		}
	}
	return std::ranges::all_of(batch.functions, [](const AsyncMirFunction& fn) { return fn.jit_function != nullptr; });
}
#endif // !ASEA_NO_MIR

void MirJit::link_ready_functions() {
	std::lock_guard lk{m_async_finalize_mutex};
	for (auto it = m_async_functions.begin(); it != m_async_functions.end();) {
		if (it->second->batch->ready.load()) {
			auto& fn = *it->second;
			if (!fn.batch->compiled) {
				m_direct_groups.erase(fn.script_function);
			}
			link_function(fn);
			it = m_async_functions.erase(it);
		} else {
			++it;
		}
	}
}

void MirJit::link_function(AsyncMirFunction& fn) {
	if (!has_script_data(*fn.script_function)) {
		return;
	}
	if (!fn.batch->compiled) {
		setup_jit_callback(*fn.script_function, nullptr, nullptr, true);
		return;
	}
	for (auto [ptr, arg] : fn.jit_entry_args) {
		*ptr = arg;
	}

	m_ignore_unregister             = fn.script_function;
	[[maybe_unused]] const auto err = set_jit_function(*fn.script_function, fn.jit_function);
	angelsea_assert(err == asSUCCESS);
	m_ignore_unregister = nullptr;
}

void MirJit::setup_jit_callback(asIScriptFunction& function, asJITFunction callback, void* ud, bool ignore_unregister) {
	if (!has_script_data(function)) {
		return;
	}
	for (InsRef ins : get_bytecode(function)) {
		if (ins.opcode() == asBC_JitEntry) {
			ins.pword0() = std::bit_cast<asPWORD>(ud);
		}
	}

	if (ignore_unregister) {
		m_ignore_unregister = &function;
	}
	set_jit_function(function, callback);
	if (ignore_unregister) {
		m_ignore_unregister = nullptr;
	}
}

void MirJit::discover_fn_config() {
	if (!m_request_fn_config_callback) {
		return;
	}

	for (auto it = m_lazy_functions.begin(); it != m_lazy_functions.end();) {
		auto& [script_fn, lazy_fn] = *it;
		if (!lazy_fn.fn_config.has_value()) {
			lazy_fn.fn_config = m_request_fn_config_callback(*script_fn);
		}

		if (lazy_fn.fn_config->disable_jit) {
			// Clear the entry before releasing the record that its bytecode references.
			setup_jit_callback(*script_fn, nullptr, nullptr, true);
			it = m_lazy_functions.erase(it);
		} else {
			++it;
		}
	}

	if (m_config.triggers.eager) {
		while (true) {
			const auto first = std::ranges::find_if(m_lazy_functions, [](const auto& entry) {
				return entry.second.fn_config.has_value();
			});
			if (first == m_lazy_functions.end()) {
				break;
			}
			auto* fn = first->first;
			auto* module = fn->GetModule();
			std::vector<asIScriptFunction*> batch{fn};
			if (module != nullptr && !static_cast<asCScriptFunction*>(fn)->IsShared()) {
				for (const auto& [candidate, pending] : m_lazy_functions) {
					if (candidate != fn && pending.fn_config && candidate->GetModule() == module
					    && !static_cast<asCScriptFunction*>(candidate)->IsShared()) {
						batch.push_back(candidate);
					}
				}
			}
			translate_pending_batch(std::move(batch));
		}
	}
}

} // namespace angelsea::detail
