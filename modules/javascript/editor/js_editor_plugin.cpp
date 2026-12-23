/**************************************************************************/
/*  js_editor_plugin.cpp                                                  */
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

#include "js_editor_plugin.h"

#include "../dts_generator.h"
#include "../ts_transpiler.h"
#include "core/os/file_access.h"
#include "editor/editor_file_system.h"
#include "editor/editor_node.h"

void EditorExportJS::_export_file(const String &p_path, const String &p_type, const Set<String> &p_features) {
	// Never ship TypeScript declaration files in exported games
	if (p_path.ends_with(".d.ts")) {
		skip();
		return;
	}

	// Transpile .ts/.mts to plain JS when exporting so runtime startup is instant
	if (p_path.ends_with(".ts") || p_path.ends_with(".mts")) {
		Vector<uint8_t> data = FileAccess::get_file_as_array(p_path);
		if (data.empty()) {
			return;
		}
		String ts_src;
		ts_src.parse_utf8((const char *)data.ptr(), data.size());
		String js_out;
		String err_msg;
		int err_line = 0;
		if (TSTranspiler::transpile(ts_src, js_out, err_msg, err_line)) {
			String tagged = "// @godot-ts-compiled\n" + js_out;
			CharString utf8 = tagged.utf8();
			Vector<uint8_t> out_bytes;
			out_bytes.resize(utf8.length());
			if (utf8.length() > 0) {
				memcpy(out_bytes.ptrw(), utf8.get_data(), utf8.length());
			}
			// Keep the same path so scene/script references stay valid; TSTranspiler skips already-compiled files.
			add_file(p_path, out_bytes, true);
		}
	}
}

void JSEditorPlugin::_bind_methods() {
	ClassDB::bind_method(D_METHOD("_generate_dts", "ud"), &JSEditorPlugin::_generate_dts);
	ClassDB::bind_method(D_METHOD("_generate_configs", "ud"), &JSEditorPlugin::_generate_configs);
}

void JSEditorPlugin::_generate_dts(const Variant &p_ud) {
	Error err = DTSGenerator::generate("res://godot.d.ts");
	if (err == OK) {
		print_line("Generated res://godot.d.ts successfully.");
		if (EditorFileSystem::get_singleton()) {
			EditorFileSystem::get_singleton()->scan_changes();
		}
	} else {
		ERR_PRINT("Failed to generate res://godot.d.ts");
	}
}

void JSEditorPlugin::_generate_configs(const Variant &p_ud) {
	Error e1 = DTSGenerator::generate_tsconfig("res://");
	Error e2 = DTSGenerator::generate_jsconfig("res://");
	if (e1 == OK && e2 == OK) {
		print_line("Generated res://tsconfig.json and res://jsconfig.json successfully.");
		if (EditorFileSystem::get_singleton()) {
			EditorFileSystem::get_singleton()->scan_changes();
		}
	} else {
		ERR_PRINT("Failed to generate tsconfig.json / jsconfig.json");
	}
}

JSEditorPlugin::JSEditorPlugin(EditorNode *p_editor) :
		editor(p_editor) {
	add_tool_menu_item("Generate TypeScript Definitions (godot.d.ts)", this, "_generate_dts");
	add_tool_menu_item("Generate tsconfig.json / jsconfig.json", this, "_generate_configs");
}
