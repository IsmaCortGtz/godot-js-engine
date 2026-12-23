/**************************************************************************/
/*  js_code_completion.cpp                                                */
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

#include "js_code_completion.h"

#include "core/class_db.h"
#include "core/engine.h"
#include "core/global_constants.h"
#include "core/io/resource_loader.h"
#include "core/map.h"
#include "core/os/dir_access.h"
#include "core/os/file_access.h"
#include "core/project_settings.h"
#include "core/set.h"
#include "core/variant.h"
#include "js_builtin_funcs.h"
#include "quickjs_binder.h"
#include "scene/main/node.h"

#ifdef TOOLS_ENABLED
#include "editor/editor_file_system.h"
#endif

namespace {

static bool _is_id_start(CharType c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}

static bool _is_id_char(CharType c) {
	return _is_id_start(c) || (c >= '0' && c <= '9');
}

static bool _is_space(CharType c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static String _resolve_godot_class(const String &p_name) {
	if (p_name == "GodotObject") {
		return "Object";
	}
	if (p_name == "GodotJSON") {
		return "_JSON";
	}
	if (ClassDB::class_exists(p_name)) {
		return p_name;
	}
	String u = "_" + p_name;
	if (ClassDB::class_exists(u)) {
		return u;
	}
	return "";
}

static Variant::Type _find_variant_type(const String &p_name) {
	static const Variant::Type vtypes[] = {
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
	for (size_t i = 0; i < sizeof(vtypes) / sizeof(vtypes[0]); i++) {
		if (Variant::get_type_name(vtypes[i]) == p_name) {
			return vtypes[i];
		}
	}
	return Variant::NIL;
}

static String _resolve_module_path(const String &p_base_path, const String &p_rel) {
	if (p_rel.begins_with("res://") || p_rel.begins_with("user://")) {
		if (FileAccess::exists(p_rel)) {
			return p_rel;
		}
		static const char *exts[] = { ".ts", ".js", ".mts", ".mjs", nullptr };
		for (int i = 0; exts[i]; i++) {
			String c = p_rel + exts[i];
			if (FileAccess::exists(c)) {
				return c;
			}
		}
		return p_rel;
	}
	String dir = p_base_path.get_base_dir();
	String resolved;
	if (dir.begins_with("res://") || dir.begins_with("user://")) {
		String scheme = dir.begins_with("res://") ? "res://" : "user://";
		String rel = js_substr_from(dir, scheme.length()).plus_file(p_rel).simplify_path();
		resolved = scheme + rel;
	} else {
		resolved = dir.plus_file(p_rel).simplify_path();
	}
	if (!FileAccess::exists(resolved)) {
		static const char *exts[] = { ".ts", ".js", ".mts", ".mjs", nullptr };
		for (int i = 0; exts[i]; i++) {
			String c = resolved + exts[i];
			if (FileAccess::exists(c)) {
				return c;
			}
		}
	}
	return resolved;
}

static String _var_type_to_display_type(const PropertyInfo &p_pi) {
	if (p_pi.type == Variant::OBJECT && p_pi.class_name != StringName()) {
		String cn = String(p_pi.class_name);
		if (cn.begins_with("_")) {
			cn = js_substr_from(cn, 1);
		}
		return cn;
	}
	switch (p_pi.type) {
		case Variant::NIL: return "any";
		case Variant::BOOL: return "boolean";
		case Variant::INT:
		case Variant::REAL: return "number";
		case Variant::STRING: return "string";
		case Variant::ARRAY: return "JSArray";
		case Variant::DICTIONARY: return "object";
		case Variant::POOL_BYTE_ARRAY:
		case Variant::POOL_INT_ARRAY:
		case Variant::POOL_REAL_ARRAY: return "JSTypedArray";
		case Variant::POOL_STRING_ARRAY:
		case Variant::POOL_VECTOR2_ARRAY:
		case Variant::POOL_VECTOR3_ARRAY:
		case Variant::POOL_COLOR_ARRAY: return "JSArray";
		default: return Variant::get_type_name(p_pi.type);
	}
}

#if !JS_HAS_COMPLETION_OPTION
struct ScriptCodeCompletionOption {
	enum Kind {
		KIND_CLASS,
		KIND_FUNCTION,
		KIND_SIGNAL,
		KIND_VARIABLE,
		KIND_MEMBER,
		KIND_ENUM,
		KIND_CONSTANT,
		KIND_NODE_PATH,
		KIND_FILE_PATH,
		KIND_PLAIN_TEXT
	};
	Kind kind;
	String display;
	String insert_text;
	ScriptCodeCompletionOption() :
			kind(KIND_PLAIN_TEXT) {}
};
#endif

struct CompletionAdder {
#if JS_HAS_COMPLETION_OPTION
	List<ScriptCodeCompletionOption> *out;
	Set<String> seen;

	CompletionAdder(List<ScriptCodeCompletionOption> *p_out) :
			out(p_out) {}

	void add(const String &p_display, const String &p_insert, ScriptCodeCompletionOption::Kind p_kind) {
		if (p_display.empty() || seen.has(p_display)) {
			return;
		}
		seen.insert(p_display);
		ScriptCodeCompletionOption opt;
		opt.display = p_display;
		opt.insert_text = p_insert;
		opt.kind = p_kind;
		out->push_back(opt);
	}
#else
	List<String> *out;
	Set<String> seen;

	CompletionAdder(List<String> *p_out) :
			out(p_out) {}

	void add(const String &p_display, const String &p_insert, ScriptCodeCompletionOption::Kind p_kind) {
		if (p_display.empty() || seen.has(p_display)) {
			return;
		}
		seen.insert(p_display);
		out->push_back(p_insert);
	}
#endif

	void add_func(const String &p_name, int p_arg_count = 1) {
		add(p_name, p_arg_count == 0 ? (p_name + "()") : (p_name + "("), ScriptCodeCompletionOption::KIND_FUNCTION);
	}

	void add_simple(const String &p_name, ScriptCodeCompletionOption::Kind p_kind) {
		add(p_name, p_name, p_kind);
	}
};

struct ObjectLiteralInfo {
	Map<String, String> props; // name -> inferred type
	Set<String> methods;
};

struct ScriptInterfaceInfo {
	Map<String, String> props;
	Map<String, String> methods; // name -> return type
};

struct ScriptEnumInfo {
	Vector<String> members;
};

struct ScriptMethodInfo {
	String name;
	int line = 0; // 1-based
	Vector<String> params;
	String return_type;
};

struct ImportedInfo {
	String local_name;
	String path;
	String exported_name; // "default" or named
	bool is_default = false;
	String class_base; // if importing a class extending Godot node/class
	Vector<String> members;
	Vector<String> methods;
};

struct ScriptContext {
	String class_name;
	String base_class;
	bool is_ts = false;
	String path;
	Object *owner = nullptr;

	Map<String, String> vars; // var name -> type name or "__obj:<id>"
	Map<String, String> fields; // class field name -> type name
	Map<String, String> onready_paths; // field name -> NodePath
	Vector<String> signals;
	Map<String, ScriptMethodInfo> methods;
	Map<String, ObjectLiteralInfo> obj_literals; // "__obj:<id>" -> members
	Map<String, ScriptInterfaceInfo> interfaces;
	Map<String, ScriptEnumInfo> enums;
	Map<String, ImportedInfo> imports;
	int next_obj_id = 1;

	String infer_expr_type(const String &p_expr, int p_depth = 0);
	void parse_source(const String &p_src);
	void parse_object_literal(const String &p_body, ObjectLiteralInfo &r_info);
	void parse_imported_module(ImportedInfo &r_imp);
};

static String _strip_quotes(const String &s) {
	String t = s.strip_edges();
	if (t.length() >= 2 && ((t[0] == '"' && t[t.length() - 1] == '"') || (t[0] == '\'' && t[t.length() - 1] == '\'') || (t[0] == '`' && t[t.length() - 1] == '`'))) {
		return t.substr(1, t.length() - 2);
	}
	return t;
}

static String _clean_ts_type(const String &p_t) {
	String t = p_t.strip_edges();
	int lt = t.find("<");
	if (lt != -1) {
		t = t.substr(0, lt).strip_edges();
	}
	int pipe = t.find("|");
	if (pipe != -1) {
		Vector<String> parts = t.split("|");
		for (int i = 0; i < parts.size(); i++) {
			String p = parts[i].strip_edges();
			if (p != "null" && p != "undefined") {
				t = p;
				break;
			}
		}
	}
	if (t.ends_with("[]")) {
		return "JSArray";
	}
	if (t == "string") {
		return "JSString";
	}
	if (t == "Array") {
		return "JSArray";
	}
	if (t == "Map") {
		return "JSMap";
	}
	if (t == "Set") {
		return "JSSet";
	}
	if (t == "Date") {
		return "JSDate";
	}
	if (t == "RegExp") {
		return "JSRegExp";
	}
	if (t == "Promise") {
		return "JSPromise";
	}
	if (t == "Uint8Array" || t == "Int32Array" || t == "Float32Array" || t == "Float64Array" || t == "PoolByteArray" || t == "PoolIntArray" || t == "PoolRealArray") {
		return "JSTypedArray";
	}
	return t;
}

void ScriptContext::parse_object_literal(const String &p_body, ObjectLiteralInfo &r_info) {
	int len = p_body.length();
	int i = 0;
	int depth = 0;
	while (i < len) {
		CharType c = p_body[i];
		if (c == '{' || c == '(' || c == '[') {
			depth++;
			i++;
			continue;
		}
		if (c == '}' || c == ')' || c == ']') {
			if (depth > 0) {
				depth--;
			}
			i++;
			continue;
		}
		if (depth == 0 && _is_id_start(c)) {
			int start = i;
			while (i < len && _is_id_char(p_body[i])) {
				i++;
			}
			String key = p_body.substr(start, i - start);
			int k = i;
			while (k < len && _is_space(p_body[k])) {
				k++;
			}
			if (k < len && p_body[k] == ':') {
				k++;
				while (k < len && _is_space(p_body[k])) {
					k++;
				}
				int ve = k;
				int d2 = 0;
				while (ve < len) {
					CharType ch = p_body[ve];
					if (ch == '{' || ch == '(' || ch == '[') {
						d2++;
					} else if (ch == '}' || ch == ')' || ch == ']') {
						if (d2 == 0) {
							break;
						}
						d2--;
					} else if (ch == ',' && d2 == 0) {
						break;
					}
					ve++;
				}
				String val = p_body.substr(k, ve - k).strip_edges();
				if (val.begins_with("function") || val.find("=>") != -1) {
					r_info.methods.insert(key);
				} else {
					r_info.props[key] = infer_expr_type(val, 2);
				}
				i = ve;
				continue;
			} else if (k < len && p_body[k] == '(') {
				r_info.methods.insert(key);
				continue;
			}
		}
		i++;
	}
}

void ScriptContext::parse_imported_module(ImportedInfo &r_imp) {
	if (r_imp.path == "godot" || r_imp.path.empty()) {
		return;
	}
	String full = _resolve_module_path(path, r_imp.path);
	Error err = OK;
	FileAccess *fa = FileAccess::open(full, FileAccess::READ, &err);
	if (err != OK || !fa) {
		return;
	}
	while (!fa->eof_reached()) {
		String line = fa->get_line().strip_edges();
		if (r_imp.is_default && line.find("export default class ") != -1) {
			int ext = line.find(" extends ");
			if (ext != -1) {
				int s = ext + 9;
				int e = s;
				while (e < line.length() && _is_id_char(line[e])) {
					e++;
				}
				r_imp.class_base = line.substr(s, e - s);
			}
		}
		if (line.begins_with("export function ")) {
			int s = 16;
			int e = s;
			while (e < line.length() && _is_id_char(line[e])) {
				e++;
			}
			r_imp.methods.push_back(line.substr(s, e - s));
		}
		if (line.begins_with("export const ") || line.begins_with("export let ")) {
			int s = line.begins_with("export const ") ? 13 : 11;
			int e = s;
			while (e < line.length() && _is_id_char(line[e])) {
				e++;
			}
			r_imp.members.push_back(line.substr(s, e - s));
		}
	}
	memdelete(fa);
}

String ScriptContext::infer_expr_type(const String &p_expr, int p_depth) {
	if (p_depth > 8) {
		return "";
	}
	String expr = p_expr.strip_edges();
	if (expr.empty()) {
		return "";
	}

	// Unwrap parens & TS `as Type`
	while (expr.begins_with("(") && expr.ends_with(")")) {
		expr = expr.substr(1, expr.length() - 2).strip_edges();
	}
	int as_pos = expr.rfind(" as ");
	if (as_pos != -1) {
		return _clean_ts_type(js_substr_from(expr, as_pos + 4));
	}

	// String / template literal
	if (expr.begins_with("\"") || expr.begins_with("'") || expr.begins_with("`")) {
		return "JSString";
	}
	// Array literal
	if (expr.begins_with("[")) {
		return "JSArray";
	}
	// Object literal
	if (expr.begins_with("{") && expr.ends_with("}")) {
		String id = "__obj:" + itos(next_obj_id++);
		ObjectLiteralInfo oli;
		parse_object_literal(expr.substr(1, expr.length() - 2), oli);
		obj_literals[id] = oli;
		return id;
	}
	// `new ClassName(...)`
	if (expr.begins_with("new ")) {
		int s = 4;
		while (s < expr.length() && _is_space(expr[s])) {
			s++;
		}
		int e = s;
		while (e < expr.length() && _is_id_char(expr[e])) {
			e++;
		}
		return _clean_ts_type(expr.substr(s, e - s));
	}
	// `this`
	if (expr == "this") {
		return base_class.empty() ? "Node" : base_class;
	}
	// `await expr` -> unwrap Promise
	if (expr.begins_with("await ")) {
		String inner = infer_expr_type(js_substr_from(expr, 6), p_depth + 1);
		if (inner == "JSPromise") {
			return "";
		}
		return inner;
	}

	// Split dotted chain respecting parens
	Vector<String> parts;
	int depth_p = 0;
	int start = 0;
	for (int i = 0; i < expr.length(); i++) {
		CharType c = expr[i];
		if (c == '(' || c == '[' || c == '<') {
			depth_p++;
		} else if (c == ')' || c == ']' || c == '>') {
			if (depth_p > 0) {
				depth_p--;
			}
		} else if (c == '.' && depth_p == 0) {
			parts.push_back(expr.substr(start, i - start).strip_edges());
			start = i + 1;
		}
	}
	parts.push_back(js_substr_from(expr, start).strip_edges());

	if (parts.size() == 0) {
		return "";
	}

	// Resolve first segment
	String seg0 = parts[0];
	bool seg0_call = false;
	String seg0_arg;
	int p0 = seg0.find("(");
	if (p0 != -1) {
		seg0_call = true;
		int pc = seg0.rfind(")");
		if (pc > p0) {
			seg0_arg = seg0.substr(p0 + 1, pc - p0 - 1).strip_edges();
		}
		seg0 = seg0.substr(0, p0).strip_edges();
	}

	// Handle TS generic call: get_node<Sprite>("...")
	int lt0 = seg0.find("<");
	if (lt0 != -1) {
		int gt0 = seg0.find(">", lt0);
		if (gt0 != -1) {
			String gen_type = _clean_ts_type(seg0.substr(lt0 + 1, gt0 - lt0 - 1));
			if (parts.size() == 1 && seg0_call) {
				return gen_type;
			}
		}
		seg0 = seg0.substr(0, lt0).strip_edges();
	}

	String cur_type;
	bool is_static = false;

	if (seg0 == "this") {
		cur_type = "__this__";
	} else if (seg0 == "Math" || seg0 == "JSON" || seg0 == "Object" || seg0 == "Array" || seg0 == "Number" || seg0 == "Promise" || seg0 == "Reflect" || seg0 == "console" || seg0 == "godot") {
		cur_type = "__static_" + seg0;
		is_static = true;
	} else if (Engine::get_singleton()->has_singleton(seg0)) {
		Object *s = Engine::get_singleton()->get_singleton_object(seg0);
		cur_type = s ? String(s->get_class_name()) : seg0;
		is_static = true; // Singleton exposes constants too
	} else if (enums.has(seg0)) {
		cur_type = "__enum:" + seg0;
		is_static = true;
	} else if (vars.has(seg0)) {
		cur_type = vars[seg0];
	} else if (fields.has(seg0)) {
		cur_type = fields[seg0];
	} else if (imports.has(seg0)) {
		if (!imports[seg0].class_base.empty()) {
			cur_type = imports[seg0].class_base;
			is_static = !seg0_call;
		} else {
			cur_type = "__import:" + seg0;
		}
	} else if (!_resolve_godot_class(seg0).empty() || _find_variant_type(seg0) != Variant::NIL) {
		cur_type = seg0;
		is_static = !seg0_call;
	} else if (seg0 == "parse_json") {
		cur_type = "JSObject";
	} else if (seg0 == "range") {
		cur_type = "JSArray";
	} else if (seg0 == "str" || seg0 == "var2str" || seg0 == "to_json") {
		cur_type = "JSString";
	} else if (seg0 == "to_signal") {
		cur_type = "JSPromise";
	} else if (seg0 == "Color8" || seg0 == "ColorN") {
		cur_type = "Color";
	} else {
		return "";
	}

	// Walk remaining segments
	for (int idx = 1; idx < parts.size(); idx++) {
		String seg = parts[idx];
		bool is_call = false;
		String call_arg;
		String generic_ret;

		int p_idx = seg.find("(");
		if (p_idx != -1) {
			is_call = true;
			int pc = seg.rfind(")");
			if (pc > p_idx) {
				call_arg = seg.substr(p_idx + 1, pc - p_idx - 1).strip_edges();
			}
			seg = seg.substr(0, p_idx).strip_edges();
		}
		int lt = seg.find("<");
		if (lt != -1) {
			int gt = seg.find(">", lt);
			if (gt != -1) {
				generic_ret = _clean_ts_type(seg.substr(lt + 1, gt - lt - 1));
			}
			seg = seg.substr(0, lt).strip_edges();
		}
		if (!generic_ret.empty() && is_call) {
			cur_type = generic_ret;
			is_static = false;
			continue;
		}

		// Handle `this.<member>`
		if (cur_type == "__this__") {
			if (!is_call && fields.has(seg)) {
				cur_type = fields[seg];
				is_static = false;
				continue;
			}
			if (!is_call && onready_paths.has(seg) && owner) {
				Node *n = Object::cast_to<Node>(owner);
				if (n) {
					Node *child = JS_NODE_GET_NODE_OR_NULL(n, NodePath(onready_paths[seg]));
					if (child) {
						cur_type = String(child->get_class_name());
						is_static = false;
						continue;
					}
				}
			}
			cur_type = base_class.empty() ? "Node" : base_class;
		}

		// ClassName.new() -> instance of ClassName
		if (is_static && is_call && seg == "new") {
			is_static = false;
			continue;
		}

		// `node.get_node("Path")` / `node.$("Path")` -> resolve actual Node class in edited scene!
		if (is_call && (seg == "get_node" || seg == "$" || seg == "get_node_or_null")) {
			String np_str = _strip_quotes(call_arg);
			if (owner && !np_str.empty()) {
				Node *n = Object::cast_to<Node>(owner);
				if (n) {
					Node *target = JS_NODE_GET_NODE_OR_NULL(n, NodePath(np_str));
					if (target) {
						cur_type = String(target->get_class_name());
						is_static = false;
						continue;
					}
				}
			}
			cur_type = "Node";
			is_static = false;
			continue;
		}

		// Object literal property
		if (cur_type.begins_with("__obj:") && obj_literals.has(cur_type)) {
			if (obj_literals[cur_type].props.has(seg)) {
				cur_type = obj_literals[cur_type].props[seg];
				continue;
			}
			return "";
		}

		// Interface property / method
		if (interfaces.has(cur_type)) {
			if (is_call && interfaces[cur_type].methods.has(seg)) {
				cur_type = _clean_ts_type(interfaces[cur_type].methods[seg]);
				continue;
			}
			if (!is_call && interfaces[cur_type].props.has(seg)) {
				cur_type = _clean_ts_type(interfaces[cur_type].props[seg]);
				continue;
			}
			return "";
		}

		// Variant value type property / method
		Variant::Type vt = _find_variant_type(cur_type);
		if (vt != Variant::NIL) {
			if (is_call) {
				if (seg == "add" || seg == "sub" || seg == "mul" || seg == "div" || seg == "neg" || seg == "clone") {
					continue;
				}
				if (seg == "toString") {
					cur_type = "JSString";
					continue;
				}
				bool has_ret = false;
				Variant::Type rt = Variant::get_method_return_type(vt, seg, &has_ret);
				if (has_ret && rt != Variant::NIL) {
					cur_type = Variant::get_type_name(rt);
					continue;
				}
				return "";
			} else {
				Variant::CallError ce;
				Variant def_v = Variant::construct(vt, nullptr, 0, ce);
				List<PropertyInfo> plist;
				def_v.get_property_list(&plist);
				bool found = false;
				for (List<PropertyInfo>::Element *E = plist.front(); E; E = E->next()) {
					if (E->get().name == seg) {
						cur_type = _var_type_to_display_type(E->get());
						found = true;
						break;
					}
				}
				if (found) {
					continue;
				}
				return "";
			}
		}

		// Godot ClassDB property / method
		String gcls = _resolve_godot_class(cur_type);
		if (!gcls.empty()) {
			if (is_call) {
				MethodBind *mb = ClassDB::get_method(gcls, seg);
				if (mb) {
					PropertyInfo ri = mb->get_return_info();
					cur_type = _var_type_to_display_type(ri);
					is_static = false;
					continue;
				}
				return "";
			} else {
				List<PropertyInfo> plist;
				ClassDB::get_property_list(gcls, &plist, false);
				bool found = false;
				for (List<PropertyInfo>::Element *E = plist.front(); E; E = E->next()) {
					if (E->get().name == seg) {
						cur_type = _var_type_to_display_type(E->get());
						is_static = false;
						found = true;
						break;
					}
				}
				if (found) {
					continue;
				}
				return "";
			}
		}

		// JS String / Array chain methods
		if (cur_type == "JSString" && is_call) {
			if (seg == "split") {
				cur_type = "JSArray";
				continue;
			}
			if (seg == "trim" || seg == "trimStart" || seg == "trimEnd" || seg == "toLowerCase" || seg == "toUpperCase" || seg == "slice" || seg == "substring" || seg == "replace" || seg == "replaceAll" || seg == "padStart" || seg == "padEnd" || seg == "repeat" || seg == "charAt") {
				cur_type = "JSString";
				continue;
			}
		}
		if (cur_type == "JSArray" && is_call) {
			if (seg == "map" || seg == "filter" || seg == "slice" || seg == "concat" || seg == "reverse" || seg == "sort" || seg == "flat" || seg == "flatMap" || seg == "splice") {
				cur_type = "JSArray";
				continue;
			}
			if (seg == "join") {
				cur_type = "JSString";
				continue;
			}
		}

		return "";
	}

	if (is_static && !cur_type.begins_with("__")) {
		return "__class_static:" + cur_type;
	}
	return cur_type;
}

void ScriptContext::parse_source(const String &p_src) {
	Vector<String> lines = p_src.split("\n");
	bool in_static_exports = false;
	bool in_static_signals = false;
	bool in_static_onready = false;
	int section_brace_depth = 0;

	String pending_onready;
	String pending_signal;

	for (int i = 0; i < lines.size(); i++) {
		String raw = lines[i];
		String line = raw.strip_edges();
		if (line.empty() || line.begins_with("//")) {
			continue;
		}

		// Decorators on preceding lines
		if (line.begins_with("@onready(")) {
			int q1 = line.find("\"");
			char q = '"';
			if (q1 == -1) {
				q1 = line.find("'");
				q = '\'';
			}
			if (q1 != -1) {
				int q2 = line.find(String::chr(q), q1 + 1);
				if (q2 != -1) {
					pending_onready = line.substr(q1 + 1, q2 - q1 - 1);
				}
			}
			continue;
		}
		if (line.begins_with("@signal")) {
			pending_signal = "__next__";
			continue;
		}

		// Imports
		if (line.begins_with("import ") && line.find(" from ") != -1) {
			int from_pos = line.find(" from ");
			String spec = line.substr(7, from_pos - 7).strip_edges();
			String mod_path = _strip_quotes(js_substr_from(line, from_pos + 6).replace(";", ""));
			if (spec.begins_with("{") && spec.ends_with("}")) {
				Vector<String> items = spec.substr(1, spec.length() - 2).split(",");
				for (int j = 0; j < items.size(); j++) {
					String it = items[j].strip_edges();
					if (it.begins_with("type ")) {
						continue;
					}
					String local = it;
					String exp = it;
					int as_p = it.find(" as ");
					if (as_p != -1) {
						exp = it.substr(0, as_p).strip_edges();
						local = js_substr_from(it, as_p + 4).strip_edges();
					}
					if (!local.empty()) {
						ImportedInfo imp;
						imp.local_name = local;
						imp.exported_name = exp;
						imp.path = mod_path;
						imp.is_default = false;
						parse_imported_module(imp);
						imports[local] = imp;
					}
				}
			} else {
				String local = spec;
				int comma = spec.find(",");
				if (comma != -1) {
					local = spec.substr(0, comma).strip_edges();
				}
				if (!local.empty() && local[0] != '*') {
					ImportedInfo imp;
					imp.local_name = local;
					imp.exported_name = "default";
					imp.path = mod_path;
					imp.is_default = true;
					parse_imported_module(imp);
					imports[local] = imp;
				}
			}
			continue;
		}

		// Class header
		if (line.find("class ") != -1 && line.find(" extends ") != -1) {
			int cpos = line.find("class ") + 6;
			int ce = cpos;
			while (ce < line.length() && _is_id_char(line[ce])) {
				ce++;
			}
			class_name = line.substr(cpos, ce - cpos);
			int epos = line.find(" extends ") + 9;
			int ee = epos;
			while (ee < line.length() && _is_id_char(line[ee])) {
				ee++;
			}
			base_class = line.substr(epos, ee - epos);
			continue;
		}

		// TS interface
		if ((line.begins_with("interface ") || line.begins_with("export interface ")) && line.find("{") != -1) {
			int ipos = line.find("interface ") + 10;
			int ie = ipos;
			while (ie < line.length() && _is_id_char(line[ie])) {
				ie++;
			}
			String iname = line.substr(ipos, ie - ipos);
			ScriptInterfaceInfo info;
			for (int j = i + 1; j < lines.size(); j++) {
				String l = lines[j].strip_edges();
				if (l.begins_with("}")) {
					i = j;
					break;
				}
				int colon = l.find(":");
				int lp = l.find("(");
				if (lp != -1 && (colon == -1 || lp < colon)) {
					int me = 0;
					while (me < l.length() && _is_id_char(l[me])) {
						me++;
					}
					String mn = l.substr(0, me);
					String rt = "any";
					int after_p = l.find("):");
					if (after_p != -1) {
						rt = js_substr_from(l, after_p + 2).replace(";", "").strip_edges();
					}
					info.methods[mn] = rt;
				} else if (colon != -1) {
					String pn = l.substr(0, colon).replace("?", "").replace("readonly ", "").strip_edges();
					String pt = js_substr_from(l, colon + 1).replace(";", "").strip_edges();
					if (!pn.empty()) {
						info.props[pn] = pt;
					}
				}
			}
			interfaces[iname] = info;
			continue;
		}

		// TS enum
		if ((line.begins_with("enum ") || line.begins_with("export enum ") || line.begins_with("const enum ")) && line.find("{") != -1) {
			int epos = line.find("enum ") + 5;
			int ee = epos;
			while (ee < line.length() && _is_id_char(line[ee])) {
				ee++;
			}
			String ename = line.substr(epos, ee - epos);
			ScriptEnumInfo einfo;
			for (int j = i + 1; j < lines.size(); j++) {
				String l = lines[j].strip_edges();
				if (l.begins_with("}")) {
					i = j;
					break;
				}
				if (l.empty() || l.begins_with("//")) {
					continue;
				}
				int me = 0;
				while (me < l.length() && _is_id_char(l[me])) {
					me++;
				}
				if (me > 0) {
					einfo.members.push_back(l.substr(0, me));
				}
			}
			enums[ename] = einfo;
			continue;
		}

		// static exports / signals / onready blocks
		if (line.begins_with("static exports") && line.find("{") != -1) {
			in_static_exports = true;
			section_brace_depth = 1;
			continue;
		}
		if (line.begins_with("static signals") && line.find("{") != -1) {
			in_static_signals = true;
			section_brace_depth = 1;
			continue;
		}
		if (line.begins_with("static onready") && line.find("{") != -1) {
			in_static_onready = true;
			section_brace_depth = 1;
			continue;
		}
		if (in_static_exports || in_static_signals || in_static_onready) {
			if (line.begins_with("}")) {
				section_brace_depth--;
				if (section_brace_depth <= 0) {
					in_static_exports = false;
					in_static_signals = false;
					in_static_onready = false;
				}
				continue;
			}
			int colon = line.find(":");
			if (colon != -1 && section_brace_depth == 1) {
				String key = line.substr(0, colon).strip_edges();
				String val = js_substr_from(line, colon + 1).replace(",", "").strip_edges();
				if (in_static_exports && !key.empty()) {
					fields[key] = infer_expr_type(val);
				} else if (in_static_signals && !key.empty()) {
					signals.push_back(key);
				} else if (in_static_onready && !key.empty()) {
					String np = _strip_quotes(val);
					onready_paths[key] = np;
					if (owner) {
						Node *n = Object::cast_to<Node>(owner);
						if (n) {
							Node *child = JS_NODE_GET_NODE_OR_NULL(n, NodePath(np));
							if (child) {
								fields[key] = String(child->get_class_name());
							}
						}
					}
				}
			}
			for (int c = 0; c < line.length(); c++) {
				if (line[c] == '{') {
					section_brace_depth++;
				} else if (line[c] == '}') {
					section_brace_depth--;
				}
			}
			continue;
		}

		// Variable declaration: const / let / var name [: Type] [= expr]
		if (line.begins_with("const ") || line.begins_with("let ") || line.begins_with("var ")) {
			int s = line.begins_with("const ") ? 6 : 4;
			int e = s;
			while (e < line.length() && _is_id_char(line[e])) {
				e++;
			}
			String vname = line.substr(s, e - s);
			if (!vname.empty()) {
				String rest = js_substr_from(line, e).strip_edges();
				String vtype;
				if (rest.begins_with(":")) {
					int eq = rest.find("=");
					String tpart = eq != -1 ? rest.substr(1, eq - 1) : js_substr_from(rest, 1).replace(";", "");
					vtype = _clean_ts_type(tpart);
				}
				if (vtype.empty() && rest.find("=") != -1) {
					String rhs = js_substr_from(rest, rest.find("=") + 1).replace(";", "").strip_edges();
					// Handle multi-line object literal: `const obj = { ... }`
					if (rhs.begins_with("{") && rhs.find("}") == -1) {
						String body = js_substr_from(rhs, 1);
						for (int j = i + 1; j < lines.size(); j++) {
							String nl = lines[j];
							int cb = nl.find("}");
							if (cb != -1) {
								body += "\n" + nl.substr(0, cb);
								break;
							}
							body += "\n" + nl;
						}
						String id = "__obj:" + itos(next_obj_id++);
						ObjectLiteralInfo oli;
						parse_object_literal(body, oli);
						obj_literals[id] = oli;
						vtype = id;
					} else {
						vtype = infer_expr_type(rhs);
					}
				}
				if (!vtype.empty()) {
					vars[vname] = vtype;
				} else {
					vars[vname] = "";
				}
			}
			continue;
		}

		// Class field with @onready / @signal / modifier / type / `=`
		String stripped = line;
		for (int m = 0; m < 4; m++) {
			if (stripped.begins_with("public ")) {
				stripped = js_substr_from(stripped, 7).strip_edges();
			} else if (stripped.begins_with("private ")) {
				stripped = js_substr_from(stripped, 8).strip_edges();
			} else if (stripped.begins_with("protected ")) {
				stripped = js_substr_from(stripped, 10).strip_edges();
			} else if (stripped.begins_with("readonly ")) {
				stripped = js_substr_from(stripped, 9).strip_edges();
			} else if (stripped.begins_with("static ")) {
				stripped = js_substr_from(stripped, 7).strip_edges();
			} else if (stripped.begins_with("async ")) {
				stripped = js_substr_from(stripped, 6).strip_edges();
			} else {
				break;
			}
		}

		// Method declaration
		if (_is_id_start(stripped[0])) {
			int me = 0;
			while (me < stripped.length() && _is_id_char(stripped[me])) {
				me++;
			}
			String name = stripped.substr(0, me);
			String after = js_substr_from(stripped, me).strip_edges();

			if (!pending_signal.empty()) {
				signals.push_back(name);
				pending_signal = "";
				continue;
			}
			if (!pending_onready.empty()) {
				onready_paths[name] = pending_onready;
				if (owner) {
					Node *n = Object::cast_to<Node>(owner);
					if (n) {
						Node *child = JS_NODE_GET_NODE_OR_NULL(n, NodePath(pending_onready));
						if (child) {
							fields[name] = String(child->get_class_name());
						}
					}
				}
				pending_onready = "";
			}

			if (after.begins_with("(") && stripped.find("{") != -1 && name != "if" && name != "for" && name != "while" && name != "switch" && name != "catch" && name != "return") {
				ScriptMethodInfo smi;
				smi.name = name;
				smi.line = i + 1;
				int cp = after.find(")");
				if (cp > 1) {
					Vector<String> ps = after.substr(1, cp - 1).split(",");
					for (int p = 0; p < ps.size(); p++) {
						String pm = ps[p].strip_edges();
						if (pm.empty()) {
							continue;
						}
						int cpos = pm.find(":");
						String pname = cpos != -1 ? pm.substr(0, cpos).replace("?", "").strip_edges() : pm;
						String ptype = cpos != -1 ? _clean_ts_type(js_substr_from(pm, cpos + 1).split("=")[0]) : "";
						smi.params.push_back(pname);
						if (!ptype.empty()) {
							vars[pname] = ptype;
						}
					}
				}
				methods[name] = smi;
				continue;
			}

			if (after.begins_with("!") || after.begins_with("?") || after.begins_with(":") || after.begins_with("=")) {
				String ftype;
				int cpos = after.find(":");
				int eq = after.find("=");
				if (cpos != -1 && (eq == -1 || cpos < eq)) {
					String tp = eq != -1 ? after.substr(cpos + 1, eq - cpos - 1) : js_substr_from(after, cpos + 1).replace(";", "");
					ftype = _clean_ts_type(tp);
				}
				if (ftype.empty() && eq != -1) {
					ftype = infer_expr_type(js_substr_from(after, eq + 1).replace(";", ""));
				}
				if (!fields.has(name) || !ftype.empty()) {
					fields[name] = ftype;
				}
			}
		}
	}
}

// ============================================================================
// Built-in JS Object & Prototype Completion Tables
// ============================================================================

static void _add_js_builtin_members(const String &p_type, CompletionAdder &a) {
	if (p_type == "__static_Math") {
		const char *fns[] = { "abs", "acos", "acosh", "asin", "asinh", "atan", "atan2", "atanh", "cbrt", "ceil", "clz32", "cos", "cosh", "exp", "expm1", "floor", "fround", "hypot", "imul", "log", "log10", "log1p", "log2", "max", "min", "pow", "random", "round", "sign", "sin", "sinh", "sqrt", "tan", "tanh", "trunc", nullptr };
		for (int i = 0; fns[i]; i++) {
			a.add_func(fns[i], String(fns[i]) == "random" ? 0 : 1);
		}
		const char *cs[] = { "E", "LN10", "LN2", "LOG10E", "LOG2E", "PI", "SQRT1_2", "SQRT2", nullptr };
		for (int i = 0; cs[i]; i++) {
			a.add_simple(cs[i], ScriptCodeCompletionOption::KIND_CONSTANT);
		}
	} else if (p_type == "__static_JSON") {
		a.add_func("parse", 1);
		a.add_func("stringify", 1);
	} else if (p_type == "__static_console") {
		const char *fns[] = { "log", "info", "debug", "warn", "error", nullptr };
		for (int i = 0; fns[i]; i++) {
			a.add_func(fns[i], 1);
		}
	} else if (p_type == "__static_Object") {
		const char *fns[] = { "keys", "values", "entries", "assign", "create", "freeze", "seal", "fromEntries", "hasOwn", "defineProperty", "getOwnPropertyNames", "getPrototypeOf", "is", nullptr };
		for (int i = 0; fns[i]; i++) {
			a.add_func(fns[i], 1);
		}
	} else if (p_type == "__static_Array") {
		a.add_func("isArray", 1);
		a.add_func("from", 1);
		a.add_func("of", 1);
	} else if (p_type == "__static_Number") {
		const char *fns[] = { "isFinite", "isInteger", "isNaN", "parseFloat", "parseInt", nullptr };
		for (int i = 0; fns[i]; i++) {
			a.add_func(fns[i], 1);
		}
		const char *cs[] = { "EPSILON", "MAX_SAFE_INTEGER", "MIN_SAFE_INTEGER", "MAX_VALUE", "MIN_VALUE", "NaN", "POSITIVE_INFINITY", "NEGATIVE_INFINITY", nullptr };
		for (int i = 0; cs[i]; i++) {
			a.add_simple(cs[i], ScriptCodeCompletionOption::KIND_CONSTANT);
		}
	} else if (p_type == "__static_Promise") {
		const char *fns[] = { "all", "allSettled", "any", "race", "resolve", "reject", nullptr };
		for (int i = 0; fns[i]; i++) {
			a.add_func(fns[i], 1);
		}
	} else if (p_type == "__static_Reflect") {
		const char *fns[] = { "apply", "construct", "get", "set", "has", "ownKeys", "deleteProperty", nullptr };
		for (int i = 0; fns[i]; i++) {
			a.add_func(fns[i], 1);
		}
	} else if (p_type == "JSArray") {
		a.add_simple("length", ScriptCodeCompletionOption::KIND_MEMBER);
		const char *fns0[] = { "pop", "shift", "reverse", "flat", nullptr };
		for (int i = 0; fns0[i]; i++) {
			a.add_func(fns0[i], 0);
		}
		const char *fns[] = { "push", "unshift", "map", "filter", "reduce", "reduceRight", "forEach", "find", "findIndex", "some", "every", "includes", "indexOf", "lastIndexOf", "slice", "splice", "concat", "join", "sort", "flatMap", "at", "fill", "keys", "values", "entries", nullptr };
		for (int i = 0; fns[i]; i++) {
			a.add_func(fns[i], 1);
		}
	} else if (p_type == "JSString") {
		a.add_simple("length", ScriptCodeCompletionOption::KIND_MEMBER);
		const char *fns0[] = { "trim", "trimStart", "trimEnd", "toLowerCase", "toUpperCase", "toString", nullptr };
		for (int i = 0; fns0[i]; i++) {
			a.add_func(fns0[i], 0);
		}
		const char *fns[] = { "includes", "startsWith", "endsWith", "indexOf", "lastIndexOf", "slice", "substring", "split", "replace", "replaceAll", "padStart", "padEnd", "repeat", "match", "matchAll", "search", "charAt", "charCodeAt", "at", nullptr };
		for (int i = 0; fns[i]; i++) {
			a.add_func(fns[i], 1);
		}
	} else if (p_type == "JSMap") {
		a.add_simple("size", ScriptCodeCompletionOption::KIND_MEMBER);
		a.add_func("clear", 0);
		a.add_func("get", 1);
		a.add_func("set", 2);
		a.add_func("has", 1);
		a.add_func("delete", 1);
		a.add_func("forEach", 1);
		a.add_func("keys", 0);
		a.add_func("values", 0);
		a.add_func("entries", 0);
	} else if (p_type == "JSSet") {
		a.add_simple("size", ScriptCodeCompletionOption::KIND_MEMBER);
		a.add_func("clear", 0);
		a.add_func("add", 1);
		a.add_func("has", 1);
		a.add_func("delete", 1);
		a.add_func("forEach", 1);
		a.add_func("values", 0);
	} else if (p_type == "JSDate") {
		const char *fns0[] = { "getTime", "getFullYear", "getMonth", "getDate", "getDay", "getHours", "getMinutes", "getSeconds", "getMilliseconds", "toISOString", "toString", nullptr };
		for (int i = 0; fns0[i]; i++) {
			a.add_func(fns0[i], 0);
		}
	} else if (p_type == "JSRegExp") {
		a.add_func("test", 1);
		a.add_func("exec", 1);
		a.add_simple("source", ScriptCodeCompletionOption::KIND_MEMBER);
		a.add_simple("flags", ScriptCodeCompletionOption::KIND_MEMBER);
	} else if (p_type == "JSPromise") {
		a.add_func("then", 1);
		a.add_func("catch", 1);
		a.add_func("finally", 1);
	} else if (p_type == "JSTypedArray") {
		a.add_simple("length", ScriptCodeCompletionOption::KIND_MEMBER);
		a.add_simple("byteLength", ScriptCodeCompletionOption::KIND_MEMBER);
		a.add_func("subarray", 1);
		a.add_func("set", 1);
		a.add_func("slice", 1);
		a.add_func("fill", 1);
		a.add_func("map", 1);
		a.add_func("forEach", 1);
	} else if (p_type == "__static_godot") {
		a.add_simple("Object", ScriptCodeCompletionOption::KIND_CLASS);
		a.add_simple("JSON", ScriptCodeCompletionOption::KIND_VARIABLE);
		a.add_func("to_signal", 2);
		a.add_func("preload", 1);
		a.add_func("generate_dts", 1);
		a.add_func("typeof", 1);
		List<StringName> classes;
		ClassDB::get_class_list(&classes);
		for (List<StringName>::Element *E = classes.front(); E; E = E->next()) {
			if (ClassDB::get_api_type(E->get()) == ClassDB::API_NONE) {
				continue;
			}
			String cn = String(E->get());
			a.add_simple(cn.begins_with("_") ? js_substr_from(cn, 1) : cn, ScriptCodeCompletionOption::KIND_CLASS);
		}
	}
}

static void _add_class_instance_members(const String &p_gcls, CompletionAdder &a) {
	List<MethodInfo> methods;
	ClassDB::get_method_list(p_gcls, &methods, false);
	for (List<MethodInfo>::Element *E = methods.front(); E; E = E->next()) {
		String mn = E->get().name;
		if (mn.begins_with("_")) {
			continue;
		}
		int argc = E->get().arguments.size();
		a.add_func(mn, (E->get().flags & METHOD_FLAG_VARARG) ? 1 : argc);
	}

	List<PropertyInfo> props;
	ClassDB::get_property_list(p_gcls, &props, false);
	for (List<PropertyInfo>::Element *E = props.front(); E; E = E->next()) {
		if (E->get().usage & (PROPERTY_USAGE_GROUP | PROPERTY_USAGE_CATEGORY)) {
			continue;
		}
		String pn = E->get().name;
		if (pn.find("/") == -1) {
			a.add_simple(pn, ScriptCodeCompletionOption::KIND_MEMBER);
		}
	}

	if (p_gcls == "Node" || ClassDB::is_parent_class(p_gcls, "Node")) {
		a.add_func("$", 1);
	}
	a.add_func("once", 1);
	a.add_func("free", 0);
}

static void _add_class_static_members(const String &p_gcls, CompletionAdder &a) {
	a.add_func("new", 0);
	List<String> consts;
	ClassDB::get_integer_constant_list(p_gcls, &consts, false);
	for (List<String>::Element *E = consts.front(); E; E = E->next()) {
		a.add_simple(E->get(), ScriptCodeCompletionOption::KIND_CONSTANT);
	}
	List<StringName> enums;
	ClassDB::get_enum_list(p_gcls, &enums, false);
	for (List<StringName>::Element *E = enums.front(); E; E = E->next()) {
		a.add_simple(E->get(), ScriptCodeCompletionOption::KIND_ENUM);
	}
}

static void _add_variant_instance_members(Variant::Type p_vt, CompletionAdder &a) {
	Variant::CallError ce;
	Variant def_v = Variant::construct(p_vt, nullptr, 0, ce);
	List<PropertyInfo> props;
	def_v.get_property_list(&props);
	for (List<PropertyInfo>::Element *E = props.front(); E; E = E->next()) {
		a.add_simple(E->get().name, ScriptCodeCompletionOption::KIND_MEMBER);
	}
	List<MethodInfo> methods;
	def_v.get_method_list(&methods);
	for (List<MethodInfo>::Element *E = methods.front(); E; E = E->next()) {
		a.add_func(E->get().name, E->get().arguments.size());
	}
	a.add_func("add", 1);
	a.add_func("sub", 1);
	a.add_func("mul", 1);
	a.add_func("div", 1);
	a.add_func("neg", 0);
	a.add_func("eq", 1);
	a.add_func("clone", 0);
	a.add_func("toString", 0);
}

static void _add_variant_static_members(Variant::Type p_vt, CompletionAdder &a) {
	List<Pair<StringName, Variant>> consts;
	js_get_variant_constants(p_vt, &consts);
	for (List<Pair<StringName, Variant>>::Element *E = consts.front(); E; E = E->next()) {
		a.add_simple(E->get().first, ScriptCodeCompletionOption::KIND_CONSTANT);
	}
}

static void _collect_node_paths(Node *p_root, Node *p_node, CompletionAdder &a, int p_depth = 0) {
	if (!p_node || p_depth > 4) {
		return;
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		Node *ch = p_node->get_child(i);
		String rel = String(p_root->get_path_to(ch));
		a.add_simple(rel, ScriptCodeCompletionOption::KIND_NODE_PATH);
		_collect_node_paths(p_root, ch, a, p_depth + 1);
	}
}

static String _format_call_hint(const MethodInfo &p_mi, int p_active_arg) {
	String hint = String(p_mi.name) + "(";
	for (int i = 0; i < p_mi.arguments.size(); i++) {
		if (i > 0) {
			hint += ", ";
		}
		String arg_str = p_mi.arguments[i].name.empty() ? ("arg" + itos(i)) : String(p_mi.arguments[i].name);
		arg_str += ": " + _var_type_to_display_type(p_mi.arguments[i]);
		if (i == p_active_arg) {
			hint += String::chr(0xFFFF) + arg_str + String::chr(0xFFFF);
		} else {
			hint += arg_str;
		}
	}
	if (p_mi.flags & METHOD_FLAG_VARARG) {
		if (p_mi.arguments.size() > 0) {
			hint += ", ";
		}
		hint += "...args";
	}
	hint += ")";
	if (p_mi.return_val.type != Variant::NIL) {
		hint += ": " + _var_type_to_display_type(p_mi.return_val);
	}
	return hint;
}

#ifdef TOOLS_ENABLED
static void _collect_fs_paths(EditorFileSystemDirectory *p_dir, CompletionAdder &a) {
	if (!p_dir) {
		return;
	}
	for (int i = 0; i < p_dir->get_file_count(); i++) {
		String fp = p_dir->get_file_path(i);
		if (!fp.ends_with(".d.ts")) {
			a.add_simple(fp, ScriptCodeCompletionOption::KIND_FILE_PATH);
		}
	}
	for (int i = 0; i < p_dir->get_subdir_count(); i++) {
		_collect_fs_paths(p_dir->get_subdir(i), a);
	}
}
#endif

} // namespace

Error JSCodeCompletion::complete(
		const String &p_code,
		const String &p_path,
		Object *p_owner,
		bool p_is_ts,
#if JS_HAS_COMPLETION_OPTION
		List<ScriptCodeCompletionOption> *r_options,
#else
		List<String> *r_options,
#endif
		bool &r_force,
		String &r_call_hint) {

	r_force = false;
	r_call_hint = "";

	int cursor = p_code.find(String::chr(0xFFFF));
	if (cursor == -1) {
		return ERR_PARSE_ERROR;
	}

	String before = p_code.substr(0, cursor);
	int line_start = before.rfind("\n");
	String line_before = (line_start == -1) ? before : js_substr_from(before, line_start + 1);

	ScriptContext ctx;
	ctx.is_ts = p_is_ts;
	ctx.path = p_path;
	ctx.owner = p_owner;
	ctx.parse_source(p_code.replace(String::chr(0xFFFF), ""));

	CompletionAdder adder(r_options);

	// ------------------------------------------------------------------------
	// 1. Call-hint detection: cursor inside `callee(arg0, arg1, <cursor>`
	// ------------------------------------------------------------------------
	{
		int paren_depth = 0;
		int open_paren = -1;
		int comma_count = 0;
		for (int i = line_before.length() - 1; i >= 0; i--) {
			CharType c = line_before[i];
			if (c == ')') {
				paren_depth++;
			} else if (c == '(') {
				if (paren_depth == 0) {
					open_paren = i;
					break;
				}
				paren_depth--;
			} else if (c == ',' && paren_depth == 0) {
				comma_count++;
			}
		}
		if (open_paren > 0) {
			int ce = open_paren;
			while (ce > 0 && _is_space(line_before[ce - 1])) {
				ce--;
			}
			int cs = ce;
			while (cs > 0 && (_is_id_char(line_before[cs - 1]) || line_before[cs - 1] == '.')) {
				cs--;
			}
			String callee = line_before.substr(cs, ce - cs).strip_edges();
			int dot = callee.rfind(".");
			if (dot != -1) {
				String recv = callee.substr(0, dot);
				String mname = js_substr_from(callee, dot + 1);
				String rtype = ctx.infer_expr_type(recv);
				if (rtype == "__this__") {
					rtype = ctx.base_class.empty() ? "Node" : ctx.base_class;
				}
				if (rtype.begins_with("__class_static:")) {
					rtype = js_substr_from(rtype, 15);
				}
				String gcls = _resolve_godot_class(rtype);
				if (!gcls.empty()) {
					List<MethodInfo> mlist;
					ClassDB::get_method_list(gcls, &mlist, false);
					for (List<MethodInfo>::Element *E = mlist.front(); E; E = E->next()) {
						if (E->get().name == mname) {
							r_call_hint = _format_call_hint(E->get(), comma_count);
							break;
						}
					}
				} else {
					Variant::Type vt = _find_variant_type(rtype);
					if (vt != Variant::NIL) {
						Variant::CallError vce;
						Variant dv = Variant::construct(vt, nullptr, 0, vce);
						List<MethodInfo> mlist;
						dv.get_method_list(&mlist);
						for (List<MethodInfo>::Element *E = mlist.front(); E; E = E->next()) {
							if (E->get().name == mname) {
								r_call_hint = _format_call_hint(E->get(), comma_count);
								break;
							}
						}
					}
				}
			} else if (!callee.empty()) {
				for (int i = 0; i < JSBuiltinFuncs::FUNC_MAX; i++) {
					JSBuiltinFuncs::Function fn = (JSBuiltinFuncs::Function)i;
					if (callee == JSBuiltinFuncs::get_func_name(fn)) {
						r_call_hint = _format_call_hint(JSBuiltinFuncs::get_info(fn), comma_count);
						break;
					}
				}
			}
		}
	}

	// ------------------------------------------------------------------------
	// 2. String literal contexts: NodePaths, Signals, InputActions, FilePaths
	// ------------------------------------------------------------------------
	{
		bool in_str = false;
		CharType qch = 0;
		int qstart = -1;
		for (int i = 0; i < line_before.length(); i++) {
			CharType c = line_before[i];
			if (c == '\\' && in_str) {
				i++;
				continue;
			}
			if (!in_str && (c == '"' || c == '\'')) {
				in_str = true;
				qch = c;
				qstart = i;
			} else if (in_str && c == qch) {
				in_str = false;
				qstart = -1;
			}
		}
		if (in_str && qstart >= 0) {
			String before_q = line_before.substr(0, qstart).strip_edges();

			// InputMap actions
			if (before_q.ends_with("is_action_pressed(") || before_q.ends_with("is_action_just_pressed(") ||
					before_q.ends_with("is_action_just_released(") || before_q.ends_with("get_action_strength(") ||
					before_q.ends_with("action_press(") || before_q.ends_with("action_release(")) {
				List<PropertyInfo> plist;
				ProjectSettings::get_singleton()->get_property_list(&plist);
				for (List<PropertyInfo>::Element *E = plist.front(); E; E = E->next()) {
					if (E->get().name.begins_with("input/")) {
						adder.add_simple(js_substr_from(E->get().name, 6), ScriptCodeCompletionOption::KIND_PLAIN_TEXT);
					}
				}
				r_force = true;
				return OK;
			}

			// NodePaths
			if (before_q.ends_with("get_node(") || before_q.ends_with("$(") || before_q.ends_with("get_node_or_null(") || before_q.ends_with("@onready(")) {
				Node *n = Object::cast_to<Node>(p_owner);
				if (n) {
					_collect_node_paths(n, n, adder);
					r_force = true;
					return OK;
				}
			}

			// Signals
			if (before_q.ends_with("connect(") || before_q.ends_with("emit_signal(") ||
					before_q.ends_with("is_connected(") || before_q.ends_with("disconnect(") ||
					before_q.ends_with("once(") || before_q.find("to_signal(") != -1) {
				for (int i = 0; i < ctx.signals.size(); i++) {
					adder.add_simple(ctx.signals[i], ScriptCodeCompletionOption::KIND_SIGNAL);
				}
				String bcls = _resolve_godot_class(ctx.base_class);
				if (!bcls.empty()) {
					List<MethodInfo> sigs;
					ClassDB::get_signal_list(bcls, &sigs, false);
					for (List<MethodInfo>::Element *E = sigs.front(); E; E = E->next()) {
						adder.add_simple(E->get().name, ScriptCodeCompletionOption::KIND_SIGNAL);
					}
				}
				r_force = true;
				return OK;
			}

			// File paths (preload, load, import from)
			if (before_q.ends_with("preload(") || before_q.ends_with("load(") || before_q.ends_with("from")) {
#ifdef TOOLS_ENABLED
				if (EditorFileSystem::get_singleton() && EditorFileSystem::get_singleton()->get_filesystem()) {
					_collect_fs_paths(EditorFileSystem::get_singleton()->get_filesystem(), adder);
				}
#endif
				r_force = true;
				return OK;
			}
		}
	}

	// ------------------------------------------------------------------------
	// 3. Dot-member access context: `expr.<partial>`
	// ------------------------------------------------------------------------
	{
		int end = line_before.length();
		while (end > 0 && _is_id_char(line_before[end - 1])) {
			end--;
		}
		if (end > 0 && line_before[end - 1] == '.') {
			int chain_end = end - 1;
			int chain_start = chain_end;
			int pdepth = 0;
			while (chain_start > 0) {
				CharType c = line_before[chain_start - 1];
				if (c == ')') {
					pdepth++;
					chain_start--;
				} else if (c == '(') {
					if (pdepth > 0) {
						pdepth--;
						chain_start--;
					} else {
						break;
					}
				} else if (pdepth > 0 || _is_id_char(c) || c == '.') {
					chain_start--;
				} else {
					break;
				}
			}
			String chain = line_before.substr(chain_start, chain_end - chain_start).strip_edges();
			String resolved = ctx.infer_expr_type(chain);

			if (resolved == "__this__") {
				// Current script's own members, methods, fields, onready
				for (Map<String, String>::Element *E = ctx.fields.front(); E; E = E->next()) {
					adder.add_simple(E->key(), ScriptCodeCompletionOption::KIND_MEMBER);
				}
				for (Map<String, String>::Element *E = ctx.onready_paths.front(); E; E = E->next()) {
					adder.add_simple(E->key(), ScriptCodeCompletionOption::KIND_MEMBER);
				}
				for (Map<String, ScriptMethodInfo>::Element *E = ctx.methods.front(); E; E = E->next()) {
					adder.add_func(E->key(), E->get().params.size());
				}
				String bcls = _resolve_godot_class(ctx.base_class);
				if (!bcls.empty()) {
					_add_class_instance_members(bcls, adder);
				}
				r_force = true;
				return OK;
			}

			if (resolved.begins_with("__obj:") && ctx.obj_literals.has(resolved)) {
				const ObjectLiteralInfo &oli = ctx.obj_literals[resolved];
				for (const Map<String, String>::Element *E = oli.props.front(); E; E = E->next()) {
					adder.add_simple(E->key(), ScriptCodeCompletionOption::KIND_MEMBER);
				}
				for (const Set<String>::Element *E = oli.methods.front(); E; E = E->next()) {
					adder.add_func(E->get(), 1);
				}
				r_force = true;
				return OK;
			}

			if (resolved.begins_with("__enum:")) {
				String ename = js_substr_from(resolved, 7);
				if (ctx.enums.has(ename)) {
					const Vector<String> &m = ctx.enums[ename].members;
					for (int i = 0; i < m.size(); i++) {
						adder.add_simple(m[i], ScriptCodeCompletionOption::KIND_CONSTANT);
					}
					r_force = true;
					return OK;
				}
			}

			if (resolved.begins_with("__import:")) {
				String iname = js_substr_from(resolved, 9);
				if (ctx.imports.has(iname)) {
					const ImportedInfo &imp = ctx.imports[iname];
					for (int i = 0; i < imp.members.size(); i++) {
						adder.add_simple(imp.members[i], ScriptCodeCompletionOption::KIND_MEMBER);
					}
					for (int i = 0; i < imp.methods.size(); i++) {
						adder.add_func(imp.methods[i], 1);
					}
					r_force = true;
					return OK;
				}
			}

			if (resolved.begins_with("__static_")) {
				_add_js_builtin_members(resolved, adder);
				r_force = true;
				return OK;
			}

			if (resolved.begins_with("JS")) {
				_add_js_builtin_members(resolved, adder);
				r_force = true;
				return OK;
			}

			if (ctx.interfaces.has(resolved)) {
				const ScriptInterfaceInfo &ii = ctx.interfaces[resolved];
				for (const Map<String, String>::Element *E = ii.props.front(); E; E = E->next()) {
					adder.add_simple(E->key(), ScriptCodeCompletionOption::KIND_MEMBER);
				}
				for (const Map<String, String>::Element *E = ii.methods.front(); E; E = E->next()) {
					adder.add_func(E->key(), 1);
				}
				r_force = true;
				return OK;
			}

			if (resolved.begins_with("__class_static:")) {
				String cname = js_substr_from(resolved, 15);
				Variant::Type vt = _find_variant_type(cname);
				if (vt != Variant::NIL) {
					_add_variant_static_members(vt, adder);
				} else {
					String gcls = _resolve_godot_class(cname);
					if (!gcls.empty()) {
						_add_class_static_members(gcls, adder);
						if (Engine::get_singleton()->has_singleton(cname)) {
							_add_class_instance_members(gcls, adder);
						}
					}
				}
				r_force = true;
				return OK;
			}

			Variant::Type vt = _find_variant_type(resolved);
			if (vt != Variant::NIL) {
				_add_variant_instance_members(vt, adder);
				r_force = true;
				return OK;
			}

			String gcls = _resolve_godot_class(resolved);
			if (!gcls.empty()) {
				_add_class_instance_members(gcls, adder);
				r_force = true;
				return OK;
			}

			r_force = true;
			return OK;
		}
	}

	// ------------------------------------------------------------------------
	// 4. General / identifier context
	// ------------------------------------------------------------------------
	// Local variables & parameters
	for (Map<String, String>::Element *E = ctx.vars.front(); E; E = E->next()) {
		adder.add_simple(E->key(), ScriptCodeCompletionOption::KIND_VARIABLE);
	}
	// Imports
	for (Map<String, ImportedInfo>::Element *E = ctx.imports.front(); E; E = E->next()) {
		adder.add_simple(E->key(), ScriptCodeCompletionOption::KIND_CLASS);
	}
	// TS interfaces & enums
	for (Map<String, ScriptInterfaceInfo>::Element *E = ctx.interfaces.front(); E; E = E->next()) {
		adder.add_simple(E->key(), ScriptCodeCompletionOption::KIND_CLASS);
	}
	for (Map<String, ScriptEnumInfo>::Element *E = ctx.enums.front(); E; E = E->next()) {
		adder.add_simple(E->key(), ScriptCodeCompletionOption::KIND_ENUM);
	}
	// JS globals & runtime helpers
	const char *js_globals[] = { "console", "Math", "JSON", "Object", "Array", "Number", "String", "Boolean", "Promise", "Map", "Set", "Date", "RegExp", "Reflect", "Error", "godot", "GodotObject", "GodotJSON", "setTimeout", "clearTimeout", "setInterval", "clearInterval", "queueMicrotask", "to_signal", "preload", "generate_dts", nullptr };
	for (int i = 0; js_globals[i]; i++) {
		adder.add_simple(js_globals[i], ScriptCodeCompletionOption::KIND_VARIABLE);
	}
	// Variant types
	const char *vnames[] = { "Vector2", "Rect2", "Vector3", "Transform2D", "Plane", "Quat", "AABB", "Basis", "Transform", "Color", "NodePath", "RID", "PoolByteArray", "PoolIntArray", "PoolRealArray", "PoolStringArray", "PoolVector2Array", "PoolVector3Array", "PoolColorArray", nullptr };
	for (int i = 0; vnames[i]; i++) {
		adder.add_simple(vnames[i], ScriptCodeCompletionOption::KIND_CLASS);
	}
	// Engine singletons
	List<Engine::Singleton> singletons;
	Engine::get_singleton()->get_singletons(&singletons);
	for (List<Engine::Singleton>::Element *E = singletons.front(); E; E = E->next()) {
		adder.add_simple(QuickJSBinder::get_global_alias(String(E->get().name)), ScriptCodeCompletionOption::KIND_VARIABLE);
	}
	// Built-in functions
	for (int i = 0; i < JSBuiltinFuncs::FUNC_MAX; i++) {
		JSBuiltinFuncs::Function fn = (JSBuiltinFuncs::Function)i;
		const char *fn_name = JSBuiltinFuncs::get_func_name(fn);
		if (fn_name && fn_name[0] && !QuickJSBinder::is_reserved_js_global(fn_name)) {
			adder.add_func(fn_name, JSBuiltinFuncs::get_info(fn).arguments.size());
		}
	}
	// ClassDB classes
	List<StringName> classes;
	ClassDB::get_class_list(&classes);
	for (List<StringName>::Element *E = classes.front(); E; E = E->next()) {
		if (ClassDB::get_api_type(E->get()) == ClassDB::API_NONE) {
			continue;
		}
		String cn = String(E->get());
		String exposed = cn.begins_with("_") ? js_substr_from(cn, 1) : cn;
		adder.add_simple(QuickJSBinder::get_global_alias(exposed), ScriptCodeCompletionOption::KIND_CLASS);
	}
	// Common GlobalConstants
	int gc_count = GlobalConstants::get_global_constant_count();
	for (int i = 0; i < gc_count; i++) {
		adder.add_simple(GlobalConstants::get_global_constant_name(i), ScriptCodeCompletionOption::KIND_CONSTANT);
	}

	return OK;
}

Error JSCodeCompletion::lookup(
		const String &p_code,
		const String &p_symbol,
		const String &p_path,
		Object *p_owner,
		ScriptLanguage::LookupResult &r_result) {

	// 1. Godot class / _core class / Variant type -> open official docs
	String gcls = _resolve_godot_class(p_symbol);
	if (!gcls.empty()) {
		r_result.type = ScriptLanguage::LookupResult::RESULT_CLASS;
		r_result.class_name = js_trim_prefix(gcls, "_");
		return OK;
	}
	if (_find_variant_type(p_symbol) != Variant::NIL) {
		r_result.type = ScriptLanguage::LookupResult::RESULT_CLASS;
		r_result.class_name = p_symbol;
		return OK;
	}

	// 2. Method defined in the current script -> jump to its line!
	ScriptContext ctx;
	ctx.path = p_path;
	ctx.owner = p_owner;
	ctx.parse_source(p_code.replace(String::chr(0xFFFF), ""));
	if (ctx.methods.has(p_symbol)) {
		r_result.type = ScriptLanguage::LookupResult::RESULT_SCRIPT_LOCATION;
		r_result.location = ctx.methods[p_symbol].line;
		return OK;
	}

	// 3. Method / property / constant on script's base Godot class
	String bcls = _resolve_godot_class(ctx.base_class);
	if (!bcls.empty()) {
		if (ClassDB::has_method(bcls, p_symbol)) {
			r_result.type = ScriptLanguage::LookupResult::RESULT_CLASS_METHOD;
			r_result.class_name = js_trim_prefix(bcls, "_");
			r_result.class_member = p_symbol;
			return OK;
		}
		if (ClassDB::has_property(bcls, p_symbol)) {
			r_result.type = ScriptLanguage::LookupResult::RESULT_CLASS_PROPERTY;
			r_result.class_name = js_trim_prefix(bcls, "_");
			r_result.class_member = p_symbol;
			return OK;
		}
		bool ok = false;
		ClassDB::get_integer_constant(bcls, p_symbol, &ok);
		if (ok) {
			r_result.type = ScriptLanguage::LookupResult::RESULT_CLASS_CONSTANT;
			r_result.class_name = js_trim_prefix(bcls, "_");
			r_result.class_member = p_symbol;
			return OK;
		}
	}

	return ERR_CANT_RESOLVE;
}
