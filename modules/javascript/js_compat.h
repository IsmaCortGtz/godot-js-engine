/**************************************************************************/
/*  js_compat.h                                                           */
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

#ifndef JS_COMPAT_H
#define JS_COMPAT_H

#include "core/color.h"
#include "core/list.h"
#include "core/math/math_defs.h"
#include "core/math/math_funcs.h"
#include "core/object.h"
#include "core/pair.h"
#include "core/script_language.h"
#include "core/ustring.h"
#include "core/variant.h"
#include "core/version.h"

// ============================================================================
// Feature Detection Flags (Godot 3.0 -> 3.7+)
// ============================================================================

#if VERSION_MINOR >= 1
#define JS_HAS_SYNTAX_HIGHLIGHTER 1
#define JS_HAS_VALIDATE_WARNINGS 1
#define JS_HAS_OBJECT_SET_INSTANCE_BINDING 1
#define JS_HAS_MULTIPLAYER_API 1
#else
#define JS_HAS_SYNTAX_HIGHLIGHTER 0
#define JS_HAS_VALIDATE_WARNINGS 0
#define JS_HAS_OBJECT_SET_INSTANCE_BINDING 0
#define JS_HAS_MULTIPLAYER_API 0
#endif

#if VERSION_MINOR >= 2
#define JS_HAS_COMPLETION_OPTION 1
#else
#define JS_HAS_COMPLETION_OPTION 0
#endif

#if VERSION_MINOR >= 6
#define JS_HAS_RES_LOAD_NO_SUBRESOURCE_CACHE 1
#else
#define JS_HAS_RES_LOAD_NO_SUBRESOURCE_CACHE 0
#endif

// ============================================================================
// Error / Warning Macros (3.0/3.1 ERR_PRINT only accepts const char *)
// ============================================================================

#if VERSION_MINOR >= 2
#define JS_ERR_PRINT(m_str) ERR_PRINT(m_str)
#define JS_WARN_PRINT(m_str) WARN_PRINT(m_str)
#define JS_ERR_FAIL_COND_MSG(m_cond, m_msg) ERR_FAIL_COND_MSG(m_cond, m_msg)
#else
#define JS_ERR_PRINT(m_str) ERR_PRINTS(m_str)
#define JS_WARN_PRINT(m_str) WARN_PRINTS(m_str)
#define JS_ERR_FAIL_COND_MSG(m_cond, m_msg) \
	do {                                    \
		if (m_cond) {                       \
			ERR_EXPLAIN(m_msg);             \
			ERR_FAIL();                     \
		}                                   \
	} while (0)
#endif

// ============================================================================
// Editor Settings Color Helper
// ============================================================================

#if VERSION_MINOR >= 7
#define JS_EDITOR_GET_COLOR(m_key) EDITOR_GET_CACHED(Color, m_key)
#else
#define JS_EDITOR_GET_COLOR(m_key) EDITOR_GET(m_key)
#endif

// ============================================================================
// RPCMode Compatibility (3.0 uses ScriptInstance::RPCMode; 3.1+ uses MultiplayerAPI::RPCMode)
// ============================================================================

#if JS_HAS_MULTIPLAYER_API
#include "core/io/multiplayer_api.h"
typedef MultiplayerAPI::RPCMode JS_RPCMode;
#define JS_RPC_MODE_DISABLED MultiplayerAPI::RPC_MODE_DISABLED
#define JS_RPC_MODE_REMOTE MultiplayerAPI::RPC_MODE_REMOTE
#define JS_RPC_MODE_MASTER MultiplayerAPI::RPC_MODE_MASTER
#define JS_RPC_MODE_PUPPET MultiplayerAPI::RPC_MODE_PUPPET
#define JS_RPC_MODE_SLAVE MultiplayerAPI::RPC_MODE_SLAVE
#define JS_RPC_MODE_REMOTESYNC MultiplayerAPI::RPC_MODE_REMOTESYNC
#define JS_RPC_MODE_SYNC MultiplayerAPI::RPC_MODE_SYNC
#define JS_RPC_MODE_MASTERSYNC MultiplayerAPI::RPC_MODE_MASTERSYNC
#define JS_RPC_MODE_PUPPETSYNC MultiplayerAPI::RPC_MODE_PUPPETSYNC
#else
typedef ScriptInstance::RPCMode JS_RPCMode;
#define JS_RPC_MODE_DISABLED ScriptInstance::RPC_MODE_DISABLED
#define JS_RPC_MODE_REMOTE ScriptInstance::RPC_MODE_REMOTE
#define JS_RPC_MODE_MASTER ScriptInstance::RPC_MODE_MASTER
#define JS_RPC_MODE_PUPPET ScriptInstance::RPC_MODE_SLAVE
#define JS_RPC_MODE_SLAVE ScriptInstance::RPC_MODE_SLAVE
#define JS_RPC_MODE_REMOTESYNC ScriptInstance::RPC_MODE_SYNC
#define JS_RPC_MODE_SYNC ScriptInstance::RPC_MODE_SYNC
#define JS_RPC_MODE_MASTERSYNC ScriptInstance::RPC_MODE_SYNC
#define JS_RPC_MODE_PUPPETSYNC ScriptInstance::RPC_MODE_SYNC
#endif

// ============================================================================
// String Helper
// ============================================================================

static _FORCE_INLINE_ String js_substr_from(const String &p_str, int p_from) {
	return p_str.substr(p_from, p_str.length() - p_from);
}

static _FORCE_INLINE_ String js_trim_prefix(const String &p_str, const String &p_prefix) {
#if VERSION_MINOR >= 1
	return p_str.trim_prefix(p_prefix);
#else
	if (p_str.begins_with(p_prefix)) {
		return p_str.substr(p_prefix.length(), p_str.length() - p_prefix.length());
	}
	return p_str;
#endif
}

// ============================================================================
// Math Fallbacks
// ============================================================================

static _FORCE_INLINE_ int64_t js_posmod(int64_t p_x, int64_t p_y) {
#if VERSION_MINOR >= 2
	return Math::posmod(p_x, p_y);
#else
	if (p_y == 0) {
		return 0;
	}
	int64_t value = p_x % p_y;
	if ((value < 0 && p_y > 0) || (value > 0 && p_y < 0)) {
		value += p_y;
	}
	return value;
#endif
}

static _FORCE_INLINE_ bool js_is_zero_approx(double p_s) {
#if VERSION_MINOR >= 2
	return Math::is_zero_approx(p_s);
#else
	return Math::absd(p_s) < CMP_EPSILON;
#endif
}

static _FORCE_INLINE_ double js_lerp_angle(double p_from, double p_to, double p_weight) {
#if VERSION_MINOR >= 2
	return Math::lerp_angle(p_from, p_to, p_weight);
#else
	double difference = Math::fmod(p_to - p_from, (double)Math_TAU);
	double distance = Math::fmod(2.0 * difference, (double)Math_TAU) - difference;
	return p_from + distance * p_weight;
#endif
}

static _FORCE_INLINE_ double js_move_toward(double p_from, double p_to, double p_delta) {
#if VERSION_MINOR >= 2
	return Math::move_toward(p_from, p_to, p_delta);
#else
	return ABS(p_to - p_from) <= p_delta ? p_to : p_from + SGN(p_to - p_from) * p_delta;
#endif
}

static _FORCE_INLINE_ double js_smoothstep(double p_from, double p_to, double p_weight) {
#if VERSION_MINOR >= 1
	return Math::smoothstep(p_from, p_to, p_weight);
#else
	if (Math::is_equal_approx((real_t)p_from, (real_t)p_to)) {
		return p_from;
	}
	double s = CLAMP((p_weight - p_from) / (p_to - p_from), 0.0, 1.0);
	return s * s * (3.0 - 2.0 * s);
#endif
}

// ============================================================================
// Variant Helpers
// ============================================================================

#if VERSION_MINOR >= 1
#define JS_NODE_GET_NODE_OR_NULL(m_node, m_path) ((m_node)->get_node_or_null(m_path))
#else
#define JS_NODE_GET_NODE_OR_NULL(m_node, m_path) (((m_node) && (m_node)->has_node(m_path)) ? (m_node)->get_node(m_path) : nullptr)
#endif

static _FORCE_INLINE_ String js_object_to_string(Object *p_obj) {
#if VERSION_MINOR >= 2
	return p_obj->to_string();
#else
	if (!p_obj) {
		return String("[null]");
	}
	return "[" + p_obj->get_class() + ":" + itos(p_obj->get_instance_id()) + "]";
#endif
}

static _FORCE_INLINE_ bool js_object_has_signal(Object *p_obj, const StringName &p_signal) {
#if VERSION_MINOR >= 2
	return p_obj->has_signal(p_signal);
#else
	if (ClassDB::has_signal(p_obj->get_class_name(), p_signal)) {
		return true;
	}
	return (bool)p_obj->call("has_user_signal", p_signal);
#endif
}

static _FORCE_INLINE_ bool js_variant_is_instance_valid(const Variant &p_v) {
#if VERSION_MINOR >= 4
	ObjectID id = p_v.get_object_instance_id();
	return id != 0 && ObjectDB::get_instance(id) != nullptr;
#else
	Object *obj = p_v;
	return obj != nullptr && ObjectDB::instance_validate(obj);
#endif
}

static inline bool _js_variant_deep_equal_fallback(const Variant &p_a, const Variant &p_b, bool p_approx, int p_depth) {
	if (p_depth > 1024) {
		return false;
	}
	if (p_a.get_type() != p_b.get_type()) {
		return false;
	}
	switch (p_a.get_type()) {
		case Variant::REAL: {
			double da = p_a;
			double db = p_b;
			if (p_approx) {
				return Math::is_equal_approx((real_t)da, (real_t)db);
			}
			return da == db;
		}
		case Variant::ARRAY: {
			Array aa = p_a;
			Array ab = p_b;
			if (aa.size() != ab.size()) {
				return false;
			}
			for (int i = 0; i < aa.size(); i++) {
				if (!_js_variant_deep_equal_fallback(aa[i], ab[i], p_approx, p_depth + 1)) {
					return false;
				}
			}
			return true;
		}
		case Variant::DICTIONARY: {
			Dictionary da = p_a;
			Dictionary db = p_b;
			if (da.size() != db.size()) {
				return false;
			}
			Array keys = da.keys();
			for (int i = 0; i < keys.size(); i++) {
				const Variant &k = keys[i];
				if (!db.has(k)) {
					return false;
				}
				if (!_js_variant_deep_equal_fallback(da[k], db[k], p_approx, p_depth + 1)) {
					return false;
				}
			}
			return true;
		}
		default:
			return p_a == p_b;
	}
}

static _FORCE_INLINE_ bool js_variant_deep_equal(const Variant &p_a, const Variant &p_b, bool p_approx) {
#if VERSION_MINOR >= 7
	return p_a.deep_equal(p_b, 0, p_approx);
#elif VERSION_MINOR >= 5
	if (!p_approx) {
		return p_a.deep_equal(p_b, 0);
	}
	return _js_variant_deep_equal_fallback(p_a, p_b, true, 0);
#else
	return _js_variant_deep_equal_fallback(p_a, p_b, p_approx, 0);
#endif
}

static inline void js_get_variant_constants(Variant::Type p_vt, List<Pair<StringName, Variant>> *r_consts) {
#if VERSION_MINOR >= 1
	List<StringName> names;
	Variant::get_constants_for_type(p_vt, &names);
	for (List<StringName>::Element *E = names.front(); E; E = E->next()) {
		bool valid = false;
		Variant cv = Variant::get_constant_value(p_vt, E->get(), &valid);
		if (valid) {
			r_consts->push_back(Pair<StringName, Variant>(E->get(), cv));
		}
	}
#else
	switch (p_vt) {
		case Variant::VECTOR2: {
			r_consts->push_back(Pair<StringName, Variant>("ZERO", Vector2(0, 0)));
			r_consts->push_back(Pair<StringName, Variant>("ONE", Vector2(1, 1)));
			r_consts->push_back(Pair<StringName, Variant>("INF", Vector2(Math_INF, Math_INF)));
			r_consts->push_back(Pair<StringName, Variant>("LEFT", Vector2(-1, 0)));
			r_consts->push_back(Pair<StringName, Variant>("RIGHT", Vector2(1, 0)));
			r_consts->push_back(Pair<StringName, Variant>("UP", Vector2(0, -1)));
			r_consts->push_back(Pair<StringName, Variant>("DOWN", Vector2(0, 1)));
		} break;
		case Variant::VECTOR3: {
			r_consts->push_back(Pair<StringName, Variant>("ZERO", Vector3(0, 0, 0)));
			r_consts->push_back(Pair<StringName, Variant>("ONE", Vector3(1, 1, 1)));
			r_consts->push_back(Pair<StringName, Variant>("INF", Vector3(Math_INF, Math_INF, Math_INF)));
			r_consts->push_back(Pair<StringName, Variant>("LEFT", Vector3(-1, 0, 0)));
			r_consts->push_back(Pair<StringName, Variant>("RIGHT", Vector3(1, 0, 0)));
			r_consts->push_back(Pair<StringName, Variant>("UP", Vector3(0, 1, 0)));
			r_consts->push_back(Pair<StringName, Variant>("DOWN", Vector3(0, -1, 0)));
			r_consts->push_back(Pair<StringName, Variant>("FORWARD", Vector3(0, 0, -1)));
			r_consts->push_back(Pair<StringName, Variant>("BACK", Vector3(0, 0, 1)));
		} break;
		case Variant::TRANSFORM2D: {
			r_consts->push_back(Pair<StringName, Variant>("IDENTITY", Transform2D()));
			r_consts->push_back(Pair<StringName, Variant>("FLIP_X", Transform2D(-1, 0, 0, 1, 0, 0)));
			r_consts->push_back(Pair<StringName, Variant>("FLIP_Y", Transform2D(1, 0, 0, -1, 0, 0)));
		} break;
		case Variant::BASIS: {
			r_consts->push_back(Pair<StringName, Variant>("IDENTITY", Basis()));
			r_consts->push_back(Pair<StringName, Variant>("FLIP_X", Basis(-1, 0, 0, 0, 1, 0, 0, 0, 1)));
			r_consts->push_back(Pair<StringName, Variant>("FLIP_Y", Basis(1, 0, 0, 0, -1, 0, 0, 0, 1)));
			r_consts->push_back(Pair<StringName, Variant>("FLIP_Z", Basis(1, 0, 0, 0, 1, 0, 0, 0, -1)));
		} break;
		case Variant::TRANSFORM: {
			r_consts->push_back(Pair<StringName, Variant>("IDENTITY", Transform()));
			r_consts->push_back(Pair<StringName, Variant>("FLIP_X", Transform(Basis(-1, 0, 0, 0, 1, 0, 0, 0, 1), Vector3(0, 0, 0))));
			r_consts->push_back(Pair<StringName, Variant>("FLIP_Y", Transform(Basis(1, 0, 0, 0, -1, 0, 0, 0, 1), Vector3(0, 0, 0))));
			r_consts->push_back(Pair<StringName, Variant>("FLIP_Z", Transform(Basis(1, 0, 0, 0, 1, 0, 0, 0, -1), Vector3(0, 0, 0))));
		} break;
		case Variant::QUAT: {
			r_consts->push_back(Pair<StringName, Variant>("IDENTITY", Quat()));
		} break;
		case Variant::COLOR: {
			static const char *color_names[] = {
				"aliceblue", "antiquewhite", "aqua", "aquamarine", "azure", "beige", "bisque", "black",
				"blanchedalmond", "blue", "blueviolet", "brown", "burlywood", "cadetblue", "chartreuse",
				"chocolate", "coral", "cornflower", "cornsilk", "crimson", "cyan", "darkblue", "darkcyan",
				"darkgoldenrod", "darkgray", "darkgreen", "darkkhaki", "darkmagenta", "darkolivegreen",
				"darkorange", "darkorchid", "darkred", "darksalmon", "darkseagreen", "darkslateblue",
				"darkslategray", "darkturquoise", "darkviolet", "deeppink", "deepskyblue", "dimgray",
				"dodgerblue", "firebrick", "floralwhite", "forestgreen", "fuchsia", "gainsboro",
				"ghostwhite", "gold", "goldenrod", "gray", "green", "greenyellow", "honeydew", "hotpink",
				"indianred", "indigo", "ivory", "khaki", "lavender", "lavenderblush", "lawngreen",
				"lemonchiffon", "lightblue", "lightcoral", "lightcyan", "lightgoldenrod", "lightgray",
				"lightgreen", "lightpink", "lightsalmon", "lightseagreen", "lightskyblue", "lightslategray",
				"lightsteelblue", "lightyellow", "lime", "limegreen", "linen", "magenta", "maroon",
				"mediumaquamarine", "mediumblue", "mediumorchid", "mediumpurple", "mediumseagreen",
				"mediumslateblue", "mediumspringgreen", "mediumturquoise", "mediumvioletred", "midnightblue",
				"mintcream", "mistyrose", "moccasin", "navajowhite", "navyblue", "oldlace", "olive",
				"olivedrab", "orange", "orangered", "orchid", "palegoldenrod", "palegreen", "paleturquoise",
				"palevioletred", "papayawhip", "peachpuff", "peru", "pink", "plum", "powderblue", "purple",
				"rebeccapurple", "red", "rosybrown", "royalblue", "saddlebrown", "salmon", "sandybrown",
				"seagreen", "seashell", "sienna", "silver", "skyblue", "slateblue", "slategray", "snow",
				"springgreen", "steelblue", "tan", "teal", "thistle", "tomato", "turquoise",
				"violet", "webgray", "webgreen", "webmaroon", "webpurple", "wheat", "white", "whitesmoke",
				"yellow", "yellowgreen",
				nullptr
			};
			for (int i = 0; color_names[i]; i++) {
				r_consts->push_back(Pair<StringName, Variant>(color_names[i], Color::named(color_names[i])));
			}
			// Color::named("transparent") does not exist in Godot 3.0.
			r_consts->push_back(Pair<StringName, Variant>("transparent", Color(1, 1, 1, 0)));
		} break;
		default:
			break;
	}
#endif
}

#endif // JS_COMPAT_H
