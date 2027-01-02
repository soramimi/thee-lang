#include <cmath>
#include "theefunc.h"
#include "theecalc.h"

namespace theelang {

Variant lib_std_exit(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 1) {
		cx->push_error("exit() takes exactly one argument");
		return {};
	}
	auto code = eval_argument(cx, args.front());
	if (cx->has_error()) return {};
	if (code.is_monostate()) {
		cx->push_error("Expected an exit code");
		return {};
	}
	auto status = code.to_i64(cx);
	if (cx->has_error()) return {};
	if (code.is_f64() && std::get<double>(code.value) != static_cast<double>(status)) {
		cx->push_error("Exit code must be an integer");
		return {};
	}
	if (status < 0 || status > 255) {
		cx->push_error("Exit code out of range (0 to 255): " + std::to_string(status));
		return {};
	}
	throw ExitRequest{status};
}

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

static Variant resized_bytes(Context *cx, const std::vector<Statement> &args, bool append)
{
	if (args.size() != 2) {
		cx->push_error(append ? "append() takes two arguments" : "resize() takes two arguments");
		return {};
	}
	auto src = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	if (!src.is_bytes()) {
		cx->push_error(append ? "append() requires bytes" : "resize() requires bytes");
		return {};
	}
	auto const &in = std::get<ByteArray>(src.value);
	auto arg = eval_argument(cx, args[1]);
	if (cx->has_error()) return {};
	if (!args[1].instructions.empty()) cx->location = args[1].instructions.front().location;
	auto tail = std::get_if<ByteArray>(&arg.value);
	uint8_t byte = 0;
	int64_t length;
	if (append) {
		if (!tail) {
			auto value = convert_byte(cx, arg);
			if (!value) return {};
			byte = *value;
		}
		size_t extra = tail ? tail->size() : 1;
		if (extra > INT64_MAX - in.size()) {
			cx->push_error("Invalid bytes length");
			return {};
		}
		length = static_cast<int64_t>(in.size()) + static_cast<int64_t>(extra);
	} else {
		if (!arg.is_i64()) {
			cx->push_error("resize() length must be i64");
			return {};
		}
		length = std::get<int64_t>(arg.value);
	}
	auto result = make_bytes(cx, length, 0);
	if (cx->has_error()) return {};
	auto &out = std::get<ByteArray>(result.value);
	auto count = std::min(in.size(), out.size());
	if (count) std::memcpy(out.data(), in.data(), count);
	if (append) {
		if (!tail) out.set(count, byte);
		else if (tail->size()) std::memcpy(out.data() + count, tail->data(), tail->size());
	}
	return result;
}

Variant lib_std_resize(Context *cx, const std::vector<Statement> &args)
{
	return resized_bytes(cx, args, false);
}

Variant lib_std_append(Context *cx, const std::vector<Statement> &args)
{
	return resized_bytes(cx, args, true);
}

Variant lib_std_hex(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 1) {
		cx->push_error("hex() takes exactly one argument");
		return {};
	}
	auto value = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	if (!value.is_bytes()) {
		cx->push_error("hex() requires bytes");
		return {};
	}
	auto const &bytes = std::get<ByteArray>(value.value);
	static constexpr char digits[] = "0123456789abcdef";
	std::string text;
	if (bytes.size() > text.max_size() / 2) {
		cx->push_error("Hex string too long");
		return {};
	}
	try {
		text.resize(bytes.size() * 2);
		for (size_t i = 0; i < bytes.size(); ++i) {
			auto byte = bytes.at(i);
			text[2*i] = digits[byte >> 4];
			text[2*i+1] = digits[byte & 15];
		}
		return text;
	} catch (const std::bad_alloc &) {
		cx->push_error("Cannot allocate hex string");
		return {};
	}
}

Variant lib_std_unhex(Context *cx, const std::vector<Statement> &args)
{
	if (args.size() != 1) {
		cx->push_error("unhex() takes exactly one argument");
		return {};
	}
	auto view = require_strview_argument(cx, args.front());
	if (cx->has_error()) return {};
	if (!view) {
		cx->push_error("unhex() requires a string or strview");
		return {};
	}
	auto text = *view->bytes();
	if (text.size() % 2) {
		cx->push_error("unhex() requires an even number of digits");
		return {};
	}
	auto result = make_bytes(cx, static_cast<int64_t>(text.size()/2), 0);
	if (cx->has_error()) return {};
	auto &out = std::get<ByteArray>(result.value);
	for (size_t i = 0; i < out.size(); ++i) {
		auto first = text.data() + 2*i;
		uint8_t byte;
		auto parsed = std::from_chars(first, first + 2, byte, 16);
		if (parsed.ec != std::errc{} || parsed.ptr != first + 2) {
			cx->push_error("Invalid hex digit at offset " + std::to_string(parsed.ptr - text.data()));
			return {};
		}
		out.set(i, byte);
	}
	return result;
}

static Variant transfer_bytes(Context *cx, const std::vector<Statement> &args, bool reading)
{
	if (args.size() != 1) {
		cx->push_error(reading ? "read_bytes() takes one argument" : "write_bytes() takes one argument");
		return {};
	}
	auto buffer = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	if (!buffer.is_bytes()) {
		cx->push_error(reading ? "read_bytes() requires bytes" : "write_bytes() requires bytes");
		return {};
	}
	auto &bytes = std::get<ByteArray>(buffer.value);
	if (!bytes.size()) return int64_t{0};
	if (reading ? !cx->read_bytes : !cx->write_bytes) {
		cx->push_error(reading ? "No byte reader configured" : "No byte writer configured");
		return {};
	}
	int64_t count;
	try {
		count = reading ? cx->read_bytes(bytes.data(), bytes.size())
						: cx->write_bytes(bytes.data(), bytes.size());
	} catch (const std::exception &) {
		cx->push_error(reading ? "Byte read failed" : "Byte write failed");
		return {};
	}
	if (count < 0 || static_cast<uint64_t>(count) > bytes.size()) {
		cx->push_error(reading ? "Byte read failed" : "Byte write failed");
		return {};
	}
	return count;
}

Variant lib_std_read_bytes(Context *cx, const std::vector<Statement> &args)
{
	return transfer_bytes(cx, args, true);
}

Variant lib_std_write_bytes(Context *cx, const std::vector<Statement> &args)
{
	return transfer_bytes(cx, args, false);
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

