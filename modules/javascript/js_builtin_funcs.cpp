/**************************************************************************/
/*  js_builtin_funcs.cpp                                                  */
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

#include "js_builtin_funcs.h"

#include "core/class_db.h"
#include "core/func_ref.h"
#include "core/io/json.h"
#include "core/io/marshalls.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object.h"
#include "core/os/os.h"
#include "core/print_string.h"
#include "core/reference.h"
#include "core/script_language.h"
#include "core/variant_parser.h"
#include "js_compat.h"

const char *JSBuiltinFuncs::get_func_name(Function p_func) {
	switch (p_func) {
		case MATH_SIN: return "sin";
		case MATH_COS: return "cos";
		case MATH_TAN: return "tan";
		case MATH_SINH: return "sinh";
		case MATH_COSH: return "cosh";
		case MATH_TANH: return "tanh";
		case MATH_ASIN: return "asin";
		case MATH_ACOS: return "acos";
		case MATH_ATAN: return "atan";
		case MATH_ATAN2: return "atan2";
		case MATH_SQRT: return "sqrt";
		case MATH_FMOD: return "fmod";
		case MATH_FPOSMOD: return "fposmod";
		case MATH_POSMOD: return "posmod";
		case MATH_FLOOR: return "floor";
		case MATH_CEIL: return "ceil";
		case MATH_ROUND: return "round";
		case MATH_ABS: return "abs";
		case MATH_SIGN: return "sign";
		case MATH_POW: return "pow";
		case MATH_LOG: return "log";
		case MATH_EXP: return "exp";
		case MATH_ISNAN: return "is_nan";
		case MATH_ISINF: return "is_inf";
		case MATH_ISEQUALAPPROX: return "is_equal_approx";
		case MATH_ISZEROAPPROX: return "is_zero_approx";
		case MATH_EASE: return "ease";
		case MATH_DECIMALS: return "decimals";
		case MATH_STEP_DECIMALS: return "step_decimals";
		case MATH_STEPIFY: return "stepify";
		case MATH_LERP: return "lerp";
		case MATH_LERP_ANGLE: return "lerp_angle";
		case MATH_INVERSE_LERP: return "inverse_lerp";
		case MATH_RANGE_LERP: return "range_lerp";
		case MATH_SMOOTHSTEP: return "smoothstep";
		case MATH_MOVE_TOWARD: return "move_toward";
		case MATH_DECTIME: return "dectime";
		case MATH_RANDOMIZE: return "randomize";
		case MATH_RAND: return "randi";
		case MATH_RANDF: return "randf";
		case MATH_RANDOM: return "rand_range";
		case MATH_SEED: return "seed";
		case MATH_RANDSEED: return "rand_seed";
		case MATH_DEG2RAD: return "deg2rad";
		case MATH_RAD2DEG: return "rad2deg";
		case MATH_LINEAR2DB: return "linear2db";
		case MATH_DB2LINEAR: return "db2linear";
		case MATH_POLAR2CARTESIAN: return "polar2cartesian";
		case MATH_CARTESIAN2POLAR: return "cartesian2polar";
		case MATH_WRAP: return "wrapi";
		case MATH_WRAPF: return "wrapf";
		case LOGIC_MAX: return "max";
		case LOGIC_MIN: return "min";
		case LOGIC_CLAMP: return "clamp";
		case LOGIC_NEAREST_PO2: return "nearest_po2";
		case OBJ_WEAKREF: return "weakref";
		case FUNC_FUNCREF: return "funcref";
		case TYPE_CONVERT: return "convert";
		case TYPE_OF: return "typeof";
		case TYPE_EXISTS: return "type_exists";
		case TEXT_CHAR: return "char";
		case TEXT_ORD: return "ord";
		case TEXT_STR: return "str";
		case TEXT_PRINT: return "print";
		case TEXT_PRINT_TABBED: return "printt";
		case TEXT_PRINT_SPACED: return "prints";
		case TEXT_PRINTERR: return "printerr";
		case TEXT_PRINTRAW: return "printraw";
		case TEXT_PRINT_DEBUG: return "print_debug";
		case PUSH_ERROR: return "push_error";
		case PUSH_WARNING: return "push_warning";
		case VAR_TO_STR: return "var2str";
		case STR_TO_VAR: return "str2var";
		case VAR_TO_BYTES: return "var2bytes";
		case BYTES_TO_VAR: return "bytes2var";
		case GEN_RANGE: return "range";
		case RESOURCE_LOAD: return "load";
		case INST2DICT: return "inst2dict";
		case DICT2INST: return "dict2inst";
		case VALIDATE_JSON: return "validate_json";
		case PARSE_JSON: return "parse_json";
		case TO_JSON: return "to_json";
		case HASH: return "hash";
		case COLOR8: return "Color8";
		case COLORN: return "ColorN";
		case INSTANCE_FROM_ID: return "instance_from_id";
		case LEN: return "len";
		case IS_INSTANCE_VALID: return "is_instance_valid";
		case DEEP_EQUAL: return "deep_equal";
		case FUNC_MAX:
			break;
	}
	return "";
}

#define JS_BF_NEED_ARGS(m_count)                                         \
	if (p_arg_count < (m_count)) {                                       \
		r_error.error = Variant::CallError::CALL_ERROR_TOO_FEW_ARGUMENTS; \
		r_error.argument = (m_count);                                    \
		return;                                                          \
	}

void JSBuiltinFuncs::call(Function p_func, const Variant **p_args, int p_arg_count, Variant &r_ret, Variant::CallError &r_error) {
	r_error.error = Variant::CallError::CALL_OK;
	r_ret = Variant();

	switch (p_func) {
		case MATH_SIN:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::sin((double)*p_args[0]);
			break;
		case MATH_COS:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::cos((double)*p_args[0]);
			break;
		case MATH_TAN:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::tan((double)*p_args[0]);
			break;
		case MATH_SINH:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::sinh((double)*p_args[0]);
			break;
		case MATH_COSH:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::cosh((double)*p_args[0]);
			break;
		case MATH_TANH:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::tanh((double)*p_args[0]);
			break;
		case MATH_ASIN:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::asin((double)*p_args[0]);
			break;
		case MATH_ACOS:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::acos((double)*p_args[0]);
			break;
		case MATH_ATAN:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::atan((double)*p_args[0]);
			break;
		case MATH_ATAN2:
			JS_BF_NEED_ARGS(2);
			r_ret = Math::atan2((double)*p_args[0], (double)*p_args[1]);
			break;
		case MATH_SQRT:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::sqrt((double)*p_args[0]);
			break;
		case MATH_FMOD:
			JS_BF_NEED_ARGS(2);
			r_ret = Math::fmod((double)*p_args[0], (double)*p_args[1]);
			break;
		case MATH_FPOSMOD:
			JS_BF_NEED_ARGS(2);
			r_ret = Math::fposmod((double)*p_args[0], (double)*p_args[1]);
			break;
		case MATH_POSMOD:
			JS_BF_NEED_ARGS(2);
			r_ret = Math::posmod((int64_t)*p_args[0], (int64_t)*p_args[1]);
			break;
		case MATH_FLOOR:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::floor((double)*p_args[0]);
			break;
		case MATH_CEIL:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::ceil((double)*p_args[0]);
			break;
		case MATH_ROUND:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::round((double)*p_args[0]);
			break;
		case MATH_ABS:
			JS_BF_NEED_ARGS(1);
			if (p_args[0]->get_type() == Variant::INT) {
				int64_t v = *p_args[0];
				r_ret = v < 0 ? -v : v;
			} else {
				r_ret = Math::absd((double)*p_args[0]);
			}
			break;
		case MATH_SIGN:
			JS_BF_NEED_ARGS(1);
			if (p_args[0]->get_type() == Variant::INT) {
				int64_t v = *p_args[0];
				r_ret = v < 0 ? -1 : (v > 0 ? 1 : 0);
			} else {
				double v = *p_args[0];
				r_ret = v < 0.0 ? -1.0 : (v > 0.0 ? 1.0 : 0.0);
			}
			break;
		case MATH_POW:
			JS_BF_NEED_ARGS(2);
			r_ret = Math::pow((double)*p_args[0], (double)*p_args[1]);
			break;
		case MATH_LOG:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::log((double)*p_args[0]);
			break;
		case MATH_EXP:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::exp((double)*p_args[0]);
			break;
		case MATH_ISNAN:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::is_nan((double)*p_args[0]);
			break;
		case MATH_ISINF:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::is_inf((double)*p_args[0]);
			break;
		case MATH_ISEQUALAPPROX:
			JS_BF_NEED_ARGS(2);
			r_ret = Math::is_equal_approx((double)*p_args[0], (double)*p_args[1]);
			break;
		case MATH_ISZEROAPPROX:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::is_zero_approx((double)*p_args[0]);
			break;
		case MATH_EASE:
			JS_BF_NEED_ARGS(2);
			r_ret = Math::ease((double)*p_args[0], (double)*p_args[1]);
			break;
		case MATH_DECIMALS:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::step_decimals((double)*p_args[0]);
			break;
		case MATH_STEP_DECIMALS:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::step_decimals((double)*p_args[0]);
			break;
		case MATH_STEPIFY:
			JS_BF_NEED_ARGS(2);
			r_ret = Math::stepify((double)*p_args[0], (double)*p_args[1]);
			break;
		case MATH_LERP:
			JS_BF_NEED_ARGS(3);
			if (p_args[0]->get_type() == Variant::INT || p_args[0]->get_type() == Variant::REAL) {
				r_ret = Math::lerp((double)*p_args[0], (double)*p_args[1], (double)*p_args[2]);
			} else {
				Variant::interpolate(*p_args[0], *p_args[1], (double)*p_args[2], r_ret);
			}
			break;
		case MATH_LERP_ANGLE:
			JS_BF_NEED_ARGS(3);
			r_ret = js_lerp_angle((double)*p_args[0], (double)*p_args[1], (double)*p_args[2]);
			break;
		case MATH_INVERSE_LERP:
			JS_BF_NEED_ARGS(3);
			r_ret = Math::inverse_lerp((double)*p_args[0], (double)*p_args[1], (double)*p_args[2]);
			break;
		case MATH_RANGE_LERP:
			JS_BF_NEED_ARGS(5);
			r_ret = Math::range_lerp((double)*p_args[0], (double)*p_args[1], (double)*p_args[2], (double)*p_args[3], (double)*p_args[4]);
			break;
		case MATH_SMOOTHSTEP:
			JS_BF_NEED_ARGS(3);
			r_ret = js_smoothstep((double)*p_args[0], (double)*p_args[1], (double)*p_args[2]);
			break;
		case MATH_MOVE_TOWARD:
			JS_BF_NEED_ARGS(3);
			r_ret = js_move_toward((double)*p_args[0], (double)*p_args[1], (double)*p_args[2]);
			break;
		case MATH_DECTIME:
			JS_BF_NEED_ARGS(3);
			r_ret = Math::dectime((double)*p_args[0], (double)*p_args[1], (double)*p_args[2]);
			break;
		case MATH_RANDOMIZE:
			Math::randomize();
			break;
		case MATH_RAND:
			r_ret = Math::rand();
			break;
		case MATH_RANDF:
			r_ret = Math::randf();
			break;
		case MATH_RANDOM:
			JS_BF_NEED_ARGS(2);
			r_ret = Math::random((double)*p_args[0], (double)*p_args[1]);
			break;
		case MATH_SEED:
			JS_BF_NEED_ARGS(1);
			Math::seed((uint64_t)*p_args[0]);
			break;
		case MATH_RANDSEED: {
			JS_BF_NEED_ARGS(1);
			uint64_t seed = (uint64_t)*p_args[0];
			int val = Math::rand_from_seed(&seed);
			Array arr;
			arr.push_back(val);
			arr.push_back(seed);
			r_ret = arr;
		} break;
		case MATH_DEG2RAD:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::deg2rad((double)*p_args[0]);
			break;
		case MATH_RAD2DEG:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::rad2deg((double)*p_args[0]);
			break;
		case MATH_LINEAR2DB:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::linear2db((double)*p_args[0]);
			break;
		case MATH_DB2LINEAR:
			JS_BF_NEED_ARGS(1);
			r_ret = Math::db2linear((double)*p_args[0]);
			break;
		case MATH_POLAR2CARTESIAN:
			JS_BF_NEED_ARGS(2);
			r_ret = Vector2(Math::cos((double)*p_args[1]), Math::sin((double)*p_args[1])) * (double)*p_args[0];
			break;
		case MATH_CARTESIAN2POLAR: {
			JS_BF_NEED_ARGS(2);
			double x = *p_args[0];
			double y = *p_args[1];
			r_ret = Vector2(Math::sqrt(x * x + y * y), Math::atan2(y, x));
		} break;
		case MATH_WRAP:
			JS_BF_NEED_ARGS(3);
			r_ret = Math::wrapi((int64_t)*p_args[0], (int64_t)*p_args[1], (int64_t)*p_args[2]);
			break;
		case MATH_WRAPF:
			JS_BF_NEED_ARGS(3);
			r_ret = Math::wrapf((double)*p_args[0], (double)*p_args[1], (double)*p_args[2]);
			break;
		case LOGIC_MAX:
			JS_BF_NEED_ARGS(2);
			r_ret = ((double)*p_args[0] > (double)*p_args[1]) ? *p_args[0] : *p_args[1];
			break;
		case LOGIC_MIN:
			JS_BF_NEED_ARGS(2);
			r_ret = ((double)*p_args[0] < (double)*p_args[1]) ? *p_args[0] : *p_args[1];
			break;
		case LOGIC_CLAMP:
			JS_BF_NEED_ARGS(3);
			if (p_args[0]->get_type() == Variant::INT && p_args[1]->get_type() == Variant::INT && p_args[2]->get_type() == Variant::INT) {
				r_ret = CLAMP((int64_t)*p_args[0], (int64_t)*p_args[1], (int64_t)*p_args[2]);
			} else {
				r_ret = CLAMP((double)*p_args[0], (double)*p_args[1], (double)*p_args[2]);
			}
			break;
		case LOGIC_NEAREST_PO2:
			JS_BF_NEED_ARGS(1);
			r_ret = next_power_of_2((uint32_t)(int64_t)*p_args[0]);
			break;
		case OBJ_WEAKREF: {
			JS_BF_NEED_ARGS(1);
			if (p_args[0]->get_type() == Variant::OBJECT) {
				Object *obj = *p_args[0];
				if (obj) {
					Ref<WeakRef> wr = memnew(WeakRef);
					Reference *ref = Object::cast_to<Reference>(obj);
					if (ref) {
						wr->set_ref(Ref<Reference>(ref));
					} else {
						wr->set_obj(obj);
					}
					r_ret = wr;
				}
			}
		} break;
		case FUNC_FUNCREF: {
			JS_BF_NEED_ARGS(2);
			Object *obj = *p_args[0];
			StringName fn = *p_args[1];
			Ref<FuncRef> fr = memnew(FuncRef);
			fr->set_instance(obj);
			fr->set_function(fn);
			r_ret = fr;
		} break;
		case TYPE_CONVERT: {
			JS_BF_NEED_ARGS(2);
			int type = (int)*p_args[1];
			if (type >= 0 && type < Variant::VARIANT_MAX) {
				Variant::CallError ce;
				const Variant *a[1] = { p_args[0] };
				r_ret = Variant::construct(Variant::Type(type), a, 1, ce);
			}
		} break;
		case TYPE_OF:
			JS_BF_NEED_ARGS(1);
			r_ret = (int)p_args[0]->get_type();
			break;
		case TYPE_EXISTS:
			JS_BF_NEED_ARGS(1);
			r_ret = ClassDB::class_exists(*p_args[0]);
			break;
		case TEXT_CHAR: {
			JS_BF_NEED_ARGS(1);
			CharType c[2] = { (CharType)(int64_t)*p_args[0], 0 };
			r_ret = String(c);
		} break;
		case TEXT_ORD: {
			JS_BF_NEED_ARGS(1);
			String s = *p_args[0];
			r_ret = s.length() > 0 ? (int64_t)s[0] : (int64_t)0;
		} break;
		case TEXT_STR: {
			String s;
			for (int i = 0; i < p_arg_count; i++) {
				s += p_args[i]->operator String();
			}
			r_ret = s;
		} break;
		case TEXT_PRINT: {
			String s;
			for (int i = 0; i < p_arg_count; i++) {
				s += p_args[i]->operator String();
			}
			print_line(s);
		} break;
		case TEXT_PRINT_TABBED: {
			String s;
			for (int i = 0; i < p_arg_count; i++) {
				if (i > 0) {
					s += "\t";
				}
				s += p_args[i]->operator String();
			}
			print_line(s);
		} break;
		case TEXT_PRINT_SPACED: {
			String s;
			for (int i = 0; i < p_arg_count; i++) {
				if (i > 0) {
					s += " ";
				}
				s += p_args[i]->operator String();
			}
			print_line(s);
		} break;
		case TEXT_PRINTERR: {
			String s;
			for (int i = 0; i < p_arg_count; i++) {
				s += p_args[i]->operator String();
			}
			JS_ERR_PRINT(s);
		} break;
		case TEXT_PRINTRAW: {
			String s;
			for (int i = 0; i < p_arg_count; i++) {
				s += p_args[i]->operator String();
			}
			OS::get_singleton()->print("%s", s.utf8().get_data());
		} break;
		case TEXT_PRINT_DEBUG: {
			String s;
			for (int i = 0; i < p_arg_count; i++) {
				s += p_args[i]->operator String();
			}
			print_line(s);
		} break;
		case PUSH_ERROR:
			JS_BF_NEED_ARGS(1);
			JS_ERR_PRINT(p_args[0]->operator String());
			break;
		case PUSH_WARNING:
			JS_BF_NEED_ARGS(1);
			JS_WARN_PRINT(p_args[0]->operator String());
			break;
		case VAR_TO_STR: {
			JS_BF_NEED_ARGS(1);
			String vars;
			VariantWriter::write_to_string(*p_args[0], vars);
			r_ret = vars;
		} break;
		case STR_TO_VAR: {
			JS_BF_NEED_ARGS(1);
			VariantParser::StreamString ss;
			ss.s = *p_args[0];
			String errs;
			int line;
			VariantParser::parse(&ss, r_ret, errs, line);
		} break;
		case VAR_TO_BYTES: {
			JS_BF_NEED_ARGS(1);
			bool full_objects = p_arg_count > 1 ? (bool)*p_args[1] : false;
			int len = 0;
			Error err = encode_variant(*p_args[0], nullptr, len, full_objects);
			if (err == OK) {
				PoolByteArray barr;
				barr.resize(len);
				PoolByteArray::Write w = barr.write();
				encode_variant(*p_args[0], w.ptr(), len, full_objects);
				r_ret = barr;
			}
		} break;
		case BYTES_TO_VAR: {
			JS_BF_NEED_ARGS(1);
			bool allow_objects = p_arg_count > 1 ? (bool)*p_args[1] : false;
			PoolByteArray barr = *p_args[0];
			PoolByteArray::Read r = barr.read();
			decode_variant(r_ret, r.ptr(), barr.size(), nullptr, allow_objects);
		} break;
		case GEN_RANGE: {
			JS_BF_NEED_ARGS(1);
			Array arr;
			if (p_arg_count == 1) {
				int64_t end = *p_args[0];
				for (int64_t i = 0; i < end; i++) {
					arr.push_back(i);
				}
			} else if (p_arg_count == 2) {
				int64_t start = *p_args[0];
				int64_t end = *p_args[1];
				for (int64_t i = start; i < end; i++) {
					arr.push_back(i);
				}
			} else {
				int64_t start = *p_args[0];
				int64_t end = *p_args[1];
				int64_t step = *p_args[2];
				if (step > 0) {
					for (int64_t i = start; i < end; i += step) {
						arr.push_back(i);
					}
				} else if (step < 0) {
					for (int64_t i = start; i > end; i += step) {
						arr.push_back(i);
					}
				}
			}
			r_ret = arr;
		} break;
		case RESOURCE_LOAD: {
			JS_BF_NEED_ARGS(1);
			String path = *p_args[0];
			RES res = ResourceLoader::load(path);
			r_ret = res;
		} break;
		case INST2DICT: {
			JS_BF_NEED_ARGS(1);
			Object *obj = *p_args[0];
			if (obj && obj->get_script_instance()) {
				Dictionary d;
				d["@path"] = obj->get_script_instance()->get_script()->get_path();
				List<PropertyInfo> plist;
				obj->get_script_instance()->get_property_list(&plist);
				for (List<PropertyInfo>::Element *E = plist.front(); E; E = E->next()) {
					if (E->get().usage & PROPERTY_USAGE_STORAGE) {
						d[E->get().name] = obj->get(E->get().name);
					}
				}
				r_ret = d;
			}
		} break;
		case DICT2INST: {
			JS_BF_NEED_ARGS(1);
			Dictionary d = *p_args[0];
			if (d.has("@path")) {
				String path = d["@path"];
				Ref<Script> s = ResourceLoader::load(path);
				if (s.is_valid()) {
					StringName base = s->get_instance_base_type();
					Object *obj = ClassDB::instance(base);
					if (obj) {
						obj->set_script(s.get_ref_ptr());
						Array keys = d.keys();
						for (int i = 0; i < keys.size(); i++) {
							String k = keys[i];
							if (k != "@path" && k != "@subpath") {
								obj->set(k, d[keys[i]]);
							}
						}
						r_ret = obj;
					}
				}
			}
		} break;
		case VALIDATE_JSON: {
			JS_BF_NEED_ARGS(1);
			String errs;
			int err_line = 0;
			Variant res;
			Error err = JSON::parse(*p_args[0], res, errs, err_line);
			r_ret = err == OK ? String("") : (vformat("Line %d: %s", err_line, errs));
		} break;
		case PARSE_JSON: {
			JS_BF_NEED_ARGS(1);
			String errs;
			int err_line = 0;
			Variant res;
			Error err = JSON::parse(*p_args[0], res, errs, err_line);
			if (err == OK) {
				r_ret = res;
			} else {
				JS_ERR_PRINT(vformat("Error parsing JSON at line %d: %s", err_line, errs));
			}
		} break;
		case TO_JSON:
			JS_BF_NEED_ARGS(1);
			r_ret = JSON::print(*p_args[0]);
			break;
		case HASH:
			JS_BF_NEED_ARGS(1);
			r_ret = (int64_t)p_args[0]->hash();
			break;
		case COLOR8: {
			JS_BF_NEED_ARGS(3);
			int r8 = *p_args[0];
			int g8 = *p_args[1];
			int b8 = *p_args[2];
			int a8 = p_arg_count > 3 ? (int)*p_args[3] : 255;
			r_ret = Color(r8 / 255.0f, g8 / 255.0f, b8 / 255.0f, a8 / 255.0f);
		} break;
		case COLORN: {
			JS_BF_NEED_ARGS(1);
			String name = *p_args[0];
			float alpha = p_arg_count > 1 ? (float)*p_args[1] : 1.0f;
			Color c = Color::named(name);
			c.a = alpha;
			r_ret = c;
		} break;
		case INSTANCE_FROM_ID: {
			JS_BF_NEED_ARGS(1);
			ObjectID id = (ObjectID)(uint64_t)*p_args[0];
			Object *obj = ObjectDB::get_instance(id);
			r_ret = obj;
		} break;
		case LEN: {
			JS_BF_NEED_ARGS(1);
			switch (p_args[0]->get_type()) {
				case Variant::STRING:
					r_ret = ((String)*p_args[0]).length();
					break;
				case Variant::DICTIONARY:
					r_ret = ((Dictionary)*p_args[0]).size();
					break;
				case Variant::ARRAY:
					r_ret = ((Array)*p_args[0]).size();
					break;
				case Variant::POOL_BYTE_ARRAY:
					r_ret = ((PoolByteArray)*p_args[0]).size();
					break;
				case Variant::POOL_INT_ARRAY:
					r_ret = ((PoolIntArray)*p_args[0]).size();
					break;
				case Variant::POOL_REAL_ARRAY:
					r_ret = ((PoolRealArray)*p_args[0]).size();
					break;
				case Variant::POOL_STRING_ARRAY:
					r_ret = ((PoolStringArray)*p_args[0]).size();
					break;
				case Variant::POOL_VECTOR2_ARRAY:
					r_ret = ((PoolVector2Array)*p_args[0]).size();
					break;
				case Variant::POOL_VECTOR3_ARRAY:
					r_ret = ((PoolVector3Array)*p_args[0]).size();
					break;
				case Variant::POOL_COLOR_ARRAY:
					r_ret = ((PoolColorArray)*p_args[0]).size();
					break;
				default:
					r_ret = 0;
					break;
			}
		} break;
		case IS_INSTANCE_VALID: {
			JS_BF_NEED_ARGS(1);
			if (p_args[0]->get_type() != Variant::OBJECT) {
				r_ret = false;
			} else {
				r_ret = js_variant_is_instance_valid(*p_args[0]);
			}
		} break;
		case DEEP_EQUAL: {
			JS_BF_NEED_ARGS(2);
			bool approx = p_arg_count > 2 ? (bool)*p_args[2] : false;
			r_ret = js_variant_deep_equal(*p_args[0], *p_args[1], approx);
		} break;
		case FUNC_MAX:
			break;
	}
}

MethodInfo JSBuiltinFuncs::get_info(Function p_func) {
	MethodInfo mi;
	mi.name = get_func_name(p_func);
	switch (p_func) {
		case MATH_SIN:
		case MATH_COS:
		case MATH_TAN:
		case MATH_SINH:
		case MATH_COSH:
		case MATH_TANH:
		case MATH_ASIN:
		case MATH_ACOS:
		case MATH_ATAN:
		case MATH_SQRT:
		case MATH_FLOOR:
		case MATH_CEIL:
		case MATH_ROUND:
		case MATH_LOG:
		case MATH_EXP:
		case MATH_DEG2RAD:
		case MATH_RAD2DEG:
		case MATH_LINEAR2DB:
		case MATH_DB2LINEAR:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "x"));
			mi.return_val.type = Variant::REAL;
			break;
		case MATH_ATAN2:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "y"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "x"));
			mi.return_val.type = Variant::REAL;
			break;
		case MATH_FMOD:
		case MATH_FPOSMOD:
		case MATH_POW:
		case MATH_EASE:
		case MATH_STEPIFY:
		case MATH_RANDOM:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "a"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "b"));
			mi.return_val.type = Variant::REAL;
			break;
		case MATH_POSMOD:
			mi.arguments.push_back(PropertyInfo(Variant::INT, "a"));
			mi.arguments.push_back(PropertyInfo(Variant::INT, "b"));
			mi.return_val.type = Variant::INT;
			break;
		case MATH_ABS:
		case MATH_SIGN:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "s"));
			mi.return_val.type = Variant::REAL;
			break;
		case MATH_ISNAN:
		case MATH_ISINF:
		case MATH_ISZEROAPPROX:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "s"));
			mi.return_val.type = Variant::BOOL;
			break;
		case MATH_ISEQUALAPPROX:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "a"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "b"));
			mi.return_val.type = Variant::BOOL;
			break;
		case MATH_DECIMALS:
		case MATH_STEP_DECIMALS:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "step"));
			mi.return_val.type = Variant::INT;
			break;
		case MATH_LERP:
			mi.arguments.push_back(PropertyInfo(Variant::NIL, "from"));
			mi.arguments.push_back(PropertyInfo(Variant::NIL, "to"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "weight"));
			mi.return_val.type = Variant::NIL;
			break;
		case MATH_LERP_ANGLE:
		case MATH_INVERSE_LERP:
		case MATH_SMOOTHSTEP:
		case MATH_MOVE_TOWARD:
		case MATH_DECTIME:
		case MATH_WRAPF:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "a"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "b"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "c"));
			mi.return_val.type = Variant::REAL;
			break;
		case MATH_RANGE_LERP:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "value"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "istart"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "istop"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "ostart"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "ostop"));
			mi.return_val.type = Variant::REAL;
			break;
		case MATH_RANDOMIZE:
			break;
		case MATH_RAND:
			mi.return_val.type = Variant::INT;
			break;
		case MATH_RANDF:
			mi.return_val.type = Variant::REAL;
			break;
		case MATH_SEED:
			mi.arguments.push_back(PropertyInfo(Variant::INT, "seed"));
			break;
		case MATH_RANDSEED:
			mi.arguments.push_back(PropertyInfo(Variant::INT, "seed"));
			mi.return_val.type = Variant::ARRAY;
			break;
		case MATH_POLAR2CARTESIAN:
		case MATH_CARTESIAN2POLAR:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "a"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "b"));
			mi.return_val.type = Variant::VECTOR2;
			break;
		case MATH_WRAP:
			mi.arguments.push_back(PropertyInfo(Variant::INT, "value"));
			mi.arguments.push_back(PropertyInfo(Variant::INT, "min"));
			mi.arguments.push_back(PropertyInfo(Variant::INT, "max"));
			mi.return_val.type = Variant::INT;
			break;
		case LOGIC_MAX:
		case LOGIC_MIN:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "a"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "b"));
			mi.return_val.type = Variant::REAL;
			break;
		case LOGIC_CLAMP:
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "value"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "min"));
			mi.arguments.push_back(PropertyInfo(Variant::REAL, "max"));
			mi.return_val.type = Variant::REAL;
			break;
		case LOGIC_NEAREST_PO2:
			mi.arguments.push_back(PropertyInfo(Variant::INT, "value"));
			mi.return_val.type = Variant::INT;
			break;
		case RESOURCE_LOAD:
			mi.arguments.push_back(PropertyInfo(Variant::STRING, "path"));
			mi.return_val.type = Variant::OBJECT;
			mi.return_val.class_name = "Resource";
			break;
		case TO_JSON:
			mi.arguments.push_back(PropertyInfo(Variant::NIL, "value"));
			mi.return_val.type = Variant::STRING;
			break;
		case PARSE_JSON:
			mi.arguments.push_back(PropertyInfo(Variant::STRING, "json"));
			mi.return_val.type = Variant::NIL;
			break;
		case VALIDATE_JSON:
			mi.arguments.push_back(PropertyInfo(Variant::STRING, "json"));
			mi.return_val.type = Variant::STRING;
			break;
		case IS_INSTANCE_VALID:
			mi.arguments.push_back(PropertyInfo(Variant::OBJECT, "instance"));
			mi.return_val.type = Variant::BOOL;
			break;
		case LEN:
			mi.arguments.push_back(PropertyInfo(Variant::NIL, "what"));
			mi.return_val.type = Variant::INT;
			break;
		case TYPE_OF:
			mi.arguments.push_back(PropertyInfo(Variant::NIL, "what"));
			mi.return_val.type = Variant::INT;
			break;
		case TYPE_EXISTS:
			mi.arguments.push_back(PropertyInfo(Variant::STRING, "type"));
			mi.return_val.type = Variant::BOOL;
			break;
		default:
			mi.flags |= METHOD_FLAG_VARARG;
			break;
	}
	return mi;
}
