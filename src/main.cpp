
#include <iostream>
#include <algorithm>
#include <iterator>
#include <unordered_set>
#include <optional>
#include <vector>
#include <functional>
#include <climits>
#include <cstring>
#include <cmath>
#include <cstdint>
#include <charconv>
#include <system_error>
#include <limits>
#include <gtest/gtest.h>
#include <variant>
#include <memory>
#include <fmt.h>
#include "toi.h"
#include "joinpath.h"
#include "checked_operator.h"

struct SourceLocation {
	size_t offset = 0;
	size_t line = 0;
	size_t column = 0;
};

struct CallSite {
	std::string name;
	SourceLocation location;
};

struct Error : SourceLocation {
	std::string what_;
	std::vector<CallSite> calls;
	std::string what() const { return what_; }
};

class Statement;
class Variant;
class Context;

int parse_number(Context *cx, char const *begin, char const *end, double *out);
int scan_space(Context *cx, char const *begin, char const *end);
static inline int scan_space(Context *cx, std::string_view s)
{
	return scan_space(cx, s.data(), s.data() + s.size());
}

enum class VariableType { Auto, I64, F64, String, StringView };
struct Variable;

class Symbol {
public:
	std::string name;
	std::weak_ptr<Variable> lvalue;
	Symbol() = default;
	Symbol(std::string_view s)
		: name(s)
	{
	}
};

class CallFunction {
public:
	SourceLocation location;
	std::string symbol;
	std::vector<Statement> args;
	bool standalone = false;
};

class Block;

struct Parameter {
	VariableType type;
	std::string name;
};

class Function {
public:
	std::vector<Parameter> parameters;
	std::optional<VariableType> return_type; // nullopt means void
	SourceLocation location;
	std::string symbol;
	std::shared_ptr<Block> block;
	Function() = default;
	Function(std::string_view s, std::shared_ptr<Block> b)
		: symbol(s)
		, block(b)
	{
	}
};

class Define {
public:
	std::string name;
	VariableType type = VariableType::Auto;
	std::shared_ptr<Variant> value;
	Define() = default;
	Define(std::string_view s)
		: name(s)
	{
	}
};

class String {
public:
	std::shared_ptr<const std::string> string_;
	String() = default;
	String(std::string s)
		: string_(std::make_shared<const std::string>(std::move(s)))
	{
	}
	size_t size() const
	{
		return string_ ? string_->size() : 0;
	}
	bool empty() const
	{
		return size() == 0;
	}
	std::string to_stdstring() const
	{
		return string_ ? *string_ : std::string();
	}
	operator bool () const
	{
		return (bool)string_;
	}
};

class StringView {
	std::shared_ptr<const std::string> string_;
	size_t offset_ = 0;
	size_t length_ = 0;
public:
	StringView() = default;
	StringView(std::shared_ptr<const std::string> s, size_t off, size_t len)
		: string_(std::move(s)), offset_(off), length_(len)
	{
		if (!*this) string_.reset();
	}
	StringView(String const &s)
		: StringView(s.string_, 0, s.size())
	{
	}
	explicit operator bool() const
	{
		return string_ && offset_ <= string_->size() && length_ <= string_->size() - offset_;
	}
	std::optional<std::string_view> bytes() const
	{
		if (!*this) return std::nullopt;
		return std::string_view(*string_).substr(offset_, length_);
	}
	StringView slice(size_t start, size_t stop) const
	{
		if (!*this) return {};
		stop = std::min(stop, length_);
		start = std::min(start, stop);
		return StringView(string_, offset_ + start, stop - start);
	}
};

class Variant {
public:
	std::variant<std::monostate, double, int64_t, String, StringView, Symbol, std::shared_ptr<Define>, std::shared_ptr<Statement>, std::shared_ptr<CallFunction>> value;
	Variant()
	{
	}
	Variant(double v) : value(v) {}
	Variant(int64_t v) : value(v) {}
	Variant(std::string s) : value(String{std::move(s)}) {}
	Variant(StringView s) : value(s) {}
	Variant(Symbol const &s) : value(s) {}
	Variant(std::shared_ptr<Statement> st) : value(st) {}
	Variant(std::shared_ptr<CallFunction> func) : value(func) {}
	Variant(std::shared_ptr<Define> def) : value(def) {}
	bool is_monostate() const
	{
		return std::holds_alternative<std::monostate>(value);
	}
	bool is_f64() const
	{
		return std::holds_alternative<double>(value);
	}
	bool is_i64() const
	{
		return std::holds_alternative<int64_t>(value);
	}
	bool is_string() const
	{
		return std::holds_alternative<String>(value);
	}
	bool is_strview() const
	{
		return std::holds_alternative<StringView>(value);
	}
	bool is_symbol() const
	{
		return std::holds_alternative<Symbol>(value);
	}
	bool validate_text(Context *cx) const;
	std::string to_stdstring() const;
	StringView to_strview() const;
	double to_f64(Context *cx) const;
	int64_t to_i64(Context *cx) const;
};

struct Variable {
	VariableType type;
	Variant value;
};

class Context {
public:
	using Scope = std::unordered_map<std::string, std::shared_ptr<Variable>>;
	Scope variables;
	std::vector<Scope> local_scopes;

	Scope &current_scope()
	{
		return local_scopes.empty() ? variables : local_scopes.back();
	}
	std::shared_ptr<Variable> find_variable(std::string const &name) const
	{
		for (auto scope = local_scopes.rbegin(); scope != local_scopes.rend(); ++scope) {
			auto it = scope->find(name);
			if (it != scope->end()) return it->second;
		}
		auto it = variables.find(name);
		return it == variables.end() ? nullptr : it->second;
	}
	std::optional<Error> error;
	SourceLocation location;
	std::vector<CallSite> calls;
	size_t source_size = 0;
	std::vector<size_t> line_starts;

	void begin_source(std::string_view source)
	{
		source_size = source.size();
		line_starts = {0};
		for (size_t i = 0; i < source.size(); ++i) {
			if (source[i] == '\n') line_starts.push_back(i + 1);
		}
		location = {0, 1, 1};
	}
	void locate(size_t remaining)
	{
		if (line_starts.empty() || remaining > source_size) return;
		size_t offset = source_size - remaining;
		auto next = std::upper_bound(line_starts.begin(), line_starts.end(), offset);
		location = {offset, size_t(next - line_starts.begin()), offset - next[-1] + 1};
	}
	std::string diagnostic() const
	{
		if (!error) return {};
		auto position = [](SourceLocation const &loc) {
			return std::to_string(loc.line) + ":" + std::to_string(loc.column);
		};
		std::string message = position(*error) + ": " + error->what();
		for (auto const &call : error->calls) {
			message += "\n  " + call.name + " called at " + position(call.location);
		}
		return message;
	}
	int breakable = 0;
	Function const *parsing_function = nullptr;
	size_t call_depth = 0;
	size_t max_call_depth = 64;
	void push_error(std::string_view msg)
	{
		if (has_error()) return;
		Error e;
		static_cast<SourceLocation &>(e) = location;
		e.calls = calls;
		e.what_ = msg;
		error = e;
	}
	bool has_error() const
	{
		return error.has_value();
	}
	std::string what_error() const
	{
		if (error.has_value()) {
			return error->what();
		}
		return {};
	}
	void set_variable(std::string_view name, Variant const &value)
	{
		auto type = value.is_i64() ? VariableType::I64 :
					value.is_f64() ? VariableType::F64 :
					value.is_string() ? VariableType::String :
					value.is_strview() ? VariableType::StringView : VariableType::Auto;
		variables[std::string(name)] = std::make_shared<Variable>(Variable{type, value});
	}
	void set_auto_variable(std::string_view name, Variant const &value)
	{
		variables[std::string(name)] = std::make_shared<Variable>(Variable{VariableType::Auto, value});
	}
	Variant get_variable(std::string_view name) const
	{
		auto variable = find_variable(std::string(name));
		return variable ? variable->value : Variant{};
	}

	std::unordered_map<std::string, Function> functions;
};

bool Variant::validate_text(Context *cx) const
{
	if ((is_string() || is_strview()) && !to_strview()) {
		cx->push_error("Invalid strview");
		return false;
	}
	return true;
}

std::string Variant::to_stdstring() const
{
	if (is_string() || is_strview()) {
		return std::string(to_strview().bytes().value());
	}
	if (is_f64()) {
		std::string out(50, '\0');
		for (;;) {
			auto [end, ec] = std::to_chars(out.data(), out.data() + out.size(),
										  std::get<double>(value), std::chars_format::fixed, 6);
			if (ec == std::errc{}) {
				out.resize(end - out.data());
				return out;
			}
			if (ec != std::errc::value_too_large) {
				throw std::system_error(std::make_error_code(ec));
			}
			out.resize(out.size() * 2);
		}
	}
	if (is_i64()) {
		char out[50];
		auto result = std::to_chars(out, out + sizeof(out), std::get<int64_t>(value));
		if (result.ec == std::errc{}) {
			return std::string(out, result.ptr);
		}
	}
	return {};
}

StringView Variant::to_strview() const
{
	if (is_string()) {
		String const &s = std::get<String>(value);
		return StringView(s);
	}
	if (is_strview()) {
		return std::get<StringView>(value);
	}
	return {};
}

double Variant::to_f64(Context *cx) const
{
	if (is_f64()) {
		return std::get<double>(value);
	}
	if (is_i64()) {
		return static_cast<double>(std::get<int64_t>(value));
	}
	if (is_string() || is_strview()) {
		if (!validate_text(cx)) return std::nan("");
		double val = 0;
		auto s = *to_strview().bytes();
		int n;
		
		n = parse_number(cx, s.data(), s.data() + s.size(), &val);
		if (n == 0 && !cx->has_error()) {
			cx->push_error("Invalid floating-point number");
		}
		if (n > 0) {
			s.remove_prefix(n);
			
			n = scan_space(cx, s);
			if (cx->has_error()) return 0.0;
			
			s.remove_prefix(n);
			if (!s.empty()) {
				cx->push_error("Unexpected characters after number");
			}
			if (!cx->has_error()) {
				return val;
			}
		}
		return std::nan("");
	}
	return 0.0;
}

int64_t Variant::to_i64(Context *cx) const
{
	if (is_i64()) {
		return std::get<int64_t>(value);
	}
	if (is_f64()) {
		double v = std::get<double>(value);
		if (!std::isfinite(v) || v < -0x1p63 || v >= 0x1p63) {
			cx->push_error("Number is outside the integer range");
			return 0;
		}
		return static_cast<int64_t>(v);
	}
	if (is_string() || is_strview()) {
		if (!validate_text(cx)) return 0;
		auto s = *to_strview().bytes();
		size_t consumed = 0;
		bool overflowed = false;
		int64_t n = toi<int64_t>(s, &consumed, &overflowed);
		if (overflowed) {
			cx->push_error("Integer overflow");
			return 0;
		}
		if (consumed == 0 || consumed != s.size()) {
			cx->push_error("Unexpected characters after integer");
			return 0;
		}
		return n;
	}
	if (!is_monostate()) cx->push_error("Cannot convert value to integer");
	return 0;
}

int scan_space(Context *cx, char const *begin, char const *end)
{
	constexpr bool allow_comment = true;
	
	char const *ptr = begin;
	while (ptr < end) {
		if (std::isspace(static_cast<unsigned char>(*ptr))) {
			ptr++;
			continue;
		}
		if (allow_comment && *ptr == '/' && ptr + 1 < end) {
			if (ptr[1] == '/') {
				ptr += 2;
				while (ptr < end && *ptr != '\r' && *ptr != '\n') {
					ptr++;
				}
				continue;
			}
			if (ptr[1] == '*') {
				ptr += 2;
				while (1) {
					if (ptr + 1 < end) {
						if (*ptr == '*' && ptr[1] == '/') {
							ptr += 2;
							break;
						}
					} else {
						cx->push_error("unterminated comment");
						return 0;
					}
					ptr++;
				}
				continue;
			}
		}
		break;
	}
	return int(ptr - begin);
}

static bool validate_number(char const *start, char const *end, char const **out_end)
{
	char const *p = start;
	if (p < end && *p == '-') {
		p++;
	}
	if (p >= end) {
		return false;
	}
	if (*p == '0') {
		p++;
	} else if (*p >= '1' && *p <= '9') {
		p++;
		while (p < end && std::isdigit(static_cast<unsigned char>(*p))) {
			p++;
		}
	} else {
		return false;
	}
	if (p < end && *p == '.') {
		p++;
		if (p >= end || !std::isdigit(static_cast<unsigned char>(*p))) {
			return false;
		}
		while (p < end && std::isdigit(static_cast<unsigned char>(*p))) {
			p++;
		}
	}
	if (p < end && (*p == 'e' || *p == 'E')) {
		p++;
		if (p < end && (*p == '+' || *p == '-')) {
			p++;
		}
		if (p >= end || !std::isdigit(static_cast<unsigned char>(*p))) {
			return false;
		}
		while (p < end && std::isdigit(static_cast<unsigned char>(*p))) {
			p++;
		}
	}
	*out_end = p;
	return true;
}

int parse_number(Context *cx, char const *begin, char const *end, double *out)
{
	constexpr bool allow_special_constant = true;
	
	char const *ptr = begin;
	ptr += scan_space(cx, ptr, end);
	if (cx->has_error()) return 0;
	
	double val = 0;
	
	if (allow_special_constant) {
		char const *p = ptr;
		bool sign = false;
		if (p < end && *p == '-') {
			p++;
			sign = true;
		}
		char const *word = p;
		while (p < end && (std::isalnum(static_cast<unsigned char>(*p)) || *p == '_')) {
			p++;
		}
		size_t len = p - word;
		if (len == 8 && std::strncmp(word, "Infinity", 8) == 0) {
			*out = sign ? -INFINITY : INFINITY;
			return int(p - begin);
		}
		if (len == 3 && std::strncmp(word, "NaN", 3) == 0) {
			*out = NAN;
			return int(p - begin);
		}
	}
	
	char const *start = ptr;
	char const *num_end = nullptr;
	if (!validate_number(start, end, &num_end)) {
		return 0;
	}
	ptr = num_end;
	
	auto [p2, ec] = std::from_chars(start, ptr, val);
	if (ec == std::errc{}) {
		(void)p2;
		*out = val;
		return int(ptr - begin);
	}
	
	return 0;
}

int parse_symbol(Context *cx, char const *begin, char const *end, std::string_view *out)
{
	char const *ptr = begin;
	if (ptr < end) {
		int c = (unsigned char)*ptr;
		if (c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c == '_') {
			ptr++;
			while (ptr < end) {
				c = (unsigned char)*ptr;
				if (c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || c == '_') {
					ptr++;
				} else {
					break;
				}
			}
			*out = std::string_view(begin, ptr - begin);
			return int(ptr - begin);
		}
	}
	return 0;
}

// Parser views are suffixes of the current input. Keep only numeric positions in the AST.
static int parse_space(Context *cx, std::string_view s)
{
	cx->locate(s.size());
	int n = scan_space(cx, s);
	cx->locate(s.size() - n);
	return n;
}

int parse_symbol(Context *cx, std::string_view s, std::string_view *out)
{
	char const *head = s.data();
	
	int n;
	n = parse_space(cx, s);
	if (cx->has_error()) return 0;
	s.remove_prefix(n);
	if (s.empty()) return 0;

	char const *begin = s.data();
	char const *end = begin + s.size();
	n = parse_symbol(cx, begin, end, out);
	if (n == 0) return 0;
	s.remove_prefix(n);
	return s.data() - head;
}

int parse_string(Context *cx, char const *begin, char const *end, std::string *out)
{
	auto push_error = [&cx](std::string const &msg){
		cx->push_error(msg);
	};
	
	char const *ptr = begin;
	ptr += scan_space(cx, ptr, end);
	if (cx->has_error()) return 0;
	
	if (ptr < end && *ptr == '\"') {
		ptr++;
		std::string s;
		s.reserve(static_cast<size_t>(end - ptr) + 10);
		while (ptr < end) {
			if (*ptr == '\"') {
				*out = std::move(s);
				ptr++;
				return int(ptr - begin);
			} else if (*ptr == '\\') {
				ptr++;
				if (ptr >= end) break;
				char c = *ptr;
				switch (c) {
				case 'b': s.push_back('\b'); ptr++; break;
				case 'n': s.push_back('\n'); ptr++; break;
				case 'r': s.push_back('\r'); ptr++; break;
				case 'f': s.push_back('\f'); ptr++; break;
				case 't': s.push_back('\t'); ptr++; break;
				case 'v': s.push_back('\v'); ptr++; break;
				case '\\':
				case '\"':
					s.push_back(c); ptr++;
					break;
				case 'u':
					{
						ptr++;
						auto parse_hex4 = [&](char const *p, uint32_t *out_unicode) -> int {
							if (p + 4 > end) return 0;
							for (int i = 0; i < 4; i++) {
								if (!std::isxdigit(static_cast<unsigned char>(p[i]))) return 0;
							}
							char tmp[5] = { p[0], p[1], p[2], p[3], 0 };
							*out_unicode = static_cast<uint32_t>(std::strtol(tmp, nullptr, 16));
							return 4;
						};
						uint32_t unicode = 0;
						int n = parse_hex4(ptr, &unicode);
						if (n == 0) {
							push_error("invalid unicode escape");
							return 0;
						}
						ptr += n;
						if (unicode >= 0xd800 && unicode < 0xdc00) {
							uint32_t surrogate = 0;
							if (ptr + 5 < end && ptr[0] == '\\' && ptr[1] == 'u') {
								int n2 = parse_hex4(ptr + 2, &surrogate);
								if (n2 == 4 && surrogate >= 0xdc00 && surrogate < 0xe000) {
									ptr += 6;
									unicode = ((unicode - 0xd800) << 10) + (surrogate - 0xdc00) + 0x10000;
								} else {
									push_error("invalid surrogate pair");
									return 0;
								}
							} else {
								push_error("unpaired high surrogate");
								return 0;
							}
						} else if (unicode >= 0xdc00 && unicode < 0xe000) {
							push_error("unpaired low surrogate");
							return 0;
						}
						if (unicode >= 0x110000) {
							push_error("invalid unicode code point");
							return 0;
						}
						if (unicode < 0x80) {
							s.push_back(static_cast<char>(unicode));
						} else if (unicode < 0x800) {
							s.push_back(static_cast<char>(((unicode >> 6) & 0x1f) | 0xc0));
							s.push_back(static_cast<char>((unicode & 0x3f) | 0x80));
						} else if (unicode < 0x10000) {
							s.push_back(static_cast<char>(((unicode >> 12) & 0x0f) | 0xe0));
							s.push_back(static_cast<char>(((unicode >> 6) & 0x3f) | 0x80));
							s.push_back(static_cast<char>((unicode & 0x3f) | 0x80));
						} else {
							s.push_back(static_cast<char>(((unicode >> 18) & 0x07) | 0xf0));
							s.push_back(static_cast<char>(((unicode >> 12) & 0x3f) | 0x80));
							s.push_back(static_cast<char>(((unicode >> 6) & 0x3f) | 0x80));
							s.push_back(static_cast<char>((unicode & 0x3f) | 0x80));
						}
						break;
					}
				default:
					s.push_back(c);
					ptr++;
					break;
				}
			} else {
				s.push_back(*ptr);
				ptr++;
			}
		}
	}
	return 0; // unexpected end of string
}


static constexpr std::string_view op_add = "+";
static constexpr std::string_view op_sub = "-";
static constexpr std::string_view op_mul = "*";
static constexpr std::string_view op_div = "/";
static constexpr std::string_view op_eq = "==";
static constexpr std::string_view op_ne = "!=";
static constexpr std::string_view op_lt = "<";
static constexpr std::string_view op_gt = ">";
static constexpr std::string_view op_le = "<=";
static constexpr std::string_view op_ge = ">=";
static constexpr std::string_view op_assign = "=";
static constexpr std::string_view op_define = "define";

static constexpr std::string_view kw_if = "if";
static constexpr std::string_view kw_else = "else";
static constexpr std::string_view kw_for = "for";
static constexpr std::string_view kw_while = "while";
static constexpr std::string_view kw_do = "do";
static constexpr std::string_view kw_break = "break";
static constexpr std::string_view kw_return = "return";

static constexpr std::string_view kw_func = "func";

static constexpr std::string_view kw_f64 = "f64";
static constexpr std::string_view kw_i64 = "i64";
static constexpr std::string_view kw_string = "string";
static constexpr std::string_view kw_strview = "strview";
static constexpr std::string_view kw_auto = "auto";
static constexpr std::string_view kw_void = "void";

static bool is_type_name(std::string_view sym)
{
	return sym == kw_f64 || sym == kw_i64 || sym == kw_string || sym == kw_strview || sym == kw_auto;
}

static bool is_reserved_name(std::string_view name)
{
	static constexpr std::string_view names[] = {
		kw_if,
		kw_else,
		kw_for,
		kw_while,
		kw_do,
		kw_break,
		kw_return,
		kw_func,
		kw_f64,
		kw_i64,
		kw_string,
		kw_strview,
		kw_auto,
		kw_void,
		"NaN",
		"Infinity",
	};
	return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

static constexpr std::string_view fn_sqrt = "sqrt";
static constexpr std::string_view fn_hypot = "hypot";
static constexpr std::string_view fn_slice = "slice";
static constexpr std::string_view fn_print = "print";
static constexpr std::string_view fn_println = "println";
static constexpr std::string_view fn_eprint = "eprint";
static constexpr std::string_view fn_eprintln = "eprintln";
static constexpr std::string_view fn_printf = "printf";
static constexpr std::string_view fn_eprintf = "eprintf";
static constexpr std::string_view fn_sprintf = "sprintf";

class Operator {
private:
	uintptr_t id_;
	int priority_;
#ifndef NDEBUG
	std::string name_;
#endif
public:
	Operator()
		: id_((uintptr_t)op_add.data())
		, priority_(1)
	{
	}
	Operator(std::string_view op, int priority)
		: id_((uintptr_t)op.data())
		, priority_(priority)
#ifndef NDEBUG
		, name_(op)
#endif
	{
	}
	int priority() const
	{
		return priority_;
	}
	bool operator == (std::string_view op) const
	{
		return id_ == (uintptr_t)op.data();
	}
	bool operator != (std::string_view op) const
	{
		return id_ != (uintptr_t)op.data();
	}
	bool operator < (uintptr_t other) const
	{
		return id_ < (uintptr_t)other;
	}
	size_t hash() const
	{
		return std::hash<uintptr_t>()(id_);
	}
};
namespace std {
template<> struct hash<Operator> {
	size_t operator()(Operator const &op) const
	{
		return op.hash();
	}
};
}


class ControlFlowIf {
public:
	std::shared_ptr<Block> then_block;
	std::shared_ptr<Block> else_block;
	
};

class ControlFlowFor {
public:
	std::shared_ptr<Block> init_expr;
	std::shared_ptr<Block> cond_expr;
	std::shared_ptr<Block> update_expr;
	std::shared_ptr<Block> body_block;
};

class ControlFlowWhile {
public:
	std::shared_ptr<Block> cond_expr;
	std::shared_ptr<Block> body_block;
};

class ControlFlowDoWhile {
public:
	std::shared_ptr<Block> body_block;
	std::shared_ptr<Block> cond_expr;
};

class Statement {
private:
public:
	struct Instruction {
		SourceLocation location;
		Operator op;
		Variant operand;
		std::variant<std::monostate, VariableType, std::shared_ptr<ControlFlowIf>, std::shared_ptr<ControlFlowFor>, std::shared_ptr<ControlFlowWhile>, std::shared_ptr<ControlFlowDoWhile>> control_flow;
		Instruction() = default;
		Instruction(Operator op, Variant operand, SourceLocation loc)
			: location(loc), op(op)
			, operand(operand)
		{}
	};
	std::vector<Instruction> instructions;
};

class Block {
public:
	std::vector<Statement> statements;
	Block() = default;
	Block(Statement const &st)
	{
		statements.push_back(st);
	}
};

enum EvalStatus {
	Normal,
	Return,
	Break,
	Error,
};
std::tuple<EvalStatus, Variant> eval(Context *cx, Block const &block);

Variant rvalue(Context *cx, Variant const &v);

static Variant eval_argument(Context *cx, Statement const &arg)
{
	auto [status, value] = eval(cx, arg);
	return status == Error ? Variant{} : rvalue(cx, value);
}

std::optional<StringView> require_strview_argument(Context *cx, Statement const &st)
{
	Variant arg = eval_argument(cx, st);
	if (cx->has_error()) return {};
	if (!arg.is_string() && !arg.is_strview()) return std::nullopt;
	return arg.to_strview();
}

Variant lib_math_sqrt(Context *cx, std::vector<Statement> const &args)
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

Variant lib_math_hypot(Context *cx, std::vector<Statement> const &args)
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

static std::string sprint_(Context *cx, std::vector<Statement> const &args, bool ln)
{
	std::string line;
	for (size_t i = 0; i < args.size(); i++) {
		Variant arg = eval_argument(cx, args[i]);
		if (cx->has_error()) return {};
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

Variant lib_std_slice(Context *cx, std::vector<Statement> const &args)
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
		if (v.is_i64()) return "i64";
		if (v.is_f64()) return "f64";
		if (v.is_string()) return "string";
		if (v.is_strview()) return "strview";
		return "void";
	};
	auto source = eval_argument(cx, args[0]);
	if (cx->has_error()) return {};
	if (!source.is_string() && !source.is_strview()) {
		argument_error(0, "expected string or strview, got " + type_name(source));
		return {};
	}
	auto s = source.to_strview();
	const size_t length = s.bytes()->size();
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
	return s.slice(indices[0], indices[1]);
}

Variant lib_std_print(Context *cx, std::vector<Statement> const &args)
{
	std::string line = sprint_(cx, args, false);
	fwrite(line.c_str(), 1, line.size(), stdout);
	return (int64_t)line.size();
}

Variant lib_std_println(Context *cx, std::vector<Statement> const &args)
{
	std::string line = sprint_(cx, args, true);
	fwrite(line.c_str(), 1, line.size(), stdout);
	return (int64_t)line.size();
}

Variant lib_std_eprint(Context *cx, std::vector<Statement> const &args)
{
	std::string line = sprint_(cx, args, false);
	fwrite(line.c_str(), 1, line.size(), stderr);
	return (int64_t)line.size();
}

Variant lib_std_eprintln(Context *cx, std::vector<Statement> const &args)
{
	std::string line = sprint_(cx, args, true);
	fwrite(line.c_str(), 1, line.size(), stderr);
	return (int64_t)line.size();
}

static std::string printf_(Context *cx, std::vector<Statement> const &args)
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
		// Non-string format specifiers may require a NUL-terminated argument.
		f.arg(arg.to_stdstring());
	}
	return f.str();
}

Variant lib_std_printf(Context *cx, std::vector<Statement> const &args)
{
	std::string line = printf_(cx, args);
	fwrite(line.c_str(), 1, line.size(), stdout);
	return (int64_t)line.size();
}

Variant lib_std_eprintf(Context *cx, std::vector<Statement> const &args)
{
	std::string line = printf_(cx, args);
	fwrite(line.c_str(), 1, line.size(), stderr);
	return (int64_t)line.size();
}

Variant lib_std_sprintf(Context *cx, std::vector<Statement> const &args)
{
	return Variant(printf_(cx, args));
}

typedef Variant (*function_t)(Context *cx, std::vector<Statement> const &args);

std::unordered_map<std::string_view, function_t> const builtin_function_map = {
{ fn_sqrt, lib_math_sqrt },
{ fn_hypot, lib_math_hypot },
{ fn_slice, lib_std_slice},
{ fn_print, lib_std_print },
{ fn_println, lib_std_println },
{ fn_eprint, lib_std_eprint },
{ fn_eprintln, lib_std_eprintln },
{ fn_printf, lib_std_printf },
{ fn_eprintf, lib_std_eprintf },
{ fn_sprintf, lib_std_sprintf },
};

int parse_formula(Context *cx, std::string_view s, int current_priority, Statement *st);

static int64_t i64_from_bits(uint64_t bits)
{
	if (bits <= uint64_t(std::numeric_limits<int64_t>::max())) {
		return static_cast<int64_t>(bits);
	}
	return -1 - static_cast<int64_t>(~bits);
}

bool accept_next_char(Context *cx, std::string_view *s, char c)
{
	int n = parse_space(cx, *s);
	if (cx->has_error()) return 0;
	s->remove_prefix(n);

	if (!s->empty() && (*s)[0] == c) {
		s->remove_prefix(1);
		return true;
	}
	return false;
}

int parse_factor(Context *cx, std::string_view s, Variant *var)
{
	char const *head = s.data();
	auto Done = [&](){
		return s.data() - head;
	};
	int n;
	n = parse_space(cx, s);
	if (cx->has_error()) return 0;
	s.remove_prefix(n);
	
	auto location = cx->location;
	if (s.empty()) {
		cx->push_error("Unexpected end of input");
		return 0;
	}
	if (s[0] == '(') {
		s.remove_prefix(1);
		std::shared_ptr<Statement> st = std::make_shared<Statement>();
		int n = parse_formula(cx, s, 0, st.get());
		if (n == 0) return 0;
		s.remove_prefix(n);
		n = parse_space(cx, s);
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
		if (s.empty() || s[0] != ')') {
			cx->push_error("Expected closing parenthesis");
			return 0;
		}
		s.remove_prefix(1);
		*var = st;
		return Done();
	}
	
	if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		std::string_view t = s;
		t.remove_prefix(2);
		size_t m = 0;
		bool overflowed = false;
		uint64_t v = toi<uint64_t, 16>(t, &m, &overflowed);
		if (overflowed) {
			cx->push_error("Integer overflow");
			return 0;
		}
		if (m > 0) {
			n = int(m);
			t.remove_prefix(n);
			*var = i64_from_bits(v);
			s = t;
			return Done();
		}
	}
	
	char const *begin = s.data();
	char const *end = begin + s.size();
	// A minus before hexadecimal is an operator applied to the bit-pattern literal.
	bool const negative_hex = s.size() > 3 && s[0] == '-' && s[1] == '0' && (s[2] == 'x' || s[2] == 'X');
	if (!negative_hex) {
		char const *number_end = nullptr;
		if (validate_number(begin, end, &number_end)) {
			std::string_view token(begin, number_end - begin);
			if (token.find_first_of(".eE") == std::string_view::npos) {
				int64_t integer = 0;
				auto [next, ec] = std::from_chars(begin, number_end, integer);
				if (ec == std::errc::result_out_of_range) {
					cx->push_error("Integer overflow");
					return 0;
				}
				if (ec == std::errc{} && next == number_end) {
					s.remove_prefix(token.size());
					*var = integer;
					return Done();
				}
			}
		}

		double val = 0;
		n = parse_number(cx, begin, end, &val);
		if (n > 0) {
			s.remove_prefix(n);
			*var = val;
			return Done();
		}
	}
	
	{
		std::string_view symbol;
		n = parse_symbol(cx, begin, end, &symbol);
		if (cx->has_error()) return 0;
		if (n > 0) {
			s.remove_prefix(n);
			if (!s.empty()) {
				if (s[0] == '(') {
					s.remove_prefix(1);
					std::shared_ptr<CallFunction> func = std::make_shared<CallFunction>();
					if (accept_next_char(cx, &s, ')')) {
						// pass: no arguments
					} else {
						while (1) {
							Statement st;
							int n = parse_formula(cx, s, 0, &st);
							if (n == 0) return 0;
							s.remove_prefix(n);
							n = parse_space(cx, s);
							if (cx->has_error()) return 0;
							s.remove_prefix(n);
							func->args.push_back(std::move(st));
							if (!s.empty() && s[0] == ',') {
								s.remove_prefix(1);
								continue;
							} else {
								break;
							}
						}
						if (!accept_next_char(cx, &s, ')')) {
							cx->push_error("Expected closing parenthesis");
							return 0;
						}
					}
					func->location = location;
					func->symbol = std::string(symbol);
					*var = func;
					return Done();
				} else {
					Symbol sym;
					sym.name = std::string(symbol);
					*var = sym;
					return Done();
				}
			}
			var->value = symbol;
			return Done();
		}
	}	
	
	{
		std::string str;
		n = parse_string(cx, begin, end, &str);
		if (cx->has_error()) return 0;
		if (n > 0) {
			s.remove_prefix(n);
			var->value = std::move(str);
			return Done();
		}
	}	
	
	if (s[0] == '-') {
		s.remove_prefix(1);
		Variant var2;
		n = parse_factor(cx, s, &var2);
		if (cx->has_error()) {
			return 0;
		}
		if (n > 0) {
			s.remove_prefix(n);
			std::shared_ptr<Statement> st = std::make_shared<Statement>();
			st->instructions.emplace_back(Operator(op_sub, 1), var2, location);
			*var = st;
			return Done();
		}
	}
	
	if (!cx->has_error()) {
		cx->push_error("Unexpected token");
	}
	return 0;
}

int parse_binary_operator(Context *cx, std::string_view s, Operator *op_out)
{
	char const *head = s.data();
	
	int n = parse_space(cx, s);
	if (cx->has_error()) return 0;
	s.remove_prefix(n);
	
	auto Match = [&](size_t len, int priority, std::string_view op)-> bool {
		assert(len == op.size());
		if (s.size() >= op.size() && std::equal(op.begin(), op.end(), s.begin())) {
			*op_out = Operator(op, priority);
			size_t m = op.size();
			s.remove_prefix(m);
			return true;
		}
		return false;
	};
	
	auto Done = [&](){
		return s.data() - head;
	};
	
	struct OpItem {
		int priority;
		std::string_view op;
	};
	static OpItem items[]
		= {
		   {  1, op_assign },
		   {  2, op_eq     },
		   {  2, op_ge     },
		   {  2, op_gt     },
		   {  2, op_le     },
		   {  2, op_lt     },
		   {  2, op_ne     },
		   {  3, op_add    },
		   {  3, op_sub    },
		   {  4, op_div    },
		   {  4, op_mul    },
		   };
	static bool initialized = false;
	if (!initialized) {
		initialized = true;
		// must be sorted by length descending to avoid ambiguity
		std::sort(std::begin(items), std::end(items), [](OpItem const &a, OpItem const &b){
			if (a.op.size() != b.op.size()) {
				return a.op.size() > b.op.size();
			}
			return false;
		});
	}
	
	for (auto const &item : items) {
		if (Match(item.op.size(), item.priority, item.op)) {
			return Done();
		}
	}
	
	return 0;
}

int parse_formula(Context *cx, std::string_view s, int current_priority, Statement *st)
{
	char const *head = s.data();
	int spaces = parse_space(cx, s);
	if (cx->has_error()) return 0;
	s.remove_prefix(spaces);
	auto location = cx->location;
	if (current_priority != 0) {
		Variant var;
		int n = parse_factor(cx, s, &var);
		if (cx->has_error()) {
			return 0;
		}
		s.remove_prefix(n);
		st->instructions.emplace_back(Operator(op_add, 3), var, location);
	}
	Operator op(op_add, 1);
	while (1) {
		if (current_priority != 0) {
			int n = parse_binary_operator(cx, s, &op);
			location = cx->location;
			if (cx->has_error()) {
				return 0;
			}
			if (n == 0) break;
			if (current_priority > op.priority()) break;
			s.remove_prefix(n);
		}
		{
			std::shared_ptr<Statement> operand = std::make_shared<Statement>();
			int n = parse_formula(cx, s, op.priority() + 1, operand.get());
			if (cx->has_error()) {
				return 0;
			}
			if (n == 0) return 0;
			s.remove_prefix(n);
			current_priority = op.priority();
			st->instructions.emplace_back(op, Variant(operand), location);
		}
	}
	
	{
		int n = parse_space(cx, s);
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
	}
	
	{
		size_t i = st->instructions.size();
		while (i > 0) {
			i--;
			if (st->instructions[i].op == op_add) {
				Variant const &operand = st->instructions[i].operand;
				if (std::shared_ptr<Statement> const *p = std::get_if<std::shared_ptr<Statement>>(&operand.value)) {
					if (p->get()->instructions.empty()) {
						st->instructions.erase(st->instructions.begin() + i);
					} else if (p->get()->instructions.size() == 1 && p->get()->instructions.front().op == op_add) {
						Variant operand2 = std::move(p->get()->instructions.front().operand);
						st->instructions[i].operand = std::move(operand2);
					}
				}
			}
		}
	}
	
	return s.data() - head;
}

std::shared_ptr<Block> require_block(Context *cx, std::string_view *s);

int parse_statement(Context *cx, std::string_view s, Statement *st)
{
	char const *head = s.data();
	int n;
	n = parse_space(cx, s);
	if (cx->has_error()) return 0;
	s.remove_prefix(n);
	if (s.empty()) return 0;
	
	auto location = cx->location;
	std::string_view sym;
	n = parse_symbol(cx, s, &sym);
	if (n > 0 && sym == kw_return) {
		if (!cx->parsing_function) {
			cx->push_error("Return outside function");
			return 0;
		}
		s.remove_prefix(n);
		Variant value;
		if (cx->parsing_function->return_type) {
			if (accept_next_char(cx, &s, ';')) {
				cx->push_error("Expected return value in " + cx->parsing_function->symbol);
				return 0;
			}
			auto expression = std::make_shared<Statement>();
			n = parse_formula(cx, s, 0, expression.get());
			if (cx->has_error()) return 0;
			s.remove_prefix(n);
			value = expression;
		}
		if (!accept_next_char(cx, &s, ';')) {
			cx->push_error(cx->parsing_function->return_type ?
						   "Expected ';' after return value" : "Expected ';' after return in void function");
			return 0;
		}
		st->instructions.emplace_back(Operator(kw_return, 0), value, location);
		if (cx->parsing_function->return_type) {
			st->instructions.back().control_flow = *cx->parsing_function->return_type;
		}
		return s.data() - head;
	}
	if (n > 0 && sym == kw_func) {
		cx->push_error("Functions can only be defined at top level");
		return 0;
	}
	if (n > 0 && sym == kw_if) {
		s.remove_prefix(n);
		if (!accept_next_char(cx, &s, '(')) {
			cx->push_error("Expected '(' after 'if'");
			return 0;
		}
		std::shared_ptr<Statement> st_cond = std::make_shared<Statement>();
		n = parse_formula(cx, s, 0, st_cond.get());
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
		if (!accept_next_char(cx, &s, ')')) {
			cx->push_error("Expected ')' after condition");
			return 0;
		}
		
		std::shared_ptr<Block> bl_then = require_block(cx, &s);
		if (cx->has_error()) return 0;
		assert(bl_then);
		
		n = parse_symbol(cx, s, &sym);
		if (n > 0 && sym == kw_else) {
			s.remove_prefix(n);
			
			std::shared_ptr<Block> bl_else = require_block(cx, &s);
			if (cx->has_error()) return 0;
			assert(bl_else);
			
			std::shared_ptr<ControlFlowIf> cf_if = std::make_shared<ControlFlowIf>();
			cf_if->then_block = bl_then;
			cf_if->else_block = bl_else;
			Variant cond_var = st_cond;
			st->instructions.emplace_back(Operator(kw_if, 0), cond_var, location);
			st->instructions.back().control_flow = cf_if;
			return s.data() - head;
		} else { // Only 'if' without 'else'
			std::shared_ptr<ControlFlowIf> cf_if = std::make_shared<ControlFlowIf>();
			cf_if->then_block = bl_then;
			Variant cond_var = st_cond;
			st->instructions.emplace_back(Operator(kw_if, 0), cond_var, location);
			st->instructions.back().control_flow = cf_if;
			return s.data() - head;
		}
	} else if (n > 0 && sym == kw_while) {
		s.remove_prefix(n);
		
		if (!accept_next_char(cx, &s, '(')) {
			cx->push_error("Expected '(' after 'while'");
			return 0;
		}
		
		Statement st_cond;
		n = parse_formula(cx, s, 0, &st_cond);
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
		
		if (!accept_next_char(cx, &s, ')')) {
			cx->push_error("Expected ')' after 'while' condition");
			return 0;
		}
		
		std::shared_ptr<Block> block = require_block(cx, &s);
		if (cx->has_error()) return 0;
		assert(block);
		
		std::shared_ptr<ControlFlowWhile> cf_while = std::make_shared<ControlFlowWhile>();
		cf_while->cond_expr = std::make_shared<Block>(st_cond);
		cf_while->body_block = block;
		st->instructions.emplace_back(Operator(kw_while, 0), Variant{}, location);
		st->instructions.back().control_flow = cf_while;
		return s.data() - head;
	} else if (n > 0 && sym == kw_do) {
		s.remove_prefix(n);
		
		std::shared_ptr<Block> block = require_block(cx, &s);
		if (cx->has_error()) return 0;
		assert(block);
		
		n = parse_symbol(cx, s, &sym);
		if (n > 0 && sym == kw_while) {
			s.remove_prefix(n);
			if (!accept_next_char(cx, &s, '(')) {
				cx->push_error("Expected '(' after 'while'");
				return 0;
			}
			
			Statement st_cond;
			n = parse_formula(cx, s, 0, &st_cond);
			if (cx->has_error()) return 0;
			s.remove_prefix(n);
			
			if (!accept_next_char(cx, &s, ')')) {
				cx->push_error("Expected ')' after 'while' condition");
				return 0;
			}
			
			if (!accept_next_char(cx, &s, ';')) {
				cx->push_error("Expected ';' after 'do-while' statement");
				return 0;
			}
			
			std::shared_ptr<ControlFlowDoWhile> cf_dowhile = std::make_shared<ControlFlowDoWhile>();
			cf_dowhile->body_block = block;
			cf_dowhile->cond_expr = std::make_shared<Block>(st_cond);
			st->instructions.emplace_back(Operator(kw_do, 0), Variant{}, location);
			st->instructions.back().control_flow = cf_dowhile;
			return s.data() - head;
		} else {
			cx->push_error("Expected 'while' after 'do' block");
			return 0;
		}		
	} else if (n > 0 && sym == kw_for) {
		s.remove_prefix(n);
		
		if (!accept_next_char(cx, &s, '(')) {
			cx->push_error("Expected '(' after 'for'");
			return 0;
		}
		
		Statement st_init;
		n = parse_formula(cx, s, 0, &st_init);
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
		
		if (!accept_next_char(cx, &s, ';')) {
			cx->push_error("Expected ';' after 'for' initialization");
			return 0;
		}
		
		Statement st_cond;
		n = parse_formula(cx, s, 0, &st_cond);
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
		
		if (!accept_next_char(cx, &s, ';')) {
			cx->push_error("Expected ';' after 'for' condition");
			return 0;
		}
		
		Statement st_update;
		n = parse_formula(cx, s, 0, &st_update);
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
		
		if (!accept_next_char(cx, &s, ')')) {
			cx->push_error("Expected ')' after 'for' update");
			return 0;
		}
		
		std::shared_ptr<Block> block = require_block(cx, &s);
		if (cx->has_error()) return 0;
		assert(block);
		
		std::shared_ptr<ControlFlowFor> cf_for = std::make_shared<ControlFlowFor>();
		cf_for->init_expr = std::make_shared<Block>(st_init);
		cf_for->cond_expr = std::make_shared<Block>(st_cond);
		cf_for->update_expr = std::make_shared<Block>(st_update);
		cf_for->body_block = block;
		st->instructions.emplace_back(Operator(kw_for, 0), Variant{}, location);
		st->instructions.back().control_flow = cf_for;
		return s.data() - head;
	} else if (n > 0 && sym == kw_break) {
		s.remove_prefix(n);
		
		st->instructions.emplace_back(Operator(kw_break, 0), Variant{}, location);
		
		(void)accept_next_char(cx, &s, ';');
		return s.data() - head;
	} else if (n > 0 && is_type_name(sym)) {
		s.remove_prefix(n);
		do {
			std::string_view name;
			n = parse_symbol(cx, s, &name);
			if (cx->has_error()) return 0;
			if (n == 0) {
				cx->push_error("Expected symbol after type declaration");
				return 0;
			}
			if (is_reserved_name(name)) {
				cx->push_error("Reserved variable name: " + std::string(name));
				return 0;
			}
			s.remove_prefix(n);
			
			auto def = std::make_shared<Define>(name);
			Variant initial;
			if (sym == kw_f64) {
				def->type = VariableType::F64;
				initial = 0.0;
			} else if (sym == kw_i64) {
				def->type = VariableType::I64;
				initial = int64_t{0};
			} else if (sym == kw_string) {
				def->type = VariableType::String;
				initial = std::string();
			} else if (sym == kw_strview) {
				def->type = VariableType::StringView;
				initial = std::string();
			}
			
			if (accept_next_char(cx, &s, '=')) {
				auto expr = std::make_shared<Statement>();
				n = parse_formula(cx, s, 1, expr.get());
				if (cx->has_error()) return 0;
				if (n == 0) {
					cx->push_error("Expected expression after '='");
					return 0;
				}
				s.remove_prefix(n);
				
				initial = expr;
			}
			
			def->value = std::make_shared<Variant>(std::move(initial));
			st->instructions.emplace_back(Operator(op_define, 0), def, location);
		} while (accept_next_char(cx, &s, ','));
		if (!accept_next_char(cx, &s, ';')) {
			cx->push_error("Expected ';' after variable declaration");
			return 0;
		}
		return s.data() - head;
	}
	
	n = parse_formula(cx, s, 0, st);
	if (cx->has_error()) return 0;
	if (st->instructions.size() == 1 && st->instructions.front().op == op_add) {
		auto &operand = st->instructions.front().operand;
		if (auto call = std::get_if<std::shared_ptr<CallFunction>>(&operand.value)) {
			(*call)->standalone = true;
		}
	}
	s.remove_prefix(n);
	
	(void)accept_next_char(cx, &s, ';');
	
	return s.data() - head;	
}

int parse_block_with_brace(Context *cx, std::string_view s, Block *block)
{
	*block = {};
	char const *head = s.data();
	
	if (!accept_next_char(cx, &s, '{')) return 0;
	
	
	while (!accept_next_char(cx, &s, '}')) {
		Statement st;
		int n = parse_statement(cx, s, &st);
		if (cx->has_error()) return 0;
		if (n == 0) {
			cx->push_error("Expected '}' to close block");
			return 0;
		}
		s.remove_prefix(n);
		block->statements.push_back(std::move(st));
	}
	
	return s.data() - head;
}


int parse_block(Context *cx, std::string_view s, Block *block)
{
	*block = {};
	char const *head = s.data();
	
	int n = parse_block_with_brace(cx, s, block);
	if (cx->has_error()) return 0;
	if (n > 0) return n;
	
	Statement st;
	n = parse_statement(cx, s, &st);
	if (cx->has_error()) return 0;
	if (n == 0) {
		cx->push_error("Expected statement or block");
		return 0;
	}
	s.remove_prefix(n);
	block->statements.push_back(std::move(st));
	
	return s.data() - head;
}

std::shared_ptr<Block> require_block(Context *cx, std::string_view *s)
{
	std::shared_ptr<Block> block = std::make_shared<Block>();
	int n = parse_block(cx, *s, block.get());
	if (cx->has_error()) return {};
	if (n == 0) {
		cx->push_error("Expected block");
		return {};
	}
	s->remove_prefix(n);
	return block;
}

EvalStatus eval2(Context *cx, Statement const &st, Variant *left);

Variant rvalue(Context *cx, Variant const &v)
{
	if (auto p = std::get_if<std::shared_ptr<Statement>>(&v.value)) {
		Variant ret;
		if (eval2(cx, *p->get(), &ret) == Error) return {};
		return rvalue(cx, ret);
	}
	auto symbol = std::get_if<Symbol>(&v.value);
	Variant result = symbol ? cx->get_variable(symbol->name) : v;
	if (!result.validate_text(cx)) return {};
	return result;
}

bool boolean_cast(Context *cx, Variant const &v)
{
	Variant right = rvalue(cx, v);
	if (right.is_i64()) {
		return right.to_i64(cx) != 0;
	} else if (right.is_f64()) {
		return right.to_f64(cx) != 0.0;
	} else if (right.is_string() || right.is_strview()) {
		return !right.to_strview().bytes()->empty();
	} else if (right.is_monostate()) {
		return false;
	} else {
		cx->push_error("Invalid condition type");
	}
	return false;	
}

static std::optional<Variant> convert_value(Context *cx, VariableType type, Variant const &value)
{
	if (!value.validate_text(cx)) return std::nullopt;
	Variant result;
	if (type == VariableType::F64) {
		result = value.to_f64(cx);
	} else if (type == VariableType::I64) {
		result = value.to_i64(cx);
	} else if (type == VariableType::String) {
		result = value.is_string() ? value : Variant(value.to_stdstring());
	} else if (type == VariableType::StringView) {
		StringView sv = value.to_strview();
		if (sv) {
			result = sv;
		} else {
			cx->push_error("Cannot convert to strview: expected string or strview");
		}
	} else if (type == VariableType::Auto) {
		result = value;
	} else {
		cx->push_error("Invalid variable type");
	}
	if (cx->has_error()) return std::nullopt;
	return result;
}

static EvalStatus eval_body(Context *cx, Block const &body, Variant *result)
{
	cx->local_scopes.emplace_back();
	auto [status, value] = eval(cx, body);
	cx->local_scopes.pop_back();
	if (status == Return) *result = std::move(value);
	return status;
}

class FunctionFrame {
	Context &cx;
	std::vector<Context::Scope> caller_scopes;
	int caller_breakable;
public:
	FunctionFrame(Context &context, CallFunction const &call)
		: cx(context), caller_breakable(cx.breakable)
	{
		cx.calls.push_back({call.symbol, call.location});
		caller_scopes.swap(cx.local_scopes);
		cx.breakable = 0;
		++cx.call_depth;
	}
	~FunctionFrame()
	{
		--cx.call_depth;
		cx.calls.pop_back();
		cx.breakable = caller_breakable;
		caller_scopes.swap(cx.local_scopes);
	}
	FunctionFrame(FunctionFrame const &) = delete;
	FunctionFrame &operator=(FunctionFrame const &) = delete;
};

static EvalStatus call_user_function(Context *cx, Function const &function, CallFunction const &call, Variant *result)
{
	if (call.args.size() != function.parameters.size()) {
		cx->push_error(function.symbol + "() expected " + std::to_string(function.parameters.size()) +
					   " arguments, got " + std::to_string(call.args.size()));
		return Error;
	}
	if (!function.return_type && !call.standalone) {
		cx->push_error("Void function used as a value: " + function.symbol);
		return Error;
	}
	if (!function.block) {
		cx->push_error("Missing function body: " + function.symbol);
		return Error;
	}
	if (cx->call_depth >= cx->max_call_depth) {
		cx->push_error("Maximum call depth exceeded: " + function.symbol);
		return Error;
	}

	Context::Scope parameters;
	for (size_t i = 0; i < call.args.size(); ++i) {
		auto const &param = function.parameters[i];
		auto value = eval_argument(cx, call.args[i]);
		if (cx->has_error()) return Error;
		auto converted = convert_value(cx, param.type, value);
		if (!converted) return Error;
		parameters.emplace(param.name, std::make_shared<Variable>(Variable{param.type, *converted}));
	}

	FunctionFrame frame(*cx, call);
	cx->local_scopes.push_back(std::move(parameters));
	*result = {};
	auto [status, value] = eval(cx, *function.block);
	if (status == Error) return Error;
	if (function.return_type) {
		if (status != Return) {
			cx->location = function.location;
			cx->push_error("Missing return value in " + function.symbol);
			return Error;
		}
		*result = std::move(value);
	}
	return Normal;
}

static EvalStatus eval_loop(Context *cx, Block const &condition, Block const &body, bool run_first, Variant *result, Block const *update = nullptr)
{
	while (true) {
		if (!run_first) {
			auto [status, value] = eval(cx, condition);
			if (status == Error) return Error;
			bool proceed = boolean_cast(cx, value);
			if (cx->has_error()) return Error;
			if (!proceed) return Normal;
		}
		run_first = false;
		++cx->breakable;
		auto status = eval_body(cx, body, result);
		--cx->breakable;
		if (status == Break) return Normal;
		if (status != Normal) return status;
		if (update && std::get<0>(eval(cx, *update)) == Error) return Error;
	}
}

EvalStatus eval2(Context *cx, Statement const &st, Variant *left)
{
	struct RestoreLocation {
		Context *cx;
		SourceLocation saved;
		~RestoreLocation() { cx->location = saved; }
	} restore{cx, cx->location};
	for (Statement::Instruction const &f : st.instructions) {
		cx->location = f.location;
		if (f.op == kw_return) {
			if (auto type = std::get_if<VariableType>(&f.control_flow)) {
				auto value = rvalue(cx, f.operand);
				if (cx->has_error()) return Error;
				if (value.is_monostate()) {
					cx->push_error("Expected a return value");
					return Error;
				}
				auto converted = convert_value(cx, *type, value);
				if (!converted) return Error;
				*left = std::move(*converted);
			}
			return Return;
		}
		if (f.op == kw_if) {
			auto const &branch = std::get<std::shared_ptr<ControlFlowIf>>(f.control_flow);
			bool condition = boolean_cast(cx, f.operand);
			if (cx->has_error()) return Error;
			auto const &body = condition ? branch->then_block : branch->else_block;
			if (body) {
				auto status = eval_body(cx, *body, left);
				if (status != Normal) return status;
			}
			continue;
		}
		if (f.op == kw_for) {
			auto const &loop = std::get<std::shared_ptr<ControlFlowFor>>(f.control_flow);
			if (loop->init_expr && std::get<0>(eval(cx, *loop->init_expr)) == Error) return Error;
			return eval_loop(cx, *loop->cond_expr, *loop->body_block, false, left, loop->update_expr.get());
		}
		if (f.op == kw_while) {
			auto const &loop = std::get<std::shared_ptr<ControlFlowWhile>>(f.control_flow);
			return eval_loop(cx, *loop->cond_expr, *loop->body_block, false, left);
		}
		if (f.op == kw_do) {
			auto const &loop = std::get<std::shared_ptr<ControlFlowDoWhile>>(f.control_flow);
			return eval_loop(cx, *loop->cond_expr, *loop->body_block, true, left);
		}
		if (f.op == kw_break) {
			// std::shared_ptr<ControlFlowBreak> const &cf_break = *std::get_if<std::shared_ptr<ControlFlowBreak>>(&f.control_flow);
			if (cx->breakable > 0) {
				return Break;
			} else {
				cx->push_error("Break statement not within a loop");
				return Error;
			}
		}
		if (f.op == op_define) {
			auto const &def = std::get<std::shared_ptr<Define>>(f.operand.value);
			if (cx->current_scope().count(def->name)) {
				cx->push_error("Variable already declared: " + def->name);
				return Error;
			}
			Variant v = rvalue(cx, *def->value);
			if (cx->has_error()) return Error;
			auto converted = convert_value(cx, def->type, v);
			if (!converted) return Error;
			cx->current_scope()[def->name] = std::make_shared<Variable>(Variable{def->type, *converted});
			continue;
		}
		Variant right = f.operand;
		if (std::shared_ptr<Statement> const *p = std::get_if<std::shared_ptr<Statement>>(&right.value)) {
			auto [stat, val] = eval(cx, *p->get());
			if (stat == Error) return Error;
			right = val;
		} else if (std::shared_ptr<CallFunction> const *p = std::get_if<std::shared_ptr<CallFunction>>(&right.value)) {
			CallFunction *func = p->get();
			cx->location = func->location;
			{
				auto it = cx->functions.find(func->symbol);
				if (it != cx->functions.end()) {
					auto stat = call_user_function(cx, it->second, *func, &right);
					if (stat == Error) return Error;
				} else {
					auto it = builtin_function_map.find(func->symbol);
					if (it != builtin_function_map.end()) {
						right = it->second(cx, func->args);
					} else {
						cx->push_error("Unknown function: " + func->symbol);
						return Error;
					}
				}
			}
		}
		if (cx->has_error()) {
			return Error;
		}
		if (f.op != op_assign && (!left->is_monostate() || f.op == op_sub)) {
			*left = rvalue(cx, *left);
			right = rvalue(cx, right);
			if (cx->has_error()) return Error;
		}
		if (f.op == op_assign) {
			right = rvalue(cx, right);
			if (cx->has_error()) return Error;
			if (Symbol *p = std::get_if<Symbol>(&left->value)) {
				auto lvalue = p->lvalue.lock();
				if (!lvalue) {
					cx->push_error("Undefined variable: " + p->name);
					return Error;
				}
				auto converted = convert_value(cx, lvalue->type, right);
				if (!converted) return Error;
				lvalue->value = *converted;
				*left = lvalue->value;
			} else {
				cx->push_error("Left-hand side of assignment must be a variable");
				return Error;
			}
		} else if (left->is_monostate() && f.op == op_add && (right.is_string() || right.is_strview())) {
			*left = std::move(right);
		} else if ((left->is_monostate() || left->is_string() || left->is_strview()) && (right.is_string() || right.is_strview())) {
			// Keep both owners alive until the operation has consumed the views.
			auto lhs = left->to_strview();
			auto rhs = right.to_strview();
			auto x = left->is_monostate() ? std::string_view{} : *lhs.bytes();
			auto y = *rhs.bytes();
			if (f.op == op_add) {
				std::string joined;
				joined.reserve(x.size() + y.size());
				joined.append(x).append(y);
				left->value = std::move(joined);
			} else if (f.op == op_sub) {
				cx->push_error("Cannot subtract strings");
				return Error;
			} else if (f.op == op_mul) {
				cx->push_error("Cannot multiply strings");
				return Error;
			} else if (f.op == op_div) {
				left->value = joinpath(x, y);
			} else if (f.op == op_eq) {
				left->value = int64_t(x == y);
			} else if (f.op == op_ne) {
				left->value = int64_t(x != y);
			} else if (f.op == op_lt) {
				left->value = int64_t(x < y);
			} else if (f.op == op_le) {
				left->value = int64_t(x <= y);
			} else if (f.op == op_gt) {
				left->value = int64_t(x > y);
			} else if (f.op == op_ge) {
				left->value = int64_t(x >= y);
			}
		} else if ((left->is_monostate() || left->is_i64()) && right.is_i64()) {
			int64_t x = rvalue(cx, *left).to_i64(cx);
			int64_t y = rvalue(cx, right).to_i64(cx);
			int64_t result = 0;
			if (f.op == op_add) {
				if (!checked_add(x, y, &result)) {
					cx->push_error("Integer overflow");
					return Error;
				}
			} else if (f.op == op_sub) {
				if (!checked_sub(x, y, &result)) {
					cx->push_error("Integer overflow");
					return Error;
				}
			} else if (f.op == op_mul) {
				if (!checked_mul(x, y, &result)) {
					cx->push_error("Integer overflow");
					return Error;
				}
			} else if (f.op == op_div) {
				if (y == 0) {
					cx->push_error("Division by zero");
					return Error;
				}
				if (x == std::numeric_limits<int64_t>::min() && y == -1) {
					cx->push_error("Integer overflow");
					return Error;
				}
				result = x / y;
			} else if (f.op == op_eq) {
				result = (x == y) ? 1 : 0;
			} else if (f.op == op_ne) {
				result = (x != y) ? 1 : 0;
			} else if (f.op == op_lt) {
				result = (x < y) ? 1 : 0;
			} else if (f.op == op_le) {
				result = (x <= y) ? 1 : 0;
			} else if (f.op == op_gt) {
				result = (x > y) ? 1 : 0;
			} else if (f.op == op_ge) {
				result = (x >= y) ? 1 : 0;
			}
			left->value = result;
		} else if ((left->is_monostate() || left->is_f64() || left->is_i64()) && (right.is_f64() || right.is_i64())) {
			double x = rvalue(cx, *left).to_f64(cx);
			double y = rvalue(cx, right).to_f64(cx);
			if (std::isnan(x) || std::isnan(y)) {
				left->value = std::nan("");
				break;
			}
			if (f.op == op_add) {
				left->value = x + y;
			} else if (f.op == op_sub) {
				left->value = x - y;
			} else if (f.op == op_mul) {
				left->value = x * y;
			} else if (f.op == op_div) {
				if (y == 0.0) {
					cx->push_error("Division by zero");
					return Error;
				}
				left->value = x / y;
			} else if (f.op == op_eq) {
				left->value = (x == y) ? 1 : 0;
			} else if (f.op == op_ne) {
				left->value = (x != y) ? 1 : 0;
			} else if (f.op == op_lt) {
				left->value = (x < y) ? 1 : 0;
			} else if (f.op == op_le) {
				left->value = (x <= y) ? 1 : 0;
			} else if (f.op == op_gt) {
				left->value = (x > y) ? 1 : 0;
			} else if (f.op == op_ge) {
				left->value = (x >= y) ? 1 : 0;
			}
		} else if (left->is_monostate() && right.is_monostate()) {
			// nop
		} else if (right.is_symbol()) {
			if (Symbol *p = std::get_if<Symbol>(&right.value)) {
				auto variable = cx->find_variable(p->name);
				if (variable) {
					p->lvalue = variable;
				} else {
					cx->push_error("Undefined variable: " + p->name);
					return Error;
				}
			}
			*left = right;
		} else {
			cx->push_error("Type mismatch: cannot operate on different types");
			return Error;
		}
	}
	return Normal;
}

std::tuple<EvalStatus, Variant> eval(Context *cx, Block const &block)
{
	Variant left;
	for (Statement const &st : block.statements) {
		left = {};
		auto status = eval2(cx, st, &left);
		if (cx->has_error()) return {Error, {}};
		if (status != Normal) {
			return {status, left};
		}
	}
	return {Normal, left};
}

static std::optional<VariableType> function_value_type(std::string_view type)
{
	if (type == kw_i64) return VariableType::I64;
	if (type == kw_f64) return VariableType::F64;
	if (type == kw_string) return VariableType::String;
	if (type == kw_strview) return VariableType::StringView;
	return std::nullopt;
}

static bool parse_parameters(Context *cx, std::string_view &s, std::vector<Parameter> &parameters)
{
	if (accept_next_char(cx, &s, ')')) return true;
	std::unordered_set<std::string> names;
	do {
		std::string_view token;
		int n = parse_symbol(cx, s, &token);
		auto type = function_value_type(token);
		if (!type) {
			cx->push_error(parameters.empty() ? "Expected ')' or parameter type" : "Expected parameter type");
			return false;
		}
		s.remove_prefix(n);
		std::string_view name;
		n = parse_symbol(cx, s, &name);
		if (n == 0) {
			cx->push_error("Expected parameter name");
			return false;
		}
		if (is_reserved_name(name) || !names.emplace(name).second) {
			cx->push_error("Reserved or duplicate parameter name: " + std::string(name));
			return false;
		}
		parameters.push_back({*type, std::string(name)});
		s.remove_prefix(n);
	} while (accept_next_char(cx, &s, ','));
	if (!accept_next_char(cx, &s, ')')) {
		cx->push_error("Expected ')' after parameters");
		return false;
	}
	return true;
}

static std::optional<Function> parse_function_definition(Context *cx, std::string_view &s)
{
	std::string_view type;
	int n = parse_symbol(cx, s, &type);
	auto return_type = function_value_type(type);
	if (!return_type && type != kw_void) {
		cx->push_error("Expected return type (void, i64, f64, string or strview)");
		return std::nullopt;
	}
	s.remove_prefix(n);

	std::string_view name;
	n = parse_symbol(cx, s, &name);
	auto location = cx->location;
	if (n == 0) {
		cx->push_error("Expected function name");
		return std::nullopt;
	}
	s.remove_prefix(n);
	if (!accept_next_char(cx, &s, '(')) {
		cx->push_error("Expected '(' after function name");
		return std::nullopt;
	}
	auto body = std::make_shared<Block>();
	Function function{name, body};
	if (!parse_parameters(cx, s, function.parameters)) return std::nullopt;
	function.return_type = return_type;
	cx->parsing_function = &function;
	n = parse_block_with_brace(cx, s, body.get());
	cx->parsing_function = nullptr;
	if (n == 0) {
		cx->push_error("Expected '{' to start function body");
		return std::nullopt;
	}
	s.remove_prefix(n);
	function.location = location;
	return function;
}

Variant calc(Context *cx, std::string_view s)
{
	cx->begin_source(s);
	int n;
	Block block;
	std::unordered_map<std::string, Function> definitions;
	while (1) {
		std::string_view token;
		n = parse_symbol(cx, s, &token);
		if (n > 0 && token == kw_func) {
			s.remove_prefix(n);
			auto function = parse_function_definition(cx, s);
			if (!function) return {};
			cx->location = function->location;
			auto const &name = function->symbol;
			if (is_reserved_name(name) || builtin_function_map.count(name)) {
				cx->push_error("Reserved function name: " + name);
				return {};
			}
			if (cx->functions.count(name) || definitions.count(name)) {
				cx->push_error("Function already defined: " + name);
				return {};
			}
			definitions.emplace(name, std::move(*function));
		} else {
			Statement st;
			n = parse_statement(cx, s, &st);
			if (cx->has_error()) break;
			if (n == 0) break;
			s.remove_prefix(n);
			block.statements.push_back(std::move(st));
		}
		
	}
	n = parse_space(cx, s);
	if (cx->has_error()) return {};
	s.remove_prefix(n);
	if (!s.empty()) {
		cx->push_error("Unexpected characters at the end of input");
		return {};
	}
	// Publish definitions only after the whole input parses, before any forward call.
	cx->functions.merge(definitions);
	auto [stat, val] = eval(cx, block);
	return stat == Error ? Variant{} : rvalue(cx, val);
}

double calc_f64(std::string_view s)
{
	Context cx;
	Variant var = calc(&cx, s);
	if (cx.has_error()) {
		fprintf(stderr, "error: %s\n", cx.diagnostic().c_str());
		return std::nan("");
	}
	return var.to_f64(&cx);
}

std::optional<int64_t> calc_i64(std::string_view s)
{
	Context cx;
	Variant var = calc(&cx, s);
	if (cx.has_error()) {
		fprintf(stderr, "error: %s\n", cx.diagnostic().c_str());
		return std::nullopt;
	}
	int64_t value = var.to_i64(&cx);
	if (cx.has_error()) {
		fprintf(stderr, "error: %s\n", cx.diagnostic().c_str());
		return std::nullopt;
	}
	return value;
}

std::string calc_string(std::string_view s)
{
	Context cx;
	Variant var = calc(&cx, s);
	if (cx.has_error()) {
		fprintf(stderr, "error: %s\n", cx.diagnostic().c_str());
		return {};
	}
	return var.to_stdstring();
}

TEST(Calc, Double)
{
	EXPECT_EQ(calc_f64("42"), 42);
	EXPECT_EQ(calc_f64("42 "), 42);
	EXPECT_EQ(calc_f64("-42"), -42);
	EXPECT_EQ(calc_f64("(42)"), 42);
	EXPECT_EQ(calc_f64("-(42)"), -42);
	EXPECT_EQ(calc_f64("-(42) - 3"), -45);
	EXPECT_EQ(calc_f64("3-(42)"), -39);
	EXPECT_EQ(calc_f64("- (42)"), -42);
	EXPECT_EQ(calc_f64("-(-42)"), 42);
	EXPECT_EQ(calc_f64("--(2)"), 2);
	EXPECT_EQ(calc_f64("-(2 - 5)"), 3);
	EXPECT_EQ(calc_f64("-(2 + 3) * 4"), -20);
	EXPECT_EQ(calc_f64("3--(2)"), 5);
	EXPECT_EQ(calc_f64("  -(42)"), -42);
	EXPECT_EQ(calc_f64("2 * -(3 + 4)"), -14);
	EXPECT_EQ(calc_f64("10 - -(2 + 3)"), 15);
	EXPECT_EQ(calc_f64("10 - 2 - 1"), 7);
	EXPECT_EQ(calc_f64("10 - 2 + 1"), 9);
	EXPECT_EQ(calc_f64("8 / 4 / 2"), 1);
	EXPECT_EQ(calc_f64("20 / 5 * 2"), 8);
	EXPECT_EQ(calc_f64("2 * 3 + 4"), 10);
	EXPECT_EQ(calc_f64("2 + 3 * 4"), 14);
	EXPECT_EQ(calc_f64("2 + 3 * (4 + 5) + 6"), 35);
	EXPECT_EQ(calc_f64("2 + (3 + 4) * 5 + 6"), 43);
	EXPECT_EQ(calc_f64("(2 + 3) + 4 * 5 + 6"), 31);
	EXPECT_EQ(calc_f64("(2 + 3) + 4 * (5 + 6)"), 49);
	EXPECT_EQ(calc_f64("(2 + 3) * 4 * (5 + 6)"), 220);
	EXPECT_EQ(calc_f64("-2 * (3 + 4)"), -14);
	EXPECT_EQ(calc_f64("2 * (3 + (4 * 5))"), 46);
	EXPECT_EQ(calc_f64("1.5 + 2.5"), 4);
	EXPECT_EQ(calc_f64("1e2 / 4"), 25);
	EXPECT_EQ(calc_f64("0x10 + 2"), 18);
	EXPECT_EQ(calc_f64(" \t2 + 3\n"), 5);
	EXPECT_EQ(calc_f64("2 /* comment */ + 3 // tail"), 5);
	
	EXPECT_EQ(calc_i64("0x0123"), 291);
	EXPECT_EQ(calc_i64("0x0abc"), 2748);
	
	EXPECT_TRUE(std::isnan(calc_f64("1+2+3z")));
	EXPECT_TRUE(std::isnan(calc_f64("1/0")));
	// EXPECT_TRUE(std::isnan(calc_f64("abc")));
	EXPECT_TRUE(std::isnan(calc_f64("1+")));
	EXPECT_TRUE(std::isnan(calc_f64("(1+2")));
	// EXPECT_TRUE(std::isnan(calc_f64("1 2")));
	
}

TEST(Calc, String)
{
	EXPECT_EQ(calc_string(R"--("abc" + "def")--"), "abcdef");
	EXPECT_EQ(calc_string(R"--("abc" / "def")--"), "abc/def");
	EXPECT_EQ(calc_string(R"--("abc/" / "/def")--"), "abc/def");
	EXPECT_EQ(calc_string(R"--("/" / "etc")--"), "/etc");
	EXPECT_EQ(calc_string(R"--("" / "etc")--"), "/etc");
	EXPECT_EQ(calc_string(R"--("/etc" / "")--"), "/etc/");
	EXPECT_EQ(calc_string(R"--("/etc" / "foo")--"), "/etc/foo");
	EXPECT_EQ(calc_string(R"--("/etc" / "foo" / "bar")--"), "/etc/foo/bar");
	EXPECT_EQ(calc_string(R"--("//abc//" / "//def//")--"), "//abc/def//");
}

TEST(Calc, StrviewLifetime)
{
	Variant result;
	{
		Context cx;
		result = calc(&cx, R"(slice("abc", 0, 2))");
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		ASSERT_TRUE(result.is_strview());
		calc(&cx, std::string(R"(strview v = "abc"; string s = "abc"; strview w = s;)"));
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		testing::internal::CaptureStdout();
		calc(&cx, R"(s = "xyz"; println(v); println(w);)");
		auto output = testing::internal::GetCapturedStdout();
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		EXPECT_EQ(output, "abc\nabc\n");
	}
	EXPECT_EQ(result.to_stdstring(), "ab");
}

TEST(Calc, StrviewFunctionLifetime)
{
	Context cx;
	testing::internal::CaptureStdout();
	Variant result = calc(&cx, R"(
		func void show(strview v) { println(v); }
		func strview get() { string s = "abc"; return s; }
		show("abc"); println(get()); get();
	)");
	auto output = testing::internal::GetCapturedStdout();
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(output, "abc\nabc\n");
	ASSERT_TRUE(result.is_strview());
	EXPECT_EQ(result.to_stdstring(), "abc");
}

TEST(Calc, SliceKeepsFirstArgument)
{
	Context cx;
	Variant result = calc(&cx, R"(
		string s = "abc";
		func i64 change() { s = "xyz"; return 2; }
		slice(s, 0, change());
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.get_variable("s").to_stdstring(), "xyz");
	EXPECT_EQ(result.to_stdstring(), "ab");
}

TEST(Calc, StrviewBounds)
{
	String s("abc");
	StringView end(s.string_, 3, 0);
	ASSERT_TRUE(end.bytes());
	EXPECT_TRUE(end.bytes()->empty());
	EXPECT_TRUE(end.slice(0, 0));
	for (auto bad : {StringView(nullptr, 0, 0), StringView(s.string_, 4, 0),
					 StringView(s.string_, 3, 1), StringView(s.string_, SIZE_MAX, 1),
					 StringView(s.string_, 1, SIZE_MAX)}) {
		EXPECT_FALSE(bad.bytes());
		EXPECT_FALSE(bad.slice(0, 1));
		Context conversion;
		EXPECT_FALSE(convert_value(&conversion, VariableType::String, bad));
		EXPECT_EQ(conversion.what_error(), "Invalid strview");
		for (auto code : {"slice(bad, println(1), 2)", "println(bad)", "printf(bad)",
						  "string x = bad;", R"("a" + bad)", "bad"}) {
			SCOPED_TRACE(code);
			Context cx;
			cx.set_variable("bad", bad);
			testing::internal::CaptureStdout();
			calc(&cx, code);
			auto output = testing::internal::GetCapturedStdout();
			EXPECT_EQ(cx.what_error(), "Invalid strview");
			EXPECT_TRUE(output.empty());
		}
	}
	Context cx;
	auto empty = calc(&cx, R"(slice("abc", 3, 3))");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	ASSERT_TRUE(empty.is_strview());
	EXPECT_EQ(empty.to_stdstring(), "");
}

TEST(Calc, NestedSliceSharesStorage)
{
	Context cx;
	calc(&cx, R"(
		string s = "abcdef";
		auto v = slice(s, 1, 5);
		strview w = slice(v, 1, 3);
		auto nested = slice(slice(s, 1, 5), 1, 3);
		auto grouped = (slice((v), 1, 3));
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	auto source = cx.get_variable("s").to_strview();
	ASSERT_TRUE(source.bytes());
	for (auto name : {"v", "w", "nested", "grouped"}) {
		SCOPED_TRACE(name);
		auto value = cx.get_variable(name);
		ASSERT_TRUE(value.is_strview());
		auto bytes = value.to_strview().bytes();
		ASSERT_TRUE(bytes);
		bool first = std::string_view(name) == "v";
		EXPECT_EQ(*bytes, first ? "bcde" : "cd");
		EXPECT_EQ(bytes->data(), source.bytes()->data() + (first ? 1 : 2));
	}
	auto concat = calc(&cx, "v + w");
	auto path = calc(&cx, "v / w");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_TRUE(concat.is_string());
	EXPECT_EQ(concat.to_stdstring(), "bcdecd");
	EXPECT_TRUE(path.is_string());
	EXPECT_EQ(path.to_stdstring(), "bcde/cd");
	calc(&cx, "-w");
	EXPECT_EQ(cx.what_error(), "Cannot subtract strings");
}

TEST(Calc, SliceByteRanges)
{
	for (auto [code, expected] : std::vector<std::pair<std::string, std::string>>{
		{R"(slice("abc",0,3))", "abc"}, {R"(slice("abc",1,2))", "b"},
		{R"(slice("abc",1,99))", "bc"}, {R"(slice("abc",0,0))", ""},
		{R"(slice("abc",3,3))", ""}, {R"(slice("abc",4,7))", ""},
		{R"(slice("abc",2,1))", ""}, {R"(slice("",0,1))", ""},
		{R"(slice("abc",0,9223372036854775807))", "abc"},
		{R"(slice("AあB",1,4))", "あ"}, {R"(slice("AあB",1,2))", std::string("あ", 1)},
		{R"(slice("a\u0000b",1,3))", std::string("\0b", 2)}}) {
		SCOPED_TRACE(code);
		Context cx;
		auto result = calc(&cx, code);
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		ASSERT_TRUE(result.is_strview());
		EXPECT_EQ(result.to_stdstring(), expected);
	}
}

TEST(Calc, SliceInvalidIndices)
{
	for (std::string index : {"-1", "minimum", "1.9", "\"2\"", "NaN", "Infinity", "view"}) {
		for (auto args : {index + ",2", "0," + index}) {
			Context cx;
			cx.set_variable("minimum", INT64_MIN);
			cx.set_variable("view", StringView(String("2")));
			calc(&cx, "slice(\"abc\"," + args + ")");
			EXPECT_NE(cx.what_error().find("slice"), std::string::npos) << args << cx.diagnostic();
		}
	}
}

TEST(Calc, SliceArgumentOrder)
{
	Context cx;
	auto result = calc(&cx, R"(i64 i = 0; slice("abcd", i = i + 1, i = i + 1);)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(result.to_stdstring(), "b");
	EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 2);
	for (std::string call : {"slice(i=1,2)", "slice(i=1,2,3,4)", "slice(42,i=1,2)",
							 R"(slice("abc",-1,i=2))", R"(slice("abc",1.5,i=2))",
							 R"(slice("abc",1/0,i=2))", R"(slice("abc",missing,i=2))"}) {
		SCOPED_TRACE(call);
		for (auto target : {"strview v", "old"}) {
			Context bad;
			calc(&bad, std::string(R"(i64 i=0; strview old="abc"; )") + target + "=" + call + "; i=9;");
			EXPECT_TRUE(bad.has_error());
			EXPECT_EQ(bad.get_variable("i").to_i64(&bad), 0);
			EXPECT_FALSE(bad.find_variable("v"));
			EXPECT_EQ(bad.get_variable("old").to_stdstring(), "abc");
		}
	}
}

TEST(Calc, SliceDiagnostics)
{
	Context cx;
	calc(&cx, "string s = \"abc\";\nslice(s, 0, s = \"2\");");
	EXPECT_EQ(cx.diagnostic(), "2:13: slice() argument 3: expected i64, got string");
	EXPECT_EQ(cx.get_variable("s").to_stdstring(), "2");
	for (auto [args, error] : std::vector<std::pair<std::string, std::string>>{
		{"42,0,2", "2:9: slice() argument 1: expected string or strview, got i64"},
		{"\"a\", -1,2", "2:14: slice() argument 2: negative index -1"},
		{"\"a\", 1 / 0,2", "2:16: Division by zero"},
		{"\"a\", missing,2", "2:14: Undefined variable: missing"}}) {
		Context bad;
		calc(&bad, "func void f() {\n  slice(" + args + ");\n}\nf();");
		EXPECT_EQ(bad.diagnostic(), error + "\n  f called at 4:1");
	}
}

TEST(Calc, StrviewTypeRules)
{
	Context cx;
	auto result = calc(&cx, R"(
		func strview identity(strview x) { return x; }
		strview v;
		i64 n = 0;
		if (v) n = 1;
		v = "abc";
		if (v) n = n + 2;
		auto w = identity(v);
		v = slice(w, 1, 3);
		v;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.get_variable("n").to_i64(&cx), 2);
	EXPECT_TRUE(cx.get_variable("w").is_strview());
	ASSERT_TRUE(result.is_strview());
	EXPECT_EQ(result.to_stdstring(), "bc");
	cx.set_variable("host", result);
	calc(&cx, "host = 42;");
	EXPECT_TRUE(cx.has_error());
	EXPECT_EQ(cx.get_variable("host").to_stdstring(), "bc");
	for (auto code : {"strview x = 42;", "func strview f() { return 42; } auto x = f();",
					  "func strview f(strview a) { return a; } auto x = f(42);"}) {
		Context bad;
		calc(&bad, code);
		EXPECT_TRUE(bad.has_error()) << code;
		EXPECT_FALSE(bad.find_variable("x"));
	}
}

TEST(Calc, StrviewNumbers)
{
	Context cx;
	calc(&cx, R"(
		func i64 number(i64 x) { return x; }
		auto v = slice("x123y", 1, 4);
		i64 i = number(v);
		f64 f;
		f = v;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 123);
	EXPECT_DOUBLE_EQ(cx.get_variable("f").to_f64(&cx), 123.0);
	for (std::string code : {R"(i64 i=v;)", R"(f64 f=v;)"}) {
		for (std::string value : {"", "123x", "1e9999", "12.3x"}) {
			Context bad;
			bad.set_variable("v", StringView(String(value)));
			calc(&bad, code);
			EXPECT_TRUE(bad.has_error()) << value << code;
		}
	}
	Context bad;
	calc(&bad, R"(i64 i = slice("x9223372036854775808y",1,20);)");
	EXPECT_EQ(bad.what_error(), "Integer overflow");
}

TEST(Calc, StrviewOperators)
{
	for (std::string a : {R"("abc")", R"(slice("zabcz",1,4))"}) {
		for (std::string b : {R"("def")", R"(slice("adefa",1,4))"}) {
			SCOPED_TRACE(a + ", " + b);
			EXPECT_EQ(calc_string(a + "+" + b), "abcdef");
			EXPECT_EQ(calc_string(a + "/" + b), "abc/def");
			for (std::string op : {"==", "!=", "<", "<=", ">", ">="}) {
				SCOPED_TRACE(op);
				EXPECT_EQ(calc_i64(a + op + b), int(op == "!=" || op == "<" || op == "<="));
				EXPECT_EQ(calc_i64(b + op + a), int(op == "!=" || op == ">" || op == ">="));
				EXPECT_EQ(calc_i64(a + op + a), int(op == "==" || op == "<=" || op == ">="));
			}
		}
	}
}

TEST(Calc, StrviewFormatting)
{
	for (std::string fn : {"printf", "eprintf", "sprintf"}) {
		for (bool fail : {false, true}) {
			SCOPED_TRACE(fn);
			Context cx;
			std::string code = R"(auto form = slice("x[%s]y",1,5); auto v = slice("zabcz",1,4); )";
			code += fn + (fail ? "(form,v,1/0);" : "(form,v);");
			testing::internal::CaptureStdout();
			testing::internal::CaptureStderr();
			auto result = calc(&cx, code);
			auto err = testing::internal::GetCapturedStderr();
			auto out = testing::internal::GetCapturedStdout();
			EXPECT_EQ(out, !fail && fn == "printf" ? "[abc]" : "");
			EXPECT_EQ(err, !fail && fn == "eprintf" ? "[abc]" : "");
			if (fail) {
				EXPECT_EQ(cx.what_error(), "Division by zero");
				EXPECT_TRUE(result.is_monostate());
			} else {
				ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
				if (fn == "sprintf") {
					EXPECT_TRUE(result.is_string());
					EXPECT_EQ(result.to_stdstring(), "[abc]");
				} else {
					EXPECT_TRUE(result.is_i64());
					EXPECT_EQ(result.to_i64(&cx), 5);
				}
			}
		}
	}
}

TEST(Calc, SliceStorage)
{
	for (size_t size : {6, 8192}) {
		Context cx;
		std::string text(size, 'a');
		text[2] = 'b';
		cx.set_variable("s", text);
		cx.set_variable("n", int64_t(size));
		calc(&cx, R"(
			auto v = slice(s, 1, n);
			auto w = slice(v, 1, n);
			string copy = w;
		)");
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		auto source = cx.get_variable("s").to_strview();
		auto v = cx.get_variable("v").to_strview();
		auto w = cx.get_variable("w").to_strview();
		auto copy = cx.get_variable("copy");
		ASSERT_TRUE(source && v && w && copy.is_string());
		EXPECT_EQ(v.bytes()->data(), source.bytes()->data() + 1);
		EXPECT_EQ(w.bytes()->data(), source.bytes()->data() + 2);
		EXPECT_NE(copy.to_strview().bytes()->data(), w.bytes()->data());
		EXPECT_EQ(copy.to_stdstring(), text.substr(2));
	}
}

TEST(Calc, StrviewFormatBoundary)
{
	EXPECT_EQ(calc_string(R"(sprintf(slice("x%s",1,2), "abc"))"), calc_string(R"(sprintf("%", "abc"))"));
	EXPECT_EQ(calc_string(R"(sprintf("%d", slice("x1234",1,3)))"), "12");
}

TEST(Calc, TypeErrors)
{
	{ Context cx; calc(&cx, R"--("a" + 1)--"); EXPECT_TRUE(cx.has_error()); }
	{ Context cx; calc(&cx, R"--(1 + "a")--"); EXPECT_TRUE(cx.has_error()); }
	{ Context cx; calc(&cx, R"--("a" - "b")--"); EXPECT_TRUE(cx.has_error()); }
	{ Context cx; calc(&cx, R"--("a" * "b")--"); EXPECT_TRUE(cx.has_error()); }
	{ Context cx; calc(&cx, R"--(-"a")--"); EXPECT_TRUE(cx.has_error()); }
}

TEST(Calc, ErrorResult)
{
	{ Context cx; calc(&cx, "abc"); EXPECT_EQ(cx.what_error(), "Undefined variable: abc"); }
	{ Context cx; calc(&cx, "NaN"); EXPECT_FALSE(cx.has_error()); }
}

TEST(Calc, NestedParseError)
{
	Context cx;
	Statement st;
	parse_statement(&cx, "(1+)", &st);
	EXPECT_TRUE(cx.has_error());
}

TEST(Calc, UnclosedComment)
{
	EXPECT_TRUE(std::isnan(calc_f64("1/*")));
}

TEST(Calc, HexRange)
{
	EXPECT_EQ(calc_i64("0x8000000000000000"), std::numeric_limits<int64_t>::min());
	EXPECT_EQ(calc_i64("-0x10"), -16);
	EXPECT_EQ(calc_i64("-0xFF"), -255);
	EXPECT_EQ(calc_i64("0xFFFFFFFFFFFFFFFF"), -1);
	EXPECT_EQ(calc_i64("-0xFFFFFFFFFFFFFFFF"), 1);
	{ Context cx; calc(&cx, "0x10000000000000000"); EXPECT_EQ(cx.what_error(), "Integer overflow"); }
	{ Context cx; calc(&cx, "0xInfinity"); EXPECT_TRUE(cx.has_error()); }
	{ Context cx; calc(&cx, "-0x8000000000000000"); EXPECT_EQ(cx.what_error(), "Integer overflow"); }
}

TEST(Calc, IntegerDivisionByZero)
{
	Context cx;
	calc(&cx, "0x1 / 0x0");
	EXPECT_EQ(cx.what_error(), "Division by zero");
}

TEST(Calc, IntegerDivision)
{
	EXPECT_EQ(calc_i64("7 / 3"), 2);
	EXPECT_EQ(calc_i64("-7 / 3"), -2);
	EXPECT_EQ(calc_f64("1 / 2.0"), 0.5);
}

TEST(Calc, IntegerArithmeticOverflow)
{
	for (std::string_view expression : {
		"0x7FFFFFFFFFFFFFFF + 0x1",
		"0x8000000000000000 + -1",
		"0x8000000000000000 - 0x1",
		"0x7FFFFFFFFFFFFFFF - -1",
		"0x4000000000000000 * 0x2",
		"0x8000000000000000 * -1",
		"0x8000000000000000 * 2",
		"0x7FFFFFFFFFFFFFFF * -2",
		"0x8000000000000000 / -0x1"
	}) {
		Context cx;
		calc(&cx, expression);
		EXPECT_EQ(cx.what_error(), "Integer overflow") << expression;
	}
	EXPECT_FALSE(calc_i64("0x7FFFFFFFFFFFFFFF + 1").has_value());
}

TEST(Calc, IntegerArithmeticBounds)
{
	EXPECT_EQ(calc_i64("0x7FFFFFFFFFFFFFFF + 0"), std::numeric_limits<int64_t>::max());
	EXPECT_EQ(calc_i64("0x8000000000000000 + 0"), std::numeric_limits<int64_t>::min());
	EXPECT_EQ(calc_i64("0x8000000000000000 - 0"), std::numeric_limits<int64_t>::min());
	EXPECT_EQ(calc_i64("0x7FFFFFFFFFFFFFFF - 0"), std::numeric_limits<int64_t>::max());
	EXPECT_EQ(calc_i64("0x8000000000000000 * 1"), std::numeric_limits<int64_t>::min());
	EXPECT_EQ(calc_i64("0x8000000000000000 * 0"), std::optional<int64_t>(0));
	EXPECT_EQ(calc_i64("0x8000000000000000 / 1"), std::numeric_limits<int64_t>::min());
}

TEST(Calc, IntegerConversionRange)
{
	{ Context cx; Variant v(std::nan("")); (void)v.to_i64(&cx); EXPECT_TRUE(cx.has_error()); }
	{ Context cx; Variant v(9223372036854775808.0); (void)v.to_i64(&cx); EXPECT_TRUE(cx.has_error()); }
	{ Context cx; Variant v; v.value = std::string{}; (void)v.to_i64(&cx); EXPECT_TRUE(cx.has_error()); }
	{ Context cx; Variant v(-0x1p63); EXPECT_EQ(v.to_i64(&cx), std::numeric_limits<int64_t>::min()); EXPECT_FALSE(cx.has_error()); }
	{ Context cx; Variant v(1.9); EXPECT_EQ(v.to_i64(&cx), 1); EXPECT_FALSE(cx.has_error()); }
	EXPECT_FALSE(calc_i64("NaN").has_value());
	EXPECT_FALSE(calc_i64("9223372036854775808").has_value());
	EXPECT_EQ(calc_i64("9223372036854775807"), std::numeric_limits<int64_t>::max());
	EXPECT_EQ(calc_i64("-9223372036854775808"), std::numeric_limits<int64_t>::min());
	{ Context cx; EXPECT_TRUE(calc(&cx, "42").is_i64()); }
	{ Context cx; EXPECT_TRUE(calc(&cx, "42.0").is_f64()); }
}

TEST(Calc, Function)
{
	EXPECT_EQ(calc_f64("sqrt(4)"), 2);
	EXPECT_EQ(calc_f64("sqrt(2+7)"), 3);
	EXPECT_EQ(calc_f64("sqrt(4+3*4)"), 4);
	EXPECT_EQ(calc_f64("1 + sqrt(2+7)"), 4);
	EXPECT_EQ(calc_f64("sqrt(2+7) + 1"), 4);
	EXPECT_EQ(calc_f64("2 * sqrt(2+7)"), 6);
	EXPECT_EQ(calc_f64("sqrt(2+7) * 4"), 12);
	EXPECT_EQ(calc_f64("sqrt(2+7) + sqrt(4+3*4)"), 7);
	EXPECT_EQ(calc_f64("sqrt(2+7) * sqrt(4+3*4)"), 12);
	EXPECT_EQ(calc_f64("sqrt(4*4) / sqrt(2*2)"), 2);
	EXPECT_EQ(calc_f64("sqrt(\"9\")"), 3);
	EXPECT_EQ(calc_f64("sqrt(\"9 \")"), 3);
	EXPECT_EQ(calc_f64("sqrt(\" 9\")"), 3);
	
	EXPECT_EQ(calc_f64("hypot(3, 4)"), 5);
	
	EXPECT_EQ(calc_string(R"--(sprintf("[%d]\n", 3 + 4))--"), "[7]\n");
	
	EXPECT_TRUE(std::isnan(calc_f64("sqrt(-1)")));
	EXPECT_TRUE(std::isnan(calc_f64(R"--(sqrt(\"9z\"))--")));

	{
		Context cx;
		cx.set_variable("x", (double)0);
		Variant v = calc(&cx, R"--(x = 42)--");
		Variant x = cx.get_variable("x");
		EXPECT_EQ(x.to_f64(&cx), 42);
	}
	
	{
		Context cx;
		cx.set_variable("x", (double)0);
		cx.set_variable("y", (double)0);
		Variant v = calc(&cx, R"--(x = 42; y = 57;)--");
		Variant x = cx.get_variable("x");
		EXPECT_EQ(x.to_f64(&cx), 42);
	}
}

TEST(Calc, Assign)
{
	{
		Context cx;
		cx.set_variable("z", (double)0);
		Variant v = calc(&cx, R"--(z = 42 + 57)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 99);
		EXPECT_EQ(v.to_f64(&cx), 99);
	}
	{
		Context cx;
		cx.set_variable("x", (double)42);
		cx.set_variable("y", (double)57);
		cx.set_variable("z", (double)0);
		Variant v = calc(&cx, R"--(z = x + y)--");
		double x = cx.get_variable("x").to_f64(&cx);
		double y = cx.get_variable("y").to_f64(&cx);
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(x, 42);
		EXPECT_EQ(y, 57);
		EXPECT_EQ(z, 99);
		EXPECT_EQ(v.to_f64(&cx), 99);
	}
}

TEST(Calc, If)
{
	{
		Context cx;
		cx.set_variable("z", (double)0);
		Variant v = calc(&cx, R"--(
if (1) {
	z = 12;
} else {
	z = 34;
}
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 12);
	}
	{
		Context cx;
		cx.set_variable("z", (double)0);
		Variant v = calc(&cx, R"--(
if (1)
	z = 12;
else
	z = 34;
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 12);
	}
	{
		Context cx;
		cx.set_variable("z", (double)0);
		Variant v = calc(&cx, R"--(
if (0) {
	z = 12;
} else {
	z = 34;
}
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 34);
	}
	{
		Context cx;
		cx.set_variable("z", (double)0);
		Variant v = calc(&cx, R"--(
if (0)
	z = 12;
else
	z = 34;
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 34);
	}
	{
		Context cx;
		cx.set_variable("z", (double)0);
		Variant v = calc(&cx, R"--(
if (0)
	z = 12;
else if (1)
	z = 34;
else
	z = 56;
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 34);
	}
	{
		Context cx;
		cx.set_variable("z", (double)0);
		Variant v = calc(&cx, R"--(
if (0)
	z = 12;
else if (0)
	z = 34;
else
	z = 56;
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 56);
	}
}

TEST(Calc, For)
{
	{
		Context cx;
		cx.set_variable("z", (double)0);
		cx.set_variable("i", (double)0);
		Variant v = calc(&cx, R"--(
for (i = 0; i < 100; i = i + 1) {
	z = z + i + 1;
}
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 5050);
	}
	{
		Context cx;
		cx.set_variable("z", (double)0);
		cx.set_variable("i", (double)0);
		Variant v = calc(&cx, R"--(
for (i = 0; i < 200; i = i + 1) {
	if (i == 100) {
		break;
	}
	z = z + i + 1;
}
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 5050);		
	}
}

TEST(Calc, While)
{
	{
		Context cx;
		cx.set_variable("z", (double)0);
		cx.set_variable("i", (double)0);
		Variant v = calc(&cx, R"--(
i = 0;
while (i < 100) {
	z = z + i + 1;
	i = i + 1;
}
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 5050);
	}
	{
		Context cx;
		cx.set_variable("z", (double)0);
		cx.set_variable("i", (double)0);
		Variant v = calc(&cx, R"--(
i = 0;
while (i < 200) {
	if (i == 100) {
		break;
	}
	z = z + i + 1;
	i = i + 1;
}
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 5050);
	}
}

TEST(Calc, DoWhile)
{
	{
		Context cx;
		cx.set_variable("z", (double)0);
		cx.set_variable("i", (double)0);
		Variant v = calc(&cx, R"--(
i = 0;
do {
	i = i + 1;
	z = z + i;
} while (i < 100);
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 5050);
	}
	{
		Context cx;
		cx.set_variable("z", (double)0);
		cx.set_variable("i", (double)0);
		Variant v = calc(&cx, R"--(
i = 0;
do {
	i = i + 1;
	z = z + i;
	if (i == 100) {
		break;
	}
} while (i < 200);
)--");
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 5050);
	}
}

TEST(Calc, UnclosedBlock)
{
	for (std::string_view source : {"if (1) { 2;", "while (0) {", "if (1) {}"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.has_error(), source != "if (1) {}") << source;
	}
}

TEST(Calc, BreakAfterLoop)
{
	for (std::string_view loop : {
		"for (i = 0; i < 0; i = i + 1) {}",
		"while (0) {}",
		"do {} while (0);"
	}) {
		Context cx;
		cx.set_variable("i", int64_t{0});
		calc(&cx, std::string(loop) + " break;");
		EXPECT_EQ(cx.what_error(), "Break statement not within a loop") << loop;
	}
}

TEST(Calc, MissingBody)
{
	for (auto source : {"if (1)", "if (0) x = 1; else", "while (0)", "while (1)",
						"for (x = 0; x < 1; x = x + 1)"}) {
		Context cx;
		Statement st;
		EXPECT_EQ(parse_statement(&cx, source, &st), 0) << source;
		EXPECT_TRUE(cx.has_error()) << source;
	}
	Context cx;
	cx.set_variable("x", int64_t{1});
	calc(&cx, "if (1) {} while (x) x = 0;");
	EXPECT_FALSE(cx.has_error());
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 0);
}

TEST(Calc, StopOnError)
{
	for (auto source : {"1 / 0; break;", "while (1) { 1 / 0; break; }",
						"for (x = 0; x < 1; x = 1 / 0) {}",
						"do { 1 / 0; } while (0);", "if (1 / 0) {} else break;",
						"hypot(1 / 0, missing(1))", "1 / 0; println(123);"}) {
		Context cx;
		cx.set_variable("x", int64_t{0});
		testing::internal::CaptureStdout();
		calc(&cx, source);
		EXPECT_EQ(testing::internal::GetCapturedStdout(), "") << source;
		EXPECT_EQ(cx.what_error(), "Division by zero") << source;
		EXPECT_EQ(cx.breakable, 0) << source;
	}
	Context cx;
	cx.set_variable("x", int64_t{0});
	calc(&cx, "while (1) { while (1) break; x = 1; break; }");
	EXPECT_FALSE(cx.has_error());
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 1);
	EXPECT_EQ(cx.breakable, 0);
}

TEST(Calc, GreaterThan)
{
	EXPECT_EQ(calc_i64("2 > 1"), 1);
	EXPECT_EQ(calc_i64("1 > 2"), 0);
	EXPECT_EQ(calc_i64("2 > 2"), 0);
	EXPECT_EQ(calc_i64("2.0 > 1.0"), 1);
	EXPECT_EQ(calc_i64("1.0 > 2.0"), 0);
	EXPECT_EQ(calc_i64("2.0 > 2"), 0);
	EXPECT_EQ(calc_i64("2 >= 2"), 1);
}

TEST(Calc, CopyVariable)
{
	Context cx;
	cx.set_variable("x", int64_t{9});
	cx.set_variable("y", int64_t{2});
	Variant result = calc(&cx, "x = y; y = 7; x + 1");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(result.to_i64(&cx), 3);
	EXPECT_TRUE(cx.get_variable("x").is_i64());
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 2);
	EXPECT_EQ(calc(&cx, "x").to_i64(&cx), 2);
	calc(&cx, "x = missing");
	EXPECT_EQ(cx.what_error(), "Undefined variable: missing");
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 2);
}

TEST(Calc, VariableArguments)
{
	Context cx;
	cx.set_variable("x", int64_t{9});
	cx.set_variable("y", int64_t{2});
	EXPECT_DOUBLE_EQ(calc(&cx, "sqrt(x)").to_f64(&cx), 3);
	EXPECT_DOUBLE_EQ(calc(&cx, "hypot(x, y)").to_f64(&cx), std::sqrt(85.0));
	testing::internal::CaptureStdout();
	calc(&cx, "println(x)");
	EXPECT_EQ(testing::internal::GetCapturedStdout(), "9\n");
	EXPECT_EQ(calc(&cx, R"(sprintf("%d", y))").to_stdstring(), "2");
	EXPECT_DOUBLE_EQ(calc(&cx, "sqrt(x = x + 7)").to_f64(&cx), 4);
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 16);
	EXPECT_FALSE(cx.has_error()) << cx.what_error();
}

TEST(Calc, NegateVariable)
{
	Context cx;
	cx.set_variable("y", int64_t{2});
	EXPECT_EQ(calc(&cx, "-y + 1").to_i64(&cx), -1);
	EXPECT_EQ(calc(&cx, "-(y + 0)").to_i64(&cx), -2);
	EXPECT_EQ(cx.get_variable("y").to_i64(&cx), 2);
	ASSERT_FALSE(cx.has_error());
	cx.set_variable("y", std::numeric_limits<int64_t>::min());
	calc(&cx, "-y");
	EXPECT_EQ(cx.what_error(), "Integer overflow");
}

TEST(Calc, StringComparison)
{
	EXPECT_EQ(calc_i64(R"("" == "")"), 1);
	EXPECT_EQ(calc_i64(R"("a" != "a")"), 0);
	EXPECT_EQ(calc_i64(R"("a" < "ab")"), 1);
	EXPECT_EQ(calc_i64(R"("a" <= "a")"), 1);
	EXPECT_EQ(calc_i64(R"("ab" > "a")"), 1);
	EXPECT_EQ(calc_i64(R"("" >= "a")"), 0);
	Context cx;
	cx.set_variable("x", int64_t{9});
	calc(&cx, R"(if ("a" == "b") x = 1;)");
	EXPECT_FALSE(cx.has_error());
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 9);
}

TEST(Calc, LargeFloatOutput)
{
	EXPECT_EQ(Variant(1.5).to_stdstring(), "1.500000");
	for (double v : {1e100, std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest()}) {
		auto s = Variant(v).to_stdstring();
		ASSERT_GE(s.size(), 7u);
		EXPECT_EQ(s.substr(s.size() - 7), ".000000");
		double parsed = 0;
		auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), parsed);
		EXPECT_EQ(ec, std::errc{});
		EXPECT_EQ(end, s.data() + s.size());
		EXPECT_EQ(parsed, v);
	}
}

TEST(Calc, ComparisonTruthTable)
{
	struct Comparison {
		const char *op;
		int less, equal, greater;
	};
	const Comparison cases[] = {
		{"==", 0, 1, 0}, {"!=", 1, 0, 1},
		{"<",  1, 0, 0}, {"<=", 1, 1, 0},
		{">",  0, 0, 1}, {">=", 0, 1, 1},
	};
	for (auto const &test : cases) {
		auto check = [&](std::string lhs, std::string rhs, int expected) {
			auto expression = lhs + " " + test.op + " " + rhs;
			SCOPED_TRACE(expression);
			Context cx;
			auto result = calc(&cx, expression);
			ASSERT_FALSE(cx.has_error()) << cx.what_error();
			ASSERT_TRUE(result.is_i64());
			EXPECT_EQ(result.to_i64(&cx), expected);
		};
		check("9007199254740992", "9007199254740993", test.less);
		check("-1", "-1", test.equal);
		check("2", "-1", test.greater);
		check("-1.5", "-1", test.less);
		check("2", "2.0", test.equal);
		check("2.5", "2.0", test.greater);
		check(R"("a")", R"("ab")", test.less);
		check(R"("")", R"("")", test.equal);
		check(R"("b")", R"("aa")", test.greater);
	}
}

TEST(Calc, SignedDivisionAndZero)
{
	EXPECT_EQ(calc_i64("7 / -3"), -2);
	EXPECT_EQ(calc_i64("-7 / -3"), 2);
	EXPECT_EQ(calc_i64("-1 / 2"), 0);
	EXPECT_EQ(calc_i64("0 / -1"), 0);
	EXPECT_EQ(calc_i64("1 / 0"), std::nullopt);
	EXPECT_EQ(calc_i64("-9223372036854775808 / -1"), std::nullopt);
	EXPECT_EQ(calc_i64("-9223372036854775809"), std::nullopt);
	EXPECT_EQ(calc_f64("7 / -2.0"), -3.5);
}

TEST(Calc, UnicodeEscapes)
{
	EXPECT_EQ(calc_string(R"("\u0041\u00E9\u3042\uD83D\uDE00")"), "A\xC3\xA9\xE3\x81\x82\xF0\x9F\x98\x80");
	EXPECT_EQ(calc_string(R"("a\u0000b")"), std::string("a\0b", 3));
	EXPECT_EQ(calc_string(R"("\uD800\uDC00\uDBFF\uDFFF")"), "\xF0\x90\x80\x80\xF4\x8F\xBF\xBF");
}

TEST(Calc, InvalidUnicodeEscapes)
{
	for (auto source : {R"("\u12")", R"("\u12g4")", R"("\uD800")",
						R"("\uDC00")", R"("\uD800\u0041")", R"("\uD800\uD800")"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
	}
}

TEST(Calc, CopyVariablePreservesType)
{
	Context cx;
	cx.set_auto_variable("x", int64_t{0});
	cx.set_auto_variable("y", 2.5);
	auto number = calc(&cx, "x = y; y = 0; -x");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	ASSERT_TRUE(number.is_f64());
	EXPECT_EQ(number.to_f64(&cx), -2.5);
	EXPECT_EQ(cx.get_variable("x").to_f64(&cx), 2.5);

	auto text = calc(&cx, R"(y = "old"; x = y; y = "new"; x)");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	ASSERT_TRUE(text.is_string());
	EXPECT_EQ(text.to_stdstring(), "old");
	EXPECT_EQ(cx.get_variable("y").to_stdstring(), "new");
}

TEST(Calc, FunctionArgumentSideEffects)
{
	Context cx;
	cx.set_variable("x", int64_t{3});
	auto result = calc(&cx, "hypot(x, x = x + 1)");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(result.to_f64(&cx), 5.0);
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 4);

	calc(&cx, "hypot(1 / 0, x = 99)");
	EXPECT_EQ(cx.what_error(), "Division by zero");
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 4);
}

TEST(Calc, LoopErrorStopsSideEffects)
{
	struct Case {
		const char *source;
		int expected;
	};
	const Case cases[] = {
		{"for (x = 1 / 0; x < 2; x = x + 1) x = 2;", 0},
		{"for (x = 1; 1 / 0; x = 3) x = 2;", 1},
		{"for (x = 1; x < 2; x = 3) x = 1 / 0;", 1},
		{"for (x = 1; x < 2; x = 1 / 0) x = 2;", 2},
		{"while (1 / 0) x = 1;", 0},
		{"do { x = 1; } while (1 / 0);", 1},
		{"while (1) { do { x = 1; x = 1 / 0; } while (0); x = 2; break; }", 1},
	};
	for (auto const &test : cases) {
		SCOPED_TRACE(test.source);
		Context cx;
		cx.set_variable("x", int64_t{0});
		calc(&cx, std::string(test.source) + " x = 99;");
		EXPECT_EQ(cx.what_error(), "Division by zero");
		EXPECT_EQ(cx.breakable, 0);
		auto x = cx.get_variable("x");
		ASSERT_TRUE(x.is_i64());
		EXPECT_EQ(x.to_i64(&cx), test.expected);
	}
}

TEST(Calc, BreakSkipsUpdateAndCondition)
{
	Context cx;
	cx.set_variable("x", int64_t{0});
	calc(&cx, "for (x = 1; x < 3; x = 1 / 0) { if (x == 1) break; }"
	          "do { x = x + 1; break; } while (1 / 0);");
	EXPECT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 2);
	EXPECT_EQ(cx.breakable, 0);
}

TEST(Calc, ParseFailurePreventsExecution)
{
	for (auto source : {"if (1) /* missing body */", "while (0) // missing body",
						"if (1) { if (0) {} else }", "do {} while (", "sqrt(1,)", "1 /*"}) {
		Context cx;
		cx.set_variable("x", int64_t{7});
		calc(&cx, std::string("x = 42; ") + source);
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 7) << source;
	}
}

TEST(Calc, FloatOutputBufferBoundary)
{
	// 2^140 has 43 decimal digits. The decimal point and six zeros fill 50 bytes.
	const std::string expected = "1393796574908163946345982392040522594123776.000000";
	EXPECT_EQ(Variant(0x1p140).to_stdstring(), expected);
	EXPECT_EQ(Variant(-0x1p140).to_stdstring(), "-" + expected);

	Context cx;
	cx.set_variable("x", -0x1p140);
	testing::internal::CaptureStdout();
	auto count = calc(&cx, "println(x)");
	auto output = testing::internal::GetCapturedStdout();
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(output, "-" + expected + "\n");
	EXPECT_EQ(count.to_i64(&cx), 52);
}

TEST(Calc, Declaration)
{
	{
		Context cx;
		Variant v = calc(&cx, R"--(
f64 x;
x = 42;
)--");
		Variant x = cx.get_variable("x");
		EXPECT_TRUE(x.is_f64());
		EXPECT_EQ(x.to_f64(&cx), 42);
	}
	{
		Context cx;
		Variant v = calc(&cx, R"--(
f64 x = 42;
)--");
		Variant x = cx.get_variable("x");
		EXPECT_TRUE(x.is_f64());
		EXPECT_EQ(x.to_f64(&cx), 42);
	}
	{
		Context cx;
		Variant v = calc(&cx, R"--(
f64 x = 42;
f64 y = 57;
f64 z = x + y;
)--");
		Variant z = cx.get_variable("z");
		EXPECT_TRUE(z.is_f64());
		EXPECT_EQ(z.to_f64(&cx), 99);
	}
	{
		Context cx;
		Variant v = calc(&cx, R"--(
i64 x;
x = 42;
)--");
		Variant x = cx.get_variable("x");
		EXPECT_TRUE(x.is_i64());
		EXPECT_EQ(x.to_i64(&cx), 42);
	}
	{
		Context cx;
		Variant v = calc(&cx, R"--(
i64 x = 42;
)--");
		Variant x = cx.get_variable("x");
		EXPECT_TRUE(x.is_i64());
		EXPECT_EQ(x.to_i64(&cx), 42);
	}
	{
		Context cx;
		Variant v = calc(&cx, R"--(
i64 x = 42;
i64 y = 57;
i64 z = x + y;
)--");
		Variant z = cx.get_variable("z");
		EXPECT_TRUE(z.is_i64());
		EXPECT_EQ(z.to_i64(&cx), 99);
	}
	{
		Context cx;
		Variant v = calc(&cx, R"--(
string x;
x = "abc";
)--");
		Variant x = cx.get_variable("x");
		EXPECT_TRUE(x.is_string());
		EXPECT_EQ(x.to_stdstring(), "abc");
	}
	{
		Context cx;
		Variant v = calc(&cx, R"--(
string x = "abc";
)--");
		Variant x = cx.get_variable("x");
		EXPECT_TRUE(x.is_string());
		EXPECT_EQ(x.to_stdstring(), "abc");
	}
	{
		Context cx;
		Variant v = calc(&cx, R"--(
string x = "abc";
string y = "def";
string z = x + y;
)--");
		Variant z = cx.get_variable("z");
		EXPECT_TRUE(z.is_string());
		EXPECT_EQ(z.to_stdstring(), "abcdef");
	}
	{
		Context cx;
		Variant v = calc(&cx, R"--(
auto x = "abc";
auto y = "def";
auto z = x / y;
)--");
		Variant z = cx.get_variable("z");
		EXPECT_TRUE(z.is_string());
		EXPECT_EQ(z.to_stdstring(), "abc/def");
	}
}

TEST(Calc, FailedDeclaration)
{
	for (auto source : {"i64 x = 1 / 0;", "string x = missing;", "i64 x = 1e100;",
						"i64 x = \"abc\";", "auto x = sqrt(-1);"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_EQ(cx.variables.count("x"), 0u) << source;
	}
}

TEST(Calc, FailedAssignmentPreservesValue)
{
	for (auto source : {"i64 x = 7; x = \"abc\";", "i64 x = 7; x = 1e100;",
						"f64 x = 7; x = \"1x\";"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_EQ(cx.get_variable("x").to_f64(&cx), 7) << source;
	}
}

TEST(Calc, DeclarationStopsOnFirstError)
{
	Context cx;
	calc(&cx, "i64 a = 7, b = 1 / 0, c = 2; i64 d; break;");
	EXPECT_EQ(cx.what_error(), "Division by zero");
	EXPECT_EQ(cx.variables.size(), 1u);
	EXPECT_EQ(cx.get_variable("a").to_i64(&cx), 7);

	Context nested;
	calc(&nested, "i64 x = 7; while (1) { x = \"abc\"; break; } break;");
	EXPECT_EQ(nested.what_error(), "Unexpected characters after integer");
	EXPECT_EQ(nested.breakable, 0);
	EXPECT_EQ(nested.get_variable("x").to_i64(&nested), 7);
}

TEST(Calc, InitializeFromVariable)
{
	Context cx;
	calc(&cx, R"(i64 a = 42, b = a; f64 f = (a); string s = "abc", t = s;
	             auto copy = a; a = 9; s = "changed";)");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.get_variable("b").to_i64(&cx), 42);
	EXPECT_TRUE(cx.get_variable("f").is_f64());
	EXPECT_EQ(cx.get_variable("f").to_f64(&cx), 42);
	EXPECT_EQ(cx.get_variable("t").to_stdstring(), "abc");
	EXPECT_TRUE(cx.get_variable("copy").is_i64());
	EXPECT_EQ(calc(&cx, "copy + 1").to_i64(&cx), 43);
}

TEST(Calc, AutoReassignment)
{
	Context cx;
	calc(&cx, "auto x, y = 1; x = 42; y = 2.5; i64 fixed = x;");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 42);
	EXPECT_EQ(cx.get_variable("y").to_f64(&cx), 2.5);
	calc(&cx, R"(x = "abc"; y = x; fixed = 3.5;)");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.get_variable("y").to_stdstring(), "abc");
	EXPECT_TRUE(cx.get_variable("fixed").is_i64());
	EXPECT_EQ(cx.get_variable("fixed").to_i64(&cx), 3);
}

TEST(Calc, InvalidFloatText)
{
	for (auto source : {R"(f64 x = "abc";)", R"(f64 x = "";)", R"(f64 x = "1e9999";)"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.what_error(), "Invalid floating-point number") << source;
		EXPECT_EQ(cx.variables.count("x"), 0u);
	}
	Context cx;
	calc(&cx, R"(f64 x = "NaN", y = " 2.5 ";)");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_TRUE(std::isnan(cx.get_variable("x").to_f64(&cx)));
	calc(&cx, R"(y = "abc";)");
	EXPECT_TRUE(cx.has_error());
	EXPECT_EQ(cx.get_variable("y").to_f64(&cx), 2.5);
}

TEST(Calc, AssignmentResultUsesStoredType)
{
	Context cx;
	auto v = calc(&cx, "i64 x; x = 1.9;");
	ASSERT_TRUE(v.is_i64());
	EXPECT_EQ(v.to_i64(&cx), 1);
	calc(&cx, "if (x = 0.5) x = 9;");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 0);
	auto text = calc(&cx, "string s; s = 42;");
	ASSERT_TRUE(text.is_string());
	EXPECT_EQ(text.to_stdstring(), "42");
	EXPECT_EQ(calc_f64("f64 a; (a = 1) / 2"), 0.5);
}

TEST(Calc, RedeclarationAndBlockScope)
{
	for (auto source : {"i64 x = 7, x = 1 / 0;", "i64 x = 7; string x = \"new\";"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.what_error(), "Variable already declared: x");
		EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 7);
	}
	Context cx;
	calc(&cx, R"(
		i64 x = 9, i = 0, total = 0;
		for (i = 0; i < 3; i = i + 1) {
			i64 x = i;
			total = total + x;
			if (i == 2) { i64 temp = x; break; }
		}
	)");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 9);
	EXPECT_EQ(cx.get_variable("total").to_i64(&cx), 3);
	EXPECT_TRUE(cx.get_variable("temp").is_monostate());
	calc(&cx, "if (1) { i64 x = 1, x = 2; }");
	EXPECT_EQ(cx.what_error(), "Variable already declared: x");
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 9);
	EXPECT_TRUE(cx.local_scopes.empty());
}

TEST(Calc, ReservedVariableNames)
{
	for (auto name : {"if", "else", "for", "while", "do", "break", "return", "func",
					  "i64", "f64", "string", "strview", "auto", "void", "NaN", "Infinity"}) {
		Context cx;
		calc(&cx, std::string("i64 valid = 1, ") + name + ";");
		EXPECT_EQ(cx.what_error(), std::string("Reserved variable name: ") + name);
		EXPECT_TRUE(cx.variables.empty());
	}
	EXPECT_EQ(calc_i64("i64 if_x = 1, NaN2 = 2, Infinity_ = 3; if_x + NaN2 + Infinity_"), 6);
}

TEST(Calc, DeclarationSyntaxErrors)
{
	for (auto source : {"i64 /*", "i64 x /*", "i64 x, /*", "i64 x = 1 /*"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.what_error(), "unterminated comment") << source;
		EXPECT_TRUE(cx.variables.empty());
	}
	for (auto source : {"i64 ;", "auto /* gap */ = 1;", "f64 a, ;", "string 1x;"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.what_error(), "Expected symbol after type declaration") << source;
		EXPECT_TRUE(cx.variables.empty());
	}
	Context cx;
	calc(&cx, "i64 x = 1");
	EXPECT_EQ(cx.what_error(), "Expected ';' after variable declaration");
	EXPECT_TRUE(cx.variables.empty());
}

TEST(Calc, UserFunctionCalls)
{
	Context cx;
	testing::internal::CaptureStdout();
	calc(&cx, R"(func void myfunc() { println("Hello, world"); })");
	EXPECT_EQ(testing::internal::GetCapturedStdout(), "");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();

	testing::internal::CaptureStdout();
	calc(&cx, "myfunc(); myfunc(); myfunc(); empty(); func void empty( /* gap */ ) {}");
	EXPECT_EQ(testing::internal::GetCapturedStdout(), "Hello, world\nHello, world\nHello, world\n");
	EXPECT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.call_depth, 0u);
}

TEST(Calc, InvalidFunctionDefinitions)
{
	struct Case {
		const char *source;
		const char *diagnostic;
	};
	const Case cases[] = {
		{"func", "Expected return type"},
		{"func auto f() {}", "Expected return type"},
		{"func void () {}", "Expected function name"},
		{"func void f", "Expected '('"},
		{"func void f f();", "Expected '('"},
		{"func void f(i64) {}", "Expected parameter name"},
		{"func void f( { }", "Expected ')'"},
		{"func void f()", "Expected '{'"},
		{"func void f() {", "Expected '}'"},
		{"func void f( /*", "unterminated comment"},
		{"func void f() { /*", "unterminated comment"},
	};
	for (auto const &test : cases) {
		SCOPED_TRACE(test.source);
		Context cx;
		calc(&cx, "func void existing() {}");
		ASSERT_FALSE(cx.has_error());
		testing::internal::CaptureStdout();
		calc(&cx, std::string("println(1); func void pending() {} ") + test.source);
		EXPECT_EQ(testing::internal::GetCapturedStdout(), "");
		EXPECT_TRUE(cx.has_error());
		EXPECT_NE(cx.what_error().find(test.diagnostic), std::string::npos) << cx.what_error();
		EXPECT_EQ(cx.functions.size(), 1u);
		EXPECT_EQ(cx.functions.count("existing"), 1u);
	}
}

TEST(Calc, MissingFunctionBody)
{
	Context cx;
	cx.functions.emplace("f", Function{"f", nullptr});
	calc(&cx, "f();");
	EXPECT_EQ(cx.what_error(), "Missing function body: f");
	EXPECT_EQ(cx.call_depth, 0u);
}

TEST(Calc, UserFunctionDepthBoundary)
{
	Context cx;
	cx.max_call_depth = 2;
	calc(&cx, "i64 x = 0; func void a() { b(); } func void b() { x = x + 1; } a(); a(); a();");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 3);
	EXPECT_EQ(cx.call_depth, 0u);

	calc(&cx, "func void outer() { a(); } outer(); x = 99;");
	EXPECT_EQ(cx.what_error(), "Maximum call depth exceeded: b");
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 3);
	EXPECT_EQ(cx.call_depth, 0u);
	EXPECT_TRUE(cx.local_scopes.empty());
}

TEST(Calc, UserFunctionRecursion)
{
	for (auto source : {"func void f() { f(); } f();",
						"func void f() { g(); } func void g() { f(); } f();"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.what_error(), "Maximum call depth exceeded: f") << source;
		EXPECT_EQ(cx.call_depth, 0u);
		EXPECT_TRUE(cx.local_scopes.empty());
	}
}

TEST(Calc, UserFunctionDepthAfterError)
{
	Context cx;
	calc(&cx, "func void f() { g(); } func void g() { 1 / 0; } f();");
	EXPECT_EQ(cx.what_error(), "Division by zero");
	EXPECT_EQ(cx.call_depth, 0u);
	EXPECT_TRUE(cx.local_scopes.empty());
}

TEST(Calc, FunctionRegistration)
{
	for (auto source : {"func void if() {}", "func void sqrt() {}", "func void slice() {}", "func void old() {}",
						"func void pending() {}", "func void outer() { func void inner() {} }"}) {
		Context cx;
		calc(&cx, "i64 x = 0; func void old() { x = 1; }");
		ASSERT_FALSE(cx.has_error());
		auto original = cx.functions.at("old").block;
		calc(&cx, std::string("x = 9; func void pending() {} ") + source);
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_EQ(cx.functions.size(), 1u);
		EXPECT_EQ(cx.functions.at("old").block, original);
		EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 0);
	}
}

TEST(Calc, InvalidVoidCalls)
{
	for (auto input : {"f(x = 7);", "x = f();", "i64 y = f();", "f() + 1;", "1 + f();",
					   "-f();", "if (f()) {}", "while (f()) {}", "println(f());"}) {
		SCOPED_TRACE(input);
		Context cx;
		calc(&cx, "i64 x = 0; func void f() { println(1); x = 99; }");
		ASSERT_FALSE(cx.has_error());
		testing::internal::CaptureStdout();
		calc(&cx, input);
		EXPECT_EQ(testing::internal::GetCapturedStdout(), "");
		EXPECT_EQ(cx.what_error(), std::string_view(input) == "f(x = 7);" ?
				  "f() expected 0 arguments, got 1" : "Void function used as a value: f");
		EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 0);
		EXPECT_EQ(cx.variables.count("y"), 0u);
	}
}

TEST(Calc, FunctionScope)
{
	Context cx;
	calc(&cx, R"(
		i64 x = 1, seen = 0;
		func void set() { i64 temp = 7; x = temp; }
		func void caller() { i64 x = 2; set(); seen = x; }
		if (1) { i64 x = 3; caller(); caller(); }
	)");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 7);
	EXPECT_EQ(cx.get_variable("seen").to_i64(&cx), 2);
	EXPECT_TRUE(cx.local_scopes.empty());
	calc(&cx, "func void read() { x = hidden; } if (1) { i64 hidden = 4; read(); }");
	EXPECT_EQ(cx.what_error(), "Undefined variable: hidden");
	EXPECT_TRUE(cx.local_scopes.empty());
}

TEST(Calc, FunctionBreakBoundary)
{
	Context cx;
	calc(&cx, "func void ok() { while (1) break; } while (1) { ok(); break; }");
	ASSERT_FALSE(cx.has_error());
	calc(&cx, "func void bad() { break; } while (1) { bad(); break; }");
	EXPECT_EQ(cx.what_error(), "Break statement not within a loop");
	EXPECT_EQ(cx.breakable, 0);
	EXPECT_EQ(cx.call_depth, 0u);
	EXPECT_TRUE(cx.local_scopes.empty());
}

TEST(Calc, ReturnFromNestedLoop)
{
	Context cx;
	calc(&cx, R"(
		i64 x = 0;
		func void stop() {
			for (x = 1; x < 3; x = 1 / 0) {
				do { if (x == 1) return; } while (1 / 0);
			}
			x = 99;
		}
		func void caller() { stop(); x = x + 1; }
		while (1) { caller(); break; }
	)");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 2);
	EXPECT_EQ(cx.breakable, 0);
	EXPECT_EQ(cx.call_depth, 0u);
	EXPECT_TRUE(cx.local_scopes.empty());
}

TEST(Calc, InvalidReturn)
{
	for (auto source : {"return;", "if (0) return;", "func void f() { return 1; }",
						"func void f() { return }"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_TRUE(cx.functions.empty());
	}
}

TEST(Calc, FunctionDiagnostics)
{
	Context cx;
	calc(&cx, std::string("func void a() {\n  b();\n}\nfunc void b() {\n  1 / 0;\n}"));
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	calc(&cx, "\n  a();");
	ASSERT_TRUE(cx.has_error());
	EXPECT_EQ(cx.what_error(), "Division by zero");
	EXPECT_EQ(cx.error->line, 5u);
	EXPECT_EQ(cx.error->column, 5u);
	ASSERT_EQ(cx.error->calls.size(), 2u);
	EXPECT_EQ(cx.diagnostic(), "5:5: Division by zero\n  a called at 2:3\n  b called at 2:3");
	EXPECT_TRUE(cx.calls.empty());

	Context syntax;
	calc(&syntax, "\nfunc void f(  {}");
	ASSERT_TRUE(syntax.has_error());
	EXPECT_EQ(syntax.error->line, 2u);
	EXPECT_EQ(syntax.error->column, 15u);
	EXPECT_NE(syntax.what_error().find("Expected ')'"), std::string::npos);

	Context arity;
	calc(&arity, "func void f() {}\n  f(2);");
	EXPECT_EQ(arity.diagnostic(), "2:3: f() expected 0 arguments, got 1");
}

TEST(Calc, TypedParameters)
{
	Context cx;
	testing::internal::CaptureStdout();
	calc(&cx, R"(
		func void show(i64 n, string label) { println(label, n); n = 99; }
		func void pair(i64 a, f64 b) { show(a, "first"); println(b); }
		i64 x = 0;
		if (1) {
			i64 x = 2;
			pair(x = x + 1, x = x + 1);
			show(x, 42);
		}
	)");
	EXPECT_EQ(testing::internal::GetCapturedStdout(), "first 3\n4.000000\n42 4\n");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 0);
	EXPECT_TRUE(cx.local_scopes.empty());
}

TEST(Calc, InvalidParameters)
{
	for (auto list : {"i64 x, f64 x", "string if", "void x", "auto n", "i64 n,", "i64 a f64 b"}) {
		Context cx;
		calc(&cx, std::string("func void f(") + list + ") {}");
		EXPECT_TRUE(cx.has_error()) << list;
		EXPECT_TRUE(cx.functions.empty());
	}
	for (auto input : {"f(x = 9);", "f(x = 9, 2, 3);", R"(f("bad", x = 9);)", "f(1 / 0, x = 9);"}) {
		Context cx;
		calc(&cx, "i64 x = 0; func void f(i64 a, i64 b) { x = 99; }");
		ASSERT_FALSE(cx.has_error());
		calc(&cx, input);
		EXPECT_TRUE(cx.has_error()) << input;
		EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 0);
		EXPECT_EQ(cx.call_depth, 0u);
		EXPECT_TRUE(cx.local_scopes.empty());
	}
}

TEST(Calc, TypedFunctionResult)
{
	EXPECT_EQ(calc_i64("func i64 twice(i64 n) { return n * 2; } twice(3) + 1"), 7);
	EXPECT_EQ(calc_i64("func i64 trunc(f64 n) { return n; } trunc(3.9)"), 3);
	EXPECT_EQ(calc_f64("func f64 one() { return 1; } one() / 2"), 0.5);
	EXPECT_EQ(calc_string(R"(func string text(i64 x) { return x; } text(7) + "!")"), "7!");
	EXPECT_EQ(calc_i64(R"(
		func i64 factorial(i64 n) {
			if (n <= 1) return 1;
			return n * factorial(n - 1);
		}
		factorial(6)
	)"), 720);
}

TEST(Calc, ReturnLocalFromLoop)
{
	Context cx;
	auto value = calc(&cx, R"(
		func string label(i64 n) {
			for (n = n + 1; n < 5; n = 1 / 0) {
				do {
					string local = n;
					if (n == 3) return local;
				} while (0);
			}
			return "other";
		}
		label(2)
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(value.to_stdstring(), "3");
	EXPECT_TRUE(cx.local_scopes.empty());
	EXPECT_TRUE(cx.calls.empty());
	EXPECT_EQ(cx.breakable, 0);
}

TEST(Calc, ReturnValueErrors)
{
	for (auto source : {"func i64 f() { return; }", "func i64 f() { return 1 }",
						"func i64 f() { if (0) return 1; }", R"(func i64 f() { return "bad"; })",
						"func i64 f() { return 1 / 0; }", "func i64 f() { auto n; return n; }",
						"func void g() {} func i64 f() { return g(); }"}) {
		SCOPED_TRACE(source);
		Context cx;
		cx.set_variable("x", int64_t{7});
		calc(&cx, std::string(source) + " x = f(); x = 99;");
		EXPECT_TRUE(cx.has_error());
		EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 7);
		EXPECT_TRUE(cx.local_scopes.empty());
		EXPECT_EQ(cx.call_depth, 0u);
	}
}

TEST(Calc, ReturnConversionDiagnostic)
{
	Context cx;
	calc(&cx, "func i64 bad() {\n  return \"x\";\n}\nbad();");
	EXPECT_EQ(cx.diagnostic(), "2:3: Unexpected characters after integer\n  bad called at 4:1");
}

TEST(Calc, SliceExample)
{
	Context cx;
	testing::internal::CaptureStdout();
	Variant v = calc(&cx, R"--(
string s = "Hello, world";
strview v = s;
string t = slice(v, 2, 10);
printf("%s\n", slice(t, 1, 7));
)--");
	auto output = testing::internal::GetCapturedStdout();
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.get_variable("t").to_stdstring(), "llo, wor");
	EXPECT_EQ(output, "lo, wo\n");
	EXPECT_EQ(v.to_i64(&cx), 7);
}

int main(int argc, char **argv)
{
	::testing::InitGoogleTest(&argc, argv);
	return RUN_ALL_TESTS();
}
