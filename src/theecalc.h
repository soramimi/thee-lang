#ifndef THEECALC_H
#define THEECALC_H

#include "theelang.h"

namespace theelang {

class LocalScope {
	Context &cx;
public:
	explicit LocalScope(Context &context) : cx(context) { cx.local_scopes.emplace_back(); }
	~LocalScope() { cx.local_scopes.pop_back(); }
	LocalScope(LocalScope const &) = delete;
	LocalScope &operator=(LocalScope const &) = delete;
};

enum EvalStatus {
	Normal,
	Return,
	Break,
	Continue,
	Error,
};

Variant rvalue(Context *cx, const Variant &v);
bool boolean_cast(Context *cx, const Variant &v);
std::optional<uint8_t> convert_byte(Context *cx, const Variant &value);
Variant make_bytes(Context *cx, int64_t length, uint8_t initial, ByteArray (*allocate)(size_t, uint8_t) = nullptr);
std::optional<Variant> convert_value(Context *cx, VariableType type, const Variant &value);
EvalStatus eval_body(Context *cx, const Block &body, Variant *result);
EvalStatus call_user_function(Context *cx, const Function &function, const CallFunction &call, Variant *result);
EvalStatus eval_loop(Context *cx, Block const &condition, Block const &body, bool run_first, Variant *result, Block const *update = nullptr);
EvalStatus eval_statement(Context *cx, const Statement &st, Variant *left);
std::tuple<EvalStatus, Variant> eval_block(Context *cx, const Block &block);

std::tuple<EvalStatus, Variant> eval_block(Context *cx, Block const &block);
Variant eval_argument(Context *cx, const Statement &arg);
std::optional<StringView> require_strview_argument(Context *cx, const Statement &st);
bool parse_parameters(Context *cx, std::string_view &s, std::vector<Parameter> &parameters);
std::optional<Function> parse_function_definition(Context *cx, std::string_view &s);
Variant calc(Context *cx, std::string_view s);
double calc_f64(std::string_view s);
std::optional<int64_t> calc_i64(std::string_view s);
std::string calc_string(std::string_view s);

} // namespace theelang

#endif // THEECALC_H
