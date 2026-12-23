/**************************************************************************/
/*  ts_transpiler.cpp                                                     */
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

#include "ts_transpiler.h"

#include "core/vector.h"

namespace {

enum TokType {
	TOK_EOF,
	TOK_IDENT,
	TOK_NUMBER,
	TOK_STRING,
	TOK_TEMPLATE,
	TOK_REGEX,
	TOK_PUNCT,
	TOK_NEWLINE,
	TOK_COMMENT,
	TOK_SPACE,
};

struct Token {
	TokType type;
	String text;
	int line;
	int col;
	int start;
	int end;
};

static bool is_ident_start(CharType c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}

static bool is_ident_part(CharType c) {
	return is_ident_start(c) || (c >= '0' && c <= '9');
}

static bool is_digit(CharType c) {
	return c >= '0' && c <= '9';
}

static bool is_regex_allowed_after(const Token &p_prev) {
	if (p_prev.type == TOK_EOF) {
		return true;
	}
	if (p_prev.type == TOK_PUNCT) {
		const String &t = p_prev.text;
		if (t == ")" || t == "]" || t == "++" || t == "--") {
			return false;
		}
		return true;
	}
	if (p_prev.type == TOK_IDENT) {
		const String &t = p_prev.text;
		return t == "return" || t == "throw" || t == "case" || t == "typeof" || t == "void" ||
				t == "delete" || t == "in" || t == "instanceof" || t == "of" || t == "new" ||
				t == "yield" || t == "await" || t == "else" || t == "do" || t == "export";
	}
	return false;
}

static Vector<Token> tokenize(const String &p_src) {
	Vector<Token> tokens;
	int len = p_src.length();
	int i = 0;
	int line = 1;
	int col = 1;
	Token last_sig;
	last_sig.type = TOK_EOF;

	auto push_tok = [&](TokType t, int start, int end, int sline, int scol) {
		Token tok;
		tok.type = t;
		tok.text = p_src.substr(start, end - start);
		tok.line = sline;
		tok.col = scol;
		tok.start = start;
		tok.end = end;
		tokens.push_back(tok);
		if (t != TOK_SPACE && t != TOK_COMMENT && t != TOK_NEWLINE) {
			last_sig = tok;
		}
	};

	while (i < len) {
		CharType c = p_src[i];
		int start = i;
		int sline = line;
		int scol = col;

		// Newlines
		if (c == '\r' || c == '\n') {
			i++;
			if (c == '\r' && i < len && p_src[i] == '\n') {
				i++;
			}
			line++;
			col = 1;
			push_tok(TOK_NEWLINE, start, i, sline, scol);
			continue;
		}

		// Whitespace
		if (c == ' ' || c == '\t' || c == '\f' || c == '\v') {
			while (i < len && (p_src[i] == ' ' || p_src[i] == '\t' || p_src[i] == '\f' || p_src[i] == '\v')) {
				i++;
				col++;
			}
			push_tok(TOK_SPACE, start, i, sline, scol);
			continue;
		}

		// Comments
		if (c == '/' && i + 1 < len) {
			if (p_src[i + 1] == '/') {
				i += 2;
				col += 2;
				while (i < len && p_src[i] != '\n' && p_src[i] != '\r') {
					i++;
					col++;
				}
				push_tok(TOK_COMMENT, start, i, sline, scol);
				continue;
			}
			if (p_src[i + 1] == '*') {
				i += 2;
				col += 2;
				while (i < len) {
					if (p_src[i] == '*' && i + 1 < len && p_src[i + 1] == '/') {
						i += 2;
						col += 2;
						break;
					}
					if (p_src[i] == '\n') {
						line++;
						col = 1;
					} else if (p_src[i] == '\r') {
						if (i + 1 < len && p_src[i + 1] == '\n') {
							i++;
						}
						line++;
						col = 1;
					} else {
						col++;
					}
					i++;
				}
				push_tok(TOK_COMMENT, start, i, sline, scol);
				continue;
			}
		}

		// Strings
		if (c == '"' || c == '\'') {
			CharType quote = c;
			i++;
			col++;
			while (i < len) {
				CharType ch = p_src[i];
				if (ch == '\\' && i + 1 < len) {
					i++;
					col++;
					if (p_src[i] == '\n') {
						line++;
						col = 1;
					} else if (p_src[i] == '\r') {
						if (i + 1 < len && p_src[i + 1] == '\n') {
							i++;
						}
						line++;
						col = 1;
					} else {
						col++;
					}
					i++;
					continue;
				}
				if (ch == '\n') {
					line++;
					col = 1;
				} else {
					col++;
				}
				i++;
				if (ch == quote) {
					break;
				}
			}
			push_tok(TOK_STRING, start, i, sline, scol);
			continue;
		}

		// Template literals (including nested ${...})
		if (c == '`') {
			i++;
			col++;
			int brace_depth = 0;
			while (i < len) {
				CharType ch = p_src[i];
				if (ch == '\\' && i + 1 < len) {
					i++;
					col++;
					if (p_src[i] == '\n') {
						line++;
						col = 1;
					} else {
						col++;
					}
					i++;
					continue;
				}
				if (brace_depth == 0) {
					if (ch == '`') {
						i++;
						col++;
						break;
					}
					if (ch == '$' && i + 1 < len && p_src[i + 1] == '{') {
						brace_depth = 1;
						i += 2;
						col += 2;
						continue;
					}
				} else {
					if (ch == '{') {
						brace_depth++;
					} else if (ch == '}') {
						brace_depth--;
					} else if (ch == '"' || ch == '\'') {
						CharType q = ch;
						i++;
						col++;
						while (i < len) {
							if (p_src[i] == '\\' && i + 1 < len) {
								i += 2;
								col += 2;
								continue;
							}
							if (p_src[i] == '\n') {
								line++;
								col = 1;
							} else {
								col++;
							}
							if (p_src[i++] == q) {
								break;
							}
						}
						continue;
					} else if (ch == '`') {
						// Nested template literal inside ${...}
						i++;
						col++;
						while (i < len) {
							if (p_src[i] == '\\' && i + 1 < len) {
								i += 2;
								col += 2;
								continue;
							}
							if (p_src[i] == '\n') {
								line++;
								col = 1;
							} else {
								col++;
							}
							if (p_src[i++] == '`') {
								break;
							}
						}
						continue;
					}
				}
				if (ch == '\n') {
					line++;
					col = 1;
				} else {
					col++;
				}
				i++;
			}
			push_tok(TOK_TEMPLATE, start, i, sline, scol);
			continue;
		}

		// Regex literal
		if (c == '/' && is_regex_allowed_after(last_sig)) {
			i++;
			col++;
			bool in_class = false;
			while (i < len) {
				CharType ch = p_src[i];
				if (ch == '\n' || ch == '\r') {
					break;
				}
				if (ch == '\\' && i + 1 < len) {
					i += 2;
					col += 2;
					continue;
				}
				if (ch == '[') {
					in_class = true;
				} else if (ch == ']') {
					in_class = false;
				} else if (ch == '/' && !in_class) {
					i++;
					col++;
					while (i < len && is_ident_part(p_src[i])) {
						i++;
						col++;
					}
					break;
				}
				i++;
				col++;
			}
			push_tok(TOK_REGEX, start, i, sline, scol);
			continue;
		}

		// Numbers
		if (is_digit(c) || (c == '.' && i + 1 < len && is_digit(p_src[i + 1]))) {
			while (i < len && (is_ident_part(p_src[i]) || p_src[i] == '.')) {
				if ((p_src[i] == 'e' || p_src[i] == 'E') && i + 1 < len && (p_src[i + 1] == '+' || p_src[i + 1] == '-')) {
					i++;
					col++;
				}
				i++;
				col++;
			}
			push_tok(TOK_NUMBER, start, i, sline, scol);
			continue;
		}

		// Identifiers / Keywords
		if (is_ident_start(c)) {
			while (i < len && is_ident_part(p_src[i])) {
				i++;
				col++;
			}
			push_tok(TOK_IDENT, start, i, sline, scol);
			continue;
		}

		// Multi-char punctuation
		if (i + 2 < len) {
			String s3 = p_src.substr(i, 3);
			if (s3 == "===" || s3 == "!==" || s3 == "..." || s3 == ">>>" || s3 == "**=" || s3 == "<<=" || s3 == ">>=" || s3 == "&&=" || s3 == "||=" || s3 == "?\?=") {
				i += 3;
				col += 3;
				push_tok(TOK_PUNCT, start, i, sline, scol);
				continue;
			}
		}
		if (i + 1 < len) {
			String s2 = p_src.substr(i, 2);
			if (s2 == "==" || s2 == "!=" || s2 == "<=" || s2 == ">=" || s2 == "=>" || s2 == "&&" || s2 == "||" || s2 == "??" || s2 == "?." || s2 == "++" || s2 == "--" || s2 == "+=" || s2 == "-=" || s2 == "*=" || s2 == "/=" || s2 == "%=" || s2 == "&=" || s2 == "|=" || s2 == "^=" || s2 == "**" || s2 == "<<" || s2 == ">>") {
				i += 2;
				col += 2;
				push_tok(TOK_PUNCT, start, i, sline, scol);
				continue;
			}
		}

		i++;
		col++;
		push_tok(TOK_PUNCT, start, i, sline, scol);
	}

	return tokens;
}

struct TranspilerState {
	const String &src;
	Vector<Token> toks;
	String out;

	// Collected metadata for the current class
	struct ClassMeta {
		bool active = false;
		bool is_tool = false;
		String class_name_val;
		String icon_val;
		Vector<String> export_entries; // "prop: { ... }"
		Vector<String> onready_entries; // "prop: \"path\""
		Vector<String> signal_entries; // "sig: [\"a\", \"b\"]"
		Vector<String> rpc_entries; // "method: mode"
		Vector<String> rset_entries; // "prop: mode"
		Vector<String> param_props; // "this.x = x;"
		bool is_constructor = false;
		bool ctor_injected = false;
		int brace_depth_at_start = 0;
		bool waiting_for_body = false;
		int body_brace_depth = -1;
		bool body_has_pending_meta = false;
	};

	TranspilerState(const String &p_src) :
			src(p_src) {
		toks = tokenize(p_src);
	}

	void emit_newlines_from_range(int p_from, int p_to) {
		for (int i = p_from; i < p_to && i < toks.size(); i++) {
			const String &t = toks[i].text;
			for (int j = 0; j < t.length(); j++) {
				if (t[j] == '\n') {
					out += "\n";
				}
			}
		}
	}

	int next_sig(int p_idx) const {
		int i = p_idx;
		while (i < toks.size() && (toks[i].type == TOK_SPACE || toks[i].type == TOK_COMMENT || toks[i].type == TOK_NEWLINE)) {
			i++;
		}
		return i;
	}

	int next_sig_same_line(int p_idx) const {
		int i = p_idx;
		while (i < toks.size() && (toks[i].type == TOK_SPACE || toks[i].type == TOK_COMMENT)) {
			i++;
		}
		return i;
	}

	int prev_sig(int p_idx) const {
		int i = p_idx - 1;
		while (i >= 0 && (toks[i].type == TOK_SPACE || toks[i].type == TOK_COMMENT || toks[i].type == TOK_NEWLINE)) {
			i--;
		}
		return i;
	}

	int find_matching(int p_idx, const String &p_open, const String &p_close) const {
		int depth = 0;
		for (int i = p_idx; i < toks.size(); i++) {
			if (toks[i].type == TOK_PUNCT) {
				if (toks[i].text == p_open) {
					depth++;
				} else if (toks[i].text == p_close) {
					depth--;
					if (depth == 0) {
						return i;
					}
				}
			}
		}
		return -1;
	}

	int find_matching_angle(int p_idx) const {
		int depth = 0;
		int paren = 0;
		int brace = 0;
		int bracket = 0;
		for (int i = p_idx; i < toks.size(); i++) {
			const Token &tk = toks[i];
			if (tk.type == TOK_PUNCT) {
				if (tk.text == "(") {
					paren++;
				} else if (tk.text == ")") {
					if (paren == 0) {
						return -1;
					}
					paren--;
				} else if (tk.text == "{") {
					brace++;
				} else if (tk.text == "}") {
					if (brace == 0) {
						return -1;
					}
					brace--;
				} else if (tk.text == "[") {
					bracket++;
				} else if (tk.text == "]") {
					if (bracket == 0) {
						return -1;
					}
					bracket--;
				} else if (tk.text == "<" && paren == 0 && brace == 0 && bracket == 0) {
					depth++;
				} else if (tk.text == ">" && paren == 0 && brace == 0 && bracket == 0) {
					depth--;
					if (depth == 0) {
						return i;
					}
				} else if (tk.text == ">>" && paren == 0 && brace == 0 && bracket == 0) {
					depth -= 2;
					if (depth <= 0) {
						return i;
					}
				} else if (tk.text == ";" && brace == 0 && paren == 0) {
					return -1;
				}
			}
		}
		return -1;
	}

	bool looks_like_type_arg_list(int p_open_idx, int p_close_idx) const {
		if (p_close_idx <= p_open_idx + 1) {
			return false;
		}
		int first = next_sig(p_open_idx + 1);
		if (first >= p_close_idx) {
			return false;
		}
		// Must start with identifier, (, {, [, string/number literal, or 'typeof'
		const Token &ft = toks[first];
		if (ft.type != TOK_IDENT && ft.type != TOK_STRING &&
				!(ft.type == TOK_PUNCT && (ft.text == "(" || ft.text == "{" || ft.text == "[" || ft.text == "..."))) {
			return false;
		}
		// Scan inside: reject operators that don't appear in TS type arguments
		for (int i = p_open_idx + 1; i < p_close_idx; i++) {
			const Token &tk = toks[i];
			if (tk.type == TOK_PUNCT) {
				if (tk.text == "==" || tk.text == "!=" || tk.text == "===" || tk.text == "!==" ||
						tk.text == "&&" || tk.text == "||" || tk.text == "+=" || tk.text == "-=" ||
						tk.text == "++" || tk.text == "--" || tk.text == ";") {
					return false;
				}
			}
			if (tk.type == TOK_IDENT && (tk.text == "return" || tk.text == "const" || tk.text == "let" || tk.text == "var" || tk.text == "if" || tk.text == "for" || tk.text == "while")) {
				return false;
			}
		}
		return true;
	}

	// Skip a TypeScript type expression starting at p_idx.
	// Stops before: , ; ) ] } = (at depth 0) or newline when appropriate.
	// Also handles '=>' inside type expressions only when inside parens or after return colon.
	int skip_type_expr(int p_idx, bool p_stop_on_assign = true, bool p_stop_on_brace = false, bool p_stop_on_arrow = false, bool p_stop_on_newline = false) const {
		int i = p_idx;
		int paren = 0;
		int brace = 0;
		int bracket = 0;
		int angle = 0;
		bool had_token = false;

		while (i < toks.size()) {
			const Token &tk = toks[i];
			if (tk.type == TOK_SPACE || tk.type == TOK_COMMENT) {
				i++;
				continue;
			}
			if (tk.type == TOK_NEWLINE) {
				if (p_stop_on_newline && paren == 0 && brace == 0 && bracket == 0 && angle == 0 && had_token) {
					int prev = prev_sig(i);
					int next = next_sig(i + 1);
					bool cont = false;
					if (prev >= 0 && toks[prev].type == TOK_PUNCT) {
						const String &pt = toks[prev].text;
						if (pt == "|" || pt == "&" || pt == "?" || pt == ":" || pt == "," || pt == "=>") {
							cont = true;
						}
					}
					if (next < toks.size() && toks[next].type == TOK_PUNCT) {
						const String &nt = toks[next].text;
						if (nt == "|" || nt == "&" || nt == "?") {
							cont = true;
						}
					}
					if (!cont) {
						return i;
					}
				}
				i++;
				continue;
			}

			if (paren == 0 && brace == 0 && bracket == 0 && angle == 0) {
				if (tk.type == TOK_PUNCT) {
					if (tk.text == ";" || tk.text == "," || tk.text == ")" || tk.text == "]") {
						return i;
					}
					if (tk.text == "}" && had_token) {
						return i;
					}
					if (tk.text == "=") {
						if (p_stop_on_assign) {
							return i;
						}
					}
					if (tk.text == "=>") {
						if (p_stop_on_arrow) {
							return i;
						}
					}
					if (tk.text == "{") {
						if (p_stop_on_brace && had_token) {
							return i;
						}
						// If brace starts an object type { a: number }, enter it;
						// otherwise if caller asked to stop on body brace, stop.
						if (p_stop_on_brace && !had_token) {
							// Could be object literal return type `{ a: number }` OR body `{ ... }`
							// Peek ahead: if next sig is `}` or `key: type` -> wait, caller passes p_stop_on_brace=true for method return types
							return i;
						}
					}
					if (tk.text == "?") {
						// Ternary in conditional type? keep going
					}
				}
				if (tk.type == TOK_IDENT && had_token) {
					if (tk.text == "implements" || tk.text == "extends" || tk.text == "as" || tk.text == "satisfies") {
						// Only stop on 'extends' if not inside conditional type
						if (tk.text != "extends") {
							return i;
						}
					}
				}
			}

			had_token = true;
			if (tk.type == TOK_PUNCT) {
				if (tk.text == "(") {
					paren++;
				} else if (tk.text == ")") {
					paren--;
				} else if (tk.text == "{") {
					brace++;
				} else if (tk.text == "}") {
					brace--;
				} else if (tk.text == "[") {
					bracket++;
				} else if (tk.text == "]") {
					bracket--;
				} else if (tk.text == "<") {
					angle++;
				} else if (tk.text == ">") {
					if (angle > 0) {
						angle--;
					}
				} else if (tk.text == ">>") {
					angle -= 2;
					if (angle < 0) {
						angle = 0;
					}
				}
			}
			i++;
		}
		return i;
	}

	// Infer Godot Variant::Type expression from a TS type name string
	static String ts_type_to_godot_type(const String &p_ts_type, String &r_resource_class) {
		r_resource_class = "";
		String t = p_ts_type.strip_edges();
		// Strip trailing nullability like `| null` or `| undefined`
		if (t.find("|") != -1) {
			Vector<String> parts = t.split("|");
			for (int i = 0; i < parts.size(); i++) {
				String p = parts[i].strip_edges();
				if (p != "null" && p != "undefined") {
					t = p;
					break;
				}
			}
		}
		if (t == "number" || t == "float" || t == "real") {
			return "TYPE_REAL";
		}
		if (t == "int") {
			return "TYPE_INT";
		}
		if (t == "boolean" || t == "bool") {
			return "TYPE_BOOL";
		}
		if (t == "string") {
			return "TYPE_STRING";
		}
		if (t == "Vector2") {
			return "TYPE_VECTOR2";
		}
		if (t == "Vector3") {
			return "TYPE_VECTOR3";
		}
		if (t == "Rect2") {
			return "TYPE_RECT2";
		}
		if (t == "Color") {
			return "TYPE_COLOR";
		}
		if (t == "NodePath") {
			return "TYPE_NODE_PATH";
		}
		if (t == "Transform2D") {
			return "TYPE_TRANSFORM2D";
		}
		if (t == "Transform") {
			return "TYPE_TRANSFORM";
		}
		if (t == "Basis") {
			return "TYPE_BASIS";
		}
		if (t == "Quat") {
			return "TYPE_QUAT";
		}
		if (t == "Plane") {
			return "TYPE_PLANE";
		}
		if (t == "AABB") {
			return "TYPE_AABB";
		}
		if (t == "RID") {
			return "TYPE_RID";
		}
		if (t.begins_with("Array") || t.ends_with("[]")) {
			return "TYPE_ARRAY";
		}
		if (t == "PoolByteArray" || t == "Uint8Array") {
			return "TYPE_RAW_ARRAY";
		}
		if (t == "PoolIntArray" || t == "Int32Array") {
			return "TYPE_INT_ARRAY";
		}
		if (t == "PoolRealArray" || t == "Float32Array") {
			return "TYPE_REAL_ARRAY";
		}
		if (t == "PoolStringArray") {
			return "TYPE_STRING_ARRAY";
		}
		if (t == "PoolVector2Array") {
			return "TYPE_VECTOR2_ARRAY";
		}
		if (t == "PoolVector3Array") {
			return "TYPE_VECTOR3_ARRAY";
		}
		if (t == "PoolColorArray") {
			return "TYPE_COLOR_ARRAY";
		}
		if (t == "Record" || t.begins_with("Record<") || t == "object" || t == "Dictionary") {
			return "TYPE_DICTIONARY";
		}
		if (t == "any" || t == "unknown" || t == "") {
			return "TYPE_NIL";
		}
		// Assume class/resource type
		r_resource_class = t;
		return "TYPE_OBJECT";
	}

	String build_meta_static_fields(const ClassMeta &m) const {
		String s;
		if (m.is_tool) {
			s += " static tool = true;";
		}
		if (!m.class_name_val.empty()) {
			s += " static class_name = " + m.class_name_val + ";";
		}
		if (!m.icon_val.empty()) {
			s += " static icon = " + m.icon_val + ";";
		}
		if (m.export_entries.size() > 0) {
			s += " static exports = { ";
			for (int i = 0; i < m.export_entries.size(); i++) {
				if (i > 0) {
					s += ", ";
				}
				s += m.export_entries[i];
			}
			s += " };";
		}
		if (m.onready_entries.size() > 0) {
			s += " static onready = { ";
			for (int i = 0; i < m.onready_entries.size(); i++) {
				if (i > 0) {
					s += ", ";
				}
				s += m.onready_entries[i];
			}
			s += " };";
		}
		if (m.signal_entries.size() > 0) {
			s += " static signals = { ";
			for (int i = 0; i < m.signal_entries.size(); i++) {
				if (i > 0) {
					s += ", ";
				}
				s += m.signal_entries[i];
			}
			s += " };";
		}
		if (m.rpc_entries.size() > 0) {
			s += " static rpc = { ";
			for (int i = 0; i < m.rpc_entries.size(); i++) {
				if (i > 0) {
					s += ", ";
				}
				s += m.rpc_entries[i];
			}
			s += " };";
		}
		if (m.rset_entries.size() > 0) {
			s += " static rset = { ";
			for (int i = 0; i < m.rset_entries.size(); i++) {
				if (i > 0) {
					s += ", ";
				}
				s += m.rset_entries[i];
			}
			s += " };";
		}
		return s;
	}

	String collect_range_text(int p_from, int p_to) const {
		String s;
		for (int i = p_from; i < p_to && i < toks.size(); i++) {
			s += toks[i].text;
		}
		return s;
	}

	// Parse a parameter list starting at '(' token index, emitting cleaned JS parameters
	// and optionally collecting TS parameter properties (public/private/protected/readonly x: T)
	int emit_param_list(int p_open_idx, Vector<String> *r_param_props) {
		int close_idx = find_matching(p_open_idx, "(", ")");
		if (close_idx == -1) {
			out += toks[p_open_idx].text;
			return p_open_idx + 1;
		}
		out += "(";
		int i = p_open_idx + 1;
		bool first_param = true;
		while (i < close_idx) {
			// Skip leading whitespace/comments/newlines (preserving newlines)
			while (i < close_idx && (toks[i].type == TOK_SPACE || toks[i].type == TOK_COMMENT || toks[i].type == TOK_NEWLINE)) {
				out += toks[i].text;
				i++;
			}
			if (i >= close_idx) {
				break;
			}
			// Check for 'this: Type' pseudo-parameter
			if (first_param && toks[i].type == TOK_IDENT && toks[i].text == "this") {
				int nxt = next_sig(i + 1);
				if (nxt < close_idx && toks[nxt].type == TOK_PUNCT && toks[nxt].text == ":") {
					int after_type = skip_type_expr(nxt + 1, true, false, false, false);
					emit_newlines_from_range(i, after_type);
					i = after_type;
					if (i < close_idx && toks[i].type == TOK_PUNCT && toks[i].text == ",") {
						i++;
					}
					first_param = false;
					continue;
				}
			}
			first_param = false;

			// Check parameter property modifiers
			bool is_param_prop = false;
			while (i < close_idx && toks[i].type == TOK_IDENT &&
					(toks[i].text == "public" || toks[i].text == "private" || toks[i].text == "protected" ||
							toks[i].text == "readonly" || toks[i].text == "override")) {
				is_param_prop = true;
				i = next_sig(i + 1);
			}

			// Optional rest '...'
			if (i < close_idx && toks[i].type == TOK_PUNCT && toks[i].text == "...") {
				out += "...";
				i = next_sig(i + 1);
			}

			// Parameter name or destructuring pattern
			String prop_name;
			if (i < close_idx && toks[i].type == TOK_IDENT) {
				prop_name = toks[i].text;
				out += prop_name;
				if (is_param_prop && r_param_props) {
					r_param_props->push_back("this." + prop_name + " = " + prop_name + ";");
				}
				i++;
			} else if (i < close_idx && toks[i].type == TOK_PUNCT && (toks[i].text == "{" || toks[i].text == "[")) {
				String op = toks[i].text;
				String cl = op == "{" ? "}" : "]";
				int pat_end = find_matching(i, op, cl);
				if (pat_end != -1 && pat_end < close_idx) {
					out += collect_range_text(i, pat_end + 1);
					i = pat_end + 1;
				}
			}

			// Optional '?' marker
			int nxt = next_sig(i);
			if (nxt < close_idx && toks[nxt].type == TOK_PUNCT && toks[nxt].text == "?") {
				emit_newlines_from_range(i, nxt + 1);
				i = nxt + 1;
				nxt = next_sig(i);
			}

			// Optional ': Type'
			if (nxt < close_idx && toks[nxt].type == TOK_PUNCT && toks[nxt].text == ":") {
				emit_newlines_from_range(i, nxt);
				int after_type = skip_type_expr(nxt + 1, true, false, false, false);
				if (after_type > close_idx) {
					after_type = close_idx;
				}
				emit_newlines_from_range(nxt, after_type);
				i = after_type;
				nxt = next_sig(i);
			}

			// Optional default value '= expr'
			if (nxt < close_idx && toks[nxt].type == TOK_PUNCT && toks[nxt].text == "=") {
				// Emit up to ',' at depth 0
				int j = i;
				int p = 0, b = 0, k = 0;
				while (j < close_idx) {
					if (toks[j].type == TOK_PUNCT) {
						if (toks[j].text == "(") {
							p++;
						} else if (toks[j].text == ")") {
							p--;
						} else if (toks[j].text == "{") {
							b++;
						} else if (toks[j].text == "}") {
							b--;
						} else if (toks[j].text == "[") {
							k++;
						} else if (toks[j].text == "]") {
							k--;
						} else if (toks[j].text == "," && p == 0 && b == 0 && k == 0) {
							break;
						}
					}
					j++;
				}
				// Recursively transpile the default value expression slice
				String def_expr = collect_range_text(i, j);
				String def_out, def_err;
				int def_err_line = 0;
				if (TSTranspiler::transpile(def_expr, def_out, def_err, def_err_line)) {
					out += def_out;
				} else {
					out += def_expr;
				}
				i = j;
			}

			// Emit comma if present
			nxt = next_sig(i);
			if (nxt < close_idx && toks[nxt].type == TOK_PUNCT && toks[nxt].text == ",") {
				emit_newlines_from_range(i, nxt);
				out += ",";
				i = nxt + 1;
			} else if (i < close_idx) {
				i = nxt;
			}
		}
		out += ")";
		return close_idx + 1;
	}

	// Parse a TS enum declaration starting at `enum` keyword
	int emit_enum(int p_enum_idx, bool p_exported) {
		int name_idx = next_sig(p_enum_idx + 1);
		if (name_idx >= toks.size() || toks[name_idx].type != TOK_IDENT) {
			return p_enum_idx + 1;
		}
		String ename = toks[name_idx].text;
		int open_idx = next_sig(name_idx + 1);
		if (open_idx >= toks.size() || toks[open_idx].text != "{") {
			return name_idx + 1;
		}
		int close_idx = find_matching(open_idx, "{", "}");
		if (close_idx == -1) {
			return open_idx + 1;
		}

		if (p_exported) {
			out += "export ";
		}
		out += "const " + ename + " = { ";

		int i = open_idx + 1;
		int64_t next_val = 0;
		bool first = true;
		while (i < close_idx) {
			int k_idx = next_sig(i);
			if (k_idx >= close_idx) {
				break;
			}
			if (toks[k_idx].type == TOK_PUNCT && toks[k_idx].text == ",") {
				i = k_idx + 1;
				continue;
			}
			String key = toks[k_idx].text;
			String key_js = (toks[k_idx].type == TOK_STRING) ? key : key;
			String key_str = (toks[k_idx].type == TOK_STRING) ? key : ("\"" + key + "\"");

			int nxt = next_sig(k_idx + 1);
			String val_expr;
			bool has_numeric = false;
			int64_t num_val = next_val;

			if (nxt < close_idx && toks[nxt].type == TOK_PUNCT && toks[nxt].text == "=") {
				int v_start = next_sig(nxt + 1);
				int v_end = v_start;
				int p = 0, b = 0, k = 0;
				while (v_end < close_idx) {
					if (toks[v_end].type == TOK_PUNCT) {
						if (toks[v_end].text == "(") {
							p++;
						} else if (toks[v_end].text == ")") {
							p--;
						} else if (toks[v_end].text == "{") {
							b++;
						} else if (toks[v_end].text == "}") {
							b--;
						} else if (toks[v_end].text == "[") {
							k++;
						} else if (toks[v_end].text == "]") {
							k--;
						} else if (toks[v_end].text == "," && p == 0 && b == 0 && k == 0) {
							break;
						}
					}
					v_end++;
				}
				val_expr = collect_range_text(v_start, v_end).strip_edges();
				if (val_expr.is_valid_integer()) {
					num_val = val_expr.to_int64();
					has_numeric = true;
					next_val = num_val + 1;
				}
				i = v_end;
			} else {
				val_expr = itos(next_val);
				num_val = next_val;
				has_numeric = true;
				next_val++;
				i = nxt;
			}

			if (!first) {
				out += ", ";
			}
			first = false;
			out += key_js + ": " + val_expr;
			if (has_numeric) {
				out += ", " + itos(num_val) + ": " + key_str;
			}
		}

		out += " }";
		emit_newlines_from_range(p_enum_idx, close_idx + 1);
		return close_idx + 1;
	}

	// Emit cleaned `import { type Foo, Bar }` list
	int emit_import_statement(int p_import_idx) {
		int after_import = next_sig(p_import_idx + 1);
		// `import type ...` -> strip entire import statement
		if (after_import < toks.size() && toks[after_import].type == TOK_IDENT && toks[after_import].text == "type") {
			int after_type_kw = next_sig(after_import + 1);
			// Distinguish `import type from "x"` (default named 'type') vs `import type Foo from "x"` / `import type { A } from "x"`
			if (after_type_kw < toks.size() &&
					(toks[after_type_kw].text == "{" || toks[after_type_kw].text == "*" ||
							(toks[after_type_kw].type == TOK_IDENT && toks[after_type_kw].text != "from"))) {
				int j = after_type_kw;
				while (j < toks.size()) {
					if (toks[j].type == TOK_PUNCT && toks[j].text == ";") {
						j++;
						break;
					}
					if (toks[j].type == TOK_NEWLINE) {
						int prev = prev_sig(j);
						if (prev >= 0 && toks[prev].type == TOK_STRING) {
							break;
						}
					}
					j++;
				}
				emit_newlines_from_range(p_import_idx, j);
				return j;
			}
		}

		// Handle inline `type` inside `import { type Foo, Bar } from "./x"`
		int brace_idx = after_import;
		// Could be `import DefaultExport, { type Foo, Bar } from "./x"`
		while (brace_idx < toks.size() && toks[brace_idx].type != TOK_STRING &&
				!(toks[brace_idx].type == TOK_PUNCT && (toks[brace_idx].text == "{" || toks[brace_idx].text == ";"))) {
			brace_idx++;
		}
		if (brace_idx < toks.size() && toks[brace_idx].type == TOK_PUNCT && toks[brace_idx].text == "{") {
			int close_brace = find_matching(brace_idx, "{", "}");
			if (close_brace != -1) {
				out += collect_range_text(p_import_idx, brace_idx);
				Vector<String> kept;
				int k = brace_idx + 1;
				while (k < close_brace) {
					int s = next_sig(k);
					if (s >= close_brace) {
						break;
					}
					int e = s;
					while (e < close_brace && !(toks[e].type == TOK_PUNCT && toks[e].text == ",")) {
						e++;
					}
					int first_id = next_sig(s);
					if (first_id < e && toks[first_id].type == TOK_IDENT && toks[first_id].text == "type") {
						int second_id = next_sig(first_id + 1);
						if (second_id < e && toks[second_id].type == TOK_IDENT) {
							// Strip inline type specifier
							k = e + 1;
							continue;
						}
					}
					String item = collect_range_text(s, e).strip_edges();
					if (!item.empty()) {
						kept.push_back(item);
					}
					k = e + 1;
				}
				if (kept.size() == 0) {
					// Entire named import was types -> strip whole statement if no default import
					String prefix = collect_range_text(p_import_idx + 1, brace_idx).strip_edges();
					if (prefix.empty()) {
						// Erase what we already wrote for `import`
						int cut = out.rfind("import");
						if (cut != -1) {
							out = out.substr(0, cut);
						}
						int j = close_brace + 1;
						while (j < toks.size()) {
							if (toks[j].type == TOK_PUNCT && toks[j].text == ";") {
								j++;
								break;
							}
							if (toks[j].type == TOK_NEWLINE) {
								int prev = prev_sig(j);
								if (prev >= 0 && toks[prev].type == TOK_STRING) {
									break;
								}
							}
							j++;
						}
						emit_newlines_from_range(p_import_idx, j);
						return j;
					}
				}
				out += "{ ";
				for (int m = 0; m < kept.size(); m++) {
					if (m > 0) {
						out += ", ";
					}
					out += kept[m];
				}
				out += " }";
				emit_newlines_from_range(brace_idx, close_brace + 1);
				return close_brace + 1;
			}
		}

		out += toks[p_import_idx].text;
		return p_import_idx + 1;
	}

	bool run(String &r_error, int &r_error_line) {
		int n = toks.size();
		int i = 0;
		int brace_depth = 0;
		bool in_var_decl = false;
		bool in_var_pattern = false;
		int var_pattern_depth = 0;
		bool pending_class_decl = false;
		bool pending_export = false;
		int last_sig_idx = -1;

		Vector<ClassMeta> class_stack;

		struct Decorator {
			String name;
			String args; // raw inside (...) or empty
		};
		Vector<Decorator> pending_decorators;

		auto current_class = [&]() -> ClassMeta * {
			if (class_stack.size() == 0) {
				return nullptr;
			}
			ClassMeta &cm = class_stack.ptrw()[class_stack.size() - 1];
			if (brace_depth == cm.brace_depth_at_start + 1) {
				return &cm;
			}
			return nullptr;
		};

		while (i < n) {
			const Token &tk = toks[i];

			if (tk.type == TOK_SPACE || tk.type == TOK_COMMENT || tk.type == TOK_NEWLINE) {
				out += tk.text;
				i++;
				continue;
			}

			// Decorators: @tool, @export, @export(...), @onready("..."), @signal, @signal(...), @rpc(...), @rset(...), @class_name("..."), @icon("...")
			if (tk.type == TOK_PUNCT && tk.text == "@") {
				int name_idx = next_sig(i + 1);
				if (name_idx < n && toks[name_idx].type == TOK_IDENT) {
					Decorator dec;
					dec.name = toks[name_idx].text;
					int after = next_sig(name_idx + 1);
					int end_idx = name_idx + 1;
					if (after < n && toks[after].type == TOK_PUNCT && toks[after].text == "(") {
						int close_p = find_matching(after, "(", ")");
						if (close_p != -1) {
							dec.args = collect_range_text(after + 1, close_p).strip_edges();
							end_idx = close_p + 1;
						}
					}
					pending_decorators.push_back(dec);
					emit_newlines_from_range(i, end_idx);
					i = end_idx;
					continue;
				}
			}

			// Track statement-level `export`
			if (tk.type == TOK_IDENT && tk.text == "export") {
				int nxt = next_sig(i + 1);
				// `export interface ...`
				if (nxt < n && toks[nxt].type == TOK_IDENT && toks[nxt].text == "interface") {
					int open_b = nxt + 1;
					while (open_b < n && toks[open_b].text != "{") {
						open_b++;
					}
					int close_b = (open_b < n) ? find_matching(open_b, "{", "}") : -1;
					if (close_b != -1) {
						emit_newlines_from_range(i, close_b + 1);
						i = close_b + 1;
						continue;
					}
				}
				// `export type ...`
				if (nxt < n && toks[nxt].type == TOK_IDENT && toks[nxt].text == "type") {
					int after_t = next_sig(nxt + 1);
					if (after_t < n && (toks[after_t].type == TOK_IDENT || toks[after_t].text == "{")) {
						int j = after_t;
						int br = 0, pr = 0, bk = 0;
						while (j < n) {
							if (toks[j].type == TOK_PUNCT) {
								if (toks[j].text == "{") {
									br++;
								} else if (toks[j].text == "}") {
									br--;
									if (br == 0 && pr == 0 && bk == 0) {
										j++;
										int ns = next_sig_same_line(j);
										if (ns < n && toks[ns].text == ";") {
											j = ns + 1;
										}
										break;
									}
								} else if (toks[j].text == "(") {
									pr++;
								} else if (toks[j].text == ")") {
									pr--;
								} else if (toks[j].text == "[") {
									bk++;
								} else if (toks[j].text == "]") {
									bk--;
								} else if (toks[j].text == ";" && br == 0 && pr == 0 && bk == 0) {
									j++;
									break;
								}
							} else if (toks[j].type == TOK_NEWLINE && br == 0 && pr == 0 && bk == 0) {
								int prev = prev_sig(j);
								int nn = next_sig(j + 1);
								bool cont = false;
								if (prev >= 0 && toks[prev].type == TOK_PUNCT && (toks[prev].text == "=" || toks[prev].text == "|" || toks[prev].text == "&")) {
									cont = true;
								}
								if (nn < n && toks[nn].type == TOK_PUNCT && (toks[nn].text == "|" || toks[nn].text == "&")) {
									cont = true;
								}
								if (!cont) {
									break;
								}
							}
							j++;
						}
						emit_newlines_from_range(i, j);
						i = j;
						continue;
					}
				}
				// `export enum` or `export const enum`
				if (nxt < n && toks[nxt].type == TOK_IDENT && toks[nxt].text == "enum") {
					i = emit_enum(nxt, true);
					continue;
				}
				if (nxt < n && toks[nxt].type == TOK_IDENT && toks[nxt].text == "const") {
					int nxt2 = next_sig(nxt + 1);
					if (nxt2 < n && toks[nxt2].type == TOK_IDENT && toks[nxt2].text == "enum") {
						i = emit_enum(nxt2, true);
						continue;
					}
				}
				// `export declare ...`
				if (nxt < n && toks[nxt].type == TOK_IDENT && toks[nxt].text == "declare") {
					int j = nxt + 1;
					int br = 0, pr = 0;
					while (j < n) {
						if (toks[j].type == TOK_PUNCT) {
							if (toks[j].text == "{") {
								br++;
							} else if (toks[j].text == "}") {
								br--;
								if (br == 0 && pr == 0) {
									j++;
									break;
								}
							} else if (toks[j].text == "(") {
								pr++;
							} else if (toks[j].text == ")") {
								pr--;
							} else if (toks[j].text == ";" && br == 0 && pr == 0) {
								j++;
								break;
							}
						} else if (toks[j].type == TOK_NEWLINE && br == 0 && pr == 0) {
							int prev = prev_sig(j);
							if (prev >= 0 && toks[prev].text != "{" && toks[prev].text != ",") {
								break;
							}
						}
						j++;
					}
					emit_newlines_from_range(i, j);
					i = j;
					continue;
				}

				pending_export = true;
				out += tk.text;
				last_sig_idx = i;
				i++;
				continue;
			}

			// Standalone `interface Name ... { ... }`
			if (tk.type == TOK_IDENT && tk.text == "interface") {
				int prev = last_sig_idx;
				if (prev < 0 || toks[prev].text != ".") {
					int open_b = i + 1;
					while (open_b < n && toks[open_b].text != "{") {
						open_b++;
					}
					int close_b = (open_b < n) ? find_matching(open_b, "{", "}") : -1;
					if (close_b != -1) {
						emit_newlines_from_range(i, close_b + 1);
						i = close_b + 1;
						continue;
					}
				}
			}

			// Standalone `type Alias<T> = ...`
			if (tk.type == TOK_IDENT && tk.text == "type" && (last_sig_idx < 0 || toks[last_sig_idx].text != ".")) {
				int nxt = next_sig(i + 1);
				if (nxt < n && toks[nxt].type == TOK_IDENT) {
					int after_name = next_sig(nxt + 1);
					if (after_name < n && toks[after_name].type == TOK_PUNCT && toks[after_name].text == "<") {
						int close_a = find_matching_angle(after_name);
						if (close_a != -1) {
							after_name = next_sig(close_a + 1);
						}
					}
					if (after_name < n && toks[after_name].type == TOK_PUNCT && toks[after_name].text == "=") {
						int j = after_name + 1;
						int br = 0, pr = 0, bk = 0;
						while (j < n) {
							if (toks[j].type == TOK_PUNCT) {
								if (toks[j].text == "{") {
									br++;
								} else if (toks[j].text == "}") {
									br--;
									if (br == 0 && pr == 0 && bk == 0) {
										j++;
										int ns = next_sig_same_line(j);
										if (ns < n && toks[ns].text == ";") {
											j = ns + 1;
										}
										break;
									}
								} else if (toks[j].text == "(") {
									pr++;
								} else if (toks[j].text == ")") {
									pr--;
								} else if (toks[j].text == "[") {
									bk++;
								} else if (toks[j].text == "]") {
									bk--;
								} else if (toks[j].text == ";" && br == 0 && pr == 0 && bk == 0) {
									j++;
									break;
								}
							} else if (toks[j].type == TOK_NEWLINE && br == 0 && pr == 0 && bk == 0) {
								int prev = prev_sig(j);
								int nn = next_sig(j + 1);
								bool cont = false;
								if (prev >= 0 && toks[prev].type == TOK_PUNCT && (toks[prev].text == "=" || toks[prev].text == "|" || toks[prev].text == "&")) {
									cont = true;
								}
								if (nn < n && toks[nn].type == TOK_PUNCT && (toks[nn].text == "|" || toks[nn].text == "&")) {
									cont = true;
								}
								if (!cont) {
									break;
								}
							}
							j++;
						}
						emit_newlines_from_range(i, j);
						i = j;
						continue;
					}
				}
			}

			// Standalone `declare ...`
			if (tk.type == TOK_IDENT && tk.text == "declare" && (last_sig_idx < 0 || toks[last_sig_idx].text != ".")) {
				int nxt = next_sig(i + 1);
				if (nxt < n && toks[nxt].type == TOK_IDENT &&
						(toks[nxt].text == "const" || toks[nxt].text == "let" || toks[nxt].text == "var" ||
								toks[nxt].text == "function" || toks[nxt].text == "class" ||
								toks[nxt].text == "namespace" || toks[nxt].text == "module" || toks[nxt].text == "global")) {
					int j = nxt + 1;
					int br = 0, pr = 0;
					while (j < n) {
						if (toks[j].type == TOK_PUNCT) {
							if (toks[j].text == "{") {
								br++;
							} else if (toks[j].text == "}") {
								br--;
								if (br == 0 && pr == 0) {
									j++;
									break;
								}
							} else if (toks[j].text == "(") {
								pr++;
							} else if (toks[j].text == ")") {
								pr--;
							} else if (toks[j].text == ";" && br == 0 && pr == 0) {
								j++;
								break;
							}
						} else if (toks[j].type == TOK_NEWLINE && br == 0 && pr == 0) {
							int prev = prev_sig(j);
							if (prev >= 0 && toks[prev].text != "{" && toks[prev].text != ",") {
								break;
							}
						}
						j++;
					}
					emit_newlines_from_range(i, j);
					i = j;
					continue;
				}
			}

			// `import ...`
			if (tk.type == TOK_IDENT && tk.text == "import" && (last_sig_idx < 0 || toks[last_sig_idx].text != ".")) {
				int nxt = next_sig(i + 1);
				// Ignore dynamic `import(...)`
				if (nxt < n && toks[nxt].text != "(") {
					i = emit_import_statement(i);
					continue;
				}
			}

			// `enum` / `const enum`
			if (tk.type == TOK_IDENT && tk.text == "enum" && (last_sig_idx < 0 || toks[last_sig_idx].text != ".")) {
				i = emit_enum(i, false);
				continue;
			}
			if (tk.type == TOK_IDENT && tk.text == "const") {
				int nxt = next_sig(i + 1);
				if (nxt < n && toks[nxt].type == TOK_IDENT && toks[nxt].text == "enum") {
					i = emit_enum(nxt, false);
					continue;
				}
			}

			// `class` declaration
			if (tk.type == TOK_IDENT && tk.text == "class" && (last_sig_idx < 0 || toks[last_sig_idx].text != ".")) {
				ClassMeta cm;
				cm.active = true;
				cm.brace_depth_at_start = brace_depth;
				for (int d = 0; d < pending_decorators.size(); d++) {
					const Decorator &dec = pending_decorators[d];
					if (dec.name == "tool") {
						cm.is_tool = true;
					} else if (dec.name == "class_name") {
						cm.class_name_val = dec.args.empty() ? "\"\"" : dec.args;
					} else if (dec.name == "icon") {
						cm.icon_val = dec.args.empty() ? "\"\"" : dec.args;
					}
					cm.body_has_pending_meta = true;
				}
				pending_decorators.clear();
				cm.waiting_for_body = true;
				class_stack.push_back(cm);
				pending_class_decl = true;
				pending_export = false;
				out += "class";
				last_sig_idx = i;
				i++;
				continue;
			}

			// Inside class header: strip `<T>` generics and `implements I1, I2`
			if (pending_class_decl) {
				if (tk.type == TOK_PUNCT && tk.text == "<") {
					int close_a = find_matching_angle(i);
					if (close_a != -1) {
						emit_newlines_from_range(i, close_a + 1);
						i = close_a + 1;
						continue;
					}
				}
				if (tk.type == TOK_IDENT && tk.text == "implements") {
					int j = i + 1;
					while (j < n && !(toks[j].type == TOK_PUNCT && toks[j].text == "{")) {
						j++;
					}
					emit_newlines_from_range(i, j);
					i = j;
					continue;
				}
				if (tk.type == TOK_PUNCT && tk.text == "{") {
					pending_class_decl = false;
				}
			}

			// Opening brace `{`
			if (tk.type == TOK_PUNCT && tk.text == "{") {
				out += "{";
				brace_depth++;
				if (class_stack.size() > 0) {
					ClassMeta &cm = class_stack.ptrw()[class_stack.size() - 1];
					if (cm.waiting_for_body) {
						cm.waiting_for_body = false;
						cm.body_brace_depth = brace_depth;
					} else if (cm.is_constructor && !cm.ctor_injected && brace_depth == cm.body_brace_depth + 1) {
						// Check if we should inject parameter properties right after `{`
						// (or after `super(...)` if present — handled below)
						bool has_super = false;
						int scan = next_sig(i + 1);
						if (scan < n && toks[scan].type == TOK_IDENT && toks[scan].text == "super") {
							has_super = true;
						}
						if (!has_super && cm.param_props.size() > 0) {
							out += " ";
							for (int p = 0; p < cm.param_props.size(); p++) {
								out += cm.param_props[p] + " ";
							}
							cm.param_props.clear();
							cm.ctor_injected = true;
						}
					}
				}
				if (in_var_pattern) {
					var_pattern_depth++;
				}
				last_sig_idx = i;
				i++;
				continue;
			}

			// Closing brace `}`
			if (tk.type == TOK_PUNCT && tk.text == "}") {
				if (class_stack.size() > 0) {
					ClassMeta &cm = class_stack.ptrw()[class_stack.size() - 1];
					if (brace_depth == cm.body_brace_depth) {
						// Emit collected metadata static fields right before closing brace of class
						String meta = build_meta_static_fields(cm);
						if (!meta.empty()) {
							out += meta + " ";
						}
						class_stack.remove(class_stack.size() - 1);
					} else if (cm.is_constructor && brace_depth == cm.body_brace_depth + 1) {
						cm.is_constructor = false;
						cm.ctor_injected = false;
						cm.param_props.clear();
					}
				}
				out += "}";
				if (brace_depth > 0) {
					brace_depth--;
				}
				if (in_var_pattern && var_pattern_depth > 0) {
					var_pattern_depth--;
				}
				last_sig_idx = i;
				i++;
				continue;
			}

			// Inside class body: handle modifiers, decorators on fields/methods, typed fields, typed methods
			ClassMeta *cm = current_class();
			if (cm && (last_sig_idx < 0 || toks[last_sig_idx].text == "{" || toks[last_sig_idx].text == "}" || toks[last_sig_idx].text == ";" || toks[last_sig_idx].line < tk.line)) {
				// Collect member modifiers
				int m_idx = i;
				bool is_static = false;
				bool is_async = false;
				bool saw_modifier = false;
				while (m_idx < n && toks[m_idx].type == TOK_IDENT) {
					const String &w = toks[m_idx].text;
					if (w == "public" || w == "private" || w == "protected" || w == "readonly" || w == "override" || w == "abstract") {
						saw_modifier = true;
						m_idx = next_sig(m_idx + 1);
					} else if (w == "static") {
						is_static = true;
						m_idx = next_sig(m_idx + 1);
					} else if (w == "async") {
						is_async = true;
						m_idx = next_sig(m_idx + 1);
					} else {
						break;
					}
				}

				// Ignore `get`/`set` accessor prefix for member name detection
				int name_idx = m_idx;
				bool is_accessor = false;
				if (name_idx < n && toks[name_idx].type == TOK_IDENT && (toks[name_idx].text == "get" || toks[name_idx].text == "set")) {
					int after_acc = next_sig(name_idx + 1);
					if (after_acc < n && toks[after_acc].type == TOK_IDENT) {
						is_accessor = true;
						name_idx = after_acc;
					}
				}

				if (name_idx < n && toks[name_idx].type == TOK_IDENT) {
					String member_name = toks[name_idx].text;
					int after_name = next_sig(name_idx + 1);

					// Check if it's a method (possibly with `<T>` generics)
					int paren_idx = after_name;
					bool has_generics = false;
					if (paren_idx < n && toks[paren_idx].type == TOK_PUNCT && toks[paren_idx].text == "<") {
						int close_a = find_matching_angle(paren_idx);
						if (close_a != -1) {
							has_generics = true;
							paren_idx = next_sig(close_a + 1);
						}
					}

					bool is_method = (paren_idx < n && toks[paren_idx].type == TOK_PUNCT && toks[paren_idx].text == "(");

					if (is_method) {
						// Process any decorators attached to this method (e.g. @rpc)
						for (int d = 0; d < pending_decorators.size(); d++) {
							const Decorator &dec = pending_decorators[d];
							if (dec.name == "rpc") {
								String mode = dec.args.empty() ? "RPC_MODE_REMOTE" : dec.args;
								cm->rpc_entries.push_back(member_name + ": " + mode);
							}
						}
						pending_decorators.clear();

						if (is_static) {
							out += "static ";
						}
						if (is_async) {
							out += "async ";
						}
						if (is_accessor) {
							out += toks[m_idx].text + " ";
						}
						out += member_name;
						if (has_generics) {
							emit_newlines_from_range(after_name, paren_idx);
						}

						bool is_ctor = (member_name == "constructor" && !is_static && !is_accessor);
						if (is_ctor) {
							cm->is_constructor = true;
							cm->ctor_injected = false;
							cm->param_props.clear();
						}
						int next_i = emit_param_list(paren_idx, is_ctor ? &cm->param_props : nullptr);
						// Strip return type annotation `: ReturnType` before `{`
						int rt_check = next_sig(next_i);
						if (rt_check < n && toks[rt_check].type == TOK_PUNCT && toks[rt_check].text == ":") {
							int body_start = skip_type_expr(rt_check + 1, false, true, false, false);
							emit_newlines_from_range(next_i, body_start);
							i = body_start;
						} else {
							i = next_i;
						}
						last_sig_idx = name_idx;
						continue;
					}

					// Check if it's a field (with optional `!` / `?`, `: Type`, `= init`)
					bool has_field_punct = (after_name < n && toks[after_name].type == TOK_PUNCT &&
							(toks[after_name].text == ":" || toks[after_name].text == "!" ||
									toks[after_name].text == "?" || toks[after_name].text == "=" || toks[after_name].text == ";"));
					bool has_member_dec = pending_decorators.size() > 0;
					if (has_field_punct || saw_modifier || has_member_dec) {
						if (is_static) {
							out += "static ";
						}
						out += member_name;

						int cur = after_name;
						// Definite assignment `!` or optional `?`
						if (cur < n && toks[cur].type == TOK_PUNCT && (toks[cur].text == "!" || toks[cur].text == "?")) {
							cur = next_sig(cur + 1);
						}

						String ts_type_str;
						if (cur < n && toks[cur].type == TOK_PUNCT && toks[cur].text == ":") {
							int type_start = cur + 1;
							int type_end = skip_type_expr(type_start, true, false, false, true);
							ts_type_str = collect_range_text(type_start, type_end).strip_edges();
							emit_newlines_from_range(cur, type_end);
							cur = next_sig(type_end);
						}

						// Process decorators attached to this field
						for (int d = 0; d < pending_decorators.size(); d++) {
							const Decorator &dec = pending_decorators[d];
							if (dec.name == "export") {
								if (!dec.args.empty()) {
									if (dec.args.begins_with("{")) {
										cm->export_entries.push_back(member_name + ": " + dec.args);
									} else {
										cm->export_entries.push_back(member_name + ": { type: " + dec.args + " }");
									}
								} else if (!ts_type_str.empty()) {
									String res_cls;
									String gtype = ts_type_to_godot_type(ts_type_str, res_cls);
									if (!res_cls.empty()) {
										cm->export_entries.push_back(member_name + ": { type: " + gtype + ", hint: PROPERTY_HINT_RESOURCE_TYPE, hint_string: \"" + res_cls + "\" }");
									} else {
										cm->export_entries.push_back(member_name + ": { type: " + gtype + " }");
									}
								} else {
									cm->export_entries.push_back(member_name + ": {}");
								}
							} else if (dec.name == "onready") {
								String p = dec.args.empty() ? ("\"" + member_name + "\"") : dec.args;
								cm->onready_entries.push_back(member_name + ": " + p);
							} else if (dec.name == "signal") {
								cm->signal_entries.push_back(member_name + ": [" + dec.args + "]");
							} else if (dec.name == "rset") {
								String mode = dec.args.empty() ? "RPC_MODE_REMOTE" : dec.args;
								cm->rset_entries.push_back(member_name + ": " + mode);
							}
						}
						pending_decorators.clear();

						if (cur < n && toks[cur].type == TOK_PUNCT && toks[cur].text == "=") {
							out += " = ";
							i = next_sig(cur + 1);
						} else {
							i = cur;
						}
						last_sig_idx = name_idx;
						continue;
					}
				}
			}

			// After `super(...)` inside constructor: inject parameter properties
			if (class_stack.size() > 0) {
				ClassMeta &ct = class_stack.ptrw()[class_stack.size() - 1];
				if (ct.is_constructor && !ct.ctor_injected && ct.param_props.size() > 0 &&
						tk.type == TOK_IDENT && tk.text == "super" && brace_depth == ct.body_brace_depth + 1) {
					int op = next_sig(i + 1);
					if (op < n && toks[op].text == "(") {
						int cl = find_matching(op, "(", ")");
						if (cl != -1) {
							String super_call = collect_range_text(i, cl + 1);
							String sc_out, sc_err;
							int sc_line = 0;
							if (TSTranspiler::transpile(super_call, sc_out, sc_err, sc_line)) {
								out += sc_out;
							} else {
								out += super_call;
							}
							int next_tok = next_sig_same_line(cl + 1);
							if (next_tok < n && toks[next_tok].text == ";") {
								out += ";";
								i = next_tok + 1;
							} else {
								out += ";";
								i = cl + 1;
							}
							out += " ";
							for (int p = 0; p < ct.param_props.size(); p++) {
								out += ct.param_props[p] + " ";
							}
							ct.param_props.clear();
							ct.ctor_injected = true;
							last_sig_idx = cl;
							continue;
						}
					}
				}
			}

			// `function` declaration / expression (strip generics, param types, return type)
			if (tk.type == TOK_IDENT && tk.text == "function") {
				out += "function";
				int cur = i + 1;
				int nxt = next_sig(cur);
				// optional generator `*`
				if (nxt < n && toks[nxt].text == "*") {
					out += collect_range_text(cur, nxt + 1);
					cur = nxt + 1;
					nxt = next_sig(cur);
				}
				// optional function name
				if (nxt < n && toks[nxt].type == TOK_IDENT) {
					out += collect_range_text(cur, nxt + 1);
					cur = nxt + 1;
					nxt = next_sig(cur);
				}
				// optional `<T>` generics
				if (nxt < n && toks[nxt].type == TOK_PUNCT && toks[nxt].text == "<") {
					int close_a = find_matching_angle(nxt);
					if (close_a != -1) {
						emit_newlines_from_range(cur, close_a + 1);
						cur = close_a + 1;
						nxt = next_sig(cur);
					}
				}
				if (nxt < n && toks[nxt].type == TOK_PUNCT && toks[nxt].text == "(") {
					int after_p = emit_param_list(nxt, nullptr);
					int rt_check = next_sig(after_p);
					if (rt_check < n && toks[rt_check].type == TOK_PUNCT && toks[rt_check].text == ":") {
						int body_start = skip_type_expr(rt_check + 1, false, true, false, false);
						emit_newlines_from_range(after_p, body_start);
						i = body_start;
					} else {
						i = after_p;
					}
					last_sig_idx = nxt;
					continue;
				}
				last_sig_idx = i;
				i++;
				continue;
			}

			// Arrow function parameter list detection: `(<params>): RetType =>` or `<T>(<params>) =>`
			if (tk.type == TOK_PUNCT && tk.text == "(") {
				int close_p = find_matching(i, "(", ")");
				if (close_p != -1) {
					int after_p = next_sig(close_p + 1);
					// Check for `): RetType =>`
					if (after_p < n && toks[after_p].type == TOK_PUNCT && toks[after_p].text == ":") {
						int maybe_arrow = skip_type_expr(after_p + 1, false, false, true, true);
						if (maybe_arrow < n && toks[maybe_arrow].type == TOK_PUNCT && toks[maybe_arrow].text == "=>") {
							emit_param_list(i, nullptr);
							emit_newlines_from_range(close_p + 1, maybe_arrow);
							i = maybe_arrow;
							last_sig_idx = close_p;
							continue;
						}
					}
					// Check for `) =>` with typed params inside
					if (after_p < n && toks[after_p].type == TOK_PUNCT && toks[after_p].text == "=>") {
						emit_param_list(i, nullptr);
						i = close_p + 1;
						last_sig_idx = close_p;
						continue;
					}
				}
			}

			// Variable declaration tracking (`let`, `const`, `var`)
			if (tk.type == TOK_IDENT && (tk.text == "let" || tk.text == "const" || tk.text == "var")) {
				in_var_decl = true;
				in_var_pattern = false;
				var_pattern_depth = 0;
				out += tk.text;
				last_sig_idx = i;
				i++;
				continue;
			}

			if (in_var_decl && tk.type == TOK_PUNCT && (tk.text == "{" || tk.text == "[") && var_pattern_depth == 0) {
				in_var_pattern = true;
			}

			// Strip variable type annotation: `let x: Type = ...` or `const [a, b]: [number, string] = ...`
			if (in_var_decl && tk.type == TOK_PUNCT && tk.text == ":" && var_pattern_depth == 0) {
				int after_type = skip_type_expr(i + 1, true, false, false, true);
				emit_newlines_from_range(i, after_type);
				i = after_type;
				continue;
			}

			// Also strip definite assignment `!` on `let x!: Type;`
			if (in_var_decl && tk.type == TOK_PUNCT && tk.text == "!" && var_pattern_depth == 0) {
				int nxt = next_sig(i + 1);
				if (nxt < n && toks[nxt].type == TOK_PUNCT && toks[nxt].text == ":") {
					i++;
					continue;
				}
			}

			if (in_var_decl && tk.type == TOK_PUNCT && (tk.text == "=" || tk.text == ";")) {
				in_var_decl = false;
				in_var_pattern = false;
				var_pattern_depth = 0;
			}

			// Strip `as Type` / `as const` / `satisfies Type`
			if (tk.type == TOK_IDENT && (tk.text == "as" || tk.text == "satisfies")) {
				// Make sure it's not a property access like `obj.as` or object key `as:` or import alias
				bool is_prop = (last_sig_idx >= 0 && toks[last_sig_idx].text == ".");
				int nxt = next_sig(i + 1);
				bool is_key = (nxt < n && toks[nxt].text == ":");
				if (!is_prop && !is_key && last_sig_idx >= 0 &&
						(toks[last_sig_idx].type == TOK_IDENT || toks[last_sig_idx].type == TOK_NUMBER ||
								toks[last_sig_idx].type == TOK_STRING || toks[last_sig_idx].type == TOK_TEMPLATE ||
								(toks[last_sig_idx].type == TOK_PUNCT && (toks[last_sig_idx].text == ")" || toks[last_sig_idx].text == "]" || toks[last_sig_idx].text == "}" || toks[last_sig_idx].text == "!")))) {
					// Make sure we're not inside `import ... as ...`
					String tail = out.right(out.length() > 80 ? out.length() - 80 : 0);
					if (tail.find("import ") == -1 && tail.find("export {") == -1) {
						int after_type = skip_type_expr(i + 1, true, false, false, true);
						emit_newlines_from_range(i, after_type);
						i = after_type;
						continue;
					}
				}
			}

			// Strip generic type arguments on calls / `new` / arrow functions: `foo<Bar>(...)`, `new Map<K, V>()`
			if (tk.type == TOK_PUNCT && tk.text == "<" && last_sig_idx >= 0 &&
					(toks[last_sig_idx].type == TOK_IDENT || toks[last_sig_idx].text == ")" || toks[last_sig_idx].text == "]" || toks[last_sig_idx].text == "=" || toks[last_sig_idx].text == "(" || toks[last_sig_idx].text == ",")) {
				int close_a = find_matching_angle(i);
				if (close_a != -1 && looks_like_type_arg_list(i, close_a)) {
					int after_a = next_sig(close_a + 1);
					// Only strip when followed by `(`, `.`, `,`, `;`, `)` (or `>` for arrow)
					if (after_a < n && toks[after_a].type == TOK_PUNCT &&
							(toks[after_a].text == "(" || toks[after_a].text == "." ||
									toks[after_a].text == "," || toks[after_a].text == ";" ||
									toks[after_a].text == ")")) {
						// Verify it's not a comparison like `a < b, c > d` or `if (x < y)`
						if (toks[after_a].text == "(") {
							emit_newlines_from_range(i, close_a + 1);
							i = close_a + 1;
							continue;
						}
					}
				}
			}

			// Strip postfix non-null assertion `expr!` (not `!=`, `!==`, or prefix `!expr`)
			if (tk.type == TOK_PUNCT && tk.text == "!" && last_sig_idx >= 0) {
				const Token &prev = toks[last_sig_idx];
				bool is_postfix_target = (prev.type == TOK_IDENT && prev.text != "return" && prev.text != "if" && prev.text != "while" && prev.text != "throw" && prev.text != "case" && prev.text != "typeof" && prev.text != "void" && prev.text != "delete" && prev.text != "await" && prev.text != "yield" && prev.text != "new") ||
						(prev.type == TOK_PUNCT && (prev.text == ")" || prev.text == "]"));
				if (is_postfix_target && prev.end == tk.start) {
					i++;
					continue;
				}
			}

			// Default: emit token verbatim
			out += tk.text;
			last_sig_idx = i;
			if (tk.type == TOK_PUNCT && tk.text == ";") {
				pending_export = false;
			}
			i++;
		}

		(void)pending_export;
		return true;
	}
};

} // namespace

bool TSTranspiler::transpile(const String &p_ts_source, String &r_js_source, String &r_error, int &r_error_line) {
	r_error = "";
	r_error_line = 0;

	if (p_ts_source.empty() || p_ts_source.begins_with("// @godot-ts-compiled")) {
		r_js_source = p_ts_source;
		return true;
	}

	TranspilerState state(p_ts_source);
	bool ok = state.run(r_error, r_error_line);
	if (ok) {
		r_js_source = state.out;
	}
	return ok;
}
