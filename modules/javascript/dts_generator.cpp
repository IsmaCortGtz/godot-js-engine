/**************************************************************************/
/*  dts_generator.cpp                                                     */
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

#include "dts_generator.h"

#include "core/class_db.h"
#include "core/engine.h"
#include "core/global_constants.h"
#include "core/os/file_access.h"
#include "core/set.h"
#include "core/string_builder.h"
#include "core/variant.h"
#include "js_builtin_funcs.h"
#include "js_compat.h"
#include "quickjs_binder.h"

static String _ts_safe_ident(const String &p_name) {
	static const char *kw[] = {
		"default", "class", "function", "var", "let", "const", "return", "in",
		"with", "delete", "typeof", "void", "new", "switch", "case", "break",
		"continue", "for", "while", "do", "if", "else", "try", "catch",
		"finally", "throw", "import", "export", "extends", "super", "this",
		"enum", "interface", "implements", "package", "private", "protected",
		"public", "static", "yield", "await", "debugger", "null", "true", "false",
		nullptr
	};
	for (int i = 0; kw[i]; i++) {
		if (p_name == kw[i]) {
			return "_" + p_name;
		}
	}
	return p_name;
}

static String _variant_type_to_ts(const PropertyInfo &p_info, bool p_for_return = false) {
	switch (p_info.type) {
		case Variant::NIL:
			return p_for_return ? "void" : "any";
		case Variant::BOOL:
			return "boolean";
		case Variant::INT:
		case Variant::REAL:
			return "number";
		case Variant::STRING:
			return "string";
		case Variant::VECTOR2:
			return "Vector2";
		case Variant::RECT2:
			return "Rect2";
		case Variant::VECTOR3:
			return "Vector3";
		case Variant::TRANSFORM2D:
			return "Transform2D";
		case Variant::PLANE:
			return "Plane";
		case Variant::QUAT:
			return "Quat";
		case Variant::AABB:
			return "AABB";
		case Variant::BASIS:
			return "Basis";
		case Variant::TRANSFORM:
			return "Transform";
		case Variant::COLOR:
			return "Color";
		case Variant::NODE_PATH:
			return p_for_return ? "NodePath" : "NodePath | string";
		case Variant::_RID:
			return "RID";
		case Variant::OBJECT: {
			if (p_info.class_name != StringName() && ClassDB::class_exists(p_info.class_name)) {
				return QuickJSBinder::get_global_alias(String(p_info.class_name));
			}
			return "GodotObject";
		}
		case Variant::DICTIONARY:
			return "Record<string, any>";
		case Variant::ARRAY:
			return "any[]";
		case Variant::POOL_BYTE_ARRAY:
			return "Uint8Array";
		case Variant::POOL_INT_ARRAY:
			return "Int32Array";
		case Variant::POOL_REAL_ARRAY:
			return "Float32Array";
		case Variant::POOL_STRING_ARRAY:
			return "string[]";
		case Variant::POOL_VECTOR2_ARRAY:
			return "Vector2[]";
		case Variant::POOL_VECTOR3_ARRAY:
			return "Vector3[]";
		case Variant::POOL_COLOR_ARRAY:
			return "Color[]";
		default:
			return "any";
	}
}

static void _sort_classes_topo(const StringName &p_cls, Set<StringName> &r_visited, Vector<StringName> &r_sorted) {
	if (r_visited.has(p_cls)) {
		return;
	}
	r_visited.insert(p_cls);
	StringName parent = ClassDB::get_parent_class_nocheck(p_cls);
	if (parent != StringName() && ClassDB::class_exists(parent)) {
		_sort_classes_topo(parent, r_visited, r_sorted);
	}
	r_sorted.push_back(p_cls);
}

static void _emit_method_signature(StringBuilder &sb, const MethodInfo &mi, bool is_static = false, bool force_any_return = false) {
	if (is_static) {
		sb.append("static ");
	}
	sb.append(mi.name);
	sb.append("(");
	int first_def = mi.arguments.size() - mi.default_arguments.size();
	for (int a = 0; a < mi.arguments.size(); a++) {
		if (a > 0) {
			sb.append(", ");
		}
		String aname = mi.arguments[a].name.empty() ? ("arg" + itos(a)) : _ts_safe_ident(mi.arguments[a].name);
		sb.append(aname);
		if (a >= first_def) {
			sb.append("?");
		}
		sb.append(": ");
		sb.append(_variant_type_to_ts(mi.arguments[a], false));
	}
	if (mi.flags & METHOD_FLAG_VARARG) {
		if (mi.arguments.size() > 0) {
			sb.append(", ");
		}
		sb.append("...args: any[]");
	}
	sb.append("): ");
	if (force_any_return || (mi.return_val.type == Variant::NIL && (mi.return_val.usage & PROPERTY_USAGE_NIL_IS_VARIANT))) {
		sb.append("any");
	} else {
		sb.append(_variant_type_to_ts(mi.return_val, true));
	}
	sb.append(";\n");
}

Error DTSGenerator::generate(const String &p_output_path) {
	StringBuilder sb;
	sb.append("// Auto-generated Godot 3.x QuickJS TypeScript definitions\n");
	sb.append("// Regenerate from Godot Editor: Project -> Tools -> Generate TypeScript Definitions (godot.d.ts)\n\n");

	// Decorators & runtime helpers
	sb.append("declare function tool(target: any): any;\n");
	sb.append("declare function class_name(name: string): (target: any) => any;\n");
	sb.append("declare function icon(path: string): (target: any) => any;\n");
	sb.append("declare function export_(target: any, key?: string): void;\n");
	sb.append("declare const _export: ((target: any, key?: string) => any) & ((typeOrDesc: number | Record<string, any>) => (target: any, key: string) => any);\n");
	sb.append("declare function onready(path?: string): (target: any, key: string) => any;\n");
	sb.append("declare function signal(...args: string[]): (target: any, key: string) => any;\n");
	sb.append("declare function rpc(mode?: number): (target: any, key: string, desc?: any) => any;\n");
	sb.append("declare function rset(mode?: number): (target: any, key: string) => any;\n\n");

	// Standard timers & console
	sb.append("declare function setTimeout(callback: (...args: any[]) => void, ms?: number): number;\n");
	sb.append("declare function clearTimeout(id: number): void;\n");
	sb.append("declare function setInterval(callback: (...args: any[]) => void, ms?: number): number;\n");
	sb.append("declare function clearInterval(id: number): void;\n");
	sb.append("declare function queueMicrotask(callback: () => void): void;\n");
	sb.append("declare const console: {\n");
	sb.append("    log(...args: any[]): void;\n");
	sb.append("    info(...args: any[]): void;\n");
	sb.append("    debug(...args: any[]): void;\n");
	sb.append("    warn(...args: any[]): void;\n");
	sb.append("    error(...args: any[]): void;\n");
	sb.append("};\n\n");

	// Special async/preload/dts helpers
	sb.append("declare function to_signal(object: GodotObject, signal_name: string): Promise<any>;\n");
	sb.append("declare function preload(path: string): any;\n");
	sb.append("declare function generate_dts(path?: string): number;\n\n");

	// Math & RPC constants
	sb.append("declare const PI: number;\n");
	sb.append("declare const TAU: number;\n");
	sb.append("declare const INF: number;\n");
	sb.append("declare const NAN: number;\n");
	sb.append("declare const RPC_MODE_DISABLED: number;\n");
	sb.append("declare const RPC_MODE_REMOTE: number;\n");
	sb.append("declare const RPC_MODE_MASTER: number;\n");
	sb.append("declare const RPC_MODE_PUPPET: number;\n");
	sb.append("declare const RPC_MODE_SLAVE: number;\n");
	sb.append("declare const RPC_MODE_REMOTESYNC: number;\n");
	sb.append("declare const RPC_MODE_SYNC: number;\n");
	sb.append("declare const RPC_MODE_MASTERSYNC: number;\n");
	sb.append("declare const RPC_MODE_PUPPETSYNC: number;\n\n");

	// GlobalConstants
	int gc_count = GlobalConstants::get_global_constant_count();
	for (int i = 0; i < gc_count; i++) {
		String name = GlobalConstants::get_global_constant_name(i);
		if (!QuickJSBinder::is_reserved_js_global(name)) {
			sb.append("declare const ");
			sb.append(name);
			sb.append(": number;\n");
		}
	}
	sb.append("\n");

	// Built-in GDScript global functions
	for (int i = 0; i < JSBuiltinFuncs::FUNC_MAX; i++) {
		JSBuiltinFuncs::Function fn = (JSBuiltinFuncs::Function)i;
		MethodInfo mi = JSBuiltinFuncs::get_info(fn);
		if (mi.name == StringName() || QuickJSBinder::is_reserved_js_global(String(mi.name))) {
			continue;
		}
		sb.append("declare function ");
		_emit_method_signature(sb, mi, false, false);
	}
	sb.append("\n");

	// Variant value types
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
		Variant::Type vt = vtypes[i];
		String tname = Variant::get_type_name(vt);
		sb.append("declare class ");
		sb.append(tname);
		sb.append(" {\n");
		sb.append("    constructor(...args: any[]);\n");

		Variant::CallError ce;
		Variant def_val = Variant::construct(vt, nullptr, 0, ce);

		List<PropertyInfo> props;
		def_val.get_property_list(&props);
		for (List<PropertyInfo>::Element *E = props.front(); E; E = E->next()) {
			sb.append("    ");
			sb.append(E->get().name);
			sb.append(": ");
			sb.append(_variant_type_to_ts(E->get(), false));
			sb.append(";\n");
		}

		List<MethodInfo> methods;
		def_val.get_method_list(&methods);
		for (List<MethodInfo>::Element *E = methods.front(); E; E = E->next()) {
			sb.append("    ");
			_emit_method_signature(sb, E->get(), false, false);
		}

		// Operator helpers
		sb.append("    add(other: ");
		sb.append(tname);
		sb.append(" | number): ");
		sb.append(tname);
		sb.append(";\n    sub(other: ");
		sb.append(tname);
		sb.append(" | number): ");
		sb.append(tname);
		sb.append(";\n    mul(other: ");
		sb.append(tname);
		sb.append(" | number): ");
		sb.append(tname);
		sb.append(";\n    div(other: ");
		sb.append(tname);
		sb.append(" | number): ");
		sb.append(tname);
		sb.append(";\n    neg(): ");
		sb.append(tname);
		sb.append(";\n    eq(other: ");
		sb.append(tname);
		sb.append("): boolean;\n    clone(): ");
		sb.append(tname);
		sb.append(";\n    toString(): string;\n");

		List<Pair<StringName, Variant>> consts;
		js_get_variant_constants(vt, &consts);
		for (List<Pair<StringName, Variant>>::Element *E = consts.front(); E; E = E->next()) {
			sb.append("    static readonly ");
			sb.append(E->get().first);
			sb.append(": ");
			sb.append(tname);
			sb.append(";\n");
		}

		sb.append("}\n\n");
	}

	// Pool*Array helpers
	sb.append("declare function PoolByteArray(sizeOrArray?: number | ArrayLike<number>): Uint8Array;\n");
	sb.append("declare function PoolIntArray(sizeOrArray?: number | ArrayLike<number>): Int32Array;\n");
	sb.append("declare function PoolRealArray(sizeOrArray?: number | ArrayLike<number>): Float32Array;\n");
	sb.append("declare function PoolStringArray(arr?: string[]): string[];\n");
	sb.append("declare function PoolVector2Array(arr?: Vector2[]): Vector2[];\n");
	sb.append("declare function PoolVector3Array(arr?: Vector3[]): Vector3[];\n");
	sb.append("declare function PoolColorArray(arr?: Color[]): Color[];\n\n");

	// All ClassDB classes (topologically sorted)
	List<StringName> raw_classes;
	ClassDB::get_class_list(&raw_classes);
	Set<StringName> visited;
	Vector<StringName> sorted;
	for (List<StringName>::Element *E = raw_classes.front(); E; E = E->next()) {
		_sort_classes_topo(E->get(), visited, sorted);
	}

	// Collect singleton names so we avoid duplicate class/const names for singleton-backed _* classes
	List<Engine::Singleton> singletons;
	Engine::get_singleton()->get_singletons(&singletons);
	Set<String> singleton_exposed_names;
	for (List<Engine::Singleton>::Element *E = singletons.front(); E; E = E->next()) {
		if (E->get().ptr) {
			singleton_exposed_names.insert(String(E->get().name));
		}
	}

	for (int i = 0; i < sorted.size(); i++) {
		StringName cls = sorted[i];
		String cls_str = cls;
		if (ClassDB::get_api_type(cls) == ClassDB::API_NONE) {
			continue;
		}

		String exposed_str = cls_str.begins_with("_") ? js_substr_from(cls_str, 1) : cls_str;
		String alias = singleton_exposed_names.has(exposed_str) ? cls_str : QuickJSBinder::get_global_alias(exposed_str);
		StringName parent = ClassDB::get_parent_class_nocheck(cls);
		String parent_str = String(parent);
		String parent_exposed = parent_str.begins_with("_") ? js_substr_from(parent_str, 1) : parent_str;
		String parent_alias = (parent != StringName() && ClassDB::class_exists(parent))
				? (singleton_exposed_names.has(parent_exposed) ? parent_str : QuickJSBinder::get_global_alias(parent_exposed))
				: "";

		sb.append("declare class ");
		sb.append(alias);
		if (!parent_alias.empty()) {
			sb.append(" extends ");
			sb.append(parent_alias);
		}
		sb.append(" {\n");
		sb.append("    static new(): ");
		sb.append(alias);
		sb.append(";\n");

		if (cls == "Object") {
			sb.append("    free(): void;\n");
			sb.append("    once(signal_name: string): Promise<any>;\n");
			sb.append("    toString(): string;\n");
		} else if (cls == "Node") {
			sb.append("    $<T extends Node = Node>(path: string | NodePath): T;\n");
			sb.append("    get_node<T extends Node = Node>(path: string | NodePath): T;\n");
		}

		List<MethodInfo> methods;
		ClassDB::get_method_list(cls, &methods, true);
		Set<StringName> seen_methods;
		for (List<MethodInfo>::Element *E = methods.front(); E; E = E->next()) {
			StringName mname = E->get().name;
			if (seen_methods.has(mname)) {
				continue;
			}
			if (cls == "Node" && mname == "get_node") {
				seen_methods.insert(mname);
				continue;
			}
			seen_methods.insert(mname);
			sb.append("    ");
			_emit_method_signature(sb, E->get(), false, false);
		}

		List<PropertyInfo> props;
		ClassDB::get_property_list(cls, &props, true);
		for (List<PropertyInfo>::Element *E = props.front(); E; E = E->next()) {
			const PropertyInfo &pi = E->get();
			if (pi.usage & (PROPERTY_USAGE_GROUP | PROPERTY_USAGE_CATEGORY)) {
				continue;
			}
			String pname = pi.name;
			if (seen_methods.has(pname) || pname.find("/") != -1) {
				continue;
			}
			sb.append("    ");
			sb.append(_ts_safe_ident(pname));
			sb.append(": ");
			sb.append(_variant_type_to_ts(pi, false));
			sb.append(";\n");
		}

		List<String> consts;
		ClassDB::get_integer_constant_list(cls, &consts, true);
		for (List<String>::Element *E = consts.front(); E; E = E->next()) {
			sb.append("    static readonly ");
			sb.append(E->get());
			sb.append(": number;\n");
		}

		List<StringName> enums;
		ClassDB::get_enum_list(cls, &enums, true);
		for (List<StringName>::Element *E = enums.front(); E; E = E->next()) {
			sb.append("    static readonly ");
			sb.append(E->get());
			sb.append(": { ");
			List<StringName> econsts;
			ClassDB::get_enum_constants(cls, E->get(), &econsts, true);
			bool first = true;
			for (List<StringName>::Element *EC = econsts.front(); EC; EC = EC->next()) {
				if (!first) {
					sb.append("; ");
				}
				first = false;
				sb.append("readonly ");
				sb.append(EC->get());
				sb.append(": number");
			}
			sb.append(" };\n");
		}

		sb.append("}\n\n");
	}

	// Engine Singletons
	for (List<Engine::Singleton>::Element *E = singletons.front(); E; E = E->next()) {
		const Engine::Singleton &s = E->get();
		if (!s.ptr) {
			continue;
		}
		String sname = s.name;
		String alias = QuickJSBinder::get_global_alias(sname);
		String scls = s.ptr->get_class_name();
		String scls_exposed = scls.begins_with("_") ? js_substr_from(scls, 1) : scls;
		String cls_alias = singleton_exposed_names.has(scls_exposed) ? scls : QuickJSBinder::get_global_alias(scls_exposed);
		sb.append("declare const ");
		sb.append(alias);
		sb.append(": ");
		sb.append(cls_alias);
		sb.append(" & typeof ");
		sb.append(cls_alias);
		sb.append(";\n");
	}

	// `godot` module declaration
	sb.append("\ndeclare module \"godot\" {\n");
	sb.append("    export const Object: typeof GodotObject;\n");
	sb.append("    export const JSON: typeof GodotJSON;\n");
	sb.append("    const godot: Record<string, any>;\n");
	sb.append("    export default godot;\n");
	sb.append("}\n");

	Error err = OK;
	FileAccess *fa = FileAccess::open(p_output_path, FileAccess::WRITE, &err);
	ERR_FAIL_COND_V(err != OK || !fa, err);
	CharString utf8 = sb.as_string().utf8();
	fa->store_buffer((const uint8_t *)utf8.get_data(), utf8.length());
	fa->close();
	memdelete(fa);
	return OK;
}

Error DTSGenerator::generate_tsconfig(const String &p_dir) {
	String path = p_dir.plus_file("tsconfig.json");
	String json =
			"{\n"
			"  \"compilerOptions\": {\n"
			"    \"target\": \"ES2020\",\n"
			"    \"module\": \"ES2020\",\n"
			"    \"moduleResolution\": \"bundler\",\n"
			"    \"strict\": false,\n"
			"    \"noEmit\": true,\n"
			"    \"skipLibCheck\": true,\n"
			"    \"experimentalDecorators\": true,\n"
			"    \"allowJs\": true,\n"
			"    \"checkJs\": false\n"
			"  },\n"
			"  \"include\": [\"**/*.ts\", \"**/*.js\", \"godot.d.ts\"]\n"
			"}\n";
	Error err = OK;
	FileAccess *fa = FileAccess::open(path, FileAccess::WRITE, &err);
	ERR_FAIL_COND_V(err != OK || !fa, err);
	CharString utf8 = json.utf8();
	fa->store_buffer((const uint8_t *)utf8.get_data(), utf8.length());
	fa->close();
	memdelete(fa);
	return OK;
}

Error DTSGenerator::generate_jsconfig(const String &p_dir) {
	String path = p_dir.plus_file("jsconfig.json");
	String json =
			"{\n"
			"  \"compilerOptions\": {\n"
			"    \"target\": \"ES2020\",\n"
			"    \"module\": \"ES2020\",\n"
			"    \"checkJs\": false,\n"
			"    \"allowJs\": true,\n"
			"    \"skipLibCheck\": true\n"
			"  },\n"
			"  \"include\": [\"**/*.js\", \"**/*.mjs\", \"godot.d.ts\"]\n"
			"}\n";
	Error err = OK;
	FileAccess *fa = FileAccess::open(path, FileAccess::WRITE, &err);
	ERR_FAIL_COND_V(err != OK || !fa, err);
	CharString utf8 = json.utf8();
	fa->store_buffer((const uint8_t *)utf8.get_data(), utf8.length());
	fa->close();
	memdelete(fa);
	return OK;
}
