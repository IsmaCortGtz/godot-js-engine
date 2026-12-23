/**************************************************************************/
/*  js_script_language.h                                                  */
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

#ifndef JS_SCRIPT_LANGUAGE_H
#define JS_SCRIPT_LANGUAGE_H

#include "core/script_language.h"
#include "js_compat.h"
#include "quickjs_binder.h"

class JSScriptLanguage : public ScriptLanguage {
protected:
	static JSScriptLanguage *singleton;
	QuickJSBinder *binder = nullptr;

public:
	static JSScriptLanguage *get_singleton() { return singleton; }

	virtual String get_name() const { return "JavaScript"; }

	virtual void init();
	virtual String get_type() const { return "JSScript"; }
	virtual String get_extension() const { return "js"; }
	virtual Error execute_file(const String &p_path);
	virtual void finish();

	virtual void get_reserved_words(List<String> *p_words) const;
	virtual bool is_control_flow_keyword(String p_string) const;
	virtual void get_comment_delimiters(List<String> *p_delimiters) const;
	virtual void get_string_delimiters(List<String> *p_delimiters) const;
	virtual Ref<Script> get_template(const String &p_class_name, const String &p_base_class_name) const;
	virtual void make_template(const String &p_class_name, const String &p_base_class_name, Ref<Script> &p_script);
	virtual bool is_using_templates() { return true; }
#if JS_HAS_VALIDATE_WARNINGS
	virtual bool validate(const String &p_script, int &r_line_error, int &r_col_error, String &r_test_error, const String &p_path = "", List<String> *r_functions = nullptr, List<Warning> *r_warnings = nullptr, Set<int> *r_safe_lines = nullptr) const;
#else
	virtual bool validate(const String &p_script, int &r_line_error, int &r_col_error, String &r_test_error, const String &p_path = "", List<String> *r_functions = nullptr) const;
#endif
	virtual Script *create_script() const;
	virtual bool has_named_classes() const { return true; }
	virtual bool supports_builtin_mode() const { return false; }
	virtual bool can_inherit_from_file() { return true; }
	virtual int find_function(const String &p_function, const String &p_code) const;
	virtual String make_function(const String &p_class, const String &p_name, const PoolStringArray &p_args) const;

#if JS_HAS_COMPLETION_OPTION
	virtual Error complete_code(const String &p_code, const String &p_path, Object *p_owner, List<ScriptCodeCompletionOption> *r_options, bool &r_force, String &r_call_hint);
#else
	virtual Error complete_code(const String &p_code, const String &p_path, Object *p_owner, List<String> *r_options, bool &r_force, String &r_call_hint);
#endif
	virtual Error lookup_code(const String &p_code, const String &p_symbol, const String &p_path, Object *p_owner, LookupResult &r_result);
	virtual void auto_indent_code(String &p_code, int p_from_line, int p_to_line) const;
	virtual void add_global_constant(const StringName &p_variable, const Variant &p_value);

	virtual String debug_get_error() const { return ""; }
	virtual int debug_get_stack_level_count() const { return 0; }
	virtual int debug_get_stack_level_line(int p_level) const { return 0; }
	virtual String debug_get_stack_level_function(int p_level) const { return ""; }
	virtual String debug_get_stack_level_source(int p_level) const { return ""; }
	virtual void debug_get_stack_level_locals(int p_level, List<String> *p_locals, List<Variant> *p_values, int p_max_subitems = -1, int p_max_depth = -1) {}
	virtual void debug_get_stack_level_members(int p_level, List<String> *p_members, List<Variant> *p_values, int p_max_subitems = -1, int p_max_depth = -1) {}
	virtual void debug_get_globals(List<String> *p_globals, List<Variant> *p_values, int p_max_subitems = -1, int p_max_depth = -1) {}
	virtual String debug_parse_stack_level_expression(int p_level, const String &p_expression, int p_max_subitems = -1, int p_max_depth = -1) { return ""; }

	virtual void reload_all_scripts();
	virtual void reload_tool_script(const Ref<Script> &p_script, bool p_soft_reload);

	virtual void get_recognized_extensions(List<String> *p_extensions) const;
	virtual void get_public_functions(List<MethodInfo> *p_functions) const;
	virtual void get_public_constants(List<Pair<String, Variant>> *p_constants) const;

	virtual void profiling_start() {}
	virtual void profiling_stop() {}
	virtual int profiling_get_accumulated_data(ProfilingInfo *p_info_arr, int p_info_max) { return 0; }
	virtual int profiling_get_frame_data(ProfilingInfo *p_info_arr, int p_info_max) { return 0; }

#if JS_HAS_OBJECT_SET_INSTANCE_BINDING
	virtual void *alloc_instance_binding_data(Object *p_object) { return nullptr; }
#else
	virtual void *alloc_instance_binding_data(Object *p_object);
#endif
	virtual void free_instance_binding_data(void *p_data);
	virtual void refcount_incremented_instance_binding(Object *p_object);
	virtual bool refcount_decremented_instance_binding(Object *p_object);

	virtual void frame();

	virtual bool handles_global_class_type(const String &p_type) const;
	virtual String get_global_class_name(const String &p_path, String *r_base_type = nullptr, String *r_icon_path = nullptr) const;

	JSScriptLanguage();
	virtual ~JSScriptLanguage();
};

class TSScriptLanguage : public JSScriptLanguage {
protected:
	static TSScriptLanguage *ts_singleton;

public:
	static TSScriptLanguage *get_singleton() { return ts_singleton; }

	virtual String get_name() const { return "TypeScript"; }

	virtual void init() {} // Shares QuickJSBinder owned by JSScriptLanguage
	virtual String get_type() const { return "TSScript"; }
	virtual String get_extension() const { return "ts"; }
	virtual void finish() {} // Shared binder cleaned up by JSScriptLanguage

	virtual void get_reserved_words(List<String> *p_words) const;
	virtual Ref<Script> get_template(const String &p_class_name, const String &p_base_class_name) const;
#if JS_HAS_VALIDATE_WARNINGS
	virtual bool validate(const String &p_script, int &r_line_error, int &r_col_error, String &r_test_error, const String &p_path = "", List<String> *r_functions = nullptr, List<Warning> *r_warnings = nullptr, Set<int> *r_safe_lines = nullptr) const;
#else
	virtual bool validate(const String &p_script, int &r_line_error, int &r_col_error, String &r_test_error, const String &p_path = "", List<String> *r_functions = nullptr) const;
#endif
	virtual Script *create_script() const;
	virtual String make_function(const String &p_class, const String &p_name, const PoolStringArray &p_args) const;

	virtual void add_global_constant(const StringName &p_variable, const Variant &p_value) {} // Already handled by JSScriptLanguage
	virtual void frame() {} // Already ticked by JSScriptLanguage
	virtual void free_instance_binding_data(void *p_data) {}
	virtual void refcount_incremented_instance_binding(Object *p_object) {}
	virtual bool refcount_decremented_instance_binding(Object *p_object) { return true; }

#if JS_HAS_COMPLETION_OPTION
	virtual Error complete_code(const String &p_code, const String &p_path, Object *p_owner, List<ScriptCodeCompletionOption> *r_options, bool &r_force, String &r_call_hint);
#else
	virtual Error complete_code(const String &p_code, const String &p_path, Object *p_owner, List<String> *r_options, bool &r_force, String &r_call_hint);
#endif
	virtual void get_recognized_extensions(List<String> *p_extensions) const;
	virtual bool handles_global_class_type(const String &p_type) const;

	TSScriptLanguage();
	virtual ~TSScriptLanguage();
};

#endif // JS_SCRIPT_LANGUAGE_H
