/**************************************************************************/
/*  quickjs_binder.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "quickjs_binder.h"

#include "core/class_db.h"
#include "core/engine.h"
#include "core/global_constants.h"
#include "core/io/multiplayer_api.h"
#include "core/io/resource_loader.h"
#include "core/math/math_defs.h"
#include "core/object.h"
#include "core/os/file_access.h"
#include "core/os/os.h"
#include "core/print_string.h"
#include "core/reference.h"
#include "core/script_language.h"
#include "dts_generator.h"
#include "js_builtin_funcs.h"
#include "js_script.h"
#include "scene/main/node.h"
#include "ts_transpiler.h"

#include <cstdint>
#include <cstring>

QuickJSBinder *QuickJSBinder::singleton = nullptr;

// Helper conversion functions
static inline String js_to_godot_string(JSContext *ctx, JSValueConst val) {
	size_t len = 0;
	const char *str = JS_ToCStringLen(ctx, &len, val);
	if (!str) {
		return String();
	}
	String ret;
	ret.parse_utf8(str, len);
	JS_FreeCString(ctx, str);
	return ret;
}

static inline JSValue godot_string_to_js(JSContext *ctx, const String &str) {
	CharString utf8 = str.utf8();
	return JS_NewStringLen(ctx, utf8.get_data(), utf8.length());
}

static void _godot_object_finalizer(JSRuntime *rt, JSValue val) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetRuntimeOpaque(rt);
	if (!binder) {
		return;
	}
	JSObjectBinding *binding = (JSObjectBinding *)JS_GetOpaque(val, binder->godot_object_class_id);
	if (!binding) {
		return;
	}
	JS_SetOpaque(val, nullptr);
	binding->js_obj = JS_UNDEFINED;

	JSObjectBinding **live = binder->live_bindings.getptr(binding->instance_id);
	if (live && *live == binding) {
		binder->live_bindings.erase(binding->instance_id);
	}

	if (!binding->detached && binding->godot_obj && ObjectDB::get_instance(binding->instance_id) == binding->godot_obj) {
		// Handle Reference unref if we owned a Godot reference (and NOT during shutdown where Godot may already be tearing down)
		if (binding->is_reference && binding->owns_godot_ref && !binder->shutting_down) {
			Object *obj = ObjectDB::get_instance(binding->instance_id);
			if (obj) {
				Reference *ref = Object::cast_to<Reference>(obj);
				if (ref && ref->unreference()) {
					memdelete(ref);
				}
			}
		}
	}
	memdelete(binding);
}

static void _variant_finalizer(JSRuntime *rt, JSValue val) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetRuntimeOpaque(rt);
	if (!binder) {
		return;
	}
	JSClassID cid = JS_GetClassID(val);
	JSVariantBinding *vb = (JSVariantBinding *)JS_GetOpaque(val, cid);
	if (vb) {
		JS_SetOpaque(val, nullptr);
		memdelete(vb);
	}
}

// ============================================================================
// JSSignalPromiseReceiver
// ============================================================================

void JSSignalPromiseReceiver::_bind_methods() {
	MethodInfo mi("_on_signal");
	ClassDB::bind_vararg_method(METHOD_FLAGS_DEFAULT, "_on_signal", &JSSignalPromiseReceiver::_on_signal, mi);
}

void JSSignalPromiseReceiver::setup(JSContext *p_ctx, JSValue p_resolve, JSValue p_reject, Object *p_source, const StringName &p_signal) {
	ctx = p_ctx;
	resolve_func = JS_DupValue(ctx, p_resolve);
	reject_func = JS_DupValue(ctx, p_reject);
	source_id = p_source->get_instance_id();
	signal_name = p_signal;
	p_source->connect(signal_name, this, "_on_signal", Vector<Variant>(), Object::CONNECT_ONESHOT);
}

Variant JSSignalPromiseReceiver::_on_signal(const Variant **p_args, int p_argcount, Variant::CallError &r_error) {
	r_error.error = Variant::CallError::CALL_OK;
	if (resolved || !ctx) {
		return Variant();
	}
	resolved = true;
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (!binder || binder->shutting_down) {
		cleanup();
		return Variant();
	}

	JSValue arg_val;
	if (p_argcount == 0) {
		arg_val = JS_UNDEFINED;
	} else if (p_argcount == 1) {
		arg_val = binder->variant_to_js(*p_args[0]);
	} else {
		arg_val = JS_NewArray(ctx);
		for (int i = 0; i < p_argcount; i++) {
			JS_SetPropertyUint32(ctx, arg_val, i, binder->variant_to_js(*p_args[i]));
		}
	}

	JSValue res = JS_Call(ctx, resolve_func, JS_UNDEFINED, 1, &arg_val);
	JS_FreeValue(ctx, arg_val);
	if (JS_IsException(res)) {
		QuickJSBinder::print_exception(ctx, "to_signal resolve");
	}
	JS_FreeValue(ctx, res);

	binder->execute_pending_jobs();
	cleanup();
	return Variant();
}

void JSSignalPromiseReceiver::cleanup() {
	if (ctx) {
		if (!JS_IsUndefined(resolve_func)) {
			JS_FreeValue(ctx, resolve_func);
			resolve_func = JS_UNDEFINED;
		}
		if (!JS_IsUndefined(reject_func)) {
			JS_FreeValue(ctx, reject_func);
			reject_func = JS_UNDEFINED;
		}
		ctx = nullptr;
	}
}

JSSignalPromiseReceiver::~JSSignalPromiseReceiver() {
	cleanup();
}

// ============================================================================
// Reserved JS globals (never overwrite ECMAScript built-ins!)
// ============================================================================

bool QuickJSBinder::is_reserved_js_global(const String &p_name) {
	static const char *reserved[] = {
		"Object", "Function", "Array", "String", "Number", "Boolean", "Symbol", "BigInt",
		"Error", "EvalError", "RangeError", "ReferenceError", "SyntaxError", "TypeError", "URIError",
		"JSON", "Math", "Date", "RegExp", "Map", "Set", "WeakMap", "WeakSet",
		"Promise", "Proxy", "Reflect", "ArrayBuffer", "SharedArrayBuffer", "DataView",
		"Int8Array", "Uint8Array", "Uint8ClampedArray", "Int16Array", "Uint16Array",
		"Int32Array", "Uint32Array", "Float32Array", "Float64Array", "BigInt64Array", "BigUint64Array",
		"globalThis", "undefined", "NaN", "Infinity", "eval", "parseInt", "parseFloat",
		"isNaN", "isFinite", "decodeURI", "decodeURIComponent", "encodeURI", "encodeURIComponent",
		"console", "setTimeout", "clearTimeout", "setInterval", "clearInterval", "queueMicrotask",
		nullptr
	};
	for (int i = 0; reserved[i]; i++) {
		if (p_name == reserved[i]) {
			return true;
		}
	}
	return false;
}

String QuickJSBinder::get_global_alias(const String &p_name) {
	if (p_name == "Object") {
		return "GodotObject";
	}
	if (p_name == "JSON") {
		return "GodotJSON";
	}
	if (is_reserved_js_global(p_name)) {
		return "Godot" + p_name;
	}
	return p_name;
}

// ============================================================================
// Lifecycle
// ============================================================================

QuickJSBinder::QuickJSBinder() {
	singleton = this;
}

QuickJSBinder::~QuickJSBinder() {
	if (initialized) {
		uninitialize();
	}
	if (singleton == this) {
		singleton = nullptr;
	}
}

void QuickJSBinder::initialize() {
	if (initialized) {
		return;
	}

	ClassDB::register_virtual_class<JSSignalPromiseReceiver>();

	rt = JS_NewRuntime();
	ERR_FAIL_COND_MSG(!rt, "Failed to create QuickJS runtime.");
	JS_SetRuntimeOpaque(rt, this);

	// Disable tight memory limit; allow normal game allocations
	JS_SetMemoryLimit(rt, (size_t)-1);
	// Generous stack size for deep recursive calls / complex scenes
	JS_SetMaxStackSize(rt, 4 * 1024 * 1024);

	ctx = JS_NewContext(rt);
	ERR_FAIL_COND_MSG(!ctx, "Failed to create QuickJS context.");
	JS_SetContextOpaque(ctx, this);

	// Module loader for ES modules ("godot", .ts, .js, .mts, .mjs, .jsc)
	JS_SetModuleLoaderFunc(rt, module_normalize, module_loader, this);

	// Register base Godot Object class ID
	godot_object_class_id = 0;
	JS_NewClassID(rt, &godot_object_class_id);
	JSClassDef obj_class_def;
	memset(&obj_class_def, 0, sizeof(obj_class_def));
	obj_class_def.class_name = "GodotObject";
	obj_class_def.finalizer = _godot_object_finalizer;
	JS_NewClass(rt, godot_object_class_id, &obj_class_def);

	// Create `godot` namespace object
	godot_namespace = JS_NewObject(ctx);
	JSValue global = JS_GetGlobalObject(ctx);
	JS_SetPropertyStr(ctx, global, "godot", JS_DupValue(ctx, godot_namespace));
	JS_FreeValue(ctx, global);

	// Populate 100% of Godot 3.x API
	register_global_constants();
	register_variant_types();
	register_class_db();
	register_singletons();
	register_builtin_funcs();
	register_console();
	register_timers();

	initialized = true;
}

void QuickJSBinder::uninitialize() {
	if (!initialized) {
		return;
	}
	shutting_down = true;

	// Clean up pending signal promise receivers
	while (signal_receivers.front()) {
		JSSignalPromiseReceiver *r = signal_receivers.front()->get();
		signal_receivers.pop_front();
		r->cleanup();
		memdelete(r);
	}

	// Clean up timers
	for (List<TimerEntry>::Element *E = timers.front(); E; E = E->next()) {
		if (!JS_IsUndefined(E->get().callback)) {
			JS_FreeValue(ctx, E->get().callback);
		}
	}
	timers.clear();

	// Detach live script instances
	while (instances.first()) {
		JSScriptInstance *inst = instances.first()->self();
		instances.remove(instances.first());
		inst->_invalidate_on_shutdown();
	}

	// Detach live scripts
	while (scripts.first()) {
		JSScript *scr = scripts.first()->self();
		scripts.remove(scripts.first());
		scr->_invalidate_on_shutdown();
	}

	js_ctor_to_script.clear();

	// Detach remaining live bindings before running GC
	const ObjectID *bid = nullptr;
	while ((bid = live_bindings.next(bid))) {
		JSObjectBinding *b = live_bindings[*bid];
		if (b) {
			b->godot_obj = nullptr;
			b->detached = true;
		}
	}
	live_bindings.clear();

	// Free class entries
	const StringName *k = nullptr;
	while ((k = class_map.next(k))) {
		ClassEntry &e = class_map[*k];
		if (!JS_IsUndefined(e.ctor)) {
			JS_FreeValue(ctx, e.ctor);
			e.ctor = JS_UNDEFINED;
		}
		if (!JS_IsUndefined(e.proto)) {
			JS_FreeValue(ctx, e.proto);
			e.proto = JS_UNDEFINED;
		}
	}
	class_map.clear();

	// Free variant type entries
	for (Map<Variant::Type, VariantTypeEntry>::Element *E = variant_types.front(); E; E = E->next()) {
		if (!JS_IsUndefined(E->get().ctor)) {
			JS_FreeValue(ctx, E->get().ctor);
			E->get().ctor = JS_UNDEFINED;
		}
		if (!JS_IsUndefined(E->get().proto)) {
			JS_FreeValue(ctx, E->get().proto);
			E->get().proto = JS_UNDEFINED;
		}
	}
	variant_types.clear();
	class_id_to_variant_type.clear();

	if (!JS_IsUndefined(godot_object_proto)) {
		JS_FreeValue(ctx, godot_object_proto);
		godot_object_proto = JS_UNDEFINED;
	}
	if (!JS_IsUndefined(godot_namespace)) {
		JS_FreeValue(ctx, godot_namespace);
		godot_namespace = JS_UNDEFINED;
	}

	JS_RunGC(rt);
	JS_FreeContext(ctx);
	ctx = nullptr;
	JS_FreeRuntime(rt);
	rt = nullptr;

	initialized = false;
	shutting_down = false;
}

void QuickJSBinder::execute_pending_jobs() {
	if (!rt || shutting_down) {
		return;
	}
	JSContext *ctx1 = nullptr;
	int ret;
	int safety = 10000;
	while ((ret = JS_ExecutePendingJob(rt, &ctx1)) > 0 && --safety > 0) {
		// Keep draining microtask queue
	}
	if (ret < 0 && ctx1) {
		print_exception(ctx1, "Promise/microtask");
	}
}

void QuickJSBinder::frame() {
	if (!initialized || shutting_down) {
		return;
	}

	uint64_t now = OS::get_singleton()->get_ticks_msec();

	// Collect timers due to fire
	Vector<uint32_t> due;
	for (List<TimerEntry>::Element *E = timers.front(); E; E = E->next()) {
		if (E->get().active && now >= E->get().next_fire_msec) {
			due.push_back(E->get().id);
		}
	}

	for (int i = 0; i < due.size(); i++) {
		uint32_t tid = due[i];
		for (List<TimerEntry>::Element *E = timers.front(); E; E = E->next()) {
			if (E->get().id == tid && E->get().active) {
				JSValue cb = JS_DupValue(ctx, E->get().callback);
				if (E->get().repeat) {
					E->get().next_fire_msec = now + E->get().interval_msec;
				} else {
					E->get().active = false;
				}
				JSValue res = JS_Call(ctx, cb, JS_UNDEFINED, 0, nullptr);
				JS_FreeValue(ctx, cb);
				if (JS_IsException(res)) {
					print_exception(ctx, "timer callback");
				}
				JS_FreeValue(ctx, res);
				break;
			}
		}
	}

	// Remove inactive timers
	List<TimerEntry>::Element *E = timers.front();
	while (E) {
		List<TimerEntry>::Element *next = E->next();
		if (!E->get().active) {
			if (!JS_IsUndefined(E->get().callback)) {
				JS_FreeValue(ctx, E->get().callback);
			}
			timers.erase(E);
		}
		E = next;
	}

	// Clean up resolved signal receivers
	List<JSSignalPromiseReceiver *>::Element *RE = signal_receivers.front();
	while (RE) {
		List<JSSignalPromiseReceiver *>::Element *next = RE->next();
		if (RE->get()->is_resolved()) {
			JSSignalPromiseReceiver *r = RE->get();
			signal_receivers.erase(RE);
			memdelete(r);
		}
		RE = next;
	}

	execute_pending_jobs();
}

// ============================================================================
// Error reporting
// ============================================================================

String QuickJSBinder::format_exception(JSContext *p_ctx, int *r_line, int *r_col, String *r_source) {
	JSValue exc = JS_GetException(p_ctx);
	if (JS_IsNull(exc) || JS_IsUndefined(exc)) {
		return "Unknown JavaScript error";
	}

	String msg = js_to_godot_string(p_ctx, exc);
	String stack;

	if (JS_IsObject(exc)) {
		JSValue st = JS_GetPropertyStr(p_ctx, exc, "stack");
		if (!JS_IsUndefined(st) && !JS_IsNull(st)) {
			stack = js_to_godot_string(p_ctx, st);
		}
		JS_FreeValue(p_ctx, st);

		JSValue ln = JS_GetPropertyStr(p_ctx, exc, "lineNumber");
		if (r_line && JS_IsNumber(ln)) {
			int32_t l = 0;
			JS_ToInt32(p_ctx, &l, ln);
			*r_line = l;
		}
		JS_FreeValue(p_ctx, ln);

		JSValue col = JS_GetPropertyStr(p_ctx, exc, "columnNumber");
		if (r_col && JS_IsNumber(col)) {
			int32_t c = 0;
			JS_ToInt32(p_ctx, &c, col);
			*r_col = c;
		}
		JS_FreeValue(p_ctx, col);

		JSValue fn = JS_GetPropertyStr(p_ctx, exc, "fileName");
		if (r_source && JS_IsString(fn)) {
			*r_source = js_to_godot_string(p_ctx, fn);
		}
		JS_FreeValue(p_ctx, fn);
	}

	JS_FreeValue(p_ctx, exc);

	// Try to extract line number from stack if not set
	if (r_line && *r_line <= 0 && !stack.empty()) {
		int colon = stack.rfind(":");
		if (colon != -1) {
			int prev_colon = stack.rfind(":", colon - 1);
			if (prev_colon != -1) {
				String lstr = stack.substr(prev_colon + 1, colon - prev_colon - 1);
				if (lstr.is_valid_integer()) {
					*r_line = lstr.to_int();
				}
			}
		}
	}

	if (!stack.empty()) {
		return msg + "\n" + stack;
	}
	return msg;
}

void QuickJSBinder::print_exception(JSContext *p_ctx, const String &p_context) {
	int line = 0;
	int col = 0;
	String src;
	String msg = format_exception(p_ctx, &line, &col, &src);
	if (p_context.empty()) {
		ERR_PRINT("JavaScript error: " + msg);
	} else {
		ERR_PRINT("JavaScript error (" + p_context + "): " + msg);
	}
}

// ============================================================================
// Variant <-> JSValue Conversion
// ============================================================================

JSValue QuickJSBinder::create_variant_wrapper(const Variant &p_val) {
	Variant::Type t = p_val.get_type();
	Map<Variant::Type, VariantTypeEntry>::Element *E = variant_types.find(t);
	if (!E) {
		return JS_UNDEFINED;
	}
	JSValue obj = JS_NewObjectProtoClass(ctx, E->get().proto, E->get().class_id);
	JSVariantBinding *vb = memnew(JSVariantBinding);
	vb->value = p_val;
	JS_SetOpaque(obj, vb);
	return obj;
}

bool QuickJSBinder::is_variant_wrapper(JSValueConst p_val, Variant &r_val) const {
	if (!JS_IsObject(p_val)) {
		return false;
	}
	JSClassID cid = JS_GetClassID(p_val);
	const Map<Variant::Type, VariantTypeEntry>::Element *E = nullptr;
	(void)E;
	const Map<JSClassID, Variant::Type>::Element *CE = class_id_to_variant_type.find(cid);
	if (!CE) {
		return false;
	}
	JSVariantBinding *vb = (JSVariantBinding *)JS_GetOpaque(p_val, cid);
	if (!vb) {
		return false;
	}
	r_val = vb->value;
	return true;
}

JSValue QuickJSBinder::variant_to_js(const Variant &p_val) {
	switch (p_val.get_type()) {
		case Variant::NIL:
			return JS_NULL;
		case Variant::BOOL:
			return JS_NewBool(ctx, (bool)p_val);
		case Variant::INT: {
			int64_t v = p_val;
			if (v >= INT32_MIN && v <= INT32_MAX) {
				return JS_NewInt32(ctx, (int32_t)v);
			}
			return JS_NewFloat64(ctx, (double)v);
		}
		case Variant::REAL:
			return JS_NewFloat64(ctx, (double)p_val);
		case Variant::STRING:
			return godot_string_to_js(ctx, p_val);
		case Variant::VECTOR2:
		case Variant::RECT2:
		case Variant::VECTOR3:
		case Variant::TRANSFORM2D:
		case Variant::PLANE:
		case Variant::QUAT:
		case Variant::AABB:
		case Variant::BASIS:
		case Variant::TRANSFORM:
		case Variant::COLOR:
		case Variant::NODE_PATH:
		case Variant::_RID:
			return create_variant_wrapper(p_val);
		case Variant::OBJECT: {
			Object *obj = p_val;
			if (!obj) {
				return JS_NULL;
			}
			return wrap_object(obj);
		}
		case Variant::DICTIONARY: {
			Dictionary dict = p_val;
			JSValue js_obj = JS_NewObject(ctx);
			Array keys = dict.keys();
			for (int i = 0; i < keys.size(); i++) {
				String key_str = keys[i];
				CharString utf8 = key_str.utf8();
				JS_SetPropertyStr(ctx, js_obj, utf8.get_data(), variant_to_js(dict[keys[i]]));
			}
			return js_obj;
		}
		case Variant::ARRAY: {
			Array arr = p_val;
			JSValue js_arr = JS_NewArray(ctx);
			for (int i = 0; i < arr.size(); i++) {
				JS_SetPropertyUint32(ctx, js_arr, i, variant_to_js(arr[i]));
			}
			return js_arr;
		}
		case Variant::POOL_BYTE_ARRAY: {
			PoolByteArray arr = p_val;
			PoolByteArray::Read r = arr.read();
			return JS_NewUint8ArrayCopy(ctx, r.ptr(), arr.size());
		}
		case Variant::POOL_INT_ARRAY: {
			PoolIntArray arr = p_val;
			JSValue js_len = JS_NewInt32(ctx, arr.size());
			JSValue ta = JS_NewTypedArray(ctx, 1, &js_len, JS_TYPED_ARRAY_INT32);
			JS_FreeValue(ctx, js_len);
			size_t offset = 0, byte_len = 0, bpe = 0;
			JSValue ab = JS_GetTypedArrayBuffer(ctx, ta, &offset, &byte_len, &bpe);
			if (!JS_IsException(ab)) {
				size_t ab_size = 0;
				uint8_t *buf = JS_GetArrayBuffer(ctx, &ab_size, ab);
				if (buf && arr.size() > 0) {
					PoolIntArray::Read r = arr.read();
					memcpy(buf + offset, r.ptr(), arr.size() * sizeof(int32_t));
				}
				JS_FreeValue(ctx, ab);
			}
			return ta;
		}
		case Variant::POOL_REAL_ARRAY: {
			PoolRealArray arr = p_val;
			JSValue js_len = JS_NewInt32(ctx, arr.size());
#ifdef REAL_T_IS_DOUBLE
			JSValue ta = JS_NewTypedArray(ctx, 1, &js_len, JS_TYPED_ARRAY_FLOAT64);
#else
			JSValue ta = JS_NewTypedArray(ctx, 1, &js_len, JS_TYPED_ARRAY_FLOAT32);
#endif
			JS_FreeValue(ctx, js_len);
			size_t offset = 0, byte_len = 0, bpe = 0;
			JSValue ab = JS_GetTypedArrayBuffer(ctx, ta, &offset, &byte_len, &bpe);
			if (!JS_IsException(ab)) {
				size_t ab_size = 0;
				uint8_t *buf = JS_GetArrayBuffer(ctx, &ab_size, ab);
				if (buf && arr.size() > 0) {
					PoolRealArray::Read r = arr.read();
					memcpy(buf + offset, r.ptr(), arr.size() * sizeof(real_t));
				}
				JS_FreeValue(ctx, ab);
			}
			return ta;
		}
		case Variant::POOL_STRING_ARRAY: {
			PoolStringArray arr = p_val;
			JSValue js_arr = JS_NewArray(ctx);
			for (int i = 0; i < arr.size(); i++) {
				JS_SetPropertyUint32(ctx, js_arr, i, godot_string_to_js(ctx, arr[i]));
			}
			return js_arr;
		}
		case Variant::POOL_VECTOR2_ARRAY: {
			PoolVector2Array arr = p_val;
			JSValue js_arr = JS_NewArray(ctx);
			for (int i = 0; i < arr.size(); i++) {
				JS_SetPropertyUint32(ctx, js_arr, i, create_variant_wrapper(arr[i]));
			}
			return js_arr;
		}
		case Variant::POOL_VECTOR3_ARRAY: {
			PoolVector3Array arr = p_val;
			JSValue js_arr = JS_NewArray(ctx);
			for (int i = 0; i < arr.size(); i++) {
				JS_SetPropertyUint32(ctx, js_arr, i, create_variant_wrapper(arr[i]));
			}
			return js_arr;
		}
		case Variant::POOL_COLOR_ARRAY: {
			PoolColorArray arr = p_val;
			JSValue js_arr = JS_NewArray(ctx);
			for (int i = 0; i < arr.size(); i++) {
				JS_SetPropertyUint32(ctx, js_arr, i, create_variant_wrapper(arr[i]));
			}
			return js_arr;
		}
		default:
			return JS_NULL;
	}
}

Variant QuickJSBinder::js_to_variant(JSValueConst p_val, Variant::Type p_hint, bool p_allow_object) {
	if (JS_IsNull(p_val) || JS_IsUndefined(p_val)) {
		return Variant();
	}
	if (JS_IsBool(p_val)) {
		return (bool)(JS_ToBool(ctx, p_val) > 0);
	}
	if (JS_IsNumber(p_val)) {
		int tag = JS_VALUE_GET_TAG(p_val);
		if (p_hint == Variant::INT || (tag == JS_TAG_INT && p_hint != Variant::REAL)) {
			int64_t iv = 0;
			JS_ToInt64(ctx, &iv, p_val);
			return iv;
		}
		double dv = 0.0;
		JS_ToFloat64(ctx, &dv, p_val);
		if (p_hint == Variant::NIL && dv == (double)(int64_t)dv && dv >= (double)INT32_MIN && dv <= (double)INT32_MAX && tag == JS_TAG_INT) {
			return (int64_t)dv;
		}
		return dv;
	}
	if (JS_IsString(p_val)) {
		String s = js_to_godot_string(ctx, p_val);
		if (p_hint == Variant::NODE_PATH) {
			return NodePath(s);
		}
		if (p_hint == Variant::COLOR) {
			return Color::html(s);
		}
		return s;
	}
	if (JS_IsBigInt(p_val)) {
		int64_t iv = 0;
		JS_ToInt64Ext(ctx, &iv, p_val);
		return iv;
	}
	if (JS_IsObject(p_val)) {
		// Check wrapped Godot Object
		JSObjectBinding *ob = get_object_binding(p_val);
		if (ob) {
			if (!p_allow_object) {
				return Variant();
			}
			if (ob->godot_obj && ObjectDB::get_instance(ob->instance_id) == ob->godot_obj) {
				Reference *ref = Object::cast_to<Reference>(ob->godot_obj);
				if (ref) {
					return Ref<Reference>(ref);
				}
				return ob->godot_obj;
			}
			return Variant();
		}

		// Check wrapped Variant value type
		Variant vwrap;
		if (is_variant_wrapper(p_val, vwrap)) {
			return vwrap;
		}

		// Check TypedArray
		int ta_type = JS_GetTypedArrayType(p_val);
		if (ta_type >= 0) {
			size_t offset = 0, byte_len = 0, bpe = 0;
			JSValue ab = JS_GetTypedArrayBuffer(ctx, p_val, &offset, &byte_len, &bpe);
			if (!JS_IsException(ab)) {
				size_t ab_size = 0;
				uint8_t *buf = JS_GetArrayBuffer(ctx, &ab_size, ab);
				Variant ret;
				if (buf) {
					if (ta_type == JS_TYPED_ARRAY_UINT8 || ta_type == JS_TYPED_ARRAY_UINT8C || ta_type == JS_TYPED_ARRAY_INT8) {
						PoolByteArray pba;
						pba.resize(byte_len);
						if (byte_len > 0) {
							PoolByteArray::Write w = pba.write();
							memcpy(w.ptr(), buf + offset, byte_len);
						}
						ret = pba;
					} else if (ta_type == JS_TYPED_ARRAY_INT32 || ta_type == JS_TYPED_ARRAY_UINT32) {
						int count = byte_len / sizeof(int32_t);
						PoolIntArray pia;
						pia.resize(count);
						if (count > 0) {
							PoolIntArray::Write w = pia.write();
							memcpy(w.ptr(), buf + offset, count * sizeof(int32_t));
						}
						ret = pia;
					} else if (ta_type == JS_TYPED_ARRAY_FLOAT32) {
						int count = byte_len / sizeof(float);
						PoolRealArray pra;
						pra.resize(count);
						if (count > 0) {
							PoolRealArray::Write w = pra.write();
							const float *fptr = (const float *)(buf + offset);
							for (int i = 0; i < count; i++) {
								w[i] = fptr[i];
							}
						}
						ret = pra;
					} else if (ta_type == JS_TYPED_ARRAY_FLOAT64) {
						int count = byte_len / sizeof(double);
						PoolRealArray pra;
						pra.resize(count);
						if (count > 0) {
							PoolRealArray::Write w = pra.write();
							const double *dptr = (const double *)(buf + offset);
							for (int i = 0; i < count; i++) {
								w[i] = dptr[i];
							}
						}
						ret = pra;
					}
				}
				JS_FreeValue(ctx, ab);
				if (ret.get_type() != Variant::NIL) {
					return ret;
				}
			}
		}

		// Check JS Array
		if (JS_IsArray(p_val)) {
			JSValue len_val = JS_GetPropertyStr(ctx, p_val, "length");
			uint32_t len = 0;
			JS_ToUint32(ctx, &len, len_val);
			JS_FreeValue(ctx, len_val);

			if (p_hint == Variant::POOL_BYTE_ARRAY) {
				PoolByteArray pba;
				pba.resize(len);
				for (uint32_t i = 0; i < len; i++) {
					JSValue el = JS_GetPropertyUint32(ctx, p_val, i);
					int32_t v = 0;
					JS_ToInt32(ctx, &v, el);
					JS_FreeValue(ctx, el);
					pba.set(i, (uint8_t)v);
				}
				return pba;
			}
			if (p_hint == Variant::POOL_INT_ARRAY) {
				PoolIntArray pia;
				pia.resize(len);
				for (uint32_t i = 0; i < len; i++) {
					JSValue el = JS_GetPropertyUint32(ctx, p_val, i);
					int32_t v = 0;
					JS_ToInt32(ctx, &v, el);
					JS_FreeValue(ctx, el);
					pia.set(i, v);
				}
				return pia;
			}
			if (p_hint == Variant::POOL_REAL_ARRAY) {
				PoolRealArray pra;
				pra.resize(len);
				for (uint32_t i = 0; i < len; i++) {
					JSValue el = JS_GetPropertyUint32(ctx, p_val, i);
					double v = 0;
					JS_ToFloat64(ctx, &v, el);
					JS_FreeValue(ctx, el);
					pra.set(i, (real_t)v);
				}
				return pra;
			}
			if (p_hint == Variant::POOL_STRING_ARRAY) {
				PoolStringArray psa;
				psa.resize(len);
				for (uint32_t i = 0; i < len; i++) {
					JSValue el = JS_GetPropertyUint32(ctx, p_val, i);
					psa.set(i, js_to_godot_string(ctx, el));
					JS_FreeValue(ctx, el);
				}
				return psa;
			}
			if (p_hint == Variant::POOL_VECTOR2_ARRAY) {
				PoolVector2Array pva;
				pva.resize(len);
				for (uint32_t i = 0; i < len; i++) {
					JSValue el = JS_GetPropertyUint32(ctx, p_val, i);
					pva.set(i, js_to_variant(el, Variant::VECTOR2));
					JS_FreeValue(ctx, el);
				}
				return pva;
			}
			if (p_hint == Variant::POOL_VECTOR3_ARRAY) {
				PoolVector3Array pva;
				pva.resize(len);
				for (uint32_t i = 0; i < len; i++) {
					JSValue el = JS_GetPropertyUint32(ctx, p_val, i);
					pva.set(i, js_to_variant(el, Variant::VECTOR3));
					JS_FreeValue(ctx, el);
				}
				return pva;
			}
			if (p_hint == Variant::POOL_COLOR_ARRAY) {
				PoolColorArray pca;
				pca.resize(len);
				for (uint32_t i = 0; i < len; i++) {
					JSValue el = JS_GetPropertyUint32(ctx, p_val, i);
					pca.set(i, js_to_variant(el, Variant::COLOR));
					JS_FreeValue(ctx, el);
				}
				return pca;
			}

			Array arr;
			arr.resize(len);
			for (uint32_t i = 0; i < len; i++) {
				JSValue el = JS_GetPropertyUint32(ctx, p_val, i);
				arr[i] = js_to_variant(el, Variant::NIL, p_allow_object);
				JS_FreeValue(ctx, el);
			}
			return arr;
		}

		// Plain JS object -> Dictionary
		if (!JS_IsFunction(ctx, p_val)) {
			Dictionary dict;
			JSPropertyEnum *tab = nullptr;
			uint32_t count = 0;
			if (JS_GetOwnPropertyNames(ctx, &tab, &count, p_val, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
				for (uint32_t i = 0; i < count; i++) {
					JSValue k_val = JS_AtomToString(ctx, tab[i].atom);
					String k_str = js_to_godot_string(ctx, k_val);
					JS_FreeValue(ctx, k_val);
					JSValue v_val = JS_GetProperty(ctx, p_val, tab[i].atom);
					dict[k_str] = js_to_variant(v_val, Variant::NIL, p_allow_object);
					JS_FreeValue(ctx, v_val);
				}
				JS_FreePropertyEnum(ctx, tab, count);
			}
			return dict;
		}
	}
	return Variant();
}

// ============================================================================
// Object Binding Helpers
// ============================================================================

JSObjectBinding *QuickJSBinder::get_object_binding(JSValueConst p_val) const {
	if (!JS_IsObject(p_val)) {
		return nullptr;
	}
	return (JSObjectBinding *)JS_GetOpaque(p_val, godot_object_class_id);
}

Object *QuickJSBinder::get_godot_object(JSValueConst p_val) const {
	JSObjectBinding *b = get_object_binding(p_val);
	if (!b || b->detached || !b->godot_obj) {
		return nullptr;
	}
	if (ObjectDB::get_instance(b->instance_id) != b->godot_obj) {
		return nullptr;
	}
	return b->godot_obj;
}

JSValue QuickJSBinder::wrap_object_with_proto(Object *p_obj, JSValueConst p_proto, bool p_is_script_instance) {
	ERR_FAIL_NULL_V(p_obj, JS_NULL);

	JSValue js_obj = JS_NewObjectProtoClass(ctx, p_proto, godot_object_class_id);
	JSObjectBinding *binding = memnew(JSObjectBinding);
	ObjectID id = p_obj->get_instance_id();
	binding->godot_obj = p_obj;
	binding->instance_id = id;
	binding->js_obj = js_obj;
	binding->is_reference = Object::cast_to<Reference>(p_obj) != nullptr;
	binding->is_script_instance = p_is_script_instance;

	if (binding->is_reference && !p_is_script_instance) {
		Reference *ref = Object::cast_to<Reference>(p_obj);
		ref->reference();
		binding->owns_godot_ref = true;
	}

	JS_SetOpaque(js_obj, binding);

	if (id != 0) {
		live_bindings[id] = binding;
		if (language_index >= 0 && !p_obj->has_script_instance_binding(language_index)) {
			p_obj->set_script_instance_binding(language_index, reinterpret_cast<void *>(static_cast<uintptr_t>(id)));
		}
	}

	return js_obj;
}

JSValue QuickJSBinder::wrap_object(Object *p_obj) {
	if (!p_obj) {
		return JS_NULL;
	}

	// If this object has a JSScriptInstance, return its JS object directly!
	if (p_obj->get_script_instance()) {
		JSScriptInstance *jsi = dynamic_cast<JSScriptInstance *>(p_obj->get_script_instance());
		if (jsi && !JS_IsUndefined(jsi->js_obj)) {
			return JS_DupValue(ctx, jsi->js_obj);
		}
	}

	// If already bound via live_bindings, return duped JS object
	JSObjectBinding **existing_ptr = live_bindings.getptr(p_obj->get_instance_id());
	if (existing_ptr && *existing_ptr) {
		JSObjectBinding *existing = *existing_ptr;
		if (!existing->detached && !JS_IsUndefined(existing->js_obj)) {
			return JS_DupValue(ctx, existing->js_obj);
		}
	}

	StringName cls = p_obj->get_class_name();
	JSValue proto = get_class_proto(cls);
	if (JS_IsUndefined(proto)) {
		proto = godot_object_proto;
	}
	JSValue js_obj = wrap_object_with_proto(p_obj, proto, false);

	// Cross-script interop: if the object has a non-JS ScriptInstance (e.g. GDScript), expose its script properties/methods on the wrapper
	ScriptInstance *si = p_obj->get_script_instance();
	if (si && !dynamic_cast<JSScriptInstance *>(si)) {
		List<MethodInfo> mlist;
		si->get_method_list(&mlist);
		for (List<MethodInfo>::Element *E = mlist.front(); E; E = E->next()) {
			StringName mname = E->get().name;
			CharString mname_utf8 = String(mname).utf8();
			JSValue name_val = godot_string_to_js(ctx, mname);
			JSValue fn = JS_NewCFunctionData2(
					ctx,
					[](JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data) -> JSValue {
						QuickJSBinder *b = (QuickJSBinder *)JS_GetContextOpaque(c);
						Object *o = b->get_godot_object(this_val);
						if (!o) {
							return JS_ThrowReferenceError(c, "Godot object has been freed");
						}
						StringName mn = js_to_godot_string(c, func_data[0]);
						Vector<Variant> args;
						args.resize(argc);
						Vector<const Variant *> ptrs;
						ptrs.resize(argc);
						for (int i = 0; i < argc; i++) {
							args.write[i] = b->js_to_variant(argv[i]);
							ptrs.write[i] = &args[i];
						}
						Variant::CallError ce;
						Variant ret = o->call(mn, ptrs.ptrw(), argc, ce);
						if (ce.error != Variant::CallError::CALL_OK) {
							return JS_ThrowTypeError(c, "Call failed: %s", Variant::get_call_error_text(o, mn, ptrs.ptrw(), argc, ce).utf8().get_data());
						}
						return b->variant_to_js(ret);
					},
					mname_utf8.get_data(), 0, 0, 1, &name_val);
			JS_FreeValue(ctx, name_val);
			JS_SetPropertyStr(ctx, js_obj, mname_utf8.get_data(), fn);
		}
		List<PropertyInfo> plist;
		si->get_property_list(&plist);
		for (List<PropertyInfo>::Element *E = plist.front(); E; E = E->next()) {
			const PropertyInfo &pi = E->get();
			if (pi.usage & (PROPERTY_USAGE_GROUP | PROPERTY_USAGE_CATEGORY)) {
				continue;
			}
			StringName pname = pi.name;
			CharString pname_utf8 = String(pname).utf8();
			JSAtom atom = JS_NewAtom(ctx, pname_utf8.get_data());
			JSValue name_val = godot_string_to_js(ctx, pname);
			JSValue getter = JS_NewCFunctionData2(
					ctx,
					[](JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data) -> JSValue {
						QuickJSBinder *b = (QuickJSBinder *)JS_GetContextOpaque(c);
						Object *o = b->get_godot_object(this_val);
						if (!o) {
							return JS_ThrowReferenceError(c, "Godot object has been freed");
						}
						return b->variant_to_js(o->get(js_to_godot_string(c, func_data[0])));
					},
					pname_utf8.get_data(), 0, 0, 1, &name_val);
			JSValue setter = JS_NewCFunctionData2(
					ctx,
					[](JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data) -> JSValue {
						QuickJSBinder *b = (QuickJSBinder *)JS_GetContextOpaque(c);
						Object *o = b->get_godot_object(this_val);
						if (!o) {
							return JS_ThrowReferenceError(c, "Godot object has been freed");
						}
						o->set(js_to_godot_string(c, func_data[0]), b->js_to_variant(argc > 0 ? argv[0] : JS_UNDEFINED));
						return JS_UNDEFINED;
					},
					pname_utf8.get_data(), 1, 0, 1, &name_val);
			JS_FreeValue(ctx, name_val);
			JS_DefinePropertyGetSet(ctx, js_obj, atom, getter, setter, JS_PROP_CONFIGURABLE);
			JS_FreeAtom(ctx, atom);
		}
	}

	return js_obj;
}

void QuickJSBinder::free_instance_binding(void *p_data) {
	ObjectID id = static_cast<ObjectID>(reinterpret_cast<uintptr_t>(p_data));
	JSObjectBinding **bp = live_bindings.getptr(id);
	if (bp && *bp) {
		(*bp)->godot_obj = nullptr;
		(*bp)->detached = true;
		live_bindings.erase(id);
	}
}

void QuickJSBinder::refcount_incremented_binding(Object *p_obj) {
	// Managed by JSScriptInstance for scripted refs
}

bool QuickJSBinder::refcount_decremented_binding(Object *p_obj) {
	return true;
}

JSValue QuickJSBinder::get_class_ctor(const StringName &p_class_name) const {
	const ClassEntry *e = class_map.getptr(p_class_name);
	return e ? e->ctor : JS_UNDEFINED;
}

JSValue QuickJSBinder::get_class_proto(const StringName &p_class_name) const {
	const ClassEntry *e = class_map.getptr(p_class_name);
	return e ? e->proto : JS_UNDEFINED;
}

// ============================================================================
// Global Constants
// ============================================================================

void QuickJSBinder::add_global_constant(const StringName &p_name, const Variant &p_value) {
	if (!initialized || shutting_down) {
		return;
	}
	String sname = p_name;
	String alias = get_global_alias(sname);
	CharString utf8 = alias.utf8();
	JSValue global = JS_GetGlobalObject(ctx);
	JSValue jv = variant_to_js(p_value);
	JS_SetPropertyStr(ctx, global, utf8.get_data(), JS_DupValue(ctx, jv));
	JS_SetPropertyStr(ctx, godot_namespace, String(p_name).utf8().get_data(), jv);
	JS_FreeValue(ctx, global);
	bound_globals.insert(p_name);
}

void QuickJSBinder::register_global_constants() {
	JSValue global = JS_GetGlobalObject(ctx);

	int count = GlobalConstants::get_global_constant_count();
	for (int i = 0; i < count; i++) {
		const char *name = GlobalConstants::get_global_constant_name(i);
		int value = GlobalConstants::get_global_constant_value(i);
		JS_SetPropertyStr(ctx, godot_namespace, name, JS_NewInt32(ctx, value));
		if (!is_reserved_js_global(name)) {
			JS_SetPropertyStr(ctx, global, name, JS_NewInt32(ctx, value));
		}
	}

	// Math constants (matches GDScript)
	JS_SetPropertyStr(ctx, godot_namespace, "PI", JS_NewFloat64(ctx, Math_PI));
	JS_SetPropertyStr(ctx, global, "PI", JS_NewFloat64(ctx, Math_PI));
	JS_SetPropertyStr(ctx, godot_namespace, "TAU", JS_NewFloat64(ctx, Math_TAU));
	JS_SetPropertyStr(ctx, global, "TAU", JS_NewFloat64(ctx, Math_TAU));
	JS_SetPropertyStr(ctx, godot_namespace, "INF", JS_NewFloat64(ctx, Math_INF));
	JS_SetPropertyStr(ctx, global, "INF", JS_NewFloat64(ctx, Math_INF));
	JS_SetPropertyStr(ctx, godot_namespace, "NAN", JS_NewFloat64(ctx, Math_NAN));
	JS_SetPropertyStr(ctx, global, "NAN", JS_NewFloat64(ctx, Math_NAN));

	// RPC mode constants
	struct {
		const char *name;
		int val;
	} rpc_consts[] = {
		{ "RPC_MODE_DISABLED", MultiplayerAPI::RPC_MODE_DISABLED },
		{ "RPC_MODE_REMOTE", MultiplayerAPI::RPC_MODE_REMOTE },
		{ "RPC_MODE_MASTER", MultiplayerAPI::RPC_MODE_MASTER },
		{ "RPC_MODE_PUPPET", MultiplayerAPI::RPC_MODE_PUPPET },
		{ "RPC_MODE_SLAVE", MultiplayerAPI::RPC_MODE_SLAVE },
		{ "RPC_MODE_REMOTESYNC", MultiplayerAPI::RPC_MODE_REMOTESYNC },
		{ "RPC_MODE_SYNC", MultiplayerAPI::RPC_MODE_SYNC },
		{ "RPC_MODE_MASTERSYNC", MultiplayerAPI::RPC_MODE_MASTERSYNC },
		{ "RPC_MODE_PUPPETSYNC", MultiplayerAPI::RPC_MODE_PUPPETSYNC },
		{ nullptr, 0 }
	};
	for (int i = 0; rpc_consts[i].name; i++) {
		JS_SetPropertyStr(ctx, godot_namespace, rpc_consts[i].name, JS_NewInt32(ctx, rpc_consts[i].val));
		JS_SetPropertyStr(ctx, global, rpc_consts[i].name, JS_NewInt32(ctx, rpc_consts[i].val));
	}

	JS_FreeValue(ctx, global);
}

// ============================================================================
// Variant Value Types Binding (100% Dynamic)
// ============================================================================

struct VariantMethodData {
	Variant::Type type;
	StringName method;
};

struct VariantPropData {
	Variant::Type type;
	StringName prop;
};

static JSValue _variant_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv, int magic) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	Variant::Type vt = (Variant::Type)magic;

	Vector<Variant> args;
	args.resize(argc);
	Vector<const Variant *> ptrs;
	ptrs.resize(argc);
	for (int i = 0; i < argc; i++) {
		args.write[i] = binder->js_to_variant(argv[i]);
		ptrs.write[i] = &args[i];
	}

	Variant::CallError ce;
	Variant v = Variant::construct(vt, ptrs.ptrw(), argc, ce, false);
	if (ce.error != Variant::CallError::CALL_OK) {
		return JS_ThrowTypeError(ctx, "Invalid arguments for %s constructor", Variant::get_type_name(vt).utf8().get_data());
	}
	return binder->create_variant_wrapper(v);
}

static JSValue _variant_method_call(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, void *opaque) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	VariantMethodData *md = (VariantMethodData *)opaque;
	Variant self;
	if (!binder->is_variant_wrapper(this_val, self)) {
		return JS_ThrowTypeError(ctx, "Expected %s instance", Variant::get_type_name(md->type).utf8().get_data());
	}

	Vector<Variant> args;
	args.resize(argc);
	Vector<const Variant *> ptrs;
	ptrs.resize(argc);
	for (int i = 0; i < argc; i++) {
		args.write[i] = binder->js_to_variant(argv[i]);
		ptrs.write[i] = &args[i];
	}

	Variant::CallError ce;
	Variant ret = self.call(md->method, ptrs.ptrw(), argc, ce);
	if (ce.error != Variant::CallError::CALL_OK) {
		return JS_ThrowTypeError(ctx, "Method call failed: %s.%s", Variant::get_type_name(md->type).utf8().get_data(), String(md->method).utf8().get_data());
	}
	return binder->variant_to_js(ret);
}

static JSValue _variant_prop_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, void *opaque) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	VariantPropData *pd = (VariantPropData *)opaque;
	Variant self;
	if (!binder->is_variant_wrapper(this_val, self)) {
		return JS_UNDEFINED;
	}
	bool valid = false;
	Variant ret = self.get_named(pd->prop, &valid);
	return valid ? binder->variant_to_js(ret) : JS_UNDEFINED;
}

static JSValue _variant_prop_set(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, void *opaque) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	VariantPropData *pd = (VariantPropData *)opaque;
	JSClassID cid = JS_GetClassID(this_val);
	JSVariantBinding *vb = (JSVariantBinding *)JS_GetOpaque(this_val, cid);
	if (!vb || argc < 1) {
		return JS_UNDEFINED;
	}
	bool valid = false;
	vb->value.set_named(pd->prop, binder->js_to_variant(argv[0]), &valid);
	return JS_UNDEFINED;
}

static JSValue _variant_op(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	Variant self;
	if (!binder->is_variant_wrapper(this_val, self)) {
		return JS_ThrowTypeError(ctx, "Expected Godot value type");
	}
	Variant::Operator op = (Variant::Operator)magic;
	Variant res;
	bool valid = false;
	if (op == Variant::OP_NEGATE) {
		Variant::evaluate(op, self, Variant(), res, valid);
	} else {
		if (argc < 1) {
			return JS_ThrowTypeError(ctx, "Operator requires 1 argument");
		}
		Variant rhs = binder->js_to_variant(argv[0]);
		Variant::evaluate(op, self, rhs, res, valid);
	}
	if (!valid) {
		return JS_ThrowTypeError(ctx, "Invalid operator operand");
	}
	return binder->variant_to_js(res);
}

static JSValue _variant_clone(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	Variant self;
	if (!binder->is_variant_wrapper(this_val, self)) {
		return JS_UNDEFINED;
	}
	return binder->create_variant_wrapper(self);
}

static JSValue _variant_to_string(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	Variant self;
	if (!binder->is_variant_wrapper(this_val, self)) {
		return godot_string_to_js(ctx, "");
	}
	return godot_string_to_js(ctx, self.operator String());
}

void QuickJSBinder::register_variant_types() {
	static const Variant::Type wrapped_types[] = {
		Variant::VECTOR2,
		Variant::RECT2,
		Variant::VECTOR3,
		Variant::TRANSFORM2D,
		Variant::PLANE,
		Variant::QUAT,
		Variant::AABB,
		Variant::BASIS,
		Variant::TRANSFORM,
		Variant::COLOR,
		Variant::NODE_PATH,
		Variant::_RID,
	};

	JSValue global = JS_GetGlobalObject(ctx);

	for (size_t i = 0; i < sizeof(wrapped_types) / sizeof(wrapped_types[0]); i++) {
		Variant::Type vt = wrapped_types[i];
		String tname = Variant::get_type_name(vt);
		CharString tname_utf8 = tname.utf8();

		JSClassID cid = 0;
		JS_NewClassID(rt, &cid);
		JSClassDef cdef;
		memset(&cdef, 0, sizeof(cdef));
		cdef.class_name = tname_utf8.get_data();
		cdef.finalizer = _variant_finalizer;
		JS_NewClass(rt, cid, &cdef);

		JSValue proto = JS_NewObject(ctx);
		JS_SetClassProto(ctx, cid, JS_DupValue(ctx, proto));

		JSValue ctor = JS_NewCFunction2(ctx, (JSCFunction *)_variant_ctor, tname_utf8.get_data(), 0, JS_CFUNC_constructor_magic, (int)vt);
		JS_SetConstructor(ctx, ctor, proto);

		// Create default instance to introspect methods & properties
		Variant::CallError ce;
		Variant def_val = Variant::construct(vt, nullptr, 0, ce);

		// Bind ALL methods dynamically
		List<MethodInfo> methods;
		def_val.get_method_list(&methods);
		for (List<MethodInfo>::Element *E = methods.front(); E; E = E->next()) {
			StringName mname = E->get().name;
			CharString mname_utf8 = String(mname).utf8();
			VariantMethodData *md = memnew(VariantMethodData);
			md->type = vt;
			md->method = mname;
			JSValue fn = JS_NewCClosure(ctx, _variant_method_call, mname_utf8.get_data(), [](void *p) { memdelete((VariantMethodData *)p); }, 0, 0, md);
			JS_SetPropertyStr(ctx, proto, mname_utf8.get_data(), fn);
		}

		// Bind ALL properties dynamically
		List<PropertyInfo> props;
		def_val.get_property_list(&props);
		for (List<PropertyInfo>::Element *E = props.front(); E; E = E->next()) {
			StringName pname = E->get().name;
			CharString pname_utf8 = String(pname).utf8();
			JSAtom atom = JS_NewAtom(ctx, pname_utf8.get_data());
			VariantPropData *pd_get = memnew(VariantPropData);
			pd_get->type = vt;
			pd_get->prop = pname;
			VariantPropData *pd_set = memnew(VariantPropData);
			pd_set->type = vt;
			pd_set->prop = pname;
			JSValue getter = JS_NewCClosure(ctx, _variant_prop_get, pname_utf8.get_data(), [](void *p) { memdelete((VariantPropData *)p); }, 0, 0, pd_get);
			JSValue setter = JS_NewCClosure(ctx, _variant_prop_set, pname_utf8.get_data(), [](void *p) { memdelete((VariantPropData *)p); }, 1, 0, pd_set);
			JS_DefinePropertyGetSet(ctx, proto, atom, getter, setter, JS_PROP_CONFIGURABLE);
			JS_FreeAtom(ctx, atom);
		}

		// Operator helpers
		JS_SetPropertyStr(ctx, proto, "add", JS_NewCFunction2(ctx, (JSCFunction *)_variant_op, "add", 1, JS_CFUNC_generic_magic, Variant::OP_ADD));
		JS_SetPropertyStr(ctx, proto, "sub", JS_NewCFunction2(ctx, (JSCFunction *)_variant_op, "sub", 1, JS_CFUNC_generic_magic, Variant::OP_SUBTRACT));
		JS_SetPropertyStr(ctx, proto, "mul", JS_NewCFunction2(ctx, (JSCFunction *)_variant_op, "mul", 1, JS_CFUNC_generic_magic, Variant::OP_MULTIPLY));
		JS_SetPropertyStr(ctx, proto, "div", JS_NewCFunction2(ctx, (JSCFunction *)_variant_op, "div", 1, JS_CFUNC_generic_magic, Variant::OP_DIVIDE));
		JS_SetPropertyStr(ctx, proto, "neg", JS_NewCFunction2(ctx, (JSCFunction *)_variant_op, "neg", 0, JS_CFUNC_generic_magic, Variant::OP_NEGATE));
		JS_SetPropertyStr(ctx, proto, "eq", JS_NewCFunction2(ctx, (JSCFunction *)_variant_op, "eq", 1, JS_CFUNC_generic_magic, Variant::OP_EQUAL));
		JS_SetPropertyStr(ctx, proto, "clone", JS_NewCFunction(ctx, _variant_clone, "clone", 0));
		JS_SetPropertyStr(ctx, proto, "toString", JS_NewCFunction(ctx, _variant_to_string, "toString", 0));

		VariantTypeEntry entry;
		entry.type = vt;
		entry.class_id = cid;
		entry.name = tname;
		entry.ctor = ctor;
		entry.proto = proto;
		variant_types[vt] = entry;
		class_id_to_variant_type[cid] = vt;

		// Bind ALL constants dynamically (e.g. Vector2.UP, Color.red, Transform.IDENTITY)
		List<StringName> consts;
		Variant::get_constants_for_type(vt, &consts);
		for (List<StringName>::Element *E = consts.front(); E; E = E->next()) {
			bool valid = false;
			Variant cv = Variant::get_constant_value(vt, E->get(), &valid);
			if (valid) {
				JS_SetPropertyStr(ctx, ctor, String(E->get()).utf8().get_data(), variant_to_js(cv));
			}
		}

		JS_SetPropertyStr(ctx, godot_namespace, tname_utf8.get_data(), JS_DupValue(ctx, ctor));
		if (!is_reserved_js_global(tname)) {
			JS_SetPropertyStr(ctx, global, tname_utf8.get_data(), JS_DupValue(ctx, ctor));
		}
	}

	// Pool*Array helper constructors on godot & globalThis
	auto add_pool_helper = [&](const char *name, JSCFunction *fn) {
		JSValue f = JS_NewCFunction(ctx, fn, name, 1);
		JS_SetPropertyStr(ctx, godot_namespace, name, JS_DupValue(ctx, f));
		JS_SetPropertyStr(ctx, global, name, f);
	};
	add_pool_helper("PoolByteArray", [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		if (argc > 0) {
			return JS_NewTypedArray(c, 1, argv, JS_TYPED_ARRAY_UINT8);
		}
		JSValue z = JS_NewInt32(c, 0);
		JSValue r = JS_NewTypedArray(c, 1, &z, JS_TYPED_ARRAY_UINT8);
		JS_FreeValue(c, z);
		return r;
	});
	add_pool_helper("PoolIntArray", [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		if (argc > 0) {
			return JS_NewTypedArray(c, 1, argv, JS_TYPED_ARRAY_INT32);
		}
		JSValue z = JS_NewInt32(c, 0);
		JSValue r = JS_NewTypedArray(c, 1, &z, JS_TYPED_ARRAY_INT32);
		JS_FreeValue(c, z);
		return r;
	});
	add_pool_helper("PoolRealArray", [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		JSTypedArrayEnum tt =
#ifdef REAL_T_IS_DOUBLE
				JS_TYPED_ARRAY_FLOAT64;
#else
				JS_TYPED_ARRAY_FLOAT32;
#endif
		if (argc > 0) {
			return JS_NewTypedArray(c, 1, argv, tt);
		}
		JSValue z = JS_NewInt32(c, 0);
		JSValue r = JS_NewTypedArray(c, 1, &z, tt);
		JS_FreeValue(c, z);
		return r;
	});
	auto array_copy_helper = [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		if (argc > 0 && JS_IsArray(argv[0])) {
			return JS_DupValue(c, argv[0]);
		}
		return JS_NewArray(c);
	};
	add_pool_helper("PoolStringArray", array_copy_helper);
	add_pool_helper("PoolVector2Array", array_copy_helper);
	add_pool_helper("PoolVector3Array", array_copy_helper);
	add_pool_helper("PoolColorArray", array_copy_helper);

	JS_FreeValue(ctx, global);
}

// ============================================================================
// ClassDB Binding (100% Dynamic)
// ============================================================================

struct ClassMethodData {
	MethodBind *bind = nullptr;
	StringName class_name;
	StringName method_name;
};

struct ClassPropData {
	StringName prop_name;
};

JSValue _class_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv, void *opaque) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	StringName *cls_name = (StringName *)opaque;

	// Determine prototype from new_target
	JSValue proto = JS_UNDEFINED;
	if (JS_IsObject(new_target)) {
		proto = JS_GetPropertyStr(ctx, new_target, "prototype");
	}
	if (!JS_IsObject(proto)) {
		if (!JS_IsUndefined(proto)) {
			JS_FreeValue(ctx, proto);
		}
		proto = JS_DupValue(ctx, binder->get_class_proto(*cls_name));
	}

	// Case 1: Called from JSScript::instance_create() via super()
	if (binder->pending_attach_object) {
		Object *obj = binder->pending_attach_object;
		binder->pending_attach_object = nullptr;
		JSValue js_obj = binder->wrap_object_with_proto(obj, proto, true);
		JS_FreeValue(ctx, proto);
		return js_obj;
	}

	// Case 2: Called directly from JS via `new Node2D()` or `new Player()`
	if (!ClassDB::can_instance(*cls_name)) {
		JS_FreeValue(ctx, proto);
		return JS_ThrowTypeError(ctx, "Class '%s' cannot be instantiated", String(*cls_name).utf8().get_data());
	}

	Object *obj = ClassDB::instance(*cls_name);
	if (!obj) {
		JS_FreeValue(ctx, proto);
		return JS_ThrowTypeError(ctx, "Failed to instantiate '%s'", String(*cls_name).utf8().get_data());
	}

	Reference *ref = Object::cast_to<Reference>(obj);
	if (ref) {
		ref->init_ref();
	}

	// Check if new_target is a JSScript subclass (or an ES-module subclass imported directly)
	Ref<JSScript> auto_scr_holder;
	JSScript *scr = nullptr;
	if (JS_IsObject(new_target)) {
		void *ptr = JS_VALUE_GET_PTR(new_target);
		Map<void *, JSScript *>::Element *SE = binder->js_ctor_to_script.find(ptr);
		if (SE) {
			scr = SE->get();
		} else {
			JSValue native_ctor = binder->get_class_ctor(*cls_name);
			if (JS_IsUndefined(native_ctor) || JS_VALUE_GET_PTR(native_ctor) != ptr) {
				// Auto-register ES-module JS/TS subclass as a JSScript so _ready/_process/_draw/signals work!
				auto_scr_holder.instance();
				auto_scr_holder->class_ctor = JS_DupValue(ctx, new_target);
				auto_scr_holder->class_proto = JS_DupValue(ctx, proto);
				auto_scr_holder->valid = true;
				auto_scr_holder->_extract_metadata();
				binder->js_ctor_to_script[ptr] = auto_scr_holder.ptr();
				if (!auto_scr_holder->self_list.in_list()) {
					binder->scripts.add(&auto_scr_holder->self_list);
				}
				scr = auto_scr_holder.ptr();
			}
		}
	}

	JSValue js_obj = binder->wrap_object_with_proto(obj, proto, scr != nullptr);
	JS_FreeValue(ctx, proto);
	if (ref && !scr) {
		// wrap_object_with_proto called ref->reference(); balance init_ref()
		ref->unreference();
	}

	if (scr) {
		JSScriptInstance *inst = memnew(JSScriptInstance);
		inst->owner = obj;
		inst->script = Ref<JSScript>(scr);
		inst->js_obj = JS_DupValue(ctx, js_obj);
		inst->binding = binder->get_object_binding(js_obj);
		inst->strong_js_ref = true;
		binder->instances.add(&inst->self_list);
		scr->instances.insert(obj);
		obj->set_script_and_instance(Ref<Script>(scr).get_ref_ptr(), inst);
		if (ref) {
			ref->unreference(); // Script instance holds its own ref semantics
		}
		scr->_register_signals_on(obj);
	}

	return js_obj;
}

static JSValue _class_new_static(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	return JS_CallConstructor(ctx, this_val, argc, argv);
}

static JSValue _class_method_call(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, void *opaque) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	ClassMethodData *md = (ClassMethodData *)opaque;
	Object *obj = binder->get_godot_object(this_val);
	if (!obj) {
		return JS_ThrowReferenceError(ctx, "Godot object has been freed (calling %s.%s)", String(md->class_name).utf8().get_data(), String(md->method_name).utf8().get_data());
	}

	Vector<Variant> args;
	args.resize(argc);
	Vector<const Variant *> ptrs;
	ptrs.resize(argc);

	for (int i = 0; i < argc; i++) {
		Variant::Type hint = Variant::NIL;
		if (md->bind && !md->bind->is_vararg() && i < md->bind->get_argument_count()) {
			PropertyInfo pi = md->bind->get_argument_info(i);
			hint = pi.type;
		}
		args.write[i] = binder->js_to_variant(argv[i], hint);
		ptrs.write[i] = &args[i];
	}

	Variant::CallError ce;
	Variant ret;
	if (md->bind) {
		ret = md->bind->call(obj, ptrs.ptrw(), argc, ce);
	} else {
		ret = obj->call(md->method_name, ptrs.ptrw(), argc, ce);
	}

	if (ce.error != Variant::CallError::CALL_OK) {
		return JS_ThrowTypeError(ctx, "%s", Variant::get_call_error_text(obj, md->method_name, ptrs.ptrw(), argc, ce).utf8().get_data());
	}

	return binder->variant_to_js(ret);
}

static JSValue _class_prop_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, void *opaque) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	ClassPropData *pd = (ClassPropData *)opaque;
	Object *obj = binder->get_godot_object(this_val);
	if (!obj) {
		return JS_ThrowReferenceError(ctx, "Godot object has been freed (reading %s)", String(pd->prop_name).utf8().get_data());
	}
	return binder->variant_to_js(obj->get(pd->prop_name));
}

static JSValue _class_prop_set(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, void *opaque) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	ClassPropData *pd = (ClassPropData *)opaque;
	Object *obj = binder->get_godot_object(this_val);
	if (!obj) {
		return JS_ThrowReferenceError(ctx, "Godot object has been freed (writing %s)", String(pd->prop_name).utf8().get_data());
	}
	if (argc >= 1) {
		Variant::Type hint = ClassDB::get_property_type(obj->get_class_name(), pd->prop_name);
		obj->set(pd->prop_name, binder->js_to_variant(argv[0], hint));
	}
	return JS_UNDEFINED;
}

static JSValue _node_dollar_helper(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	Object *obj = binder->get_godot_object(this_val);
	if (!obj) {
		return JS_ThrowReferenceError(ctx, "Node has been freed");
	}
	Node *node = Object::cast_to<Node>(obj);
	if (!node || argc < 1) {
		return JS_NULL;
	}
	NodePath np(js_to_godot_string(ctx, argv[0]));
	Node *child = node->get_node_or_null(np);
	return child ? binder->wrap_object(child) : JS_NULL;
}

static JSValue _obj_once_helper(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	Object *obj = binder->get_godot_object(this_val);
	if (!obj || argc < 1) {
		return JS_ThrowTypeError(ctx, "once() requires a valid object and signal name");
	}
	StringName sig = js_to_godot_string(ctx, argv[0]);
	return binder->create_signal_promise(obj, sig);
}

static JSValue _obj_free_helper(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	Object *obj = binder->get_godot_object(this_val);
	if (!obj) {
		return JS_ThrowReferenceError(ctx, "Attempted to free an already freed object");
	}
	if (Object::cast_to<Reference>(obj)) {
		return JS_ThrowTypeError(ctx, "Cannot manually free a Reference-counted object");
	}
	JSObjectBinding *b = binder->get_object_binding(this_val);
	if (b) {
		b->godot_obj = nullptr;
		b->detached = true;
	}
	memdelete(obj);
	return JS_UNDEFINED;
}

static JSValue _obj_to_string_helper(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	Object *obj = binder->get_godot_object(this_val);
	if (!obj) {
		return godot_string_to_js(ctx, "[Freed Object]");
	}
	return godot_string_to_js(ctx, obj->to_string());
}

static void _topo_sort_class(const StringName &p_cls, Set<StringName> &r_visited, Vector<StringName> &r_sorted) {
	if (r_visited.has(p_cls)) {
		return;
	}
	r_visited.insert(p_cls);
	StringName parent = ClassDB::get_parent_class_nocheck(p_cls);
	if (parent != StringName() && ClassDB::class_exists(parent)) {
		_topo_sort_class(parent, r_visited, r_sorted);
	}
	r_sorted.push_back(p_cls);
}

void QuickJSBinder::register_class_db() {
	List<StringName> raw_classes;
	ClassDB::get_class_list(&raw_classes);

	Set<StringName> visited;
	Vector<StringName> sorted;
	for (List<StringName>::Element *E = raw_classes.front(); E; E = E->next()) {
		_topo_sort_class(E->get(), visited, sorted);
	}

	JSValue global = JS_GetGlobalObject(ctx);

	for (int i = 0; i < sorted.size(); i++) {
		StringName cls = sorted[i];
		String cls_str = cls;
		if (ClassDB::get_api_type(cls) == ClassDB::API_NONE) {
			continue;
		}
		String exposed_str = cls_str.begins_with("_") ? cls_str.substr(1) : cls_str;
		CharString exposed_utf8 = exposed_str.utf8();

		CharString cls_utf8 = cls_str.utf8();
		StringName parent = ClassDB::get_parent_class_nocheck(cls);
		JSValue parent_proto = get_class_proto(parent);

		JSValue proto;
		if (!JS_IsUndefined(parent_proto)) {
			proto = JS_NewObjectProto(ctx, parent_proto);
		} else {
			proto = JS_NewObject(ctx);
		}

		StringName *cls_tag = memnew(StringName(cls));
		JSValue ctor = JS_NewCClosure(
				ctx,
				[](JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv, int magic, void *opaque) -> JSValue {
					return _class_ctor(c, this_val, argc, argv, opaque);
				},
				cls_utf8.get_data(),
				[](void *p) { memdelete((StringName *)p); },
				0, 0, cls_tag);
		JS_SetConstructorBit(ctx, ctor, true);
		JS_SetConstructor(ctx, ctor, proto);

		// Set constructor prototype chain so static inheritance works in ES6 subclasses
		if (parent != StringName()) {
			JSValue parent_ctor = get_class_ctor(parent);
			if (!JS_IsUndefined(parent_ctor)) {
				JS_SetPrototype(ctx, ctor, parent_ctor);
			}
		}

		// Godot-style `.new()` static method on every class constructor
		JS_SetPropertyStr(ctx, ctor, "new", JS_NewCFunction(ctx, _class_new_static, "new", 0));

		// Bind ALL methods of this class (no inheritance — prototype chain handles it)
		List<MethodInfo> methods;
		ClassDB::get_method_list(cls, &methods, true);
		Set<StringName> bound_methods;
		for (List<MethodInfo>::Element *E = methods.front(); E; E = E->next()) {
			StringName mname = E->get().name;
			if (bound_methods.has(mname)) {
				continue;
			}
			MethodBind *mb = ClassDB::get_method(cls, mname);
			if (!mb) {
				continue;
			}
			bound_methods.insert(mname);

			ClassMethodData *md = memnew(ClassMethodData);
			md->bind = mb;
			md->class_name = cls;
			md->method_name = mname;

			CharString mname_utf8 = String(mname).utf8();
			JSValue fn = JS_NewCClosure(ctx, _class_method_call, mname_utf8.get_data(), [](void *p) { memdelete((ClassMethodData *)p); }, 0, 0, md);
			JS_SetPropertyStr(ctx, proto, mname_utf8.get_data(), fn);
		}

		// Bind ALL properties of this class (no inheritance)
		List<PropertyInfo> props;
		ClassDB::get_property_list(cls, &props, true);
		for (List<PropertyInfo>::Element *E = props.front(); E; E = E->next()) {
			const PropertyInfo &pi = E->get();
			if (pi.usage & (PROPERTY_USAGE_GROUP | PROPERTY_USAGE_CATEGORY)) {
				continue;
			}
			StringName pname = pi.name;
			// Skip if method with same name exists on this class or property name contains '/'
			if (bound_methods.has(pname) || String(pname).find("/") != -1) {
				continue;
			}
			CharString pname_utf8 = String(pname).utf8();
			JSAtom atom = JS_NewAtom(ctx, pname_utf8.get_data());
			ClassPropData *pd_get = memnew(ClassPropData);
			pd_get->prop_name = pname;
			ClassPropData *pd_set = memnew(ClassPropData);
			pd_set->prop_name = pname;
			JSValue getter = JS_NewCClosure(ctx, _class_prop_get, pname_utf8.get_data(), [](void *p) { memdelete((ClassPropData *)p); }, 0, 0, pd_get);
			JSValue setter = JS_NewCClosure(ctx, _class_prop_set, pname_utf8.get_data(), [](void *p) { memdelete((ClassPropData *)p); }, 1, 0, pd_set);
			JS_DefinePropertyGetSet(ctx, proto, atom, getter, setter, JS_PROP_CONFIGURABLE);
			JS_FreeAtom(ctx, atom);
		}

		// Bind ALL integer constants directly on constructor
		List<String> consts;
		ClassDB::get_integer_constant_list(cls, &consts, true);
		for (List<String>::Element *E = consts.front(); E; E = E->next()) {
			bool success = false;
			int val = ClassDB::get_integer_constant(cls, E->get(), &success);
			if (success) {
				JS_SetPropertyStr(ctx, ctor, E->get().utf8().get_data(), JS_NewInt32(ctx, val));
			}
		}

		// Bind ALL enums as nested objects on constructor
		List<StringName> enums;
		ClassDB::get_enum_list(cls, &enums, true);
		for (List<StringName>::Element *E = enums.front(); E; E = E->next()) {
			JSValue enum_obj = JS_NewObject(ctx);
			List<StringName> enum_consts;
			ClassDB::get_enum_constants(cls, E->get(), &enum_consts, true);
			for (List<StringName>::Element *CE = enum_consts.front(); CE; CE = CE->next()) {
				bool success = false;
				int val = ClassDB::get_integer_constant(cls, CE->get(), &success);
				if (success) {
					JS_SetPropertyStr(ctx, enum_obj, String(CE->get()).utf8().get_data(), JS_NewInt32(ctx, val));
				}
			}
			JS_SetPropertyStr(ctx, ctor, String(E->get()).utf8().get_data(), enum_obj);
		}

		// Special ergonomic helpers
		if (cls == "Object") {
			godot_object_proto = JS_DupValue(ctx, proto);
			JS_SetPropertyStr(ctx, proto, "free", JS_NewCFunction(ctx, _obj_free_helper, "free", 0));
			JS_SetPropertyStr(ctx, proto, "once", JS_NewCFunction(ctx, _obj_once_helper, "once", 1));
			JS_SetPropertyStr(ctx, proto, "toString", JS_NewCFunction(ctx, _obj_to_string_helper, "toString", 0));
		} else if (cls == "Node") {
			JS_SetPropertyStr(ctx, proto, "$", JS_NewCFunction(ctx, _node_dollar_helper, "$", 1));
		}

		// Expose on godot.<ClassName> and globalThis.<ClassName / Alias>
		JS_SetPropertyStr(ctx, godot_namespace, exposed_utf8.get_data(), JS_DupValue(ctx, ctor));
		String alias = get_global_alias(exposed_str);
		JS_SetPropertyStr(ctx, global, alias.utf8().get_data(), JS_DupValue(ctx, ctor));

		ClassEntry entry;
		entry.name = cls;
		entry.parent = parent;
		entry.ctor = ctor;
		entry.proto = proto;
		class_map[cls] = entry;
	}

	JS_FreeValue(ctx, global);
}

// ============================================================================
// Engine Singletons
// ============================================================================

void QuickJSBinder::register_singletons() {
	List<Engine::Singleton> singletons;
	Engine::get_singleton()->get_singletons(&singletons);

	JSValue global = JS_GetGlobalObject(ctx);

	for (List<Engine::Singleton>::Element *E = singletons.front(); E; E = E->next()) {
		const Engine::Singleton &s = E->get();
		if (!s.ptr) {
			continue;
		}
		String sname = s.name;
		JSValue js_singleton = wrap_object(s.ptr);

		// Copy class constants & enums onto the singleton instance so Input.MOUSE_MODE_CAPTURED works!
		StringName cls = s.ptr->get_class_name();
		List<String> consts;
		ClassDB::get_integer_constant_list(cls, &consts, false);
		for (List<String>::Element *CE = consts.front(); CE; CE = CE->next()) {
			bool ok = false;
			int v = ClassDB::get_integer_constant(cls, CE->get(), &ok);
			if (ok) {
				JS_SetPropertyStr(ctx, js_singleton, CE->get().utf8().get_data(), JS_NewInt32(ctx, v));
			}
		}
		List<StringName> enums;
		ClassDB::get_enum_list(cls, &enums, false);
		for (List<StringName>::Element *EE = enums.front(); EE; EE = EE->next()) {
			JSValue eobj = JS_NewObject(ctx);
			List<StringName> econsts;
			ClassDB::get_enum_constants(cls, EE->get(), &econsts, false);
			for (List<StringName>::Element *EC = econsts.front(); EC; EC = EC->next()) {
				bool ok = false;
				int v = ClassDB::get_integer_constant(cls, EC->get(), &ok);
				if (ok) {
					JS_SetPropertyStr(ctx, eobj, String(EC->get()).utf8().get_data(), JS_NewInt32(ctx, v));
				}
			}
			JS_SetPropertyStr(ctx, js_singleton, String(EE->get()).utf8().get_data(), eobj);
		}

		JS_SetPropertyStr(ctx, godot_namespace, sname.utf8().get_data(), JS_DupValue(ctx, js_singleton));
		String alias = get_global_alias(sname);
		JS_SetPropertyStr(ctx, global, alias.utf8().get_data(), js_singleton);
	}

	JS_FreeValue(ctx, global);
}

// ============================================================================
// GDScript Built-in Global Functions + to_signal / yield / preload / generate_dts
// ============================================================================

static JSValue _builtin_func_call(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	JSBuiltinFuncs::Function fn = (JSBuiltinFuncs::Function)magic;

	Vector<Variant> args;
	args.resize(argc);
	Vector<const Variant *> ptrs;
	ptrs.resize(argc);
	for (int i = 0; i < argc; i++) {
		args.write[i] = binder->js_to_variant(argv[i]);
		ptrs.write[i] = &args[i];
	}

	Variant ret;
	Variant::CallError ce;
	JSBuiltinFuncs::call(fn, ptrs.ptrw(), argc, ret, ce);
	if (ce.error != Variant::CallError::CALL_OK) {
		return JS_ThrowTypeError(ctx, "Built-in function '%s' failed (error %d)", JSBuiltinFuncs::get_func_name(fn), (int)ce.error);
	}
	return binder->variant_to_js(ret);
}

JSValue QuickJSBinder::create_signal_promise(Object *p_obj, const StringName &p_signal) {
	JSValue resolving[2] = { JS_UNDEFINED, JS_UNDEFINED };
	JSValue promise = JS_NewPromiseCapability(ctx, resolving);
	if (JS_IsException(promise)) {
		return promise;
	}
	JSSignalPromiseReceiver *recv = memnew(JSSignalPromiseReceiver);
	recv->setup(ctx, resolving[0], resolving[1], p_obj, p_signal);
	signal_receivers.push_back(recv);
	JS_FreeValue(ctx, resolving[0]);
	JS_FreeValue(ctx, resolving[1]);
	return promise;
}

static JSValue _js_to_signal(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	if (argc < 2) {
		return JS_ThrowTypeError(ctx, "to_signal(object, signal_name) requires 2 arguments");
	}
	Object *obj = binder->get_godot_object(argv[0]);
	if (!obj) {
		return JS_ThrowReferenceError(ctx, "to_signal: invalid or freed Godot object");
	}
	StringName sig = js_to_godot_string(ctx, argv[1]);
	return binder->create_signal_promise(obj, sig);
}

static JSValue _js_preload(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	if (argc < 1) {
		return JS_ThrowTypeError(ctx, "preload(path) requires a path argument");
	}
	String path = js_to_godot_string(ctx, argv[0]);
	if (!path.begins_with("res://") && !path.begins_with("user://") && !binder->current_script_path.empty()) {
		path = binder->current_script_path.get_base_dir().plus_file(path).simplify_path();
	}
	RES res = ResourceLoader::load(path);
	return binder->variant_to_js(res);
}

static JSValue _js_generate_dts(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
	String path = argc > 0 ? js_to_godot_string(ctx, argv[0]) : "res://godot.d.ts";
	Error err = DTSGenerator::generate(path);
	return JS_NewInt32(ctx, (int)err);
}

void QuickJSBinder::register_builtin_funcs() {
	JSValue global = JS_GetGlobalObject(ctx);

	for (int i = 0; i < JSBuiltinFuncs::FUNC_MAX; i++) {
		JSBuiltinFuncs::Function fn = (JSBuiltinFuncs::Function)i;
		const char *name = JSBuiltinFuncs::get_func_name(fn);
		if (!name || name[0] == '\0') {
			continue;
		}
		JSValue jfn = JS_NewCFunction2(ctx, (JSCFunction *)_builtin_func_call, name, 0, JS_CFUNC_generic_magic, i);
		JS_SetPropertyStr(ctx, godot_namespace, name, JS_DupValue(ctx, jfn));
		if (!is_reserved_js_global(name)) {
			JS_SetPropertyStr(ctx, global, name, jfn);
		} else {
			JS_FreeValue(ctx, jfn);
		}
	}

	JSValue ts_fn = JS_NewCFunction(ctx, _js_to_signal, "to_signal", 2);
	JS_SetPropertyStr(ctx, godot_namespace, "to_signal", JS_DupValue(ctx, ts_fn));
	JS_SetPropertyStr(ctx, global, "to_signal", JS_DupValue(ctx, ts_fn));
	JS_SetPropertyStr(ctx, godot_namespace, "yield", JS_DupValue(ctx, ts_fn));
	JS_SetPropertyStr(ctx, global, "yield", ts_fn);

	JSValue pl_fn = JS_NewCFunction(ctx, _js_preload, "preload", 1);
	JS_SetPropertyStr(ctx, godot_namespace, "preload", JS_DupValue(ctx, pl_fn));
	JS_SetPropertyStr(ctx, global, "preload", pl_fn);

	JSValue dts_fn = JS_NewCFunction(ctx, _js_generate_dts, "generate_dts", 1);
	JS_SetPropertyStr(ctx, godot_namespace, "generate_dts", JS_DupValue(ctx, dts_fn));
	JS_SetPropertyStr(ctx, global, "generate_dts", dts_fn);

	JS_FreeValue(ctx, global);
}

// ============================================================================
// Console & Timers
// ============================================================================

static String _format_console_args(JSContext *ctx, int argc, JSValueConst *argv) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	String s;
	for (int i = 0; i < argc; i++) {
		if (i > 0) {
			s += " ";
		}
		if (JS_IsString(argv[i])) {
			s += js_to_godot_string(ctx, argv[i]);
		} else if (JS_IsNull(argv[i])) {
			s += "null";
		} else if (JS_IsUndefined(argv[i])) {
			s += "undefined";
		} else {
			Variant v = binder->js_to_variant(argv[i]);
			if (v.get_type() != Variant::NIL) {
				s += v.operator String();
			} else {
				s += js_to_godot_string(ctx, argv[i]);
			}
		}
	}
	return s;
}

void QuickJSBinder::register_console() {
	JSValue console = JS_NewObject(ctx);
	auto log_fn = [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		print_line(_format_console_args(c, argc, argv));
		return JS_UNDEFINED;
	};
	JS_SetPropertyStr(ctx, console, "log", JS_NewCFunction(ctx, log_fn, "log", 0));
	JS_SetPropertyStr(ctx, console, "info", JS_NewCFunction(ctx, log_fn, "info", 0));
	JS_SetPropertyStr(ctx, console, "debug", JS_NewCFunction(ctx, log_fn, "debug", 0));
	JS_SetPropertyStr(ctx, console, "warn", JS_NewCFunction(ctx, [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		WARN_PRINT(_format_console_args(c, argc, argv));
		return JS_UNDEFINED;
	}, "warn", 0));
	JS_SetPropertyStr(ctx, console, "error", JS_NewCFunction(ctx, [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		ERR_PRINT(_format_console_args(c, argc, argv));
		return JS_UNDEFINED;
	}, "error", 0));

	JSValue global = JS_GetGlobalObject(ctx);
	JS_SetPropertyStr(ctx, global, "console", console);
	JS_FreeValue(ctx, global);
}

void QuickJSBinder::register_timers() {
	JSValue global = JS_GetGlobalObject(ctx);

	auto make_timer = [](JSContext *c, int argc, JSValueConst *argv, bool repeat) -> JSValue {
		QuickJSBinder *b = (QuickJSBinder *)JS_GetContextOpaque(c);
		if (argc < 1 || !JS_IsFunction(c, argv[0])) {
			return JS_ThrowTypeError(c, "Expected callback function");
		}
		int64_t delay_ms = 0;
		if (argc >= 2) {
			JS_ToInt64(c, &delay_ms, argv[1]);
			if (delay_ms < 0) {
				delay_ms = 0;
			}
		}
		TimerEntry te;
		te.id = b->next_timer_id++;
		te.callback = JS_DupValue(c, argv[0]);
		te.interval_msec = (uint64_t)delay_ms;
		te.next_fire_msec = OS::get_singleton()->get_ticks_msec() + (uint64_t)delay_ms;
		te.repeat = repeat;
		te.active = true;
		b->timers.push_back(te);
		return JS_NewUint32(c, te.id);
	};

	JS_SetPropertyStr(ctx, global, "setTimeout", JS_NewCFunction(ctx, [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		return JS_UNDEFINED;
	}, "setTimeout", 2));
	// Replace with real implementations using C closures capturing nothing
	auto set_timeout = [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		QuickJSBinder *b = (QuickJSBinder *)JS_GetContextOpaque(c);
		if (argc < 1 || !JS_IsFunction(c, argv[0])) {
			return JS_ThrowTypeError(c, "setTimeout requires a callback function");
		}
		int64_t delay_ms = 0;
		if (argc >= 2) {
			JS_ToInt64(c, &delay_ms, argv[1]);
			if (delay_ms < 0) {
				delay_ms = 0;
			}
		}
		TimerEntry te;
		te.id = b->next_timer_id++;
		te.callback = JS_DupValue(c, argv[0]);
		te.interval_msec = (uint64_t)delay_ms;
		te.next_fire_msec = OS::get_singleton()->get_ticks_msec() + (uint64_t)delay_ms;
		te.repeat = false;
		te.active = true;
		b->timers.push_back(te);
		return JS_NewUint32(c, te.id);
	};
	auto set_interval = [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		QuickJSBinder *b = (QuickJSBinder *)JS_GetContextOpaque(c);
		if (argc < 1 || !JS_IsFunction(c, argv[0])) {
			return JS_ThrowTypeError(c, "setInterval requires a callback function");
		}
		int64_t delay_ms = 0;
		if (argc >= 2) {
			JS_ToInt64(c, &delay_ms, argv[1]);
			if (delay_ms < 0) {
				delay_ms = 0;
			}
		}
		TimerEntry te;
		te.id = b->next_timer_id++;
		te.callback = JS_DupValue(c, argv[0]);
		te.interval_msec = (uint64_t)delay_ms;
		te.next_fire_msec = OS::get_singleton()->get_ticks_msec() + (uint64_t)delay_ms;
		te.repeat = true;
		te.active = true;
		b->timers.push_back(te);
		return JS_NewUint32(c, te.id);
	};
	auto clear_timer = [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		if (argc < 1) {
			return JS_UNDEFINED;
		}
		QuickJSBinder *b = (QuickJSBinder *)JS_GetContextOpaque(c);
		uint32_t id = 0;
		JS_ToUint32(c, &id, argv[0]);
		for (List<TimerEntry>::Element *E = b->timers.front(); E; E = E->next()) {
			if (E->get().id == id) {
				E->get().active = false;
				break;
			}
		}
		return JS_UNDEFINED;
	};
	auto queue_microtask = [](JSContext *c, JSValueConst, int argc, JSValueConst *argv) -> JSValue {
		if (argc < 1 || !JS_IsFunction(c, argv[0])) {
			return JS_UNDEFINED;
		}
		JSValue resolving[2];
		JSValue p = JS_NewPromiseCapability(c, resolving);
		JSValue unused = JS_Call(c, resolving[0], JS_UNDEFINED, 0, nullptr);
		JS_FreeValue(c, unused);
		JS_FreeValue(c, resolving[0]);
		JS_FreeValue(c, resolving[1]);
		JSValue then_fn = JS_GetPropertyStr(c, p, "then");
		JSValue r = JS_Call(c, then_fn, p, 1, &argv[0]);
		JS_FreeValue(c, then_fn);
		JS_FreeValue(c, p);
		JS_FreeValue(c, r);
		return JS_UNDEFINED;
	};
	(void)make_timer;

	JS_SetPropertyStr(ctx, global, "setTimeout", JS_NewCFunction(ctx, set_timeout, "setTimeout", 2));
	JS_SetPropertyStr(ctx, global, "clearTimeout", JS_NewCFunction(ctx, clear_timer, "clearTimeout", 1));
	JS_SetPropertyStr(ctx, global, "setInterval", JS_NewCFunction(ctx, set_interval, "setInterval", 2));
	JS_SetPropertyStr(ctx, global, "clearInterval", JS_NewCFunction(ctx, clear_timer, "clearInterval", 1));
	JS_SetPropertyStr(ctx, global, "queueMicrotask", JS_NewCFunction(ctx, queue_microtask, "queueMicrotask", 1));

	JS_FreeValue(ctx, global);
}

// ============================================================================
// ES Module Loader ("godot", res://, relative paths, .ts/.js/.mts/.mjs/.jsc)
// ============================================================================

static int _godot_module_init(JSContext *ctx, JSModuleDef *m) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	JS_SetModuleExport(ctx, m, "default", JS_DupValue(ctx, binder->godot_namespace));

	JSPropertyEnum *tab = nullptr;
	uint32_t count = 0;
	if (JS_GetOwnPropertyNames(ctx, &tab, &count, binder->godot_namespace, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
		for (uint32_t i = 0; i < count; i++) {
			JSValue k_val = JS_AtomToString(ctx, tab[i].atom);
			String k = js_to_godot_string(ctx, k_val);
			JS_FreeValue(ctx, k_val);
			if (k == "default") {
				continue;
			}
			JSValue v = JS_GetProperty(ctx, binder->godot_namespace, tab[i].atom);
			JS_SetModuleExport(ctx, m, k.utf8().get_data(), v);
		}
		JS_FreePropertyEnum(ctx, tab, count);
	}
	return 0;
}

static JSModuleDef *_create_godot_module(JSContext *ctx, const char *name) {
	QuickJSBinder *binder = (QuickJSBinder *)JS_GetContextOpaque(ctx);
	JSModuleDef *m = JS_NewCModule(ctx, name, _godot_module_init);
	if (!m) {
		return nullptr;
	}
	JS_AddModuleExport(ctx, m, "default");

	JSPropertyEnum *tab = nullptr;
	uint32_t count = 0;
	if (JS_GetOwnPropertyNames(ctx, &tab, &count, binder->godot_namespace, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
		for (uint32_t i = 0; i < count; i++) {
			JSValue k_val = JS_AtomToString(ctx, tab[i].atom);
			String k = js_to_godot_string(ctx, k_val);
			JS_FreeValue(ctx, k_val);
			if (k == "default") {
				continue;
			}
			JS_AddModuleExport(ctx, m, k.utf8().get_data());
		}
		JS_FreePropertyEnum(ctx, tab, count);
	}
	return m;
}

char *QuickJSBinder::module_normalize(JSContext *p_ctx, const char *p_base_name, const char *p_name, void *p_opaque) {
	String name;
	name.parse_utf8(p_name);
	if (name == "godot") {
		char *res = (char *)js_malloc(p_ctx, 6);
		memcpy(res, "godot", 6);
		return res;
	}

	String base;
	if (p_base_name) {
		base.parse_utf8(p_base_name);
	}

	String resolved;
	if (name.begins_with("res://") || name.begins_with("user://")) {
		resolved = name.simplify_path();
	} else if (name.begins_with("./") || name.begins_with("../")) {
		String dir = base.get_base_dir();
		if (dir.begins_with("res://") || dir.begins_with("user://")) {
			String scheme = dir.begins_with("res://") ? "res://" : "user://";
			String rel = dir.substr(scheme.length()).plus_file(name).simplify_path();
			resolved = scheme + rel;
		} else {
			resolved = dir.plus_file(name).simplify_path();
		}
	} else {
		resolved = name;
	}

	// Auto-resolve extension if omitted
	if (!FileAccess::exists(resolved)) {
		static const char *exts[] = { ".ts", ".js", ".mts", ".mjs", ".jsc", nullptr };
		for (int i = 0; exts[i]; i++) {
			String cand = resolved + exts[i];
			if (FileAccess::exists(cand)) {
				resolved = cand;
				break;
			}
		}
	}

	CharString utf8 = resolved.utf8();
	char *res = (char *)js_malloc(p_ctx, utf8.length() + 1);
	memcpy(res, utf8.get_data(), utf8.length() + 1);
	return res;
}

JSModuleDef *QuickJSBinder::module_loader(JSContext *p_ctx, const char *p_name, void *p_opaque) {
	String path;
	path.parse_utf8(p_name);

	if (path == "godot") {
		return _create_godot_module(p_ctx, p_name);
	}

	Error err = OK;
	FileAccess *fa = FileAccess::open(path, FileAccess::READ, &err);
	if (err != OK || !fa) {
		JS_ThrowReferenceError(p_ctx, "Could not load JS/TS module '%s'", p_name);
		return nullptr;
	}

	// QuickJS bytecode module (.jsc)
	if (path.ends_with(".jsc")) {
		uint64_t len = fa->get_len();
		Vector<uint8_t> buf;
		buf.resize(len);
		fa->get_buffer(buf.ptrw(), len);
		memdelete(fa);

		JSValue func_val = JS_ReadObject(p_ctx, buf.ptr(), len, JS_READ_OBJ_BYTECODE);
		if (JS_IsException(func_val)) {
			return nullptr;
		}
		JSModuleDef *m = (JSModuleDef *)JS_VALUE_GET_PTR(func_val);
		JS_FreeValue(p_ctx, func_val);
		return m;
	}

	// Source module (.js, .mjs, .ts, .mts)
	uint64_t len = fa->get_len();
	Vector<uint8_t> buf;
	buf.resize(len + 1);
	fa->get_buffer(buf.ptrw(), len);
	buf.write[len] = 0;
	memdelete(fa);

	String src;
	src.parse_utf8((const char *)buf.ptr(), len);

	if (path.ends_with(".ts") || path.ends_with(".mts")) {
		String js_out;
		String ts_err;
		int err_line = 0;
		if (!TSTranspiler::transpile(src, js_out, ts_err, err_line)) {
			JS_ThrowSyntaxError(p_ctx, "TypeScript transpile error in '%s' line %d: %s", p_name, err_line, ts_err.utf8().get_data());
			return nullptr;
		}
		src = js_out;
	}

	CharString utf8 = src.utf8();
	JSValue func_val = JS_Eval(p_ctx, utf8.get_data(), utf8.length(), p_name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
	if (JS_IsException(func_val)) {
		return nullptr;
	}

	JSModuleDef *m = (JSModuleDef *)JS_VALUE_GET_PTR(func_val);
	JS_FreeValue(p_ctx, func_val);
	return m;
}

// ============================================================================
// Compilation & Validation
// ============================================================================

bool QuickJSBinder::compile_and_eval_module(const String &p_js_source, const String &p_path, JSValue &r_module_ns, String &r_error, int &r_err_line, int &r_err_col) {
	r_module_ns = JS_UNDEFINED;
	r_error = "";
	r_err_line = 0;
	r_err_col = 0;

	String prev_path = current_script_path;
	current_script_path = p_path;

	CharString src_utf8 = p_js_source.utf8();
	CharString path_utf8 = p_path.utf8();

	JSValue compiled = JS_Eval(ctx, src_utf8.get_data(), src_utf8.length(), path_utf8.get_data(), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
	if (JS_IsException(compiled)) {
		r_error = format_exception(ctx, &r_err_line, &r_err_col);
		current_script_path = prev_path;
		return false;
	}

	JSModuleDef *m = (JSModuleDef *)JS_VALUE_GET_PTR(compiled);
	JSValue eval_res = JS_EvalFunction(ctx, compiled);
	if (JS_IsException(eval_res)) {
		r_error = format_exception(ctx, &r_err_line, &r_err_col);
		current_script_path = prev_path;
		return false;
	}
	JS_FreeValue(ctx, eval_res);

	execute_pending_jobs();

	r_module_ns = JS_GetModuleNamespace(ctx, m);
	current_script_path = prev_path;
	if (JS_IsException(r_module_ns)) {
		r_error = format_exception(ctx, &r_err_line, &r_err_col);
		r_module_ns = JS_UNDEFINED;
		return false;
	}
	return true;
}

bool QuickJSBinder::validate_code(const String &p_code, const String &p_path, bool p_is_ts, int &r_line, int &r_col, String &r_error) {
	r_line = 0;
	r_col = 0;
	r_error = "";

	String js_code = p_code;
	if (p_is_ts) {
		if (!TSTranspiler::transpile(p_code, js_code, r_error, r_line)) {
			return false;
		}
	}

	CharString src_utf8 = js_code.utf8();
	CharString path_utf8 = p_path.utf8();
	JSValue compiled = JS_Eval(ctx, src_utf8.get_data(), src_utf8.length(), path_utf8.get_data(), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
	if (JS_IsException(compiled)) {
		r_error = format_exception(ctx, &r_line, &r_col);
		return false;
	}
	JS_FreeValue(ctx, compiled);
	return true;
}

Vector<uint8_t> QuickJSBinder::compile_to_bytecode(const String &p_js_source, const String &p_path, String &r_error) {
	Vector<uint8_t> out;
	CharString src_utf8 = p_js_source.utf8();
	CharString path_utf8 = p_path.utf8();
	JSValue compiled = JS_Eval(ctx, src_utf8.get_data(), src_utf8.length(), path_utf8.get_data(), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
	if (JS_IsException(compiled)) {
		r_error = format_exception(ctx);
		return out;
	}
	size_t len = 0;
	uint8_t *buf = JS_WriteObject(ctx, &len, compiled, JS_WRITE_OBJ_BYTECODE);
	JS_FreeValue(ctx, compiled);
	if (!buf) {
		r_error = "Failed to serialize QuickJS bytecode";
		return out;
	}
	out.resize(len);
	memcpy(out.ptrw(), buf, len);
	js_free(ctx, buf);
	return out;
}

bool QuickJSBinder::eval_bytecode_module(const uint8_t *p_buf, size_t p_len, const String &p_path, JSValue &r_module_ns, String &r_error) {
	r_module_ns = JS_UNDEFINED;
	r_error = "";
	JSValue obj = JS_ReadObject(ctx, p_buf, p_len, JS_READ_OBJ_BYTECODE);
	if (JS_IsException(obj)) {
		r_error = format_exception(ctx);
		return false;
	}
	JSModuleDef *m = (JSModuleDef *)JS_VALUE_GET_PTR(obj);
	JSValue res = JS_EvalFunction(ctx, obj);
	if (JS_IsException(res)) {
		r_error = format_exception(ctx);
		return false;
	}
	JS_FreeValue(ctx, res);
	execute_pending_jobs();
	r_module_ns = JS_GetModuleNamespace(ctx, m);
	return !JS_IsException(r_module_ns);
}

// ============================================================================
// Script Inheritance Inspection
// ============================================================================

String QuickJSBinder::get_class_native_base(JSValueConst p_ctor) {
	JSValue cur = JS_DupValue(ctx, p_ctor);
	int depth = 0;
	while (JS_IsObject(cur) && depth < 64) {
		depth++;
		JSValue name_val = JS_GetPropertyStr(ctx, cur, "name");
		String cname = js_to_godot_string(ctx, name_val);
		JS_FreeValue(ctx, name_val);

		if (ClassDB::class_exists(cname)) {
			JSValue known = get_class_ctor(cname);
			if (!JS_IsUndefined(known) && JS_VALUE_GET_PTR(known) == JS_VALUE_GET_PTR(cur)) {
				JS_FreeValue(ctx, cur);
				return cname;
			}
		}

		JSValue next = JS_GetPrototype(ctx, cur);
		JS_FreeValue(ctx, cur);
		cur = next;
	}
	JS_FreeValue(ctx, cur);
	return "Reference";
}

JSScript *QuickJSBinder::find_base_script(JSValueConst p_ctor) {
	JSValue parent = JS_GetPrototype(ctx, p_ctor);
	int depth = 0;
	while (JS_IsObject(parent) && depth < 64) {
		depth++;
		void *ptr = JS_VALUE_GET_PTR(parent);
		Map<void *, JSScript *>::Element *E = js_ctor_to_script.find(ptr);
		if (E) {
			JS_FreeValue(ctx, parent);
			return E->get();
		}
		JSValue next = JS_GetPrototype(ctx, parent);
		JS_FreeValue(ctx, parent);
		parent = next;
	}
	JS_FreeValue(ctx, parent);
	return nullptr;
}
