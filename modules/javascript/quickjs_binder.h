/**************************************************************************/
/*  quickjs_binder.h                                                      */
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

#ifndef QUICKJS_BINDER_H
#define QUICKJS_BINDER_H

#include "core/hash_map.h"
#include "core/list.h"
#include "core/map.h"
#include "core/object.h"
#include "core/self_list.h"
#include "core/ustring.h"
#include "core/variant.h"

extern "C" {
#include "quickjs.h"
}

class JSScript;
class JSScriptInstance;

struct JSObjectBinding {
	Object *godot_obj = nullptr;
	ObjectID instance_id = 0;
	JSValue js_obj = JS_UNDEFINED;
	bool is_reference = false;
	bool owns_godot_ref = false;
	bool is_script_instance = false;
	bool detached = false;
};

struct JSVariantBinding {
	Variant value;
};

class JSSignalPromiseReceiver : public Object {
	GDCLASS(JSSignalPromiseReceiver, Object);

	JSContext *ctx = nullptr;
	JSValue resolve_func = JS_UNDEFINED;
	JSValue reject_func = JS_UNDEFINED;
	ObjectID source_id = 0;
	StringName signal_name;
	bool resolved = false;

protected:
	static void _bind_methods();

public:
	Variant _on_signal(const Variant **p_args, int p_argcount, Variant::CallError &r_error);
	void setup(JSContext *p_ctx, JSValue p_resolve, JSValue p_reject, Object *p_source, const StringName &p_signal);
	void cleanup();
	bool is_resolved() const { return resolved; }

	JSSignalPromiseReceiver() {}
	~JSSignalPromiseReceiver();
};

class QuickJSBinder {
public:
	struct TimerEntry {
		uint32_t id = 0;
		JSValue callback = JS_UNDEFINED;
		uint64_t next_fire_msec = 0;
		uint64_t interval_msec = 0;
		bool repeat = false;
		bool active = true;
	};

	struct ClassEntry {
		StringName name;
		StringName parent;
		JSValue ctor = JS_UNDEFINED;
		JSValue proto = JS_UNDEFINED;
	};

	struct VariantTypeEntry {
		Variant::Type type = Variant::NIL;
		JSClassID class_id = 0;
		String name;
		JSValue ctor = JS_UNDEFINED;
		JSValue proto = JS_UNDEFINED;
	};

	JSRuntime *rt = nullptr;
	JSContext *ctx = nullptr;
	JSClassID godot_object_class_id = 0;
	JSValue godot_namespace = JS_UNDEFINED;
	JSValue godot_object_proto = JS_UNDEFINED;
	int language_index = -1;
	bool initialized = false;
	bool shutting_down = false;

	// Pending Godot Object for native constructor super() during JSScript::instance_create()
	Object *pending_attach_object = nullptr;
	String current_script_path;

	// Registered classes & variant value types
	HashMap<StringName, ClassEntry> class_map;
	Map<Variant::Type, VariantTypeEntry> variant_types;
	Map<JSClassID, Variant::Type> class_id_to_variant_type;

	// Reverse lookup: JS class constructor pointer -> JSScript*
	Map<void *, JSScript *> js_ctor_to_script;

	// Live ObjectID -> JSObjectBinding* map (Object::_script_instance_bindings stores ObjectID, never a raw pointer)
	HashMap<ObjectID, JSObjectBinding *> live_bindings;

	// Live scripts & instances for deterministic shutdown cleanup
	SelfList<JSScript>::List scripts;
	SelfList<JSScriptInstance>::List instances;

	// Timers (setTimeout / setInterval)
	List<TimerEntry> timers;
	uint32_t next_timer_id = 1;

	// Pending signal promises
	List<JSSignalPromiseReceiver *> signal_receivers;

	// Global autoloads / constants tracked for cleanup
	Set<StringName> bound_globals;

	static QuickJSBinder *singleton;

public:
	static QuickJSBinder *get_singleton() { return singleton; }

	bool is_initialized() const { return initialized; }
	int get_language_index() const { return language_index; }
	void set_language_index(int p_idx) { language_index = p_idx; }

	void initialize();
	void uninitialize();
	void frame();
	void execute_pending_jobs();

	// Error reporting
	static String format_exception(JSContext *p_ctx, int *r_line = nullptr, int *r_col = nullptr, String *r_source = nullptr);
	static void print_exception(JSContext *p_ctx, const String &p_context = "");

	// Variant <-> JSValue conversion
	JSValue variant_to_js(const Variant &p_val);
	Variant js_to_variant(JSValueConst p_val, Variant::Type p_hint = Variant::NIL, bool p_allow_object = true);

	// Object binding helpers
	JSObjectBinding *get_object_binding(JSValueConst p_val) const;
	Object *get_godot_object(JSValueConst p_val) const;
	JSValue wrap_object(Object *p_obj);
	JSValue wrap_object_with_proto(Object *p_obj, JSValueConst p_proto, bool p_is_script_instance);
	void free_instance_binding(void *p_data);
	void refcount_incremented_binding(Object *p_obj);
	bool refcount_decremented_binding(Object *p_obj);

	// ClassDB / Variant / Global / Singleton / Builtin registration
	void register_global_constants();
	void register_variant_types();
	void register_class_db();
	void register_singletons();
	void register_builtin_funcs();
	void register_console();
	void register_timers();
	void add_global_constant(const StringName &p_name, const Variant &p_value);

	// Module compilation & execution
	bool compile_and_eval_module(const String &p_js_source, const String &p_path, JSValue &r_module_ns, String &r_error, int &r_err_line, int &r_err_col);
	bool validate_code(const String &p_code, const String &p_path, bool p_is_ts, int &r_line, int &r_col, String &r_error);
	Vector<uint8_t> compile_to_bytecode(const String &p_js_source, const String &p_path, String &r_error);
	bool eval_bytecode_module(const uint8_t *p_buf, size_t p_len, const String &p_path, JSValue &r_module_ns, String &r_error);

	// Script metadata helper
	String get_class_native_base(JSValueConst p_ctor);
	JSScript *find_base_script(JSValueConst p_ctor);
	JSValue get_class_ctor(const StringName &p_class_name) const;
	JSValue get_class_proto(const StringName &p_class_name) const;

	// Helper to identify JS global names we must never overwrite
	static bool is_reserved_js_global(const String &p_name);
	static String get_global_alias(const String &p_name);

	// Check if a Variant is a wrapped Godot value type
	JSValue create_variant_wrapper(const Variant &p_val);
	bool is_variant_wrapper(JSValueConst p_val, Variant &r_val) const;

	// Signal promise helper
	JSValue create_signal_promise(Object *p_obj, const StringName &p_signal);

	// Module loader callbacks
	static char *module_normalize(JSContext *p_ctx, const char *p_base_name, const char *p_name, void *p_opaque);
	static JSModuleDef *module_loader(JSContext *p_ctx, const char *p_name, void *p_opaque);

	QuickJSBinder();
	~QuickJSBinder();
};

#endif // QUICKJS_BINDER_H
