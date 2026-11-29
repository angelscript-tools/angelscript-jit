// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include <angelscript.h>
#include <cstring>
#include <new>
#include <string_view>

namespace list_fixture {

struct ListValue {
	int value;
};

inline void construct_list_value(asIScriptGeneric* call) {
	const auto* buffer = static_cast<const asBYTE*>(call->GetArgAddress(0));
	int type_id, value;
	std::memcpy(&type_id, buffer, sizeof(type_id));
	std::memcpy(&value, buffer + sizeof(type_id), sizeof(value));
	const auto* type    = call->GetEngine()->GetTypeInfoById(type_id);
	const bool  is_item = type != nullptr && std::string_view{type->GetName()} == "ListItem";
	::new (call->GetObject()) ListValue{is_item ? value : 0};
}

inline bool register_list_value(asIScriptEngine& engine) {
	const auto flags = asOBJ_VALUE | asOBJ_POD | asGetTypeTraits<ListValue>();
	return engine.RegisterObjectType("ListValue", sizeof(ListValue), flags) >= 0
	    && engine.RegisterObjectBehaviour(
	           "ListValue",
	           asBEHAVE_LIST_CONSTRUCT,
	           "void f(const int &in) {?}",
	           asFUNCTION(construct_list_value),
	           asCALL_GENERIC
	       ) >= 0
	    && engine.RegisterObjectProperty("ListValue", "int value", asOFFSET(ListValue, value)) >= 0;
}

} // namespace list_fixture
