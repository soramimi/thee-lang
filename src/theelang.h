#ifndef THEELANG_H
#define THEELANG_H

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
#include <stdexcept>
#include <variant>
#include <memory>
#include <fmt.h>
#include "toi.h"
#include "joinpath.h"
#include "checked_operator.h"

namespace theelang {

struct SourceLocation {
	size_t offset = 0;
	size_t line = 0;
	size_t column = 0;
};

struct CallSite {
	std::string name;
	SourceLocation location;
};

struct Error_ : SourceLocation {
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

enum class VariableType { Auto, Bool, I64, F64, String, StringView, Bytes };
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

class ByteArray {
	using Storage = std::vector<uint8_t>;
	std::shared_ptr<Storage> storage_;
	size_t offset_ = 0;
	size_t length_;

	size_t position(size_t index) const
	{
		if (index >= length_) throw std::out_of_range("Byte index out of range");
		return offset_ + index;
	}

public:
	explicit ByteArray(size_t size = 0, uint8_t initial = 0)
		: storage_(std::make_shared<Storage>(size, initial)), length_(size) {}

	explicit ByteArray(std::string_view text) : ByteArray(text.size())
	{
		if (!text.empty()) std::memcpy(data(), text.data(), text.size());
	}

	size_t size() const { return length_; }
	const uint8_t *data() const { return length_ ? storage_->data() + offset_ : nullptr; }
	uint8_t *data() { return length_ ? storage_->data() + offset_ : nullptr; }
	uint8_t at(size_t index) const { return (*storage_)[position(index)]; }
	void set(size_t index, uint8_t value) { (*storage_)[position(index)] = value; }

	ByteArray slice(size_t start, size_t stop) const
	{
		auto view = *this;
		stop = std::min(stop, size());
		start = std::min(start, stop);
		view.offset_ += start;
		view.length_ = stop - start;
		return view;
	}

	std::string to_string() const
	{
		if (!size()) return {};
		return std::string(reinterpret_cast<const char *>(data()), size());
	}
	bool operator==(const ByteArray &other) const
	{
		return size() == other.size() && (!size() || std::memcmp(data(), other.data(), size()) == 0);
	}
	void fill(uint8_t value)
	{
		if (size()) std::fill_n(data(), size(), value);
	}
	ByteArray clone() const
	{
		ByteArray copy(size());
		if (size()) std::memcpy(copy.data(), data(), size());
		return copy;
	}
};

// Keep the allocation alive even if the source variable is rebound.
struct ByteRef {
	ByteArray array;
	size_t offset;
};

class Variant {
public:
	std::variant<std::monostate, bool, double, int64_t, String, StringView, ByteArray, ByteRef, Symbol, std::shared_ptr<Define>, std::shared_ptr<Statement>, std::shared_ptr<CallFunction>> value;
	Variant()
	{
	}
	Variant(bool v) : value(v) {}
	Variant(char const *s) : Variant(std::string(s)) {}
	Variant(double v) : value(v) {}
	Variant(int64_t v) : value(v) {}
	Variant(std::string s) : value(String{std::move(s)}) {}
	Variant(StringView s) : value(s) {}
	Variant(ByteArray b) : value(std::move(b)) {}
	Variant(ByteRef ref) : value(std::move(ref)) {}
	bool is_bytes() const { return std::holds_alternative<ByteArray>(value); }
	bool is_byte_ref() const { return std::holds_alternative<ByteRef>(value); }
	Variant(Symbol const &s) : value(s) {}
	Variant(std::shared_ptr<Statement> st) : value(st) {}
	Variant(std::shared_ptr<CallFunction> func) : value(func) {}
	Variant(std::shared_ptr<Define> def) : value(def) {}
	bool is_monostate() const
	{
		return std::holds_alternative<std::monostate>(value);
	}
	bool is_void() const
	{
		return std::holds_alternative<std::monostate>(value);
	}
	bool is_bool() const
	{
		return std::holds_alternative<bool>(value);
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
	// Synchronous host I/O. The buffer is borrowed only for this call.
	// Return the transferred byte count, or a negative value on failure.
	std::function<int64_t(uint8_t *, size_t)> read_bytes;
	std::function<int64_t(const uint8_t *, size_t)> write_bytes;

	Scope variables;
	std::vector<Scope> local_scopes;

	Scope &current_scope();
	std::shared_ptr<Variable> find_variable(std::string const &name) const;
	std::optional<Error_> error;
	int exit_code = 0; // Explicit script exit status, or zero on fallthrough.
	SourceLocation location;
	std::vector<CallSite> calls;
	size_t source_size = 0;
	std::vector<size_t> line_starts;

	void begin_source(std::string_view source);
	void locate(size_t remaining);
	std::string diagnostic() const;
	int breakable = 0;
	Function const *parsing_function = nullptr;
	size_t call_depth = 0;
	size_t max_call_depth = 64;
	void push_error(std::string_view msg);
	bool has_error() const;
	std::string what_error() const;
	void set_variable(std::string_view name, Variant const &value);
	void set_auto_variable(std::string_view name, Variant const &value);
	Variant get_variable(std::string_view name) const;

	std::unordered_map<std::string, Function> functions;
};

inline bool Variant::validate_text(Context *cx) const
{
	if ((is_string() || is_strview()) && !to_strview()) {
		cx->push_error("Invalid strview");
		return false;
	}
	return true;
}









int scan_space(Context *cx, char const *begin, char const *end);

// static bool validate_number(char const *start, char const *end, char const **out_end);

int parse_number(Context *cx, char const *begin, char const *end, double *out);

int parse_symbol(Context *cx, char const *begin, char const *end, std::string_view *out);

// Parser views are suffixes of the current input. Keep only numeric positions in the AST.
// static int parse_space(Context *cx, std::string_view s);

int parse_symbol(Context *cx, std::string_view s, std::string_view *out);

int parse_string(Context *cx, char const *begin, char const *end, std::string *out);


static constexpr std::string_view op_pre_inc = "pre++";
static constexpr std::string_view op_pre_dec = "pre--";
static constexpr std::string_view op_post_inc = "post++";
static constexpr std::string_view op_post_dec = "post--";
static constexpr std::string_view op_subscript = "[]";
static constexpr std::string_view op_conditional = "?";
static constexpr std::string_view op_not = "!";
static constexpr std::string_view op_and = "&&";
static constexpr std::string_view op_or = "||";
static constexpr std::string_view op_add = "+";
static constexpr std::string_view op_sub = "-";
static constexpr std::string_view op_mul = "*";
static constexpr std::string_view op_bit_not = "~";
static constexpr std::string_view op_bit_and = "&";
static constexpr std::string_view op_bit_or = "|";
static constexpr std::string_view op_bit_xor = "^";
static constexpr std::string_view op_shl = "<<";
static constexpr std::string_view op_shr = ">>";
static constexpr std::string_view op_mod = "%";
static constexpr std::string_view op_div = "/";
static constexpr std::string_view op_eq = "==";
static constexpr std::string_view op_ne = "!=";
static constexpr std::string_view op_lt = "<";
static constexpr std::string_view op_gt = ">";
static constexpr std::string_view op_le = "<=";
static constexpr std::string_view op_ge = ">=";
static constexpr std::string_view op_add_assign = "+=";
static constexpr std::string_view op_sub_assign = "-=";
static constexpr std::string_view op_mul_assign = "*=";
static constexpr std::string_view op_div_assign = "/=";
static constexpr std::string_view op_assign = "=";
static constexpr std::string_view op_define = "define";

static constexpr std::string_view kw_if = "if";
static constexpr std::string_view kw_else = "else";
static constexpr std::string_view kw_for = "for";
static constexpr std::string_view kw_while = "while";
static constexpr std::string_view kw_do = "do";
static constexpr std::string_view kw_continue = "continue";
static constexpr std::string_view kw_break = "break";
static constexpr std::string_view kw_return = "return";

static constexpr std::string_view kw_func = "func";

static constexpr std::string_view kw_f64 = "f64";
static constexpr std::string_view kw_bool = "bool";
static constexpr std::string_view kw_true = "true";
static constexpr std::string_view kw_false = "false";
static constexpr std::string_view kw_i64 = "i64";
static constexpr std::string_view kw_string = "string";
static constexpr std::string_view kw_strview = "strview";
static constexpr std::string_view kw_bytes = "bytes";
static constexpr std::string_view kw_auto = "auto";
static constexpr std::string_view kw_void = "void";

bool is_type_name(std::string_view sym);

bool is_reserved_name(std::string_view name);

static constexpr std::string_view fn_sqrt = "sqrt";
static constexpr std::string_view fn_hypot = "hypot";
static constexpr std::string_view fn_clone = "clone";
static constexpr std::string_view fn_fill = "fill";
static constexpr std::string_view fn_copy = "copy";
static constexpr std::string_view fn_resize = "resize";
static constexpr std::string_view fn_append = "append";
static constexpr std::string_view fn_hex = "hex";
static constexpr std::string_view fn_unhex = "unhex";
static constexpr std::string_view fn_read_bytes = "read_bytes";
static constexpr std::string_view fn_write_bytes = "write_bytes";
static constexpr std::string_view fn_len = "len";
static constexpr std::string_view fn_slice = "slice";
static constexpr std::string_view fn_exit = "exit";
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

struct ConditionalExpression;
struct Subscript;

class Statement {
private:
public:
	struct Instruction {
		SourceLocation location;
		Operator op;
		Variant operand;
		std::variant<std::monostate, VariableType, std::shared_ptr<ControlFlowIf>, std::shared_ptr<ControlFlowFor>, std::shared_ptr<ControlFlowWhile>, std::shared_ptr<ControlFlowDoWhile>, std::shared_ptr<ConditionalExpression>, std::shared_ptr<Subscript>> control_flow;
		Instruction() = default;
		Instruction(Operator op, Variant operand, SourceLocation loc)
			: location(loc), op(op)
			, operand(operand)
		{}
	};
	std::vector<Instruction> instructions;
};

struct Subscript {
	enum class Kind { Index, Range, Length };
	Kind kind = Kind::Index;
	std::optional<Statement> start;
	std::optional<Statement> end_or_length;
};

struct ConditionalExpression {
	Statement when_true;
	Statement when_false;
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
	Continue,
	Error,
};
std::tuple<EvalStatus, Variant> eval_block(Context *cx, Block const &block);

Variant rvalue(Context *cx, Variant const &v);

Variant eval_argument(Context *cx, Statement const &arg);

std::optional<StringView> require_strview_argument(Context *cx, Statement const &st);


typedef Variant (*function_t)(Context *cx, std::vector<Statement> const &args);

int parse_formula(Context *cx, std::string_view s, int current_priority, Statement *st);

static inline int64_t i64_from_bits(uint64_t bits)
{
	if (bits <= uint64_t(std::numeric_limits<int64_t>::max())) {
		return static_cast<int64_t>(bits);
	}
	return -1 - static_cast<int64_t>(~bits);
}

bool accept_next_char(Context *cx, std::string_view *s, char c);

int parse_factor(Context *cx, std::string_view s, Variant *var);

int parse_binary_operator(Context *cx, std::string_view s, Operator *op_out);

int parse_formula(Context *cx, std::string_view s, int current_priority, Statement *st);

std::shared_ptr<Block> require_block(Context *cx, std::string_view *s);

int parse_statement(Context *cx, std::string_view s, Statement *st);

int parse_block_with_brace(Context *cx, std::string_view s, Block *block);


int parse_block(Context *cx, std::string_view s, Block *block);

std::shared_ptr<Block> require_block(Context *cx, std::string_view *s);

EvalStatus eval_statement(Context *cx, Statement const &st, Variant *left);

Variant rvalue(Context *cx, Variant const &v);

bool boolean_cast(Context *cx, Variant const &v);

std::optional<uint8_t> convert_byte(Context *cx, Variant const &value);
Variant make_bytes(Context *cx, int64_t length, uint8_t initial,
                   ByteArray (*allocate)(size_t, uint8_t) = nullptr);
std::optional<Variant> convert_value(Context *cx, VariableType type, Variant const &value);

// static EvalStatus eval_body(Context *cx, Block const &body, Variant *result);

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

// static EvalStatus call_user_function(Context *cx, Function const &function, CallFunction const &call, Variant *result);

EvalStatus eval_loop(Context *cx, Block const &condition, Block const &body, bool run_first, Variant *result, Block const *update = nullptr);

// EvalStatus eval_statement(Context *cx, Statement const &st, Variant *left);

// std::tuple<EvalStatus, Variant> eval_block(Context *cx, Block const &block);

static inline std::optional<VariableType> function_value_type(std::string_view type)
{
	if (type == kw_bool) return VariableType::Bool;
	if (type == kw_i64) return VariableType::I64;
	if (type == kw_f64) return VariableType::F64;
	if (type == kw_string) return VariableType::String;
	if (type == kw_strview) return VariableType::StringView;
	if (type == kw_bytes) return VariableType::Bytes;
	return std::nullopt;
}

// static bool parse_parameters(Context *cx, std::string_view &s, std::vector<Parameter> &parameters);

// static std::optional<Function> parse_function_definition(Context *cx, std::string_view &s);

Variant calc(Context *cx, std::string_view s);

double calc_f64(std::string_view s);

std::optional<int64_t> calc_i64(std::string_view s);

std::string calc_string(std::string_view s);

} // namespace theelang

namespace std {
template<> struct hash<theelang::Operator> {
	size_t operator()(theelang::Operator const &op) const
	{
		return op.hash();
	}
};
}


#endif // THEELANG_H
