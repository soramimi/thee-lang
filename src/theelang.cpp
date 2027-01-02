#include "theelang.h"
#include "theefunc.h"
#include <cassert>

namespace theelang {

std::unordered_map<std::string_view, function_t> const builtin_function_map = {
{ fn_sqrt, lib_math_sqrt },
{ fn_hypot, lib_math_hypot },
{ kw_bytes, lib_std_bytes },
{ kw_string, lib_std_string },
{ fn_clone, lib_std_clone },
{ fn_fill, lib_std_fill },
{ fn_copy, lib_std_copy },
{ fn_resize, lib_std_resize },
{ fn_append, lib_std_append },
{ fn_hex, lib_std_hex },
{ fn_unhex, lib_std_unhex },
{ fn_read_bytes, lib_std_read_bytes },
{ fn_write_bytes, lib_std_write_bytes },
{ fn_len, lib_std_len },
{ fn_slice, lib_std_slice },
{ fn_exit, lib_std_exit },
{ fn_print, lib_std_print },
{ fn_println, lib_std_println },
{ fn_eprint, lib_std_eprint },
{ fn_eprintln, lib_std_eprintln },
{ fn_printf, lib_std_printf },
{ fn_eprintf, lib_std_eprintf },
{ fn_sprintf, lib_std_sprintf },
};


// Context

Context::Scope &Context::current_scope()
{
	return local_scopes.empty() ? variables : local_scopes.back();
}

std::shared_ptr<Variable> Context::find_variable(const std::string &name) const
{
	for (auto scope = local_scopes.rbegin(); scope != local_scopes.rend(); ++scope) {
		auto it = scope->find(name);
		if (it != scope->end()) return it->second;
	}
	auto it = variables.find(name);
	return it == variables.end() ? nullptr : it->second;
}

void Context::begin_source(std::string_view source)
{
	source_size = source.size();
	line_starts = {0};
	for (size_t i = 0; i < source.size(); ++i) {
		if (source[i] == '\n') line_starts.push_back(i + 1);
	}
	location = {0, 1, 1};
}

void Context::locate(size_t remaining)
{
	if (line_starts.empty() || remaining > source_size) return;
	size_t offset = source_size - remaining;
	auto next = std::upper_bound(line_starts.begin(), line_starts.end(), offset);
	location = {offset, size_t(next - line_starts.begin()), offset - next[-1] + 1};
}

std::string Context::diagnostic() const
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

void Context::push_error(std::string_view msg)
{
	if (has_error()) return;
	Error_ e;
	static_cast<SourceLocation &>(e) = location;
	e.calls = calls;
	e.what_ = msg;
	error = e;
}

bool Context::has_error() const
{
	return error.has_value();
}

std::string Context::what_error() const
{
	if (error.has_value()) {
		return error->what();
	}
	return {};
}

static std::optional<VariableType> infer_type(Context *cx, const Variant &value)
{
	if (value.is_bytes()) return VariableType::Bytes;
	if (value.is_bool()) return VariableType::Bool;
	if (value.is_i64()) return VariableType::I64;
	if (value.is_f64()) return VariableType::F64;
	if (value.is_string()) return VariableType::String;
	if (value.is_strview()) return VariableType::StringView;
	cx->push_error("Cannot infer variable type without a value");
	return std::nullopt;
}

void Context::set_variable(std::string_view name, const Variant &value)
{
	auto type = infer_type(this, value);
	if (!type) return;
	variables[std::string(name)] = std::make_shared<Variable>(Variable{*type, value});
}

void Context::set_auto_variable(std::string_view name, const Variant &value)
{
	if (value.validate_text(this)) set_variable(name, value);
}

Variant Context::get_variable(std::string_view name) const
{
	auto variable = find_variable(std::string(name));
	return variable ? variable->value : Variant{};
}

// Variant

std::string Variant::to_stdstring() const
{
	if (is_bool()) return std::get<bool>(value) ? "true" : "false";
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
	if (is_bytes()) {
		cx->push_error("Cannot convert bytes to f64");
		return 0;
	}
	if (is_bool()) return std::get<bool>(value) ? 1.0 : 0.0;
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
	if (is_bool()) return std::get<bool>(value) ? 1 : 0;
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

//

int scan_space(Context *cx, const char *begin, const char *end)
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

bool validate_number(const char *start, const char *end, const char **out_end)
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
	if (p < end && *p == '.' && (p + 1 == end || p[1] != '.')) {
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

int parse_number(Context *cx, const char *begin, const char *end, double *out)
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

int parse_symbol(Context *cx, const char *begin, const char *end, std::string_view *out)
{
	char const *ptr = begin;
	if (ptr < end) {
		int c = (unsigned char)*ptr;
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
			ptr++;
			while (ptr < end) {
				c = (unsigned char)*ptr;
				if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') {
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

int parse_space(Context *cx, std::string_view s)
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

int parse_string(Context *cx, const char *begin, const char *end, std::string *out)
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

bool is_type_name(std::string_view sym)
{
	return sym == kw_bool || sym == kw_f64 || sym == kw_i64 || sym == kw_string || sym == kw_strview || sym == kw_bytes || sym == kw_auto;
}

bool is_reserved_name(std::string_view name)
{
	static constexpr std::string_view names[] = {
		kw_if,
		kw_else,
		kw_for,
		kw_while,
		kw_do,
		kw_break,
		kw_continue,
		kw_return,
		kw_func,
		kw_f64,
		kw_bool,
		kw_true,
		kw_false,
		kw_i64,
		kw_string,
		kw_strview,
		kw_bytes,
		kw_auto,
		kw_void,
		"NaN",
		"Infinity",
	};
	return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

Variant eval_argument(Context *cx, const Statement &arg)
{
	auto [status, value] = eval_block(cx, arg);
	return status == Error ? Variant{} : rvalue(cx, value);
}

std::optional<StringView> require_strview_argument(Context *cx, const Statement &st)
{
	Variant arg = eval_argument(cx, st);
	if (cx->has_error()) return {};
	if (!arg.is_string() && !arg.is_strview()) return std::nullopt;
	return arg.to_strview();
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

static bool make_update(Context *cx, Variant *operand, Operator op, SourceLocation location)
{
	// Unwrap parentheses, but preserve the subscript expression until evaluation.
	const Variant *target = operand;
	while (auto st = std::get_if<std::shared_ptr<Statement>>(&target->value)) {
		auto const &code = (*st)->instructions;
		if (code.size() != 1 || code.front().op != op_add) break;
		target = &code.front().operand;
	}
	bool index = false;
	if (auto st = std::get_if<std::shared_ptr<Statement>>(&target->value)) {
		auto const &code = (*st)->instructions;
		if (!code.empty() && code.back().op == op_subscript) {
			auto const &sub = std::get<std::shared_ptr<Subscript>>(code.back().control_flow);
			index = sub->kind == Subscript::Kind::Index;
		}
	}
	if (!target->is_symbol() && !index) {
		cx->location = location;
		cx->push_error("++ and -- require a variable");
		return false;
	}
	auto update = std::make_shared<Statement>();
	update->instructions.emplace_back(op, *target, location);
	*operand = std::move(update);
	return true;
}

static int parse_primary(Context *cx, std::string_view s, Variant *var)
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
	if (s.substr(0, 2) == "++" || s.substr(0, 2) == "--") {
		Operator op(s.front() == '+' ? op_pre_inc : op_pre_dec, 11);
		s.remove_prefix(2);
		n = parse_factor(cx, s, var);
		if (!n || cx->has_error() || !make_update(cx, var, op, location)) return 0;
		s.remove_prefix(n);
		return Done();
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
			if (symbol == kw_bytes || symbol == kw_string) {
				s.remove_prefix(parse_space(cx, s));
				if (cx->has_error()) return 0;
			}
			if (symbol == kw_true || symbol == kw_false) {
				*var = (symbol == kw_true);
				return Done();
			}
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

	if (s[0] == '-' || s[0] == '!' || s[0] == '~') {
		auto unary = s[0] == '!' ? op_not : s[0] == '~' ? op_bit_not : op_sub;
		s.remove_prefix(1);
		Variant var2;
		n = parse_factor(cx, s, &var2);
		if (cx->has_error()) {
			return 0;
		}
		if (n > 0) {
			s.remove_prefix(n);
			std::shared_ptr<Statement> st = std::make_shared<Statement>();
			st->instructions.emplace_back(Operator(unary, 11), var2, location);
			*var = st;
			return Done();
		}
	}

	if (!cx->has_error()) {
		cx->push_error("Unexpected token");
	}
	return 0;
}

// Parse the contents after '['. Only '..' permits omitted bounds.
static bool parse_subscript(Context *cx, std::string_view &s, Subscript &sub)
{
	auto expression = [&](std::optional<Statement> &out) {
		int n = parse_formula(cx, s, 0, &out.emplace());
		if (cx->has_error() || n == 0) return false;
		s.remove_prefix(n);
		return true;
	};
	s.remove_prefix(parse_space(cx, s));
	if (cx->has_error()) return false;
	if (s.substr(0, 2) != ".." && !expression(sub.start)) return false;
	if (s.substr(0, 2) == "..") {
		sub.kind = Subscript::Kind::Range;
		s.remove_prefix(2);
		if (accept_next_char(cx, &s, ']')) return true;
		if (!expression(sub.end_or_length)) return false;
	} else if (accept_next_char(cx, &s, ',')) {
		sub.kind = Subscript::Kind::Length;
		if (!expression(sub.end_or_length)) return false;
	}
	if (accept_next_char(cx, &s, ']')) return true;
	cx->push_error("Expected ']' after subscript");
	return false;
}

int parse_factor(Context *cx, std::string_view s, Variant *var)
{
	auto location = cx->location;
	int n = parse_primary(cx, s, var);
	if (cx->has_error() || !n) return 0;
	auto rest = s.substr(n);
	std::shared_ptr<Statement> chain;
	while (true) {
		rest.remove_prefix(parse_space(cx, rest));
		if (cx->has_error()) return 0;
		auto postfix = cx->location;
		if (!rest.empty() && rest.front() == '[') {
			rest.remove_prefix(1);
			auto sub = std::make_shared<Subscript>();
			if (!parse_subscript(cx, rest, *sub)) return 0;
			if (!chain) {
				chain = std::make_shared<Statement>();
				chain->instructions.emplace_back(Operator(op_add, 9), std::move(*var), location);
				*var = chain;
			}
			chain->instructions.emplace_back(Operator(op_subscript, 12), Variant{}, postfix);
			chain->instructions.back().control_flow = std::move(sub);
		} else if (rest.substr(0, 2) == "++" || rest.substr(0, 2) == "--") {
			Operator op(rest.front() == '+' ? op_post_inc : op_post_dec, 12);
			if (!make_update(cx, var, op, postfix)) return 0;
			rest.remove_prefix(2);
		} else {
			break;
		}
		n = int(s.size() - rest.size());
	}
	return n;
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
	// Match multi-character operators before their one-character prefixes.
	static constexpr OpItem items[] = {
		{ 2, op_or },
		{ 3, op_and },
		{ 7, op_eq },
		{ 7, op_ne },
		{ 7, op_ge },
		{ 7, op_le },
		{ 8, op_shl },
		{ 8, op_shr },
		{ 1, op_add_assign },
		{ 1, op_sub_assign },
		{ 1, op_mul_assign },
		{ 1, op_div_assign },
		{ 1, op_assign },
		{ 4, op_bit_or },
		{ 5, op_bit_xor },
		{ 6, op_bit_and },
		{ 7, op_gt },
		{ 7, op_lt },
		{ 9, op_add },
		{ 9, op_sub },
		{ 10, op_div },
		{ 10, op_mul },
		{ 10, op_mod },
	};
	for (auto const &item : items) {
		if (Match(item.op.size(), item.priority, item.op)) {
			return Done();
		}
	}

	return 0;
}

static std::string_view compound_operation(Operator const &op)
{
	if (op == op_add_assign) return op_add;
	if (op == op_sub_assign) return op_sub;
	if (op == op_mul_assign) return op_mul;
	if (op == op_div_assign) return op_div;
	return {};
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
		st->instructions.emplace_back(Operator(op_add, 9), var, location);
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
			// Assignments associate to the right.
			bool assignment = op == op_assign || !compound_operation(op).empty();
			int n = parse_formula(cx, s, op.priority() + (assignment ? 0 : 1), operand.get());
			if (cx->has_error()) {
				return 0;
			}
			if (n == 0) return 0;
			s.remove_prefix(n);
			// Keep this level's minimum precedence even after a stronger operator.
			if (current_priority == 0) current_priority = 1;
			st->instructions.emplace_back(op, Variant(operand), location);
		}
	}

	{
		int n = parse_space(cx, s);
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
	}

	// Only the assignment level can consume '?' after the logical OR expression.
	// Both arms accept assignments and nested conditionals, binding to the right.
	if (current_priority == 1 && !s.empty() && s.front() == '?') {
		auto question = cx->location;
		s.remove_prefix(1);
		auto branches = std::make_shared<ConditionalExpression>();
		int n = parse_formula(cx, s, 1, &branches->when_true);
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
		if (!accept_next_char(cx, &s, ':')) {
			cx->push_error("Expected ':' in conditional expression");
			return 0;
		}
		n = parse_formula(cx, s, 1, &branches->when_false);
		if (cx->has_error()) return 0;
		s.remove_prefix(n);
		st->instructions.emplace_back(Operator(op_conditional, 1), Variant{}, question);
		st->instructions.back().control_flow = std::move(branches);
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

int parse_declaration(Context *cx, std::string_view s, Statement *st, std::string_view sym)
{
	char const *head = s.data();
	int n;
	
	auto location = cx->location;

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
	if (sym == kw_bool) {
		def->type = VariableType::Bool;
		initial = false;
	} else if (sym == kw_f64) {
		def->type = VariableType::F64;
		initial = 0.0;
	} else if (sym == kw_i64) {
		def->type = VariableType::I64;
		initial = int64_t{0};
	} else if (sym == kw_string) {
		def->type = VariableType::String;
		initial = std::string();
	} else if (sym == kw_bytes) {
		def->type = VariableType::Bytes;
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
	} else if (def->type == VariableType::Auto) {
		cx->push_error("Expected initializer for auto variable: " + std::string(name));
		return 0;
	}
	
	def->value = std::make_shared<Variant>(std::move(initial));
	st->instructions.emplace_back(Operator(op_define, 0), def, location);
	
	return s.data() - head;
}

int parse_expression(Context *cx, std::string_view s, Statement *st)
{
	char const *head = s.data();
	int n;

	std::string_view sym;
	n = parse_symbol(cx, s, &sym);
	if (n > 0 && is_type_name(sym)) {
		s.remove_prefix(n);
		do {
			n = parse_declaration(cx, s, st, sym);
			if (cx->has_error()) return 0;
			if (n == 0) {
				cx->push_error("Expected variable declaration");
				return 0;
			}
			s.remove_prefix(n);
		} while (accept_next_char(cx, &s, ','));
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
	return s.data() - head;
}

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
	if (sym == kw_bytes || sym == kw_string) {
		// 先読みして、コンストラクタ式の可能性がある場合は変数宣言として扱わない
		auto rest = s.substr(n);
		rest.remove_prefix(parse_space(cx, rest));
		if (cx->has_error()) return 0;
		if (!rest.empty() && rest.front() == '(') n = 0; // Constructor expression
	}
	if (n > 0 && sym == kw_return) {
		s.remove_prefix(n);
		auto function = cx->parsing_function;
		const bool has_value = !accept_next_char(cx, &s, ';');
		if (function && function->return_type && !has_value) {
			cx->push_error("Expected return value in " + function->symbol);
			return 0;
		}
		if (function && !function->return_type && has_value) {
			cx->push_error("Expected ';' after return in void function");
			return 0;
		}
		Statement expression;
		if (has_value) {
			n = parse_formula(cx, s, 0, &expression);
			if (cx->has_error()) return 0;
			s.remove_prefix(n);
			if (!accept_next_char(cx, &s, ';')) {
				cx->push_error("Expected ';' after return value");
				return 0;
			}
		}
		if (!function) {
			// Lower script-level return to exit so both share argument checks and unwinding.
			if (!has_value) {
				expression.instructions.emplace_back(Operator(op_add, 9), int64_t{0}, location);
			}
			auto call = std::make_shared<CallFunction>();
			call->symbol = fn_exit;
			call->location = location;
			call->standalone = true;
			call->args.push_back(std::move(expression));
			st->instructions.emplace_back(Operator(op_add, 9), call, location);
			return s.data() - head;
		}
		Variant value;
		if (has_value) value = std::make_shared<Statement>(std::move(expression));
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
		}
		// Only 'if' without 'else'
		std::shared_ptr<ControlFlowIf> cf_if = std::make_shared<ControlFlowIf>();
		cf_if->then_block = bl_then;
		Variant cond_var = st_cond;
		st->instructions.emplace_back(Operator(kw_if, 0), cond_var, location);
		st->instructions.back().control_flow = cf_if;
		return s.data() - head;
	}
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

		std::shared_ptr<Block> block = require_block(cx, &s);
		if (cx->has_error()) return 0;
		assert(block);

		std::shared_ptr<ControlFlowWhile> cf_while = std::make_shared<ControlFlowWhile>();
		cf_while->cond_expr = std::make_shared<Block>(st_cond);
		cf_while->body_block = block;
		st->instructions.emplace_back(Operator(kw_while, 0), Variant{}, location);
		st->instructions.back().control_flow = cf_while;
		return s.data() - head;
	}
	if (n > 0 && sym == kw_do) {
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
	}
	if (n > 0 && sym == kw_for) {
		s.remove_prefix(n);

		if (!accept_next_char(cx, &s, '(')) {
			cx->push_error("Expected '(' after 'for'");
			return 0;
		}

		Statement st_init;
		n = parse_expression(cx, s, &st_init);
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
	}
	if (n > 0 && (sym == kw_break || sym == kw_continue)) {
		s.remove_prefix(n);
		auto keyword = sym == kw_break ? kw_break : kw_continue;
		st->instructions.emplace_back(Operator(keyword, 0), Variant{}, location);
		if (!accept_next_char(cx, &s, ';') && sym == kw_continue && !s.empty() && s.front() != '}') {
			cx->push_error("Expected ';' after continue");
			return 0;
		}
		return s.data() - head;
	}

	if (n > 0 && is_type_name(sym)) {
		s.remove_prefix(n);
		do {
			n = parse_declaration(cx, s, st, sym);
			if (cx->has_error()) return 0;
			if (n == 0) {
				cx->push_error("Expected variable declaration");
				return 0;
			}
			s.remove_prefix(n);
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

static bool check_byte_index(Context *cx, const ByteArray &array, uint64_t index)
{
	if (index < array.size()) return true;
	cx->push_error("Byte index out of range");
	return false;
}

struct LValue {
	std::variant<std::shared_ptr<Variable>, ByteRef> target;

	Variant read(Context *cx) const
	{
		if (auto ref = std::get_if<ByteRef>(&target)) {
			if (!check_byte_index(cx, ref->array, ref->offset)) return {};
			return int64_t(ref->array.at(ref->offset));
		}
		return std::get<std::shared_ptr<Variable>>(target)->value;
	}

	Variant write(Context *cx, const Variant &value)
	{
		if (auto ref = std::get_if<ByteRef>(&target)) {
			// Recheck after RHS evaluation, before modifying shared storage.
			if (!check_byte_index(cx, ref->array, ref->offset)) return {};
			auto byte = convert_byte(cx, value);
			if (!byte) return {};
			ref->array.set(ref->offset, *byte);
			return int64_t(*byte);
		}
		auto &variable = *std::get<std::shared_ptr<Variable>>(target);
		auto converted = convert_value(cx, variable.type, value);
		if (!converted) return {};
		variable.value = std::move(*converted);
		return variable.value;
	}
};

static std::optional<LValue> resolve_lvalue(Context *cx, const Variant &v)
{
	if (auto symbol = std::get_if<Symbol>(&v.value)) {
		auto variable = symbol->lvalue.lock();
		if (!variable) variable = cx->find_variable(symbol->name);
		if (variable) return LValue{variable};
		cx->push_error("Undefined variable: " + symbol->name);
	} else if (auto ref = std::get_if<ByteRef>(&v.value)) {
		if (!check_byte_index(cx, ref->array, ref->offset)) return std::nullopt;
		return LValue{*ref};
	} else {
		cx->push_error("Left-hand side of assignment must be a variable");
	}
	return std::nullopt;
}

Variant rvalue(Context *cx, const Variant &v)
{
	if (auto p = std::get_if<std::shared_ptr<Statement>>(&v.value)) {
		Variant ret;
		if (eval_statement(cx, *p->get(), &ret) == Error) return {};
		return rvalue(cx, ret);
	}
	Variant result;
	if (v.is_symbol() || v.is_byte_ref()) {
		auto target = resolve_lvalue(cx, v);
		if (!target) return {};
		result = target->read(cx);
	} else {
		result = v;
	}
	if (!result.validate_text(cx)) return {};
	return result;
}

bool boolean_cast(Context *cx, const Variant &v)
{
	Variant right = rvalue(cx, v);
	if (right.is_bool()) return std::get<bool>(right.value);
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

std::optional<uint8_t> convert_byte(Context *cx, const Variant &value)
{
	if (!value.is_i64() && !value.is_bool() && !value.is_f64()) {
		cx->push_error("Byte value must be numeric or bool");
		return std::nullopt;
	}
	auto n = value.to_i64(cx);
	if (cx->has_error()) return std::nullopt;
	if (n < 0 || n > 255) {
		cx->push_error("Byte value out of range (0..255)");
		return std::nullopt;
	}
	return static_cast<uint8_t>(n);
}

Variant make_bytes(Context *cx, int64_t length, uint8_t initial, ByteArray (*allocate)(size_t, uint8_t))
{
	if (length < 0 || uint64_t(length) > std::vector<uint8_t>().max_size()) {
		cx->push_error("Invalid bytes length");
		return {};
	}
	auto size = static_cast<size_t>(length);
	try {
		return allocate ? allocate(size, initial) : ByteArray(size, initial);
	} catch (const std::length_error &) {
		cx->push_error("Invalid bytes length");
	} catch (const std::bad_alloc &) {
		cx->push_error("Cannot allocate bytes");
	}
	return {};
}

std::optional<Variant> convert_value(Context *cx, VariableType type, const Variant &value)
{
	if (!value.validate_text(cx)) return std::nullopt;
	Variant result;
	if (type == VariableType::Bytes || value.is_bytes()) {
		if (type == VariableType::Bytes && value.is_bytes()) return value;
		cx->push_error("Cannot implicitly convert between bytes and other types");
		return std::nullopt;
	}
	if (type == VariableType::Bool) {
		result = boolean_cast(cx, value);
	} else if (type == VariableType::F64) {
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
	} else {
		cx->push_error("Invalid variable type");
	}
	if (cx->has_error()) return std::nullopt;
	return result;
}

EvalStatus eval_body(Context *cx, const Block &body, Variant *result)
{
	cx->local_scopes.emplace_back();
	auto [status, value] = eval_block(cx, body);
	cx->local_scopes.pop_back();
	if (status == Return) *result = std::move(value);
	return status;
}





EvalStatus call_user_function(Context *cx, const Function &function, const CallFunction &call, Variant *result)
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
	auto [status, value] = eval_block(cx, *function.block);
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

EvalStatus eval_loop(Context *cx, const Block &condition, const Block &body, bool run_first, Variant *result, const Block *update)
{
	while (true) {
		if (!run_first) {
			auto [status, value] = eval_block(cx, condition);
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
		// Continue still runs the for update before the next condition check.
		if (status != Normal && status != Continue) return status;
		if (update && std::get<0>(eval_block(cx, *update)) == Error) return Error;
	}
}

static Variant eval_subscript(Context *cx, const Variant &source, const Subscript &sub)
{
	// Pin the original storage before an index expression can reassign the source.
	auto owner = rvalue(cx, source);
	if (cx->has_error()) return {};
	auto bound = [&](const Statement &expr, const char *name) -> std::optional<int64_t> {
		auto value = eval_argument(cx, expr);
		if (cx->has_error()) return std::nullopt;
		cx->location = expr.instructions.front().location;
		if (!value.is_i64()) {
			cx->push_error(std::string(name) + " must be i64");
			return std::nullopt;
		}
		auto index = std::get<int64_t>(value.value);
		if (index < 0 && sub.kind != Subscript::Kind::Index) {
			cx->push_error(std::string(name) + " must be non-negative");
			return std::nullopt;
		}
		return index;
	};
	auto array = std::get_if<ByteArray>(&owner.value);
	auto view = owner.to_strview();
	if (!array && !view) {
		cx->push_error("Subscript requires a string, strview or bytes");
		return {};
	}
	const size_t size = array ? array->size() : view.bytes()->size();
	size_t start = 0;
	if (sub.start) {
		auto first = bound(*sub.start, sub.kind == Subscript::Kind::Index ? "Index" : "Start");
		if (!first) return {};
		if (sub.kind == Subscript::Kind::Index) {
			if (array) {
				if (!check_byte_index(cx, *array, static_cast<uint64_t>(*first))) return {};
				return ByteRef{*array, static_cast<size_t>(*first)};
			}
			if (*first < 0 || uint64_t(*first) >= size) return int64_t{0};
			return int64_t(static_cast<unsigned char>((*view.bytes())[size_t(*first)]));
		}
		start = std::min<uint64_t>(*first, size);
	}
	size_t stop = size;
	if (sub.end_or_length) {
		bool length = sub.kind == Subscript::Kind::Length;
		auto second = bound(*sub.end_or_length, length ? "Length" : "Stop");
		if (!second) return {};
		// Clamp before adding so even INT64_MAX cannot overflow.
		size_t base = length ? start : 0;
		stop = base + std::min<uint64_t>(*second, size - base);
	}
	if (array) return array->slice(start, stop);
	return view.slice(start, stop);
}

template<class T>
static std::optional<bool> compare_values(const Operator &op, T x, T y)
{
	if (op == op_eq) return x == y;
	if (op == op_ne) return x != y;
	if (op == op_lt) return x < y;
	if (op == op_le) return x <= y;
	if (op == op_gt) return x > y;
	if (op == op_ge) return x >= y;
	return std::nullopt;
}

static EvalStatus eval_update(Context *cx, const Statement::Instruction &instruction, Variant *result)
{
	Variant operand = instruction.operand;
	if (auto st = std::get_if<std::shared_ptr<Statement>>(&instruction.operand.value)) {
		operand = {};
		if (eval_statement(cx, **st, &operand) == Error) return Error;
		if (!operand.is_byte_ref()) {
			cx->push_error("++ and -- require a writable byte element");
			return Error;
		}
	}
	auto target = resolve_lvalue(cx, operand);
	if (!target) return Error;
	auto const &op = instruction.op;
	bool increment = op == op_pre_inc || op == op_post_inc;
	bool prefix = op == op_pre_inc || op == op_pre_dec;
	auto value = target->read(cx);
	if (cx->has_error()) return Error;
	Variant next;
	if (value.is_i64()) {
		auto old = std::get<int64_t>(value.value);
		int64_t updated;
		bool ok = increment ? checked_add(old, 1, &updated) : checked_sub(old, 1, &updated);
		if (!ok) {
			cx->push_error("Integer overflow");
			return Error;
		}
		next = updated;
	} else if (value.is_f64()) {
		auto old = std::get<double>(value.value);
		next = increment ? old + 1.0 : old - 1.0;
	} else {
		cx->push_error("++ and -- require an i64 or f64 variable");
		return Error;
	}
	auto stored = target->write(cx, next);
	if (cx->has_error()) return Error;
	*result = prefix ? stored : value;
	return Normal;
}

EvalStatus eval_statement(Context *cx, const Statement &st, Variant *left)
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
			if (loop->init_expr && std::get<0>(eval_block(cx, *loop->init_expr)) == Error) return Error;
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
		if (f.op == kw_break || f.op == kw_continue) {
			if (cx->breakable > 0) return f.op == kw_break ? Break : Continue;
			cx->push_error(f.op == kw_break ? "Break statement not within a loop" :
						   "Continue statement not within a loop");
			return Error;
		}
		if (f.op == op_define) {
			auto const &def = std::get<std::shared_ptr<Define>>(f.operand.value);
			if (cx->current_scope().count(def->name)) {
				cx->push_error("Variable already declared: " + def->name);
				return Error;
			}
			Variant v = def->type == VariableType::Bytes && def->value->is_monostate()
				? make_bytes(cx, 0, 0) : rvalue(cx, *def->value);
			if (cx->has_error()) return Error;
			// Infer per execution. A shared declaration can initialize different calls.
			auto type = def->type;
			if (type == VariableType::Auto) {
				auto inferred = infer_type(cx, v);
				if (!inferred) return Error;
				type = *inferred;
			}
			auto converted = convert_value(cx, type, v);
			if (!converted) return Error;
			cx->current_scope()[def->name] = std::make_shared<Variable>(Variable{type, *converted});
			continue;
		}
		if (f.op == op_pre_inc || f.op == op_pre_dec || f.op == op_post_inc || f.op == op_post_dec) {
			if (eval_update(cx, f, left) == Error) return Error;
			continue;
		}
		if (f.op == op_subscript) {
			auto const &sub = std::get<std::shared_ptr<Subscript>>(f.control_flow);
			*left = eval_subscript(cx, *left, *sub);
			if (cx->has_error()) return Error;
			continue;
		}
		if (f.op == op_conditional) {
			bool condition = boolean_cast(cx, *left);
			if (cx->has_error()) return Error;
			auto const &branches = std::get<std::shared_ptr<ConditionalExpression>>(f.control_flow);
			auto const &selected = condition ? branches->when_true : branches->when_false;
			*left = eval_argument(cx, selected);
			if (cx->has_error()) return Error;
			continue;
		}
		if (f.op == op_and || f.op == op_or) {
			// The right operand is a parsed statement. Evaluate it only if needed.
			bool value = boolean_cast(cx, *left);
			if (cx->has_error()) return Error;
			if ((f.op == op_and && value) || (f.op == op_or && !value)) {
				value = boolean_cast(cx, f.operand);
				if (cx->has_error()) return Error;
			}
			*left = value;
			continue;
		}
		// Resolve the target once, before evaluating the right-hand side.
		std::optional<LValue> target;
		auto compound = compound_operation(f.op);
		if (f.op == op_assign || !compound.empty()) {
			target = resolve_lvalue(cx, *left);
			if (!target) return Error;
			if (!compound.empty()) {
				auto value = target->read(cx);
				if (cx->has_error()) return Error;
				// ByteRef reads always produce an i64. Only variables may be uninitialized.
				if (left->is_symbol() && value.is_monostate()) {
					cx->push_error("Uninitialized variable: " + std::get<Symbol>(left->value).name);
					return Error;
				}
				*left = std::move(value);
			}
		} else if (left->is_symbol() || left->is_byte_ref()) {
			// Snapshot the left operand before the right operand can change it.
			*left = rvalue(cx, *left);
			if (cx->has_error()) return Error;
		}
		Variant right = f.operand;
		if (std::shared_ptr<Statement> const *p = std::get_if<std::shared_ptr<Statement>>(&right.value)) {
			auto [stat, val] = eval_block(cx, *p->get());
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
						if (it->second == lib_std_fill && !func->standalone) {
							cx->push_error("Void function used as a value: fill");
							return Error;
						}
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
		if (f.op == op_bit_not) {
			right = rvalue(cx, right);
			if (cx->has_error()) return Error;
			if (!right.is_i64()) {
				cx->push_error("Bitwise complement requires an i64 operand");
				return Error;
			}
			*left = i64_from_bits(~static_cast<uint64_t>(std::get<int64_t>(right.value)));
			continue;
		}
		if (f.op == op_not) {
			*left = !boolean_cast(cx, right);
			if (cx->has_error()) return Error;
			continue;
		}
		if (f.op != op_assign && (!left->is_monostate() || f.op == op_sub)) {
			right = rvalue(cx, right);
			if (cx->has_error()) return Error;
		}
		if (f.op == op_bit_and || f.op == op_bit_or || f.op == op_bit_xor ||
			f.op == op_shl || f.op == op_shr) {
			if (!left->is_i64() || !right.is_i64()) {
				cx->push_error("Bitwise operators require two i64 operands");
				return Error;
			}
			uint64_t bits = static_cast<uint64_t>(std::get<int64_t>(left->value));
			int64_t rhs = std::get<int64_t>(right.value);
			if (f.op == op_bit_and) {
				bits &= static_cast<uint64_t>(rhs);
			} else if (f.op == op_bit_or) {
				bits |= static_cast<uint64_t>(rhs);
			} else if (f.op == op_bit_xor) {
				bits ^= static_cast<uint64_t>(rhs);
			} else {
				if (rhs < 0 || rhs >= 64) {
					cx->push_error("Shift count must be between 0 and 63");
					return Error;
				}
				if (f.op == op_shl) {
					bits <<= rhs;
				} else {
					// Sign-extend without relying on signed right shift in C++17.
					bits = (bits >> 63) ? ~(~bits >> rhs) : bits >> rhs;
				}
			}
			*left = i64_from_bits(bits);
			continue;
		}
		if (f.op == op_mod && (!left->is_i64() || !right.is_i64())) {
			cx->push_error("Remainder requires two i64 operands");
			return Error;
		}
		// Compound assignments use the same operations and checks as ordinary arithmetic.
		auto op = compound.empty() ? f.op : Operator(compound, f.op.priority());
		if (op == op_assign) {
			*left = rvalue(cx, right);
			if (cx->has_error()) return Error;
		} else if (left->is_monostate() && op == op_add && (right.is_byte_ref() || right.is_bytes() || right.is_bool() || right.is_string() || right.is_strview())) {
			*left = std::move(right);
		} else if (left->is_bytes() && right.is_bytes() && (op == op_eq || op == op_ne)) {
			bool equal = std::get<ByteArray>(left->value) == std::get<ByteArray>(right.value);
			left->value = op == op_eq ? equal : !equal;
		} else if (left->is_bool() && right.is_bool() && (op == op_eq || op == op_ne)) {
			bool equal = std::get<bool>(left->value) == std::get<bool>(right.value);
			left->value = op == op_eq ? equal : !equal;
		} else if ((left->is_monostate() || left->is_string() || left->is_strview()) && (right.is_string() || right.is_strview())) {
			// Keep both owners alive until the operation has consumed the views.
			auto lhs = left->to_strview();
			auto rhs = right.to_strview();
			auto x = left->is_monostate() ? std::string_view{} : *lhs.bytes();
			auto y = *rhs.bytes();
			if (auto comparison = compare_values(op, x, y)) {
				left->value = *comparison;
			} else if (op == op_add) {
				std::string joined;
				joined.reserve(x.size() + y.size());
				joined.append(x).append(y);
				left->value = std::move(joined);
			} else if (op == op_sub) {
				cx->push_error("Cannot subtract strings");
				return Error;
			} else if (op == op_mul) {
				cx->push_error("Cannot multiply strings");
				return Error;
			} else if (op == op_div) {
				left->value = joinpath(x, y);
			}
		} else if ((left->is_monostate() || left->is_i64()) && right.is_i64()) {
			int64_t x = rvalue(cx, *left).to_i64(cx);
			int64_t y = rvalue(cx, right).to_i64(cx);
			if (auto comparison = compare_values(op, x, y)) {
				left->value = *comparison;
				continue;
			}
			int64_t result = 0;
			if (op == op_add) {
				if (!checked_add(x, y, &result)) {
					cx->push_error("Integer overflow");
					return Error;
				}
			} else if (op == op_sub) {
				if (!checked_sub(x, y, &result)) {
					cx->push_error("Integer overflow");
					return Error;
				}
			} else if (op == op_mul) {
				if (!checked_mul(x, y, &result)) {
					cx->push_error("Integer overflow");
					return Error;
				}
			} else if (op == op_div || op == op_mod) {
				if (y == 0) {
					cx->push_error("Division by zero");
					return Error;
				}
				if (x == std::numeric_limits<int64_t>::min() && y == -1) {
					cx->push_error("Integer overflow");
					return Error;
				}
				result = op == op_mod ? x % y : x / y;
			}
			left->value = result;
		} else if ((left->is_monostate() || left->is_f64() || left->is_i64()) && (right.is_f64() || right.is_i64())) {
			double x = rvalue(cx, *left).to_f64(cx);
			double y = rvalue(cx, right).to_f64(cx);
			if (auto comparison = compare_values(op, x, y)) {
				left->value = *comparison;
			} else if (std::isnan(x) || std::isnan(y)) {
				left->value = std::nan("");
			} else if (op == op_add) {
				left->value = x + y;
			} else if (op == op_sub) {
				left->value = x - y;
			} else if (op == op_mul) {
				left->value = x * y;
			} else if (op == op_div) {
				if (y == 0.0) {
					cx->push_error("Division by zero");
					return Error;
				}
				left->value = x / y;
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
		if (target) {
			cx->location = f.location;
			*left = target->write(cx, *left);
			if (cx->has_error()) return Error;
		}
	}
	return Normal;
}

std::tuple<EvalStatus, Variant> eval_block(Context *cx, const Block &block)
{
	Variant left;
	for (Statement const &st : block.statements) {
		left = {};
		auto status = eval_statement(cx, st, &left);
		if (cx->has_error()) return {Error, {}};
		if (status != Normal) {
			return {status, left};
		}
	}
	return {Normal, left};
}

bool parse_parameters(Context *cx, std::string_view &s, std::vector<Parameter> &parameters)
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

std::optional<Function> parse_function_definition(Context *cx, std::string_view &s)
{
	std::string_view type;
	int n = parse_symbol(cx, s, &type);
	auto return_type = function_value_type(type);
	if (!return_type && type != kw_void) {
		cx->push_error("Expected return type (void, bool, i64, f64, string, strview or bytes)");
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
	cx->exit_code = 0;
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
	const auto scope_depth = cx->local_scopes.size();
	const int breakable = cx->breakable;
	try {
		auto [stat, val] = eval_block(cx, block);
		return stat == Error ? Variant{} : rvalue(cx, val);
	} catch (const ExitRequest &request) {
		// FunctionFrame restores callers, but exit bypasses block and loop cleanup.
		cx->local_scopes.resize(scope_depth);
		cx->breakable = breakable;
		cx->exit_code = static_cast<int>(request.code);
		return request.code;
	}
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

} // namespace theelang
