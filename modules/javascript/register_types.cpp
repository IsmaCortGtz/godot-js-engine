/**************************************************************************/
/*  register_types.cpp                                                    */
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

#include "register_types.h"

#include "core/class_db.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "js_compat.h"
#include "js_script.h"
#include "js_script_language.h"

#ifdef TOOLS_ENABLED
#include "editor/editor_node.h"
#include "editor/js_editor_plugin.h"
#if JS_HAS_SYNTAX_HIGHLIGHTER
#include "editor/js_highlighter.h"
#endif
#include "editor/plugins/script_editor_plugin.h"
#endif

static JSScriptLanguage *script_language_js = nullptr;
static TSScriptLanguage *script_language_ts = nullptr;

#if VERSION_MINOR >= 1
static Ref<ResourceFormatLoaderJSScript> resource_loader_js;
static Ref<ResourceFormatSaverJSScript> resource_saver_js;
static Ref<ResourceFormatLoaderTSScript> resource_loader_ts;
static Ref<ResourceFormatSaverTSScript> resource_saver_ts;
#else
static ResourceFormatLoaderJSScript *resource_loader_js = nullptr;
static ResourceFormatSaverJSScript *resource_saver_js = nullptr;
static ResourceFormatLoaderTSScript *resource_loader_ts = nullptr;
static ResourceFormatSaverTSScript *resource_saver_ts = nullptr;
#endif

#ifdef TOOLS_ENABLED
static void _js_editor_init() {
	Ref<EditorExportJS> js_export;
	js_export.instance();
	EditorExport::get_singleton()->add_export_plugin(js_export);

	JSEditorPlugin *plugin = memnew(JSEditorPlugin(EditorNode::get_singleton()));
	EditorNode::get_singleton()->add_editor_plugin(plugin);
}
#endif

void register_javascript_types() {
	ClassDB::register_class<JSScript>();
	ClassDB::register_class<TSScript>();

	script_language_js = memnew(JSScriptLanguage);
	ScriptServer::register_language(script_language_js);

	script_language_ts = memnew(TSScriptLanguage);
	ScriptServer::register_language(script_language_ts);

#if VERSION_MINOR >= 1
	resource_loader_js.instance();
	ResourceLoader::add_resource_format_loader(resource_loader_js);

	resource_saver_js.instance();
	ResourceSaver::add_resource_format_saver(resource_saver_js);

	resource_loader_ts.instance();
	ResourceLoader::add_resource_format_loader(resource_loader_ts);

	resource_saver_ts.instance();
	ResourceSaver::add_resource_format_saver(resource_saver_ts);
#else
	resource_loader_js = memnew(ResourceFormatLoaderJSScript);
	ResourceLoader::add_resource_format_loader(resource_loader_js);

	resource_saver_js = memnew(ResourceFormatSaverJSScript);
	ResourceSaver::add_resource_format_saver(resource_saver_js);

	resource_loader_ts = memnew(ResourceFormatLoaderTSScript);
	ResourceLoader::add_resource_format_loader(resource_loader_ts);

	resource_saver_ts = memnew(ResourceFormatSaverTSScript);
	ResourceSaver::add_resource_format_saver(resource_saver_ts);
#endif

#ifdef TOOLS_ENABLED
#if JS_HAS_SYNTAX_HIGHLIGHTER
	ScriptEditor::register_create_syntax_highlighter_function(JSSyntaxHighlighter::create);
#endif
	EditorNode::add_init_callback(_js_editor_init);
#endif
}

void unregister_javascript_types() {
	if (script_language_ts) {
		ScriptServer::unregister_language(script_language_ts);
		memdelete(script_language_ts);
		script_language_ts = nullptr;
	}
	if (script_language_js) {
		ScriptServer::unregister_language(script_language_js);
		memdelete(script_language_js);
		script_language_js = nullptr;
	}

#if VERSION_MINOR >= 1
	ResourceLoader::remove_resource_format_loader(resource_loader_js);
	resource_loader_js.unref();
	ResourceSaver::remove_resource_format_saver(resource_saver_js);
	resource_saver_js.unref();

	ResourceLoader::remove_resource_format_loader(resource_loader_ts);
	resource_loader_ts.unref();
	ResourceSaver::remove_resource_format_saver(resource_saver_ts);
	resource_saver_ts.unref();
#else
	if (resource_loader_js) {
		memdelete(resource_loader_js);
		resource_loader_js = nullptr;
	}
	if (resource_saver_js) {
		memdelete(resource_saver_js);
		resource_saver_js = nullptr;
	}
	if (resource_loader_ts) {
		memdelete(resource_loader_ts);
		resource_loader_ts = nullptr;
	}
	if (resource_saver_ts) {
		memdelete(resource_saver_ts);
		resource_saver_ts = nullptr;
	}
#endif
}
