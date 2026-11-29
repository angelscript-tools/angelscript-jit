// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include <angelsea/config.hpp>
#include <scriptarray/scriptarray.h>

#include <cstddef>
#include <cstring>
#include <memory>
#include <stdexcept>

namespace array_fixture {

struct ArrayLayoutProbe : CScriptArray {
	// Form a pointer to the protected base member and apply it to an actual add-on object.
	static auto buffer_member() { return &ArrayLayoutProbe::buffer; }
};

inline const angelsea::JitConfig::ArrayAccess& layout() {
	static const auto access = [] {
		// Keep the probe's template instance and type IDs out of the engines running the fixtures.
		const auto release_engine = [](asIScriptEngine* engine) { engine->ShutDownAndRelease(); };
		const std::unique_ptr<asIScriptEngine, decltype(release_engine)> engine{asCreateScriptEngine(), release_engine};
		if (!engine) {
			throw std::runtime_error{"could not create array layout probe engine"};
		}
		RegisterScriptArray(engine.get(), true);
		auto* type = engine->GetTypeInfoByDecl("array<int>");
		if (type == nullptr) {
			throw std::runtime_error{"could not instantiate array layout probe"};
		}
		const auto release_array = [](CScriptArray* array) { array->Release(); };
		const std::unique_ptr<CScriptArray, decltype(release_array)> sample{
		    CScriptArray::Create(type, asUINT{3}), release_array
		};
		if (!sample) {
			throw std::runtime_error{"could not allocate array layout probe"};
		}

		struct BufferHeader {
			asDWORD capacity;
			asDWORD count;
		};
		const auto& buffer = (*sample).*ArrayLayoutProbe::buffer_member();
		const auto count_offset = offsetof(BufferHeader, count);
		// Make capacity differ from size so an SDK layout change cannot silently swap the fields.
		sample->Reserve(8);
		const auto data_offset = reinterpret_cast<asPWORD>(sample->At(0)) - reinterpret_cast<asPWORD>(buffer);
		asUINT count = 0;
		std::memcpy(&count, reinterpret_cast<const char*>(buffer) + count_offset, sizeof(count));
		if (data_offset < sizeof(BufferHeader) || count != sample->GetSize()) {
			throw std::runtime_error{"unexpected array layout in SDK add-on"};
		}
		return angelsea::JitConfig::ArrayAccess{
		    .template_name = "array",
		    .template_namespace = "",
		    .buffer_offset = reinterpret_cast<asPWORD>(&buffer) - reinterpret_cast<asPWORD>(sample.get()),
		    .count_offset = count_offset,
		    .data_offset = data_offset,
		};
	}();
	return access;
}

} // namespace array_fixture
