/**************************************************************************/
/*  js_script.cpp                                                         */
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

#include "js_script.h"

#include "core/class_db.h"
#include "core/os/file_access.h"
#include "core/reference.h"
#include "js_script_language.h"
#include "scene/main/node.h"
#include "ts_transpiler.h"

static inline String _js_to_str(JSContext *ctx, JSValueConst v) {
	size_t len = 0;
	const char *s = JS_ToCStringLen(ctx, &len, v);
	if (!s) {
		return String();
	}
	String r;
	r.parse_utf8(s, len);
	JS_FreeCString(ctx, s);
	return r;
}

static inline void _scan_js_dependencies(const String &p_path, List<String> *p_deps) {
	Error err = OK;
	FileAccess *fa = FileAccess::open(p_path, FileAccess::READ, &err);
	if (err != OK || !fa) {
		return;
	}
	String base_dir = p_path.get_base_dir();
	Set<String> seen;

	while (!fa->eof_reached()) {
		String line = fa->get_line();
		// Match `from "..."` or `from '...'`
		int from_pos = line.find("from ");
		if (from_pos == -1) {
			from_pos = line.find("preload(");
		}
		if (from_pos != -1) {
			int q1 = line.find("\"", from_pos);
			char qch = '"';
			if (q1 == -1) {
				q1 = line.find("'", from_pos);
				qch = '\'';
			}
			if (q1 != -1) {
				int q2 = line.find(String::chr(qch), q1 + 1);
				if (q2 != -1) {
					String target = line.substr(q1 + 1, q2 - q1 - 1);
					if (target != "godot" && !target.empty()) {
						String resolved = target;
						if (target.begins_with("./") || target.begins_with("../")) {
							String scheme = base_dir.begins_with("res://") ? "res://" : (base_dir.begins_with("user://") ? "user://" : "");
							String rel = js_substr_from(base_dir, scheme.length()).plus_file(target).simplify_path();
							resolved = scheme + rel;
						}
						if (!FileAccess::exists(resolved)) {
							static const char *exts[] = { ".ts", ".js", ".mts", ".mjs", nullptr };
							for (int i = 0; exts[i]; i++) {
								String cand = resolved + exts[i];
								if (FileAccess::exists(cand)) {
									resolved = cand;
									break;
								}
							}
						}
						if (FileAccess::exists(resolved) && !seen.has(resolved)) {
							seen.insert(resolved);
							p_deps->push_back(resolved);
						}
					}
				}
			}
		}
	}
	memdelete(fa);
}

// ============================================================================
// JSScript
// ============================================================================

JSScript::JSScript() :
		self_list(this) {
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (binder && binder->is_initialized()) {
		binder->scripts.add(&self_list);
	}
}

JSScript::~JSScript() {
	_free_js_values();
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (binder && self_list.in_list()) {
		binder->scripts.remove(&self_list);
	}
}

void JSScript::_bind_methods() {
	ClassDB::bind_vararg_method(METHOD_FLAGS_DEFAULT, "new", &JSScript::_new, MethodInfo("new"));
}

void JSScript::_free_js_values() {
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (!binder || !binder->ctx) {
		module_ns = JS_UNDEFINED;
		class_ctor = JS_UNDEFINED;
		class_proto = JS_UNDEFINED;
		return;
	}
	if (!JS_IsUndefined(class_ctor)) {
		void *ptr = JS_VALUE_GET_PTR(class_ctor);
		binder->js_ctor_to_script.erase(ptr);
		JS_FreeValue(binder->ctx, class_ctor);
		class_ctor = JS_UNDEFINED;
	}
	if (!JS_IsUndefined(class_proto)) {
		JS_FreeValue(binder->ctx, class_proto);
		class_proto = JS_UNDEFINED;
	}
	if (!JS_IsUndefined(module_ns)) {
		JS_FreeValue(binder->ctx, module_ns);
		module_ns = JS_UNDEFINED;
	}
}

void JSScript::_invalidate_on_shutdown() {
	_free_js_values();
	base_script.unref();
	valid = false;
}

bool JSScript::is_typescript() const {
	String p = get_path();
	return p.ends_with(".ts") || p.ends_with(".mts");
}

void JSScript::set_bytecode(const Vector<uint8_t> &p_bytecode) {
	bytecode = p_bytecode;
	has_bytecode = !bytecode.empty();
}

Variant JSScript::_new(const Variant **p_args, int p_argcount, Variant::CallError &r_error) {
	r_error.error = Variant::CallError::CALL_OK;
	if (!valid) {
		r_error.error = Variant::CallError::CALL_ERROR_INSTANCE_IS_NULL;
		return Variant();
	}
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	ERR_FAIL_COND_V(!binder || !binder->is_initialized(), Variant());

	Vector<JSValue> js_args;
	js_args.resize(p_argcount);
	for (int i = 0; i < p_argcount; i++) {
		js_args.ptrw()[i] = binder->variant_to_js(*p_args[i]);
	}

	JSValue res = JS_CallConstructor(binder->ctx, class_ctor, p_argcount, js_args.ptrw());
	for (int i = 0; i < p_argcount; i++) {
		JS_FreeValue(binder->ctx, js_args.ptrw()[i]);
	}
	if (JS_IsException(res)) {
		QuickJSBinder::print_exception(binder->ctx, get_path() + ".new()");
		r_error.error = Variant::CallError::CALL_ERROR_INVALID_METHOD;
		return Variant();
	}
	Variant ret = binder->js_to_variant(res);
	JS_FreeValue(binder->ctx, res);
	return ret;
}

bool JSScript::can_instance() const {
#ifdef TOOLS_ENABLED
	return valid && !JS_IsUndefined(class_ctor) && (tool || ScriptServer::is_scripting_enabled());
#else
	return valid && !JS_IsUndefined(class_ctor);
#endif
}

Ref<Script> JSScript::get_base_script() const {
	return base_script;
}

bool JSScript::inherits_script(const Ref<Script> &p_script) const {
	Ref<JSScript> s = p_script;
	if (s.is_null()) {
		return false;
	}
	const JSScript *cur = this;
	while (cur) {
		if (cur == s.ptr()) {
			return true;
		}
		cur = cur->base_script.ptr();
	}
	return false;
}

StringName JSScript::get_instance_base_type() const {
	return native_base_type;
}

void JSScript::_extract_metadata() {
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	JSContext *ctx = binder->ctx;

	tool = false;
	script_class_name = "";
	script_icon_path = "";
	exported_properties.clear();
	default_values.clear();
	signals.clear();
	methods.clear();
	onready_paths.clear();
	rpc_modes.clear();
	rset_modes.clear();
	base_script.unref();

	// Inheritance info
	JSScript *parent_scr = binder->find_base_script(class_ctor);
	if (parent_scr && parent_scr != this) {
		base_script = Ref<JSScript>(parent_scr);
		native_base_type = parent_scr->native_base_type;
	} else {
		native_base_type = binder->get_class_native_base(class_ctor);
	}

	// static tool
	JSValue tool_val = JS_GetPropertyStr(ctx, class_ctor, "tool");
	if (!JS_IsUndefined(tool_val) && JS_ToBool(ctx, tool_val) > 0) {
		tool = true;
	}
	JS_FreeValue(ctx, tool_val);

	// static class_name
	JSValue cname_val = JS_GetPropertyStr(ctx, class_ctor, "class_name");
	if (JS_IsString(cname_val)) {
		script_class_name = _js_to_str(ctx, cname_val);
	}
	JS_FreeValue(ctx, cname_val);

	// static icon
	JSValue icon_val = JS_GetPropertyStr(ctx, class_ctor, "icon");
	if (JS_IsString(icon_val)) {
		script_icon_path = _js_to_str(ctx, icon_val);
	}
	JS_FreeValue(ctx, icon_val);

	// static exports
	JSValue exports_val = JS_GetPropertyStr(ctx, class_ctor, "exports");
	if (JS_IsObject(exports_val)) {
		JSPropertyEnum *tab = nullptr;
		uint32_t count = 0;
		if (JS_GetOwnPropertyNames(ctx, &tab, &count, exports_val, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
			for (uint32_t i = 0; i < count; i++) {
				JSValue k_val = JS_AtomToString(ctx, tab[i].atom);
				String pname = _js_to_str(ctx, k_val);
				JS_FreeValue(ctx, k_val);

				JSValue desc = JS_GetProperty(ctx, exports_val, tab[i].atom);
				PropertyInfo pi;
				pi.name = pname;
				pi.type = Variant::NIL;
				pi.hint = PROPERTY_HINT_NONE;
				pi.usage = PROPERTY_USAGE_DEFAULT | PROPERTY_USAGE_SCRIPT_VARIABLE;
				Variant def_val;

				if (JS_IsFunction(ctx, desc)) {
					// Shorthand: e.g. `target: PackedScene`
					JSValue nval = JS_GetPropertyStr(ctx, desc, "name");
					String cls = _js_to_str(ctx, nval);
					JS_FreeValue(ctx, nval);
					pi.type = Variant::OBJECT;
					pi.hint = PROPERTY_HINT_RESOURCE_TYPE;
					pi.hint_string = cls;
				} else if (JS_IsObject(desc) && !JS_IsArray(desc) && !binder->is_variant_wrapper(desc, def_val) && !binder->get_object_binding(desc)) {
					// Descriptor object: { type, default, hint, hint_string, usage }
					JSValue tv = JS_GetPropertyStr(ctx, desc, "type");
					if (JS_IsNumber(tv)) {
						int32_t t = 0;
						JS_ToInt32(ctx, &t, tv);
						pi.type = (Variant::Type)t;
					} else if (JS_IsFunction(ctx, tv)) {
						JSValue nval = JS_GetPropertyStr(ctx, tv, "name");
						String cls = _js_to_str(ctx, nval);
						JS_FreeValue(ctx, nval);
						pi.type = Variant::OBJECT;
						pi.hint = PROPERTY_HINT_RESOURCE_TYPE;
						pi.hint_string = cls;
					}
					JS_FreeValue(ctx, tv);

					JSValue hv = JS_GetPropertyStr(ctx, desc, "hint");
					if (JS_IsNumber(hv)) {
						int32_t h = 0;
						JS_ToInt32(ctx, &h, hv);
						pi.hint = (PropertyHint)h;
					}
					JS_FreeValue(ctx, hv);

					JSValue hsv = JS_GetPropertyStr(ctx, desc, "hint_string");
					if (JS_IsString(hsv)) {
						pi.hint_string = _js_to_str(ctx, hsv);
					}
					JS_FreeValue(ctx, hsv);

					JSValue uv = JS_GetPropertyStr(ctx, desc, "usage");
					if (JS_IsNumber(uv)) {
						int32_t u = 0;
						JS_ToInt32(ctx, &u, uv);
						pi.usage = (uint32_t)u;
					}
					JS_FreeValue(ctx, uv);

					JSValue dv = JS_GetPropertyStr(ctx, desc, "default");
					if (!JS_IsUndefined(dv)) {
						def_val = binder->js_to_variant(dv, pi.type);
						if (pi.type == Variant::NIL) {
							pi.type = def_val.get_type();
						}
					}
					JS_FreeValue(ctx, dv);
				} else {
					// Direct default value: e.g. `speed: 200`, `name: "Hero"`, `pos: new Vector2()`
					def_val = binder->js_to_variant(desc);
					pi.type = def_val.get_type();
				}

				JS_FreeValue(ctx, desc);
				exported_properties.push_back(pi);
				if (def_val.get_type() != Variant::NIL) {
					default_values[pname] = def_val;
				}
			}
			JS_FreePropertyEnum(ctx, tab, count);
		}
	}
	JS_FreeValue(ctx, exports_val);

	// static signals: ["sig1", "sig2"] OR { sig1: ["a", "b"], sig2: [] }
	JSValue sigs_val = JS_GetPropertyStr(ctx, class_ctor, "signals");
	if (JS_IsArray(sigs_val)) {
		JSValue len_v = JS_GetPropertyStr(ctx, sigs_val, "length");
		uint32_t len = 0;
		JS_ToUint32(ctx, &len, len_v);
		JS_FreeValue(ctx, len_v);
		for (uint32_t i = 0; i < len; i++) {
			JSValue el = JS_GetPropertyUint32(ctx, sigs_val, i);
			String sname = _js_to_str(ctx, el);
			JS_FreeValue(ctx, el);
			if (!sname.empty()) {
				MethodInfo mi;
				mi.name = sname;
				signals[sname] = mi;
			}
		}
	} else if (JS_IsObject(sigs_val)) {
		JSPropertyEnum *tab = nullptr;
		uint32_t count = 0;
		if (JS_GetOwnPropertyNames(ctx, &tab, &count, sigs_val, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
			for (uint32_t i = 0; i < count; i++) {
				JSValue k_val = JS_AtomToString(ctx, tab[i].atom);
				String sname = _js_to_str(ctx, k_val);
				JS_FreeValue(ctx, k_val);
				MethodInfo mi;
				mi.name = sname;
				JSValue arg_arr = JS_GetProperty(ctx, sigs_val, tab[i].atom);
				if (JS_IsArray(arg_arr)) {
					JSValue len_v = JS_GetPropertyStr(ctx, arg_arr, "length");
					uint32_t len = 0;
					JS_ToUint32(ctx, &len, len_v);
					JS_FreeValue(ctx, len_v);
					for (uint32_t a = 0; a < len; a++) {
						JSValue ael = JS_GetPropertyUint32(ctx, arg_arr, a);
						String aname = _js_to_str(ctx, ael);
						JS_FreeValue(ctx, ael);
						mi.arguments.push_back(PropertyInfo(Variant::NIL, aname));
					}
				}
				JS_FreeValue(ctx, arg_arr);
				signals[sname] = mi;
			}
			JS_FreePropertyEnum(ctx, tab, count);
		}
	}
	JS_FreeValue(ctx, sigs_val);

	// static onready: { sprite: "Sprite" }
	JSValue onready_val = JS_GetPropertyStr(ctx, class_ctor, "onready");
	if (JS_IsObject(onready_val)) {
		JSPropertyEnum *tab = nullptr;
		uint32_t count = 0;
		if (JS_GetOwnPropertyNames(ctx, &tab, &count, onready_val, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
			for (uint32_t i = 0; i < count; i++) {
				JSValue k_val = JS_AtomToString(ctx, tab[i].atom);
				String pname = _js_to_str(ctx, k_val);
				JS_FreeValue(ctx, k_val);
				JSValue v_val = JS_GetProperty(ctx, onready_val, tab[i].atom);
				if (JS_IsString(v_val)) {
					onready_paths[pname] = _js_to_str(ctx, v_val);
				}
				JS_FreeValue(ctx, v_val);
			}
			JS_FreePropertyEnum(ctx, tab, count);
		}
	}
	JS_FreeValue(ctx, onready_val);

	// static rpc / static rset
	JSValue rpc_val = JS_GetPropertyStr(ctx, class_ctor, "rpc");
	if (JS_IsObject(rpc_val)) {
		JSPropertyEnum *tab = nullptr;
		uint32_t count = 0;
		if (JS_GetOwnPropertyNames(ctx, &tab, &count, rpc_val, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
			for (uint32_t i = 0; i < count; i++) {
				JSValue k_val = JS_AtomToString(ctx, tab[i].atom);
				String mname = _js_to_str(ctx, k_val);
				JS_FreeValue(ctx, k_val);
				JSValue v_val = JS_GetProperty(ctx, rpc_val, tab[i].atom);
				int32_t mode = 0;
				JS_ToInt32(ctx, &mode, v_val);
				JS_FreeValue(ctx, v_val);
				rpc_modes[mname] = (JS_RPCMode)mode;
			}
			JS_FreePropertyEnum(ctx, tab, count);
		}
	}
	JS_FreeValue(ctx, rpc_val);

	JSValue rset_val = JS_GetPropertyStr(ctx, class_ctor, "rset");
	if (JS_IsObject(rset_val)) {
		JSPropertyEnum *tab = nullptr;
		uint32_t count = 0;
		if (JS_GetOwnPropertyNames(ctx, &tab, &count, rset_val, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
			for (uint32_t i = 0; i < count; i++) {
				JSValue k_val = JS_AtomToString(ctx, tab[i].atom);
				String pname = _js_to_str(ctx, k_val);
				JS_FreeValue(ctx, k_val);
				JSValue v_val = JS_GetProperty(ctx, rset_val, tab[i].atom);
				int32_t mode = 0;
				JS_ToInt32(ctx, &mode, v_val);
				JS_FreeValue(ctx, v_val);
				rset_modes[pname] = (JS_RPCMode)mode;
			}
			JS_FreePropertyEnum(ctx, tab, count);
		}
	}
	JS_FreeValue(ctx, rset_val);

	// Inspect prototype methods (including JS base scripts, stopping before native ClassDB proto)
	JSValue cur_proto = JS_DupValue(ctx, class_proto);
	JSValue native_proto = binder->get_class_proto(native_base_type);
	void *native_ptr = JS_IsObject(native_proto) ? JS_VALUE_GET_PTR(native_proto) : nullptr;
	int depth = 0;
	while (JS_IsObject(cur_proto) && depth < 32) {
		depth++;
		if (native_ptr && JS_VALUE_GET_PTR(cur_proto) == native_ptr) {
			break;
		}
		JSPropertyEnum *tab = nullptr;
		uint32_t count = 0;
		if (JS_GetOwnPropertyNames(ctx, &tab, &count, cur_proto, JS_GPN_STRING_MASK) == 0) {
			for (uint32_t i = 0; i < count; i++) {
				JSValue k_val = JS_AtomToString(ctx, tab[i].atom);
				String mname = _js_to_str(ctx, k_val);
				JS_FreeValue(ctx, k_val);
				if (mname == "constructor" || methods.has(mname)) {
					continue;
				}
				JSValue fn = JS_GetProperty(ctx, cur_proto, tab[i].atom);
				if (JS_IsFunction(ctx, fn)) {
					MethodInfo mi;
					mi.name = mname;
					methods[mname] = mi;
				}
				JS_FreeValue(ctx, fn);
			}
			JS_FreePropertyEnum(ctx, tab, count);
		}
		JSValue next = JS_GetPrototype(ctx, cur_proto);
		JS_FreeValue(ctx, cur_proto);
		cur_proto = next;
	}
	JS_FreeValue(ctx, cur_proto);
}

void JSScript::_register_signals_on(Object *p_obj) const {
	if (base_script.is_valid()) {
		base_script->_register_signals_on(p_obj);
	}
	for (const Map<StringName, MethodInfo>::Element *E = signals.front(); E; E = E->next()) {
		if (!js_object_has_signal(p_obj, E->key())) {
			p_obj->add_user_signal(E->get());
		}
	}
}

void JSScript::_apply_default_exports_on(Object *p_obj) const {
	if (base_script.is_valid()) {
		base_script->_apply_default_exports_on(p_obj);
	}
	for (const Map<StringName, Variant>::Element *E = default_values.front(); E; E = E->next()) {
		p_obj->set(E->key(), E->get());
	}
}

void JSScript::_collect_onready_paths(Map<StringName, String> &r_paths) const {
	if (base_script.is_valid()) {
		base_script->_collect_onready_paths(r_paths);
	}
	for (const Map<StringName, String>::Element *E = onready_paths.front(); E; E = E->next()) {
		r_paths[E->key()] = E->get();
	}
}

Error JSScript::reload(bool p_keep_state) {
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	ERR_FAIL_COND_V(!binder || !binder->is_initialized(), ERR_UNCONFIGURED);

	_free_js_values();
	valid = false;

	String script_path = get_path();
	if (script_path.empty()) {
		script_path = path;
	}
	if (script_path.empty()) {
		script_path = is_typescript() ? "anonymous.ts" : "anonymous.js";
	}

	String err_msg;
	int err_line = 0;
	int err_col = 0;

	if (has_bytecode) {
		if (!binder->eval_bytecode_module(bytecode.ptr(), bytecode.size(), script_path, module_ns, err_msg)) {
			JS_ERR_PRINT(vformat("JS bytecode error in '%s': %s", script_path, err_msg));
			return ERR_PARSE_ERROR;
		}
	} else {
		String js_code = source;
		if (is_typescript()) {
			if (!TSTranspiler::transpile(source, js_code, err_msg, err_line)) {
				JS_ERR_PRINT(vformat("TS transpile error in '%s' line %d: %s", script_path, err_line, err_msg));
				return ERR_PARSE_ERROR;
			}
		}

		if (!binder->compile_and_eval_module(js_code, script_path, module_ns, err_msg, err_line, err_col)) {
			JS_ERR_PRINT(vformat("JS/TS error in '%s' (line %d, col %d): %s", script_path, err_line, err_col, err_msg));
			return ERR_PARSE_ERROR;
		}
	}

	// Extract default exported class
	JSValue def_export = JS_GetPropertyStr(binder->ctx, module_ns, "default");
	if (JS_IsUndefined(def_export) || !JS_IsFunction(binder->ctx, def_export)) {
		JS_FreeValue(binder->ctx, def_export);
		// Allow utility modules without a default class export
		valid = false;
		return OK;
	}

	class_ctor = def_export;
	class_proto = JS_GetPropertyStr(binder->ctx, class_ctor, "prototype");
	binder->js_ctor_to_script[JS_VALUE_GET_PTR(class_ctor)] = this;

	if (!self_list.in_list()) {
		binder->scripts.add(&self_list);
	}

	_extract_metadata();
	valid = true;

#ifdef TOOLS_ENABLED
	update_exports();
#endif

	return OK;
}

ScriptInstance *JSScript::instance_create(Object *p_this) {
	if (!valid) {
		return nullptr;
	}
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	ERR_FAIL_COND_V(!binder || !binder->is_initialized(), nullptr);

	// Set pending_attach_object so `super()` inside user's JS/TS constructor binds directly to `p_this`!
	Object *prev_pending = binder->pending_attach_object;
	binder->pending_attach_object = p_this;

	JSValue js_obj = JS_CallConstructor(binder->ctx, class_ctor, 0, nullptr);
	binder->pending_attach_object = prev_pending;

	if (JS_IsException(js_obj)) {
		QuickJSBinder::print_exception(binder->ctx, get_path() + " constructor");
		return nullptr;
	}

	JSScriptInstance *inst = memnew(JSScriptInstance);
	inst->owner = p_this;
	inst->script = Ref<JSScript>(this);
	inst->js_obj = js_obj;
	inst->binding = binder->get_object_binding(js_obj);
	inst->strong_js_ref = true;
	binder->instances.add(&inst->self_list);
	instances.insert(p_this);

	// Apply default exports (if class field didn't already set them)
	for (const Map<StringName, Variant>::Element *E = default_values.front(); E; E = E->next()) {
		CharString utf8 = String(E->key()).utf8();
		JSAtom atom = JS_NewAtom(binder->ctx, utf8.get_data());
		JSValue existing = JS_GetProperty(binder->ctx, js_obj, atom);
		if (JS_IsUndefined(existing)) {
			JS_SetProperty(binder->ctx, js_obj, atom, binder->variant_to_js(E->get()));
		}
		JS_FreeValue(binder->ctx, existing);
		JS_FreeAtom(binder->ctx, atom);
	}

	_register_signals_on(p_this);

	return inst;
}

PlaceHolderScriptInstance *JSScript::placeholder_instance_create(Object *p_this) {
#ifdef TOOLS_ENABLED
	PlaceHolderScriptInstance *si = memnew(PlaceHolderScriptInstance(get_language(), Ref<Script>(this), p_this));
	placeholders.insert(si);
	update_exports();
	return si;
#else
	return nullptr;
#endif
}

#ifdef TOOLS_ENABLED
void JSScript::_placeholder_erased(PlaceHolderScriptInstance *p_placeholder) {
	placeholders.erase(p_placeholder);
}
#endif

bool JSScript::instance_has(const Object *p_this) const {
	return instances.has(const_cast<Object *>(p_this));
}

bool JSScript::has_source_code() const {
	return !source.empty();
}

String JSScript::get_source_code() const {
	return source;
}

void JSScript::set_source_code(const String &p_code) {
	source = p_code;
}

bool JSScript::has_method(const StringName &p_method) const {
	if (methods.has(p_method)) {
		return true;
	}
	if (base_script.is_valid()) {
		return base_script->has_method(p_method);
	}
	return false;
}

MethodInfo JSScript::get_method_info(const StringName &p_method) const {
	const Map<StringName, MethodInfo>::Element *E = methods.find(p_method);
	if (E) {
		return E->get();
	}
	if (base_script.is_valid()) {
		return base_script->get_method_info(p_method);
	}
	return MethodInfo();
}

bool JSScript::is_tool() const {
	return tool;
}

bool JSScript::is_valid() const {
	return valid;
}

ScriptLanguage *JSScript::get_language() const {
	return JSScriptLanguage::get_singleton();
}

bool JSScript::has_script_signal(const StringName &p_signal) const {
	if (signals.has(p_signal)) {
		return true;
	}
	if (base_script.is_valid()) {
		return base_script->has_script_signal(p_signal);
	}
	return false;
}

void JSScript::get_script_signal_list(List<MethodInfo> *r_signals) const {
	if (base_script.is_valid()) {
		base_script->get_script_signal_list(r_signals);
	}
	for (const Map<StringName, MethodInfo>::Element *E = signals.front(); E; E = E->next()) {
		r_signals->push_back(E->get());
	}
}

bool JSScript::get_property_default_value(const StringName &p_property, Variant &r_value) const {
	const Map<StringName, Variant>::Element *E = default_values.find(p_property);
	if (E) {
		r_value = E->get();
		return true;
	}
	if (base_script.is_valid()) {
		return base_script->get_property_default_value(p_property, r_value);
	}
	return false;
}

void JSScript::update_exports() {
#ifdef TOOLS_ENABLED
	if (placeholders.size() == 0) {
		return;
	}
	List<PropertyInfo> props;
	get_script_property_list(&props);
	Map<StringName, Variant> vals;
	if (base_script.is_valid()) {
		for (const Map<StringName, Variant>::Element *E = base_script->default_values.front(); E; E = E->next()) {
			vals[E->key()] = E->get();
		}
	}
	for (const Map<StringName, Variant>::Element *E = default_values.front(); E; E = E->next()) {
		vals[E->key()] = E->get();
	}
	for (Set<PlaceHolderScriptInstance *>::Element *E = placeholders.front(); E; E = E->next()) {
		E->get()->update(props, vals);
	}
#endif
}

void JSScript::get_script_method_list(List<MethodInfo> *p_list) const {
	if (base_script.is_valid()) {
		base_script->get_script_method_list(p_list);
	}
	for (const Map<StringName, MethodInfo>::Element *E = methods.front(); E; E = E->next()) {
		p_list->push_back(E->get());
	}
}

void JSScript::get_script_property_list(List<PropertyInfo> *p_list) const {
	if (base_script.is_valid()) {
		base_script->get_script_property_list(p_list);
	}
	for (const List<PropertyInfo>::Element *E = exported_properties.front(); E; E = E->next()) {
		p_list->push_back(E->get());
	}
}

void JSScript::get_constants(Map<StringName, Variant> *p_constants) {
}

void JSScript::get_members(Set<StringName> *p_members) {
	for (const List<PropertyInfo>::Element *E = exported_properties.front(); E; E = E->next()) {
		p_members->insert(E->get().name);
	}
}

ScriptLanguage *TSScript::get_language() const {
	return TSScriptLanguage::get_singleton();
}

// ============================================================================
// JSScriptInstance
// ============================================================================

JSScriptInstance::JSScriptInstance() :
		self_list(this) {
}

JSScriptInstance::~JSScriptInstance() {
	if (script.is_valid() && owner) {
		script->instances.erase(owner);
	}
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (binder && self_list.in_list()) {
		binder->instances.remove(&self_list);
	}
	if (binding) {
		if (binder) {
			JSObjectBinding **bp = binder->live_bindings.getptr(binding->instance_id);
			if (bp && *bp == binding) {
				binder->live_bindings.erase(binding->instance_id);
			}
		}
		binding->godot_obj = nullptr;
		binding->detached = true;
		binding = nullptr;
	}
	if (binder && binder->ctx && !JS_IsUndefined(js_obj)) {
		if (strong_js_ref) {
			JS_FreeValue(binder->ctx, js_obj);
		}
		js_obj = JS_UNDEFINED;
	}
}

void JSScriptInstance::_invalidate_on_shutdown() {
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (binding) {
		if (binder) {
			JSObjectBinding **bp = binder->live_bindings.getptr(binding->instance_id);
			if (bp && *bp == binding) {
				binder->live_bindings.erase(binding->instance_id);
			}
		}
		binding->godot_obj = nullptr;
		binding->detached = true;
		binding = nullptr;
	}
	if (binder && binder->ctx && !JS_IsUndefined(js_obj)) {
		if (strong_js_ref) {
			JS_FreeValue(binder->ctx, js_obj);
		}
		js_obj = JS_UNDEFINED;
	}
	script.unref();
	owner = nullptr;
}

void JSScriptInstance::_resolve_onready() {
	if (onready_resolved || script.is_null() || !owner) {
		return;
	}
	onready_resolved = true;
	Node *node = Object::cast_to<Node>(owner);
	if (!node) {
		return;
	}
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (!binder || !binder->ctx || JS_IsUndefined(js_obj)) {
		return;
	}
	Map<StringName, String> paths;
	script->_collect_onready_paths(paths);
	for (Map<StringName, String>::Element *E = paths.front(); E; E = E->next()) {
		Node *target = JS_NODE_GET_NODE_OR_NULL(node, NodePath(E->get()));
		JSValue jval = target ? binder->wrap_object(target) : JS_NULL;
		JS_SetPropertyStr(binder->ctx, js_obj, String(E->key()).utf8().get_data(), jval);
	}
}

bool JSScriptInstance::set(const StringName &p_name, const Variant &p_value) {
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (!binder || !binder->ctx || JS_IsUndefined(js_obj) || script.is_null()) {
		return false;
	}
	// Avoid recursing into native ClassDB properties
	if (ClassDB::has_property(owner->get_class_name(), p_name)) {
		return false;
	}
	CharString utf8 = String(p_name).utf8();
	JSAtom atom = JS_NewAtom(binder->ctx, utf8.get_data());
	bool has = JS_HasProperty(binder->ctx, js_obj, atom) > 0;
	bool is_export = false;
	for (const List<PropertyInfo>::Element *E = script->exported_properties.front(); E; E = E->next()) {
		if (E->get().name == p_name) {
			is_export = true;
			break;
		}
	}
	if (has || is_export || (script->base_script.is_valid() && script->base_script->default_values.has(p_name))) {
		JS_SetProperty(binder->ctx, js_obj, atom, binder->variant_to_js(p_value));
		JS_FreeAtom(binder->ctx, atom);
		return true;
	}
	JS_FreeAtom(binder->ctx, atom);
	return false;
}

bool JSScriptInstance::get(const StringName &p_name, Variant &r_ret) const {
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (!binder || !binder->ctx || JS_IsUndefined(js_obj) || script.is_null()) {
		return false;
	}
	if (ClassDB::has_property(owner->get_class_name(), p_name)) {
		return false;
	}
	CharString utf8 = String(p_name).utf8();
	JSAtom atom = JS_NewAtom(binder->ctx, utf8.get_data());
	if (JS_HasProperty(binder->ctx, js_obj, atom) > 0) {
		JSValue v = JS_GetProperty(binder->ctx, js_obj, atom);
		if (!JS_IsFunction(binder->ctx, v)) {
			r_ret = binder->js_to_variant(v);
			JS_FreeValue(binder->ctx, v);
			JS_FreeAtom(binder->ctx, atom);
			return true;
		}
		JS_FreeValue(binder->ctx, v);
	}
	JS_FreeAtom(binder->ctx, atom);
	return false;
}

void JSScriptInstance::get_property_list(List<PropertyInfo> *p_properties) const {
	if (script.is_valid()) {
		script->get_script_property_list(p_properties);
	}
}

Variant::Type JSScriptInstance::get_property_type(const StringName &p_name, bool *r_is_valid) const {
	if (script.is_valid()) {
		for (const List<PropertyInfo>::Element *E = script->exported_properties.front(); E; E = E->next()) {
			if (E->get().name == p_name) {
				if (r_is_valid) {
					*r_is_valid = true;
				}
				return E->get().type;
			}
		}
	}
	if (r_is_valid) {
		*r_is_valid = false;
	}
	return Variant::NIL;
}

void JSScriptInstance::get_method_list(List<MethodInfo> *p_list) const {
	if (script.is_valid()) {
		script->get_script_method_list(p_list);
	}
}

bool JSScriptInstance::has_method(const StringName &p_method) const {
	if (script.is_valid()) {
		return script->has_method(p_method);
	}
	return false;
}

Variant JSScriptInstance::call(const StringName &p_method, const Variant **p_args, int p_argcount, Variant::CallError &r_error) {
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (!binder || !binder->ctx || JS_IsUndefined(js_obj) || script.is_null()) {
		r_error.error = Variant::CallError::CALL_ERROR_INVALID_METHOD;
		return Variant();
	}

	if (!script->has_method(p_method)) {
		r_error.error = Variant::CallError::CALL_ERROR_INVALID_METHOD;
		return Variant();
	}

	if (p_method == "_ready") {
		_resolve_onready();
	}

	CharString mname_utf8 = String(p_method).utf8();
	JSValue fn = JS_GetPropertyStr(binder->ctx, js_obj, mname_utf8.get_data());
	if (!JS_IsFunction(binder->ctx, fn)) {
		JS_FreeValue(binder->ctx, fn);
		r_error.error = Variant::CallError::CALL_ERROR_INVALID_METHOD;
		return Variant();
	}

	Vector<JSValue> js_args;
	js_args.resize(p_argcount);
	for (int i = 0; i < p_argcount; i++) {
		js_args.ptrw()[i] = binder->variant_to_js(*p_args[i]);
	}

	JSValue res = JS_Call(binder->ctx, fn, js_obj, p_argcount, js_args.ptrw());
	JS_FreeValue(binder->ctx, fn);
	for (int i = 0; i < p_argcount; i++) {
		JS_FreeValue(binder->ctx, js_args.ptrw()[i]);
	}

	if (JS_IsException(res)) {
		QuickJSBinder::print_exception(binder->ctx, script->get_path() + "::" + String(p_method));
		r_error.error = Variant::CallError::CALL_OK;
		return Variant();
	}

	Variant ret = binder->js_to_variant(res);
	JS_FreeValue(binder->ctx, res);
	binder->execute_pending_jobs();

	r_error.error = Variant::CallError::CALL_OK;
	return ret;
}

void JSScriptInstance::call_multilevel(const StringName &p_method, const Variant **p_args, int p_argcount) {
	Variant::CallError ce;
	call(p_method, p_args, p_argcount, ce);
}

void JSScriptInstance::call_multilevel_reversed(const StringName &p_method, const Variant **p_args, int p_argcount) {
	Variant::CallError ce;
	call(p_method, p_args, p_argcount, ce);
}

void JSScriptInstance::notification(int p_notification) {
	if (script.is_valid() && script->has_method("_notification")) {
		Variant v = p_notification;
		const Variant *args[1] = { &v };
		Variant::CallError ce;
		call("_notification", args, 1, ce);
	}
}

String JSScriptInstance::to_string(bool *r_valid) {
	if (script.is_valid() && script->has_method("_to_string")) {
		Variant::CallError ce;
		Variant ret = call("_to_string", nullptr, 0, ce);
		if (ce.error == Variant::CallError::CALL_OK) {
			if (r_valid) {
				*r_valid = true;
			}
			return ret.operator String();
		}
	}
	if (r_valid) {
		*r_valid = false;
	}
	return String();
}

void JSScriptInstance::refcount_incremented() {
	QuickJSBinder *binder = QuickJSBinder::get_singleton();
	if (!binder || !binder->ctx || JS_IsUndefined(js_obj)) {
		return;
	}
	if (!strong_js_ref) {
		JS_DupValue(binder->ctx, js_obj);
		strong_js_ref = true;
	}
}

bool JSScriptInstance::refcount_decremented() {
	return true;
}

JS_RPCMode JSScriptInstance::get_rpc_mode(const StringName &p_method) const {
	if (script.is_valid()) {
		const Map<StringName, JS_RPCMode>::Element *E = script->rpc_modes.find(p_method);
		if (E) {
			return E->get();
		}
		if (script->base_script.is_valid()) {
			return script->base_script->rpc_modes.has(p_method) ? script->base_script->rpc_modes[p_method] : JS_RPC_MODE_DISABLED;
		}
	}
	return JS_RPC_MODE_DISABLED;
}

JS_RPCMode JSScriptInstance::get_rset_mode(const StringName &p_variable) const {
	if (script.is_valid()) {
		const Map<StringName, JS_RPCMode>::Element *E = script->rset_modes.find(p_variable);
		if (E) {
			return E->get();
		}
	}
	return JS_RPC_MODE_DISABLED;
}

ScriptLanguage *JSScriptInstance::get_language() {
	return script.is_valid() ? script->get_language() : JSScriptLanguage::get_singleton();
}

// ============================================================================
// ResourceFormatLoader / Saver for JSScript (.js, .mjs, .jsc)
// ============================================================================

#if JS_HAS_RES_LOAD_NO_SUBRESOURCE_CACHE
RES ResourceFormatLoaderJSScript::load(const String &p_path, const String &p_original_path, Error *r_error, bool p_no_subresource_cache) {
#else
RES ResourceFormatLoaderJSScript::load(const String &p_path, const String &p_original_path, Error *r_error) {
#endif
	if (r_error) {
		*r_error = ERR_FILE_CANT_OPEN;
	}
	Error err = OK;
	FileAccess *fa = FileAccess::open(p_path, FileAccess::READ, &err);
	if (err != OK || !fa) {
		return RES();
	}

	Ref<JSScript> script;
	script.instance();
	script->set_path(p_original_path.empty() ? p_path : p_original_path);

	uint64_t len = fa->get_len();
	if (p_path.ends_with(".jsc")) {
		Vector<uint8_t> buf;
		buf.resize(len);
		fa->get_buffer(buf.ptrw(), len);
		memdelete(fa);
		script->set_bytecode(buf);
	} else {
		Vector<uint8_t> buf;
		buf.resize(len + 1);
		fa->get_buffer(buf.ptrw(), len);
		buf.ptrw()[len] = 0;
		memdelete(fa);
		String src;
		src.parse_utf8((const char *)buf.ptr(), len);
		script->set_source_code(src);
	}

	err = script->reload();
	if (r_error) {
		*r_error = err;
	}
	return script;
}

void ResourceFormatLoaderJSScript::get_recognized_extensions(List<String> *p_extensions) const {
	p_extensions->push_back("js");
	p_extensions->push_back("mjs");
	p_extensions->push_back("jsc");
}

bool ResourceFormatLoaderJSScript::handles_type(const String &p_type) const {
	return p_type == "Script" || p_type == "JSScript";
}

String ResourceFormatLoaderJSScript::get_resource_type(const String &p_path) const {
	String el = p_path.get_extension().to_lower();
	if (el == "js" || el == "mjs" || el == "jsc") {
		return "JSScript";
	}
	return "";
}

void ResourceFormatLoaderJSScript::get_dependencies(const String &p_path, List<String> *p_dependencies, bool p_add_types) {
	if (!p_path.ends_with(".jsc")) {
		_scan_js_dependencies(p_path, p_dependencies);
	}
}

Error ResourceFormatSaverJSScript::save(const String &p_path, const RES &p_resource, uint32_t p_flags) {
	Ref<JSScript> script = p_resource;
	ERR_FAIL_COND_V(script.is_null(), ERR_INVALID_PARAMETER);

	Error err = OK;
	FileAccess *fa = FileAccess::open(p_path, FileAccess::WRITE, &err);
	ERR_FAIL_COND_V(err != OK || !fa, err);

	if (p_path.ends_with(".jsc")) {
		const Vector<uint8_t> &bc = script->get_bytecode();
		fa->store_buffer(bc.ptr(), bc.size());
	} else {
		CharString utf8 = script->get_source_code().utf8();
		fa->store_buffer((const uint8_t *)utf8.get_data(), utf8.length());
	}
	fa->close();
	memdelete(fa);
	return OK;
}

void ResourceFormatSaverJSScript::get_recognized_extensions(const RES &p_resource, List<String> *p_extensions) const {
	if (Object::cast_to<JSScript>(*p_resource) && !Object::cast_to<TSScript>(*p_resource)) {
		p_extensions->push_back("js");
		p_extensions->push_back("mjs");
		p_extensions->push_back("jsc");
	}
}

bool ResourceFormatSaverJSScript::recognize(const RES &p_resource) const {
	return Object::cast_to<JSScript>(*p_resource) != nullptr && Object::cast_to<TSScript>(*p_resource) == nullptr;
}

// ============================================================================
// ResourceFormatLoader / Saver for TSScript (.ts, .mts — ignores .d.ts!)
// ============================================================================

#if JS_HAS_RES_LOAD_NO_SUBRESOURCE_CACHE
RES ResourceFormatLoaderTSScript::load(const String &p_path, const String &p_original_path, Error *r_error, bool p_no_subresource_cache) {
#else
RES ResourceFormatLoaderTSScript::load(const String &p_path, const String &p_original_path, Error *r_error) {
#endif
	if (p_path.ends_with(".d.ts")) {
		if (r_error) {
			*r_error = ERR_FILE_UNRECOGNIZED;
		}
		return RES();
	}
	if (r_error) {
		*r_error = ERR_FILE_CANT_OPEN;
	}
	Error err = OK;
	FileAccess *fa = FileAccess::open(p_path, FileAccess::READ, &err);
	if (err != OK || !fa) {
		return RES();
	}

	uint64_t len = fa->get_len();
	Vector<uint8_t> buf;
	buf.resize(len + 1);
	fa->get_buffer(buf.ptrw(), len);
	buf.ptrw()[len] = 0;
	memdelete(fa);

	String src;
	src.parse_utf8((const char *)buf.ptr(), len);

	Ref<TSScript> script;
	script.instance();
	script->set_path(p_original_path.empty() ? p_path : p_original_path);
	script->set_source_code(src);
	err = script->reload();
	if (r_error) {
		*r_error = err;
	}
	return script;
}

void ResourceFormatLoaderTSScript::get_recognized_extensions(List<String> *p_extensions) const {
	p_extensions->push_back("ts");
	p_extensions->push_back("mts");
}

bool ResourceFormatLoaderTSScript::handles_type(const String &p_type) const {
	return p_type == "Script" || p_type == "TSScript";
}

String ResourceFormatLoaderTSScript::get_resource_type(const String &p_path) const {
	if (p_path.ends_with(".d.ts")) {
		return "";
	}
	String el = p_path.get_extension().to_lower();
	if (el == "ts" || el == "mts") {
		return "TSScript";
	}
	return "";
}

void ResourceFormatLoaderTSScript::get_dependencies(const String &p_path, List<String> *p_dependencies, bool p_add_types) {
	if (!p_path.ends_with(".d.ts")) {
		_scan_js_dependencies(p_path, p_dependencies);
	}
}

Error ResourceFormatSaverTSScript::save(const String &p_path, const RES &p_resource, uint32_t p_flags) {
	Ref<TSScript> script = p_resource;
	ERR_FAIL_COND_V(script.is_null(), ERR_INVALID_PARAMETER);

	Error err = OK;
	FileAccess *fa = FileAccess::open(p_path, FileAccess::WRITE, &err);
	ERR_FAIL_COND_V(err != OK || !fa, err);

	CharString utf8 = script->get_source_code().utf8();
	fa->store_buffer((const uint8_t *)utf8.get_data(), utf8.length());
	fa->close();
	memdelete(fa);
	return OK;
}

void ResourceFormatSaverTSScript::get_recognized_extensions(const RES &p_resource, List<String> *p_extensions) const {
	if (Object::cast_to<TSScript>(*p_resource)) {
		p_extensions->push_back("ts");
		p_extensions->push_back("mts");
	}
}

bool ResourceFormatSaverTSScript::recognize(const RES &p_resource) const {
	return Object::cast_to<TSScript>(*p_resource) != nullptr;
}
