/**************************************************************************/
/*  js_script_language.cpp                                                */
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

#include "js_script_language.h"

#include "core/class_db.h"
#include "core/engine.h"
#include "core/global_constants.h"
#include "core/io/resource_loader.h"
#include "core/os/file_access.h"
#include "js_builtin_funcs.h"
#include "js_code_completion.h"
#include "js_script.h"

JSScriptLanguage *JSScriptLanguage::singleton = nullptr;
TSScriptLanguage *TSScriptLanguage::ts_singleton = nullptr;

JSScriptLanguage::JSScriptLanguage() {
	singleton = this;
}

JSScriptLanguage::~JSScriptLanguage() {
	if (binder) {
		memdelete(binder);
		binder = nullptr;
	}
	if (singleton == this) {
		singleton = nullptr;
	}
}

void JSScriptLanguage::init() {
	// Find our language index in ScriptServer
	int idx = -1;
	for (int i = 0; i < ScriptServer::get_language_count(); i++) {
		if (ScriptServer::get_language(i) == this) {
			idx = i;
			break;
		}
	}

	binder = memnew(QuickJSBinder);
	binder->set_language_index(idx);
	binder->initialize();
}

void JSScriptLanguage::finish() {
	if (binder) {
		binder->uninitialize();
		memdelete(binder);
		binder = nullptr;
	}
}

void JSScriptLanguage::frame() {
	if (binder) {
		binder->frame();
	}
}

Error JSScriptLanguage::execute_file(const String &p_path) {
	Ref<Script> scr = ResourceLoader::load(p_path);
	if (scr.is_null() || !scr->is_valid()) {
		return ERR_CANT_OPEN;
	}
	return OK;
}

void JSScriptLanguage::get_reserved_words(List<String> *p_words) const {
	static const char *words[] = {
		"await", "break", "case", "catch", "class", "const", "continue",
		"debugger", "default", "delete", "do", "else", "export", "extends",
		"false", "finally", "for", "function", "if", "import", "in",
		"instanceof", "let", "new", "null", "return", "static", "super",
		"switch", "this", "throw", "true", "try", "typeof", "undefined",
		"var", "void", "while", "with", "yield", "async", "of", "from", "as",
		nullptr
	};
	for (int i = 0; words[i]; i++) {
		p_words->push_back(words[i]);
	}
}

bool JSScriptLanguage::is_control_flow_keyword(String p_string) const {
	return p_string == "if" || p_string == "else" || p_string == "for" ||
			p_string == "while" || p_string == "do" || p_string == "switch" ||
			p_string == "case" || p_string == "break" || p_string == "continue" ||
			p_string == "return" || p_string == "try" || p_string == "catch" ||
			p_string == "finally" || p_string == "throw";
}

void JSScriptLanguage::get_comment_delimiters(List<String> *p_delimiters) const {
	p_delimiters->push_back("//");
	p_delimiters->push_back("/* */");
}

void JSScriptLanguage::get_string_delimiters(List<String> *p_delimiters) const {
	p_delimiters->push_back("\" \"");
	p_delimiters->push_back("' '");
	p_delimiters->push_back("` `");
}

Ref<Script> JSScriptLanguage::get_template(const String &p_class_name, const String &p_base_class_name) const {
	String cname = p_class_name.empty() ? "MyScript" : p_class_name;
	String base = p_base_class_name.empty() ? "Node" : p_base_class_name;
	String src =
			"export default class " + cname + " extends " + base + " {\n"
			"\t// Propiedades exportadas al Inspector:\n"
			"\t// static exports = {\n"
			"\t//     speed: 200,\n"
			"\t// };\n"
			"\n"
			"\t// Señales personalizadas:\n"
			"\t// static signals = {\n"
			"\t//     score_changed: [\"value\"],\n"
			"\t// };\n"
			"\n"
			"\t// Referencias @onready:\n"
			"\t// static onready = {\n"
			"\t//     sprite: \"Sprite\",\n"
			"\t// };\n"
			"\n"
			"\t_ready() {\n"
			"\t\t// Se ejecuta cuando el nodo entra al árbol de escena.\n"
			"\t}\n"
			"\n"
			"\t// _process(delta) {\n"
			"\t// }\n"
			"}\n";

	Ref<JSScript> scr;
	scr.instance();
	scr->set_source_code(src);
	return scr;
}

void JSScriptLanguage::make_template(const String &p_class_name, const String &p_base_class_name, Ref<Script> &p_script) {
	Ref<Script> tmpl = get_template(p_class_name, p_base_class_name);
	if (p_script.is_valid() && tmpl.is_valid()) {
		p_script->set_source_code(tmpl->get_source_code());
	}
}

#if JS_HAS_VALIDATE_WARNINGS
bool JSScriptLanguage::validate(const String &p_script, int &r_line_error, int &r_col_error, String &r_test_error, const String &p_path, List<String> *r_functions, List<Warning> *r_warnings, Set<int> *r_safe_lines) const {
#else
bool JSScriptLanguage::validate(const String &p_script, int &r_line_error, int &r_col_error, String &r_test_error, const String &p_path, List<String> *r_functions) const {
#endif
	QuickJSBinder *b = QuickJSBinder::get_singleton();
	if (!b || !b->is_initialized()) {
		return true;
	}
	return b->validate_code(p_script, p_path.empty() ? "script.js" : p_path, false, r_line_error, r_col_error, r_test_error);
}

Script *JSScriptLanguage::create_script() const {
	return memnew(JSScript);
}

int JSScriptLanguage::find_function(const String &p_function, const String &p_code) const {
	Vector<String> lines = p_code.split("\n");
	String target = p_function + "(";
	for (int i = 0; i < lines.size(); i++) {
		String l = lines[i].strip_edges();
		if (l.begins_with(target) || l.begins_with("async " + target) || l.begins_with("function " + target)) {
			return i + 1;
		}
	}
	return -1;
}

String JSScriptLanguage::make_function(const String &p_class, const String &p_name, const PoolStringArray &p_args) const {
	String s = "\t" + p_name + "(";
	for (int i = 0; i < p_args.size(); i++) {
		if (i > 0) {
			s += ", ";
		}
		String a = p_args[i];
		int colon = a.find(":");
		if (colon != -1) {
			a = a.substr(0, colon);
		}
		s += a;
	}
	s += ") {\n\t\t// Replace with function body.\n\t}\n";
	return s;
}

#if JS_HAS_COMPLETION_OPTION
Error JSScriptLanguage::complete_code(const String &p_code, const String &p_path, Object *p_owner, List<ScriptCodeCompletionOption> *r_options, bool &r_force, String &r_call_hint) {
#else
Error JSScriptLanguage::complete_code(const String &p_code, const String &p_path, Object *p_owner, List<String> *r_options, bool &r_force, String &r_call_hint) {
#endif
	return JSCodeCompletion::complete(p_code, p_path, p_owner, false, r_options, r_force, r_call_hint);
}

Error JSScriptLanguage::lookup_code(const String &p_code, const String &p_symbol, const String &p_path, Object *p_owner, LookupResult &r_result) {
	return JSCodeCompletion::lookup(p_code, p_symbol, p_path, p_owner, r_result);
}

void JSScriptLanguage::auto_indent_code(String &p_code, int p_from_line, int p_to_line) const {
	// Basic brace-based auto-indent
	Vector<String> lines = p_code.split("\n");
	int indent = 0;
	for (int i = 0; i < lines.size(); i++) {
		String trimmed = lines[i].strip_edges();
		if (trimmed.begins_with("}") || trimmed.begins_with("]") || trimmed.begins_with(")")) {
			if (indent > 0) {
				indent--;
			}
		}
		if (i >= p_from_line && i <= p_to_line) {
			String tabs;
			for (int t = 0; t < indent; t++) {
				tabs += "\t";
			}
			lines.write[i] = tabs + trimmed;
		}
		for (int c = 0; c < trimmed.length(); c++) {
			if (trimmed[c] == '{') {
				indent++;
			} else if (trimmed[c] == '}' && c > 0) {
				if (indent > 0) {
					indent--;
				}
			}
		}
	}
	p_code = String("\n").join(lines);
}

void JSScriptLanguage::add_global_constant(const StringName &p_variable, const Variant &p_value) {
	if (binder) {
		binder->add_global_constant(p_variable, p_value);
	}
}

void JSScriptLanguage::reload_all_scripts() {
	if (!binder) {
		return;
	}
	for (SelfList<JSScript> *E = binder->scripts.first(); E; E = E->next()) {
		E->self()->reload(true);
	}
}

void JSScriptLanguage::reload_tool_script(const Ref<Script> &p_script, bool p_soft_reload) {
	Ref<JSScript> scr = p_script;
	if (scr.is_valid()) {
		scr->reload(p_soft_reload);
	}
}

void JSScriptLanguage::get_recognized_extensions(List<String> *p_extensions) const {
	p_extensions->push_back("js");
	p_extensions->push_back("mjs");
	p_extensions->push_back("jsc");
}

void JSScriptLanguage::get_public_functions(List<MethodInfo> *p_functions) const {
	for (int i = 0; i < JSBuiltinFuncs::FUNC_MAX; i++) {
		p_functions->push_back(JSBuiltinFuncs::get_info((JSBuiltinFuncs::Function)i));
	}
}

void JSScriptLanguage::get_public_constants(List<Pair<String, Variant>> *p_constants) const {
	p_constants->push_back(Pair<String, Variant>("PI", Math_PI));
	p_constants->push_back(Pair<String, Variant>("TAU", Math_TAU));
	p_constants->push_back(Pair<String, Variant>("INF", Math_INF));
	p_constants->push_back(Pair<String, Variant>("NAN", Math_NAN));
}

#if !JS_HAS_OBJECT_SET_INSTANCE_BINDING
void *JSScriptLanguage::alloc_instance_binding_data(Object *p_object) {
	return p_object ? reinterpret_cast<void *>(static_cast<uintptr_t>(p_object->get_instance_id())) : nullptr;
}
#endif

void JSScriptLanguage::free_instance_binding_data(void *p_data) {
	if (binder) {
		binder->free_instance_binding(p_data);
	}
}

void JSScriptLanguage::refcount_incremented_instance_binding(Object *p_object) {
	if (binder) {
		binder->refcount_incremented_binding(p_object);
	}
}

bool JSScriptLanguage::refcount_decremented_instance_binding(Object *p_object) {
	if (binder) {
		return binder->refcount_decremented_binding(p_object);
	}
	return true;
}

bool JSScriptLanguage::handles_global_class_type(const String &p_type) const {
	return p_type == "JSScript";
}

String JSScriptLanguage::get_global_class_name(const String &p_path, String *r_base_type, String *r_icon_path) const {
	if (p_path.ends_with(".d.ts") || p_path.ends_with(".jsc")) {
		return "";
	}
	Error err = OK;
	FileAccess *fa = FileAccess::open(p_path, FileAccess::READ, &err);
	if (err != OK || !fa) {
		return "";
	}

	String found_class;
	String found_base;
	String found_icon;

	while (!fa->eof_reached()) {
		String line = fa->get_line().strip_edges();
		if (line.find("@class_name(") != -1) {
			int q1 = line.find("\"");
			if (q1 == -1) {
				q1 = line.find("'");
			}
			if (q1 != -1) {
				int q2 = line.find(String::chr(line[q1]), q1 + 1);
				if (q2 != -1) {
					found_class = line.substr(q1 + 1, q2 - q1 - 1);
				}
			}
		} else if (line.find("static class_name") != -1 && line.find("=") != -1) {
			int eq = line.find("=");
			int q1 = line.find("\"", eq);
			if (q1 == -1) {
				q1 = line.find("'", eq);
			}
			if (q1 != -1) {
				int q2 = line.find(String::chr(line[q1]), q1 + 1);
				if (q2 != -1) {
					found_class = line.substr(q1 + 1, q2 - q1 - 1);
				}
			}
		} else if (line.find("@icon(") != -1) {
			int q1 = line.find("\"");
			if (q1 == -1) {
				q1 = line.find("'");
			}
			if (q1 != -1) {
				int q2 = line.find(String::chr(line[q1]), q1 + 1);
				if (q2 != -1) {
					found_icon = line.substr(q1 + 1, q2 - q1 - 1);
				}
			}
		} else if (line.find("class ") != -1 && line.find(" extends ") != -1) {
			int ext = line.find(" extends ") + 9;
			int end = ext;
			while (end < line.length() && ((line[end] >= 'a' && line[end] <= 'z') || (line[end] >= 'A' && line[end] <= 'Z') || (line[end] >= '0' && line[end] <= '9') || line[end] == '_')) {
				end++;
			}
			found_base = line.substr(ext, end - ext);
		}
	}
	memdelete(fa);

	if (r_base_type && !found_base.empty()) {
		*r_base_type = found_base;
	}
	if (r_icon_path && !found_icon.empty()) {
		*r_icon_path = found_icon;
	}
	return found_class;
}

// ============================================================================
// TSScriptLanguage
// ============================================================================

TSScriptLanguage::TSScriptLanguage() {
	ts_singleton = this;
}

TSScriptLanguage::~TSScriptLanguage() {
	if (ts_singleton == this) {
		ts_singleton = nullptr;
	}
}

void TSScriptLanguage::get_reserved_words(List<String> *p_words) const {
	JSScriptLanguage::get_reserved_words(p_words);
	static const char *ts_words[] = {
		"interface", "type", "enum", "declare", "namespace", "module",
		"implements", "public", "private", "protected", "readonly",
		"abstract", "override", "satisfies", "keyof", "infer", "never",
		"unknown", "any", "boolean", "number", "string", "symbol", "bigint", "object",
		nullptr
	};
	for (int i = 0; ts_words[i]; i++) {
		p_words->push_back(ts_words[i]);
	}
}

Ref<Script> TSScriptLanguage::get_template(const String &p_class_name, const String &p_base_class_name) const {
	String cname = p_class_name.empty() ? "MyScript" : p_class_name;
	String base = p_base_class_name.empty() ? "Node" : p_base_class_name;
	String src =
			"export default class " + cname + " extends " + base + " {\n"
			"\t// Propiedades exportadas al Inspector:\n"
			"\t// @export\n"
			"\t// speed: number = 200;\n"
			"\n"
			"\t// Señales personalizadas:\n"
			"\t// @signal(\"value\")\n"
			"\t// score_changed;\n"
			"\n"
			"\t// Referencias @onready:\n"
			"\t// @onready(\"Sprite\")\n"
			"\t// sprite!: Sprite;\n"
			"\n"
			"\t_ready(): void {\n"
			"\t\t// Se ejecuta cuando el nodo entra al árbol de escena.\n"
			"\t}\n"
			"\n"
			"\t// _process(delta: number): void {\n"
			"\t// }\n"
			"}\n";

	Ref<TSScript> scr;
	scr.instance();
	scr->set_source_code(src);
	return scr;
}

#if JS_HAS_VALIDATE_WARNINGS
bool TSScriptLanguage::validate(const String &p_script, int &r_line_error, int &r_col_error, String &r_test_error, const String &p_path, List<String> *r_functions, List<Warning> *r_warnings, Set<int> *r_safe_lines) const {
#else
bool TSScriptLanguage::validate(const String &p_script, int &r_line_error, int &r_col_error, String &r_test_error, const String &p_path, List<String> *r_functions) const {
#endif
	QuickJSBinder *b = QuickJSBinder::get_singleton();
	if (!b || !b->is_initialized()) {
		return true;
	}
	return b->validate_code(p_script, p_path.empty() ? "script.ts" : p_path, true, r_line_error, r_col_error, r_test_error);
}

Script *TSScriptLanguage::create_script() const {
	return memnew(TSScript);
}

String TSScriptLanguage::make_function(const String &p_class, const String &p_name, const PoolStringArray &p_args) const {
	String s = "\t" + p_name + "(";
	for (int i = 0; i < p_args.size(); i++) {
		if (i > 0) {
			s += ", ";
		}
		String a = p_args[i];
		int colon = a.find(":");
		if (colon != -1) {
			s += a.substr(0, colon) + ": any";
		} else {
			s += a + ": any";
		}
	}
	s += "): void {\n\t\t// Replace with function body.\n\t}\n";
	return s;
}

#if JS_HAS_COMPLETION_OPTION
Error TSScriptLanguage::complete_code(const String &p_code, const String &p_path, Object *p_owner, List<ScriptCodeCompletionOption> *r_options, bool &r_force, String &r_call_hint) {
#else
Error TSScriptLanguage::complete_code(const String &p_code, const String &p_path, Object *p_owner, List<String> *r_options, bool &r_force, String &r_call_hint) {
#endif
	return JSCodeCompletion::complete(p_code, p_path, p_owner, true, r_options, r_force, r_call_hint);
}

void TSScriptLanguage::get_recognized_extensions(List<String> *p_extensions) const {
	p_extensions->push_back("ts");
	p_extensions->push_back("mts");
}

bool TSScriptLanguage::handles_global_class_type(const String &p_type) const {
	return p_type == "TSScript";
}
