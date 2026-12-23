#include "theefunc.h"
#include <cmath>

namespace theelang {

Variant lib_math_sqrt(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 1) {
		cx->push_error("sqrt() takes exactly one argument");
		return {};
	}
	Variant arg1 = eval_argument(cx, args.front());
	if (cx->has_error()) return {};
	double v = arg1.to_f64(cx);
	if (cx->has_error()) return {};
	if (v < 0.0) {
		cx->push_error("Cannot take square root of negative number");
		return std::nan("");
	}
	return std::sqrt(v);
}

Variant lib_math_hypot(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 2) {
		cx->push_error("hypot() takes exactly two arguments");
		return {};
	}
	Variant arg1 = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	double x = arg1.to_f64(cx);
	if (cx->has_error()) return {};
	Variant arg2 = eval_argument(cx, args[1]);
	if (cx->has_error()) return {};
	double y = arg2.to_f64(cx);
	if (cx->has_error()) return {};
	return std::hypot(x, y);
}

std::string sprint_(Context *cx, const std::vector<Statement> &args, bool ln)
{
	std::string line;
	for (size_t i = 0; i < args.size(); i++) {
		Variant arg = eval_argument(cx, args[i]);
		if (cx->has_error()) return {};
		if (arg.is_bytes()) {
			cx->push_error("Cannot implicitly format bytes as text");
			return {};
		}
		if (i != 0) {
			line += ' ';
		}
		if (arg.is_string() || arg.is_strview()) {
			line.append(*arg.to_strview().bytes());
		} else {
			line += arg.to_stdstring();
		}
	}
	if (ln) {
		line += '\n';
	}
	return line;
}

Variant lib_std_clone(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 1) {
		cx->push_error("clone() takes exactly one argument");
		return {};
	}
	auto source = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	if (!source.is_bytes()) {
		cx->push_error("clone() requires bytes");
		return {};
	}
	try {
		return std::get<ByteArray>(source.value).clone();
	} catch (const std::bad_alloc &) {
		cx->push_error("Cannot allocate bytes");
		return {};
	}
}

Variant lib_std_fill(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 2) {
		cx->push_error("fill() takes exactly two arguments");
		return {};
	}
	auto target = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	if (!target.is_bytes()) {
		cx->push_error("fill() requires bytes as its first argument");
		return {};
	}
	auto value = eval_argument(cx, args[1]);
	if (cx->has_error()) return {};
	if (!args[1].instructions.empty()) cx->location = args[1].instructions.front().location;
	auto byte = convert_byte(cx, value);
	if (byte) std::get<ByteArray>(target.value).fill(*byte);
	return {};
}

Variant lib_std_string(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 1) {
		cx->push_error("string() takes exactly one argument");
		return {};
	}
	auto source = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	if (!source.is_bytes()) {
		cx->push_error("string() requires bytes");
		return {};
	}
	try {
		return std::get<ByteArray>(source.value).to_string();
	} catch (const std::length_error &) {
		cx->push_error("Invalid string length");
	} catch (const std::bad_alloc &) {
		cx->push_error("Cannot allocate string");
	}
	return {};
}

Variant lib_std_bytes(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 1 && args.size() != 2) {
		cx->push_error("bytes() takes one or two arguments");
		return {};
	}
	auto source = eval_argument(cx, args.front());
	if (!args.front().instructions.empty()) cx->location = args.front().instructions.front().location;
	if (cx->has_error()) return {};
	if (args.size() == 1 && (source.is_string() || source.is_strview())) {
		try {
			return ByteArray(*source.to_strview().bytes());
		} catch (const std::length_error &) {
			cx->push_error("Invalid bytes length");
		} catch (const std::bad_alloc &) {
			cx->push_error("Cannot allocate bytes");
		}
		return {};
	}
	if (!source.is_i64() || std::get<int64_t>(source.value) < 0) {
		cx->push_error("bytes() length must be a non-negative i64");
		return {};
	}
	uint8_t initial = 0;
	if (args.size() == 2) {
		auto value = eval_argument(cx, args[1]);
		if (cx->has_error()) return {};
		if (!args[1].instructions.empty()) cx->location = args[1].instructions.front().location;
		auto byte = convert_byte(cx, value);
		if (!byte) return {};
		initial = *byte;
	}
	return make_bytes(cx, std::get<int64_t>(source.value), initial);
}

Variant lib_std_copy(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 2) {
		cx->push_error("copy() takes exactly two arguments");
		return {};
	}
	auto dst = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	if (!dst.is_bytes()) {
		cx->push_error("copy() destination must be bytes");
		return {};
	}
	auto src = eval_argument(cx, args[1]);
	if (cx->has_error()) return {};
	if (!src.is_bytes()) {
		cx->push_error("copy() source must be bytes");
		return {};
	}
	auto &out = std::get<ByteArray>(dst.value);
	auto const &in = std::get<ByteArray>(src.value);
	auto count = std::min(out.size(), in.size());
	if (count) std::memmove(out.data(), in.data(), count);
	return static_cast<int64_t>(count);
}

Variant lib_std_len(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 1) {
		cx->push_error("len() takes exactly one argument");
		return {};
	}
	auto arg = eval_argument(cx, args.front());
	if (cx->has_error()) return {};
	size_t size;
	if (arg.is_bytes()) {
		size = std::get<ByteArray>(arg.value).size();
	} else if (auto view = arg.to_strview()) {
		size = view.bytes()->size();
	} else {
		cx->push_error("len() requires a string, strview or bytes");
		return {};
	}
	if (size > std::numeric_limits<int64_t>::max()) {
		cx->push_error("String length exceeds i64 range");
		return {};
	}
	return static_cast<int64_t>(size);
}

Variant lib_std_slice(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 3) {
		cx->push_error("slice() takes exactly three arguments");
		return {};
	}
	auto argument_error = [&](size_t i, std::string const &message) {
		if (!args[i].instructions.empty()) cx->location = args[i].instructions.front().location;
		cx->push_error("slice() argument " + std::to_string(i + 1) + ": " + message);
	};
	auto type_name = [](Variant const &v) -> std::string {
		if (v.is_bytes()) return "bytes";
		if (v.is_bool()) return "bool";
		if (v.is_i64()) return "i64";
		if (v.is_f64()) return "f64";
		if (v.is_string()) return "string";
		if (v.is_strview()) return "strview";
		return "void";
	};
	auto source = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	auto array = std::get_if<ByteArray>(&source.value);
	if (!array && !source.is_string() && !source.is_strview()) {
		argument_error(0, "expected string, strview or bytes, got " + type_name(source));
		return {};
	}
	auto s = source.to_strview();
	const size_t length = array ? array->size() : s.bytes()->size();
	size_t indices[2];
	for (size_t i = 1; i <= 2; ++i) {
		auto arg = eval_argument(cx, args[i]);
		if (cx->has_error()) return {};
		if (!arg.is_i64()) {
			argument_error(i, "expected i64, got " + type_name(arg));
			return {};
		}
		auto index = std::get<int64_t>(arg.value);
		if (index < 0) {
			argument_error(i, "negative index " + std::to_string(index));
			return {};
		}
		indices[i - 1] = std::min<uint64_t>(index, length);
	}
	if (array) return array->slice(indices[0], indices[1]);
	return s.slice(indices[0], indices[1]);
}

Variant lib_std_print(Context *cx, const std::vector<Statement> &args)
{
	std::string line = sprint_(cx, args, false);
	fwrite(line.c_str(), 1, line.size(), stdout);
	return (int64_t)line.size();
}

Variant lib_std_println(Context *cx, const std::vector<Statement> &args)
{
	std::string line = sprint_(cx, args, true);
	fwrite(line.c_str(), 1, line.size(), stdout);
	return (int64_t)line.size();
}

Variant lib_std_eprint(Context *cx, const std::vector<Statement> &args)
{
	std::string line = sprint_(cx, args, false);
	fwrite(line.c_str(), 1, line.size(), stderr);
	return (int64_t)line.size();
}

Variant lib_std_eprintln(Context *cx, const std::vector<Statement> &args)
{
	std::string line = sprint_(cx, args, true);
	fwrite(line.c_str(), 1, line.size(), stderr);
	return (int64_t)line.size();
}

std::string printf_(Context *cx, const std::vector<Statement> &args)
{
	if (args.empty()) {
		cx->push_error("printf() requires at least one argument");
		return {};
	}
	auto format = require_strview_argument(cx, args[0]);
	if (cx->has_error()) return {};
	if (!format) {
		cx->push_error("First argument of printf must be a string");
		return {};
	}
	auto bytes = format->bytes();
	if (!bytes) {
		cx->push_error("Invalid strview");
		return {};
	}
	// The formatter looks ahead past a trailing '%' for a second '%'.
	std::string terminated(*bytes);
	fmt f(terminated);
	for (size_t i = 1; i < args.size(); i++) {
		Variant arg = eval_argument(cx, args[i]);
		if (cx->has_error()) return {};
		if (arg.is_bytes()) {
			cx->push_error("Cannot implicitly format bytes as text");
			return {};
		}
		// Non-string format specifiers may require a NUL-terminated argument.
		f.arg(arg.to_stdstring());
	}
	return f.str();
}

Variant lib_std_printf(Context *cx, const std::vector<Statement> &args)
{
	std::string line = printf_(cx, args);
	fwrite(line.c_str(), 1, line.size(), stdout);
	return (int64_t)line.size();
}

Variant lib_std_eprintf(Context *cx, const std::vector<Statement> &args)
{
	std::string line = printf_(cx, args);
	fwrite(line.c_str(), 1, line.size(), stderr);
	return (int64_t)line.size();
}

Variant lib_std_sprintf(Context *cx, const std::vector<Statement> &args)
{
	return Variant(printf_(cx, args));
}

} // namespace theelang

