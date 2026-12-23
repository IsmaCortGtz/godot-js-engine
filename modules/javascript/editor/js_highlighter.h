/**************************************************************************/
/*  js_highlighter.h                                                      */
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

#ifndef JS_HIGHLIGHTER_H
#define JS_HIGHLIGHTER_H

#include "../js_compat.h"

#if JS_HAS_SYNTAX_HIGHLIGHTER
#include "scene/gui/text_edit.h"

class JSSyntaxHighlighter : public SyntaxHighlighter {
	Color font_color;
	Color symbol_color;
	Color keyword_color;
	Color control_flow_color;
	Color function_color;
	Color function_definition_color;
	Color number_color;
	Color comment_color;
	Color string_color;
	Color base_type_color;
	Color engine_type_color;
	Color user_type_color;
	Color member_color;

public:
	static SyntaxHighlighter *create();

	virtual void _update_cache();
	virtual Map<int, TextEdit::HighlighterInfo> _get_line_syntax_highlighting(int p_line);

#if VERSION_MINOR == 1
	virtual String get_name() { return "JavaScript / TypeScript"; }
#else
	virtual String get_name() const { return "JavaScript / TypeScript"; }
#endif
	virtual List<String> get_supported_languages();
};
#endif // JS_HAS_SYNTAX_HIGHLIGHTER

#endif // JS_HIGHLIGHTER_H
