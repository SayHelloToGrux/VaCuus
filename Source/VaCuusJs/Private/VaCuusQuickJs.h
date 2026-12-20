// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT

#pragma once

#include "Misc/EngineVersionComparison.h"

/**
 * THE ONE PLACE quickjs.h IS INCLUDED FROM. Nothing in this module may include
 * "quickjs.h" directly; include this instead.
 *
 * WHY IT EXISTS -- the first Win64 build, which is the first time the vendored header met
 * MSVC. quickjs.h:856 is
 *
 *     static inline JSValue JS_ToBoolean(JSContext *ctx, JSValueConst val)
 *     { return JS_NewBool(ctx, JS_ToBool(ctx, val)); }
 *
 * and JS_ToBool returns int while JS_NewBool takes a bool, so MSVC raises C4800
 * ("implicit conversion to bool, possible information loss") in the HEADER, once per
 * including TU -- 20 of them. clang has no such warning, which is why Linux and macOS
 * never saw it.
 *
 * WHY NOT THE MECHANISM VaCuusRml USES. VaCuusRml.Build.cs hands its vendored headers to
 * UBT as a *system* include path, which becomes /external:W0 on MSVC and -isystem on
 * clang. That is not available here: ModuleRules.cs:1281 declares only
 * PublicSystemIncludePaths -- there is no private system variant -- and quickjs's include
 * path is deliberately PRIVATE (VaCuusJs.Build.cs), because patch #1 strips JS_* symbol
 * visibility and an unreachable header is what makes a wrong include fail at compile time
 * instead of at load time. Making it public to buy a warning flag would trade a real
 * invariant for a cosmetic one. So the suppression is scoped to this header instead,
 * which is narrower than /external:W0 anyway: it names one warning rather than silencing
 * the whole file.
 *
 * The push/pop pair is what keeps it from leaking into the includer's own code.
 */

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push)
// C4800: implicit conversion to bool. quickjs.h:856, JS_ToBoolean.
#pragma warning(disable : 4800)
#endif

#if defined(VACUUS_QUICKJS_HIDE_SYMBOLS)
#include "VaCuusQuickJsAndroidHeaders.h"
#pragma GCC visibility push(hidden)
#endif
#include "quickjs.h"
#if defined(VACUUS_QUICKJS_HIDE_SYMBOLS)
#pragma GCC visibility pop
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#endif

#if UE_VERSION_OLDER_THAN(5, 0, 0)
// The vendored declaration macros use C++20 designated union initializers.
// Populate the same union members with assignments in C++17.
namespace VaCuusQuickJs
{
inline JSCFunctionListEntry DefineMagicFunction(const char* Name, uint8_t Length,
	decltype(JSCFunctionType::generic_magic) Function, int16_t Magic)
{
	JSCFunctionListEntry Entry{Name, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, JS_DEF_CFUNC, Magic, {}};
	Entry.u.func.length = Length;
	Entry.u.func.cproto = JS_CFUNC_generic_magic;
	Entry.u.func.cfunc.generic_magic = Function;
	return Entry;
}

inline JSCFunctionListEntry DefineAccessor(const char* Name,
	decltype(JSCFunctionType::getter) Getter, decltype(JSCFunctionType::setter) Setter)
{
	JSCFunctionListEntry Entry{Name, JS_PROP_CONFIGURABLE, JS_DEF_CGETSET, 0, {}};
	Entry.u.getset.get.getter = Getter;
	Entry.u.getset.set.setter = Setter;
	return Entry;
}

inline JSCFunctionListEntry DefineMagicAccessor(const char* Name,
	decltype(JSCFunctionType::getter_magic) Getter, decltype(JSCFunctionType::setter_magic) Setter, int16_t Magic)
{
	JSCFunctionListEntry Entry{Name, JS_PROP_CONFIGURABLE, JS_DEF_CGETSET_MAGIC, Magic, {}};
	Entry.u.getset.get.getter_magic = Getter;
	Entry.u.getset.set.setter_magic = Setter;
	return Entry;
}
}

#undef JS_CFUNC_DEF
#define JS_CFUNC_DEF(Name, Length, Function) \
	{ Name, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, JS_DEF_CFUNC, 0, { { Length, JS_CFUNC_generic, { Function } } } }
#undef JS_CFUNC_MAGIC_DEF
#define JS_CFUNC_MAGIC_DEF(Name, Length, Function, Magic) VaCuusQuickJs::DefineMagicFunction(Name, Length, Function, Magic)
#undef JS_CGETSET_DEF
#define JS_CGETSET_DEF(Name, Getter, Setter) VaCuusQuickJs::DefineAccessor(Name, Getter, Setter)
#undef JS_CGETSET_MAGIC_DEF
#define JS_CGETSET_MAGIC_DEF(Name, Getter, Setter, Magic) VaCuusQuickJs::DefineMagicAccessor(Name, Getter, Setter, Magic)
#endif
