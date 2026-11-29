#!/bin/sh
# AOT check: export every script of the corpus, build it with clang, load it and compare with the VM.
# usage: run.sh <angelsea-differential> <work dir> [extra clang flags]
# CC=cl builds with MSVC (run from a vcvars shell; EXT=dll).
# On Windows pass -DASEA_ABI_MSVC=1 and set EXT=dll; on Linux EXT=so and -fPIC.
diff_bin=$1; work=$2; shift 2
ext=${EXT:-so}
cc=${CC:-clang}
here=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$work"
fail=0

loaded_count() {
	sed -n 's/LoadAot: \([0-9]*\) functions/\1/p' | head -1
}

check_direct_dependencies() {
	awk -F '\t' '
		$2 == "function" {
			for (i = 1; i <= 4; i++)
				if (index($3, names[i] "(")) symbols[i] = $1
		}
		$2 == "dependency" { edges[$1 SUBSEP $3] = 1 }
		BEGIN {
			names[1] = "testThreeFunctionChain"; names[2] = "chainTop"
			names[3] = "chainMiddle"; names[4] = "chainLeaf"
		}
		END {
			for (i = 1; i <= 3; i++)
				if (!symbols[i] || !symbols[i+1] || !((symbols[i] SUBSEP symbols[i+1]) in edges))
					exit 1
		}
	' "$1"
}

check_direct_fallbacks() (
	original=$1
	base=$2
	expected=$3
	mutated="$base-literal.as"
	renamed="$base-renamed.as"
	sed 's/value \* value + 3/value * value + 4/' "$original" >"$mutated" || return 1
	sed 's/chainLeaf/renamedChainLeaf/g' "$original" >"$renamed" || return 1
	for script in "$mutated" "$renamed"; do
		result=$(ASEA_HITS=999999999 ASEA_AOT="$base" "$diff_bin" --all "$script" 2>&1) || return 1
		actual=$(echo "$result" | loaded_count)
		if [ "${actual:-0}" -ne "$expected" ]; then
			return 1
		fi
	done
	# Only the top matches the filter, so its dependencies cannot be installed.
	result=$(ASEA_HITS=999999999 ASEA_AOT_ONLY=chainTop ASEA_AOT="$base" \
		"$diff_bin" --all "$original" 2>&1) || return 1
	[ "$(echo "$result" | loaded_count)" = 0 ] || return 1

	# Editing a single extern row invalidates the pair.
	altered="$base.altered"
	cp "$base.$ext" "$altered.$ext" || return 1
	awk '
		BEGIN { FS = OFS = "\t" }
		$2 == "bytecode" && / chainLeaf\(/ { $3 = "int missingChainLeaf(int value)"; changed = 1 }
		{ print }
		END { exit !changed }
	' "$base.externs" >"$altered.externs" || return 1
	result=$(ASEA_HITS=999999999 ASEA_AOT="$altered" "$diff_bin" --all "$original" 2>&1) || return 1
	[ "$(echo "$result" | loaded_count)" = 0 ] || return 1

	awk 'BEGIN { FS = OFS = "\t" } NR == 1 { NF = 3 } { print }' "$base.externs" >"$altered.externs" || return 1
	result=$(ASEA_HITS=999999999 ASEA_AOT="$altered" "$diff_bin" --all "$original" 2>&1) || return 1
	[ "$(echo "$result" | loaded_count)" = 0 ]
)

check_mismatched_export() (
	base=$1
	fresh="$base.fresh"
	mutated="$base-literal.as"
	ASEA_HITS=999999999 ASEA_EXPORT_C="$fresh" "$diff_bin" --all "$mutated" >/dev/null 2>&1 || return 1
	[ -s "$fresh.c" ] && [ -s "$fresh.externs" ] || return 1
	cp "$base.$ext" "$fresh.$ext" || return 1
	result=$(ASEA_HITS=999999999 ASEA_AOT="$fresh" "$diff_bin" --all "$mutated" 2>&1) || return 1
	[ "$(echo "$result" | loaded_count)" = 0 ]
)

check_shifted_cast() (
	[ "$1" = 1 ] || return 1
	result=$(ASEA_HITS=999999999 ASEA_AOT_ONLY=castProbe ASEA_SHIFT_CAST_ID=1 ASEA_AOT="$work/$b" \
		"$diff_bin" --cast-fixture "$f" 2>&1) || return 1
	[ "$(echo "$result" | loaded_count)" = 0 ]
)

check_suspend_load() (
	result=$(ASEA_HITS=999999999 run_fixture "$f" 2>&1) || return 1
	[ "$(echo "$result" | loaded_count)" = "$1" ]
)

check_suspend_probe() (
	[ "$1" = "$2" ] || return 1
	expected=$2
	shift 2
	ASEA_AOT="$work/$b" ASEA_STRICT_SUSPEND=1 check_suspend_load 0 || return 1

	strict="$b.strict"
	ASEA_HITS=999999999 ASEA_STRICT_SUSPEND=1 ASEA_EXPORT_C="$work/$strict" run_fixture "$f" >/dev/null 2>&1 \
	    || return 1
	[ -s "$work/$strict.c" ] && [ -s "$work/$strict.externs" ] || return 1
	build "$strict" "$@" || return 1
	ASEA_AOT="$work/$strict" ASEA_STRICT_SUSPEND=1 check_suspend_load "$expected" || return 1
	ASEA_AOT="$work/$strict" check_suspend_load 0
)

check_excluded_callee() (
	[ "$1" = 1 ] || return 1
	awk -F '\t' '
		$2 == "function" && $3 == "void main()" { caller = $1 }
		$2 == "function" && / excludedCallee\(/ { exported = 1 }
		$2 == "bytecode" && / excludedCallee\(/ { bytecode = $1 }
		$2 == "uses" { uses[$1 SUBSEP $3] = 1 }
		$2 == "dependency" { dependency = 1 }
		END { exit !(caller && bytecode && ((caller SUBSEP bytecode) in uses) && !exported && !dependency) }
	' "$work/$b.externs" || return 1
	# Keep the callee declaration and the caller body. Force several new live 64-bit frame slots in the callee.
	mutated="$work/$b-grown.as"
	awk '
		/return value;/ {
			print "    uint64 first = uint64(value) * value;"
			print "    uint64 second = (first >> 7) + value;"
			print "    uint64 third = (second >> 3) + first;"
			print "    uint64 fourth = (third >> 5) + second;"
			print "    return value + uint(first + second + third + fourth);"
			next
		}
		{ print }
	' "$f" >"$mutated" || return 1
	result=$(ASEA_HITS=999999999 ASEA_AOT="$work/$b" run_fixture "$mutated" 2>&1) || return 1
	[ "$(echo "$result" | loaded_count)" = 0 ]
)

check_ambiguous_factory() (
	[ "$1" = 1 ] || return 1
	awk -F '\t' '
		$3 ~ / Item\(/ && $2 == "script_function" { factory = 1 }
		$3 ~ / Item\(/ && $2 == "bytecode" { bytecode = 1 }
		END { exit !(factory && bytecode) }
	' "$work/$b.externs" || return 1
	result=$(ASEA_AOT_DUPLICATE_FACTORY=1 ASEA_AOT="$work/$b" run_fixture "$f" 2>&1) || return 1
	[ "$(echo "$result" | loaded_count)" = 0 ]
)

check_generic_handle_mode() (
	[ "$1" = 1 ] || return 1
	# Confirm the artifact actually emits a direct call to getAotHandle.
	symbol=$(awk -F '\t' '$2 == "system_function" && $3 ~ / getAotHandle\(/ { print $1 }' "$work/$b.externs")
	[ -n "$symbol" ] && grep -q "^#define $symbol " "$work/$b.c" || return 1
	result=$(ASEA_AOT_GENERIC_MODE_1=1 ASEA_AOT="$work/$b" run_fixture "$f" 2>&1) || return 1
	[ "$(echo "$result" | loaded_count)" = 0 ]
)

check_array_access_layout() (
	[ "$1" = 2 ] || return 1
	grep -q 'array_index >= array_count' "$work/$b.c" || return 1
	for setting in ASEA_NO_ARRAY_ACCESS ASEA_SHIFT_ARRAY_LAYOUT; do
		result=$(export "$setting=1"; ASEA_AOT="$work/$b" run_fixture "$f" 2>&1) || return 1
		[ "$(echo "$result" | loaded_count)" = 1 ] || return 1
		result=$(export "$setting=1"; ASEA_AOT_ONLY=arrayAccessProbe ASEA_AOT="$work/$b" run_fixture "$f" 2>&1) \
		    || return 1
		[ "$(echo "$result" | loaded_count)" = 0 ] || return 1
	done
)

run_fixture() {
	case "$b" in
		cast_shift) ASEA_HITS=999999999 ASEA_AOT_ONLY=castProbe "$diff_bin" --cast-fixture "$1" ;;
		excluded_callee) ASEA_HITS=999999999 "$diff_bin" --max-bytecode-bytes 128 "$1" ;;
		shared_factory) ASEA_HITS=999999999 "$diff_bin" --aot-shared-factory "$1" ;;
		generic_handle) ASEA_HITS=999999999 "$diff_bin" --aot-generic-handle "$1" ;;
		array_access_layout) ASEA_HITS=999999999 "$diff_bin" --all "$1" ;;
		suspend_line_cues) "$diff_bin" --aot-suspend-line-cues --entry 'int main()' "$1" ;;
		suspend_inline_call) "$diff_bin" --aot-suspend-inline-call --entry 'int caller()' "$1" ;;
		*) "$diff_bin" "$script_arg" "$1" ;;
	esac
}

for f in "$here"/scripts/*.as "$here"/bench/*.as "$here"/scripts/arrays/list_value.as \
         "$here"/scripts/arrays/cast_shift.as "$here"/aot/excluded_callee.as \
         "$here"/aot/shared_factory.as "$here"/aot/generic_handle.as "$here"/aot/array_access_layout.as \
         "$here"/aot/suspend_line_cues.as "$here"/aot/suspend_inline_call.as; do
	b=$(basename "$f" .as)
	script_arg=--all
	required=no
	if [ "$f" = "$here/scripts/arrays/list_value.as" ]; then
		script_arg=--list-value
		required=yes
	elif [ "$b" = direct_call_frames ] || [ "$b" = cast_shift ] || [ "$b" = excluded_callee ] \
	  || [ "$b" = shared_factory ] || [ "$b" = generic_handle ] || [ "$b" = array_access_layout ] \
	  || [ "$b" = array_access ] || [ "$b" = array_primitives ] || [ "$b" = float_integer_casts ] \
	  || [ "$b" = suspend_line_cues ] || [ "$b" = suspend_inline_call ]; then
		# Export and load are mandatory, including on targets with only the AOT backend.
		required=yes
	elif ! run_fixture "$f" >/dev/null 2>&1; then
		echo "skip $b (does not run with the JIT alone)"; continue
	fi
	rm -f "$work/$b".*
	if ! ASEA_EXPORT_C="$work/$b" run_fixture "$f" >/dev/null 2>&1 && [ "$required" = yes ]; then
		echo "EXPORT FAIL $b"; fail=1; continue
	fi
	if [ ! -f "$work/$b.c" ] || [ ! -f "$work/$b.externs" ]; then
		if [ "$required" = yes ]; then
			echo "EXPORT FAIL $b"; fail=1
		fi
		continue
	fi
	if [ "$b" = direct_call_frames ] && ! check_direct_dependencies "$work/$b.externs"; then
		echo "DEPENDENCY FAIL $b"; fail=1; continue
	fi
	if [ "$cc" = cl ]; then
		# the x64 branch of the generated ABI ladder needs this flag; a 32-bit target must not set it
		msvc_abi=; [ "${VSCMD_ARG_TGT_ARCH:-x64}" = x64 ] && msvc_abi=/DASEA_ABI_MSVC=1
		build() (
			stem=$1
			cd "$work" &&
				MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL="*" cl /nologo /TC /O2 /LD \
				"/FI$(cd "$here/aot" && pwd -W)/msvc_shim.h" /DASEA_SUPPORT=1 \
				$msvc_abi "$stem.c" "/Fe:$stem.$ext" >"$stem.err" 2>&1
		)
	else
		build() (
			stem=$1
			shift
			$cc -shared -O2 -DASEA_SUPPORT=1 -Wno-everything "$@" "$work/$stem.c" \
			    -o "$work/$stem.$ext" 2>"$work/$stem.err"
		)
	fi
	if ! build "$b" "$@"; then
		echo "BUILD FAIL $b"; fail=1; continue
	fi
	out=$(ASEA_HITS=999999999 ASEA_AOT="$work/$b" run_fixture "$f" 2>&1)
	loaded=$(echo "$out" | loaded_count)
	if echo "$out" | grep -q "MISMATCH" || ! echo "$out" | grep -q "all scripts match"; then
		echo "MISMATCH $b"; fail=1
		echo "$out" | grep -v '^ok ' | head -20 | sed 's/^/    /'
	elif [ "${loaded:-0}" -eq 0 ]; then
		echo "LOAD FAIL $b (no AOT functions installed)"; fail=1
	elif [ "$b" = direct_call_frames ] && {
		[ "$loaded" -le 4 ] || ! check_direct_fallbacks "$f" "$work/$b" "$((loaded - 4))"
	}; then
		echo "DEPENDENCY FALLBACK FAIL $b"; fail=1
	elif [ "$b" = direct_call_frames ] && ! check_mismatched_export "$work/$b"; then
		echo "EXPORT PAIR FAIL $b"; fail=1
	elif [ "$b" = cast_shift ] && ! check_shifted_cast "$loaded"; then
		echo "SHIFTED CAST FAIL $b"; fail=1
	elif [ "$b" = excluded_callee ] && ! check_excluded_callee "$loaded"; then
		echo "CALLEE FRAME FALLBACK FAIL $b"; fail=1
	elif [ "$b" = shared_factory ] && ! check_ambiguous_factory "$loaded"; then
		echo "AMBIGUOUS FACTORY FALLBACK FAIL $b"; fail=1
	elif [ "$b" = generic_handle ] && ! check_generic_handle_mode "$loaded"; then
		echo "GENERIC HANDLE MODE FALLBACK FAIL $b"; fail=1
	elif [ "$b" = array_access_layout ] && ! check_array_access_layout "$loaded"; then
		echo "ARRAY ACCESS LAYOUT FALLBACK FAIL $b"; fail=1
	elif [ "$b" = array_access_layout ] && ! ASEA_AOT="$work/$b" ASEA_STRICT_SUSPEND=1 check_suspend_load 0; then
		echo "STRICT SUSPEND FALLBACK FAIL $b"; fail=1
	elif [ "$b" = suspend_line_cues ] && ! check_suspend_probe "$loaded" 1 "$@"; then
		echo "LINE CUE SUSPEND MODE FAIL $b"; fail=1
	elif [ "$b" = suspend_inline_call ] && {
		! grep -q 'cs->len < cs->max_len' "$work/$b.c" || ! check_suspend_probe "$loaded" 2 "$@"
	}; then
		echo "INLINE CALL SUSPEND MODE FAIL $b"; fail=1
	elif [ "$b" = float_integer_casts ] && [ "$loaded" != 7 ]; then
		echo "FLOAT CAST LOAD FAIL $b (expected 7 functions, loaded $loaded)"; fail=1
	else
		echo "ok $b (aot functions: $loaded)"
	fi
done
exit $fail
