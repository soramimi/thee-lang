#include "theecalc.h"
#include "theefunc.h"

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

std::optional<VariableType> infer_type(Context *cx, const Variant &value);
std::string_view compound_operation(Operator const &op);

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
	LocalScope scope(*cx);
	auto [status, value] = eval_block(cx, body);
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
			LocalScope loop_scope(*cx);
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
	const int breakable = cx->breakable;
	try {
		auto [stat, val] = eval_block(cx, block);
		return stat == Error ? Variant{} : rvalue(cx, val);
	} catch (const ExitRequest &request) {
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