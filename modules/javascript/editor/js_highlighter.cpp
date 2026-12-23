/**************************************************************************/
/*  js_highlighter.cpp                                                    */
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

#include "js_highlighter.h"

#if JS_HAS_SYNTAX_HIGHLIGHTER
#include "core/class_db.h"
#include "core/engine.h"
#include "editor/editor_settings.h"

SyntaxHighlighter *JSSyntaxHighlighter::create() {
	return memnew(JSSyntaxHighlighter);
}

List<String> JSSyntaxHighlighter::get_supported_languages() {
	List<String> langs;
	langs.push_back("JavaScript");
	langs.push_back("TypeScript");
	return langs;
}

void JSSyntaxHighlighter::_update_cache() {
	font_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/text_color");
	symbol_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/symbol_color");
	keyword_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/keyword_color");
	control_flow_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/control_flow_keyword_color");
	function_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/function_color");
	number_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/number_color");
	comment_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/comment_color");
	string_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/string_color");
	base_type_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/base_type_color");
	engine_type_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/engine_type_color");
	user_type_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/user_type_color");
	member_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/member_variable_color");

	const String text_editor_color_theme = EditorSettings::get_singleton()->get("text_editor/theme/color_theme");
	const bool default_theme = text_editor_color_theme == "Default";

#if VERSION_MINOR >= 1
	if (default_theme || EditorSettings::get_singleton()->is_dark_theme()) {
#else
	if (default_theme) {
#endif
		function_definition_color = Color(0.4, 0.9, 1.0);
	} else {
		function_definition_color = Color(0.0, 0.65, 0.73);
	}

	if (EditorSettings::get_singleton()->has_setting("text_editor/highlighting/gdscript/function_definition_color")) {
		function_definition_color = JS_EDITOR_GET_COLOR("text_editor/highlighting/gdscript/function_definition_color");
	}
}

static bool _is_word_start(CharType c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}

static bool _is_word_char(CharType c) {
	return _is_word_start(c) || (c >= '0' && c <= '9');
}

static bool _is_digit(CharType c) {
	return c >= '0' && c <= '9';
}

static bool _is_hex_char(CharType c) {
	return _is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool _is_upper(CharType c) {
	return c >= 'A' && c <= 'Z';
}

static bool _is_control_flow(const String &w) {
	static const char *cf[] = {
		"if", "else", "for", "while", "do", "switch", "case", "break",
		"continue", "return", "try", "catch", "finally", "throw",
		"await", "yield", "import", "export", "from", "default",
		nullptr
	};
	for (int i = 0; cf[i]; i++) {
		if (w == cf[i]) {
			return true;
		}
	}
	return false;
}

static bool _is_keyword(const String &w) {
	static const char *kws[] = {
		"class", "extends", "implements", "interface", "type", "enum", "declare",
		"const", "let", "var", "function", "static", "async", "new", "this",
		"super", "true", "false", "null", "undefined", "typeof", "instanceof",
		"in", "of", "as", "delete", "void", "public", "private", "protected",
		"readonly", "override", "abstract", "satisfies", "constructor",
		nullptr
	};
	for (int i = 0; kws[i]; i++) {
		if (w == kws[i]) {
			return true;
		}
	}
	return false;
}

static bool _is_base_type(const String &w) {
	static const char *types[] = {
		"number", "string", "boolean", "void", "any", "unknown", "never", "object",
		"symbol", "bigint",
		"Vector2", "Vector3", "Rect2", "Color", "Transform2D", "Transform",
		"Basis", "Quat", "Plane", "AABB", "NodePath", "RID",
		"PoolByteArray", "PoolIntArray", "PoolRealArray", "PoolStringArray",
		"PoolVector2Array", "PoolVector3Array", "PoolColorArray",
		nullptr
	};
	for (int i = 0; types[i]; i++) {
		if (w == types[i]) {
			return true;
		}
	}
	return false;
}

static bool _is_engine_type(const String &w) {
	static const char *js_globals[] = {
		"GodotObject", "GodotJSON", "Math", "JSON", "Promise", "Array", "Object",
		"Map", "Set", "WeakMap", "WeakSet", "RegExp", "Date", "Error", "console", "godot",
		nullptr
	};
	for (int i = 0; js_globals[i]; i++) {
		if (w == js_globals[i]) {
			return true;
		}
	}
	if (ClassDB::class_exists(w)) {
		return true;
	}
	if (ClassDB::class_exists("_" + w)) {
		return true;
	}
	if (Engine::get_singleton()->has_singleton(w)) {
		return true;
	}
	return false;
}

static bool _is_type_context_keyword(const String &w) {
	return w == "class" || w == "extends" || w == "implements" || w == "new" ||
			w == "interface" || w == "enum" || w == "as" || w == "type" || w == "instanceof";
}

static bool _is_followed_by_call(const String &p_line, int p_pos) {
	int len = p_line.length();
	int k = p_pos;
	while (k < len && (p_line[k] == ' ' || p_line[k] == '\t')) {
		k++;
	}
	if (k < len && p_line[k] == '(') {
		return true;
	}
	// Handle TypeScript generic calls: foo<Bar>(...)
	if (k < len && p_line[k] == '<') {
		int depth = 1;
		k++;
		while (k < len && depth > 0) {
			if (p_line[k] == '<') {
				depth++;
			} else if (p_line[k] == '>') {
				depth--;
			} else if (p_line[k] == ';' || p_line[k] == '{' || p_line[k] == '}') {
				return false;
			}
			k++;
		}
		if (depth == 0) {
			while (k < len && (p_line[k] == ' ' || p_line[k] == '\t')) {
				k++;
			}
			if (k < len && p_line[k] == '(') {
				return true;
			}
		}
	}
	return false;
}

Map<int, TextEdit::HighlighterInfo> JSSyntaxHighlighter::_get_line_syntax_highlighting(int p_line) {
	Map<int, TextEdit::HighlighterInfo> color_map;
	const String &line = text_editor->get_line(p_line);
	int len = line.length();
	if (len == 0) {
		return color_map;
	}

	int in_region = text_editor->_is_line_in_region(p_line);
	const Map<int, TextEdit::Text::ColorRegionInfo> cri_map = text_editor->_get_line_color_region_info(p_line);
	int deregion = 0;

	Color prev_color;
	auto emit = [&](int p_col, const Color &p_color) {
		if (p_color != prev_color) {
			TextEdit::HighlighterInfo hi;
			hi.color = p_color;
			color_map[p_col] = hi;
			prev_color = p_color;
		}
	};

	String prev_word;
	bool after_dot = false;
	bool after_colon = false;
	bool line_only_leading_space = true;
	bool first_token_on_line = true;

	int i = 0;
	while (i < len) {
		CharType c = line[i];

		// Handle end of active TextEdit color region
		if (deregion > 0) {
			emit(i, text_editor->_get_color_region(in_region).color);
			deregion--;
			if (deregion == 0) {
				in_region = -1;
			}
			i++;
			continue;
		}

		// Check if a TextEdit color region starts/ends at this column
		if (cri_map.has(i)) {
			const TextEdit::Text::ColorRegionInfo &cri = cri_map[i];
			if (in_region == -1) {
				if (!cri.end) {
					in_region = cri.region;
					emit(i, text_editor->_get_color_region(in_region).color);
					i++;
					continue;
				}
			} else {
				TextEdit::ColorRegion cr = text_editor->_get_color_region(cri.region);
				if (in_region == cri.region && !cr.line_only && (cri.end || cr.eq)) {
					deregion = (cr.eq ? cr.begin_key.length() : cr.end_key.length()) - 1;
					emit(i, cr.color);
					if (deregion <= 0) {
						in_region = -1;
						deregion = 0;
					}
					i++;
					continue;
				}
			}
		}

		// Inside a TextEdit-tracked region (multi-line /* */, //, "...", '...', `...`)
		if (in_region >= 0) {
			emit(i, text_editor->_get_color_region(in_region).color);
			i++;
			continue;
		}

		// Whitespace
		if (c == ' ' || c == '\t') {
			i++;
			continue;
		}

		// Fallback single-line comment `//`
		if (c == '/' && i + 1 < len && line[i + 1] == '/') {
			emit(i, comment_color);
			break;
		}

		// Fallback block comment `/* ... */`
		if (c == '/' && i + 1 < len && line[i + 1] == '*') {
			emit(i, comment_color);
			i += 2;
			while (i < len) {
				if (line[i] == '*' && i + 1 < len && line[i + 1] == '/') {
					i += 2;
					break;
				}
				i++;
			}
			first_token_on_line = false;
			continue;
		}

		// Fallback strings / template literals
		if (c == '"' || c == '\'' || c == '`') {
			CharType q = c;
			emit(i, string_color);
			i++;
			while (i < len) {
				if (line[i] == '\\' && i + 1 < len) {
					i += 2;
					continue;
				}
				if (line[i] == q) {
					i++;
					break;
				}
				i++;
			}
			after_dot = false;
			after_colon = false;
			first_token_on_line = false;
			line_only_leading_space = false;
			prev_word = "";
			continue;
		}

		// Decorators (@tool, @export, @onready, @signal, @rpc, @rset, @class_name, @icon)
		if (c == '@' && i + 1 < len && _is_word_start(line[i + 1])) {
			emit(i, keyword_color);
			i++;
			while (i < len && _is_word_char(line[i])) {
				i++;
			}
			after_dot = false;
			after_colon = false;
			first_token_on_line = false;
			line_only_leading_space = false;
			prev_word = "@";
			continue;
		}

		// Numbers (decimal, float, hex 0x, binary 0b, scientific 1e-5, numeric separators _)
		if (_is_digit(c) || (c == '.' && i + 1 < len && _is_digit(line[i + 1]))) {
			emit(i, number_color);
			if (c == '0' && i + 1 < len && (line[i + 1] == 'x' || line[i + 1] == 'X')) {
				i += 2;
				while (i < len && (_is_hex_char(line[i]) || line[i] == '_')) {
					i++;
				}
			} else if (c == '0' && i + 1 < len && (line[i + 1] == 'b' || line[i + 1] == 'B')) {
				i += 2;
				while (i < len && (line[i] == '0' || line[i] == '1' || line[i] == '_')) {
					i++;
				}
			} else {
				i++;
				while (i < len && (_is_digit(line[i]) || line[i] == '.' || line[i] == '_')) {
					i++;
				}
				if (i < len && (line[i] == 'e' || line[i] == 'E')) {
					i++;
					if (i < len && (line[i] == '+' || line[i] == '-')) {
						i++;
					}
					while (i < len && (_is_digit(line[i]) || line[i] == '_')) {
						i++;
					}
				}
			}
			after_dot = false;
			after_colon = false;
			first_token_on_line = false;
			line_only_leading_space = false;
			prev_word = "";
			continue;
		}

		// Identifiers / Keywords / Types / Functions / Members
		if (_is_word_start(c)) {
			int start = i;
			while (i < len && _is_word_char(line[i])) {
				i++;
			}
			String word = line.substr(start, i - start);
			bool is_call = _is_followed_by_call(line, i);

			if (!after_dot && _is_control_flow(word)) {
				emit(start, control_flow_color);
			} else if (!after_dot && _is_keyword(word)) {
				emit(start, keyword_color);
			} else if (_is_base_type(word) && !is_call) {
				emit(start, base_type_color);
			} else if (!after_dot && _is_engine_type(word)) {
				emit(start, engine_type_color);
			} else if (is_call) {
				bool is_decl = (prev_word == "function") ||
						(first_token_on_line && line_only_leading_space && !after_dot) ||
						(prev_word == "async" || prev_word == "static" || prev_word == "public" ||
								prev_word == "private" || prev_word == "protected" || prev_word == "override");
				emit(start, is_decl ? function_definition_color : function_color);
			} else if (after_dot) {
				emit(start, member_color);
			} else if (_is_upper(word[0]) && (after_colon || _is_type_context_keyword(prev_word))) {
				emit(start, user_type_color);
			} else if (_is_base_type(word)) {
				emit(start, base_type_color);
			} else {
				emit(start, font_color);
			}

			prev_word = word;
			after_dot = false;
			after_colon = false;
			first_token_on_line = false;
			line_only_leading_space = false;
			continue;
		}

		// Symbols & operators
		emit(i, symbol_color);
		after_dot = (c == '.');
		after_colon = (c == ':');
		first_token_on_line = false;
		line_only_leading_space = false;
		prev_word = "";
		i++;
	}

	return color_map;
}
#endif // JS_HAS_SYNTAX_HIGHLIGHTER
