/**************************************************************************/
/*  js_script.h                                                           */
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

#ifndef JS_SCRIPT_H
#define JS_SCRIPT_H

#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/list.h"
#include "core/map.h"
#include "core/script_language.h"
#include "core/self_list.h"
#include "core/set.h"
#include "js_compat.h"
#include "quickjs_binder.h"

class JSScriptInstance;

class JSScript : public Script {
	GDCLASS(JSScript, Script);

	friend class JSScriptInstance;
	friend class QuickJSBinder;
	friend JSValue _class_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv, void *opaque);
	friend class JSScriptLanguage;
	friend class TSScriptLanguage;

protected:
	String source;
	String path;
	Vector<uint8_t> bytecode;
	bool has_bytecode = false;

	bool valid = false;
	bool tool = false;
	StringName native_base_type = "Reference";
	Ref<JSScript> base_script;
	String script_class_name;
	String script_icon_path;

	JSValue module_ns = JS_UNDEFINED;
	JSValue class_ctor = JS_UNDEFINED;
	JSValue class_proto = JS_UNDEFINED;

	List<PropertyInfo> exported_properties;
	Map<StringName, Variant> default_values;
	Map<StringName, MethodInfo> signals;
	Map<StringName, MethodInfo> methods;
	Map<StringName, String> onready_paths;
	Map<StringName, JS_RPCMode> rpc_modes;
	Map<StringName, JS_RPCMode> rset_modes;

	Set<Object *> instances;
	SelfList<JSScript> self_list;

#ifdef TOOLS_ENABLED
	Set<PlaceHolderScriptInstance *> placeholders;
	virtual void _placeholder_erased(PlaceHolderScriptInstance *p_placeholder);
#endif

	void _free_js_values();
	void _extract_metadata();
	void _register_signals_on(Object *p_obj) const;
	void _apply_default_exports_on(Object *p_obj) const;
	void _collect_onready_paths(Map<StringName, String> &r_paths) const;

	static void _bind_methods();

public:
	SelfList<JSScript> *get_self_list() { return &self_list; }
	void _invalidate_on_shutdown();

	virtual bool is_typescript() const;
	void set_bytecode(const Vector<uint8_t> &p_bytecode);
	const Vector<uint8_t> &get_bytecode() const { return bytecode; }

	Variant _new(const Variant **p_args, int p_argcount, Variant::CallError &r_error);

	virtual bool can_instance() const;
	virtual Ref<Script> get_base_script() const;
	virtual bool inherits_script(const Ref<Script> &p_script) const;
	virtual StringName get_instance_base_type() const;
	virtual ScriptInstance *instance_create(Object *p_this);
	virtual PlaceHolderScriptInstance *placeholder_instance_create(Object *p_this);
	virtual bool instance_has(const Object *p_this) const;

	virtual bool has_source_code() const;
	virtual String get_source_code() const;
	virtual void set_source_code(const String &p_code);
	virtual Error reload(bool p_keep_state = false);

	virtual bool has_method(const StringName &p_method) const;
	virtual MethodInfo get_method_info(const StringName &p_method) const;

	virtual bool is_tool() const;
	virtual bool is_valid() const;

	virtual ScriptLanguage *get_language() const;

	virtual bool has_script_signal(const StringName &p_signal) const;
	virtual void get_script_signal_list(List<MethodInfo> *r_signals) const;

	virtual bool get_property_default_value(const StringName &p_property, Variant &r_value) const;

	virtual void update_exports();
	virtual void get_script_method_list(List<MethodInfo> *p_list) const;
	virtual void get_script_property_list(List<PropertyInfo> *p_list) const;

	virtual void get_constants(Map<StringName, Variant> *p_constants);
	virtual void get_members(Set<StringName> *p_members);

	virtual bool is_placeholder_fallback_enabled() const { return !valid; }

	JSValue get_class_ctor() const { return class_ctor; }
	JSValue get_class_proto() const { return class_proto; }

	JSScript();
	virtual ~JSScript();
};

class TSScript : public JSScript {
	GDCLASS(TSScript, JSScript);

public:
	virtual bool is_typescript() const { return true; }
	virtual ScriptLanguage *get_language() const;

	TSScript() {}
	virtual ~TSScript() {}
};

class JSScriptInstance : public ScriptInstance {
	friend class JSScript;
	friend class QuickJSBinder;
	friend JSValue _class_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv, void *opaque);

public:
	Object *owner = nullptr;
	Ref<JSScript> script;
	JSValue js_obj = JS_UNDEFINED;
	JSObjectBinding *binding = nullptr;
	bool strong_js_ref = true;
	bool onready_resolved = false;
	SelfList<JSScriptInstance> self_list;

	void _resolve_onready();
	void _invalidate_on_shutdown();

	virtual bool set(const StringName &p_name, const Variant &p_value);
	virtual bool get(const StringName &p_name, Variant &r_ret) const;
	virtual void get_property_list(List<PropertyInfo> *p_properties) const;
	virtual Variant::Type get_property_type(const StringName &p_name, bool *r_is_valid = nullptr) const;

	virtual Object *get_owner() { return owner; }

	virtual void get_method_list(List<MethodInfo> *p_list) const;
	virtual bool has_method(const StringName &p_method) const;
	virtual Variant call(const StringName &p_method, const Variant **p_args, int p_argcount, Variant::CallError &r_error);
	virtual void call_multilevel(const StringName &p_method, const Variant **p_args, int p_argcount);
	virtual void call_multilevel_reversed(const StringName &p_method, const Variant **p_args, int p_argcount);
	virtual void notification(int p_notification);
	virtual String to_string(bool *r_valid);

	virtual void refcount_incremented();
	virtual bool refcount_decremented();

	virtual Ref<Script> get_script() const { return script; }
	virtual JS_RPCMode get_rpc_mode(const StringName &p_method) const;
	virtual JS_RPCMode get_rset_mode(const StringName &p_variable) const;
	virtual ScriptLanguage *get_language();

	JSScriptInstance();
	virtual ~JSScriptInstance();
};

class ResourceFormatLoaderJSScript : public ResourceFormatLoader {
public:
#if JS_HAS_RES_LOAD_NO_SUBRESOURCE_CACHE
	virtual RES load(const String &p_path, const String &p_original_path = "", Error *r_error = nullptr, bool p_no_subresource_cache = false);
#else
	virtual RES load(const String &p_path, const String &p_original_path = "", Error *r_error = nullptr);
#endif
	virtual void get_recognized_extensions(List<String> *p_extensions) const;
	virtual bool handles_type(const String &p_type) const;
	virtual String get_resource_type(const String &p_path) const;
	virtual void get_dependencies(const String &p_path, List<String> *p_dependencies, bool p_add_types = false);
};

class ResourceFormatSaverJSScript : public ResourceFormatSaver {
public:
	virtual Error save(const String &p_path, const RES &p_resource, uint32_t p_flags = 0);
	virtual void get_recognized_extensions(const RES &p_resource, List<String> *p_extensions) const;
	virtual bool recognize(const RES &p_resource) const;
};

class ResourceFormatLoaderTSScript : public ResourceFormatLoader {
public:
#if JS_HAS_RES_LOAD_NO_SUBRESOURCE_CACHE
	virtual RES load(const String &p_path, const String &p_original_path = "", Error *r_error = nullptr, bool p_no_subresource_cache = false);
#else
	virtual RES load(const String &p_path, const String &p_original_path = "", Error *r_error = nullptr);
#endif
	virtual void get_recognized_extensions(List<String> *p_extensions) const;
	virtual bool handles_type(const String &p_type) const;
	virtual String get_resource_type(const String &p_path) const;
	virtual void get_dependencies(const String &p_path, List<String> *p_dependencies, bool p_add_types = false);
};

class ResourceFormatSaverTSScript : public ResourceFormatSaver {
public:
	virtual Error save(const String &p_path, const RES &p_resource, uint32_t p_flags = 0);
	virtual void get_recognized_extensions(const RES &p_resource, List<String> *p_extensions) const;
	virtual bool recognize(const RES &p_resource) const;
};

#endif // JS_SCRIPT_H
