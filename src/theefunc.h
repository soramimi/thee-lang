#ifndef THEEFUNC_H
#define THEEFUNC_H

#include "theelang.h"

namespace theelang {

// Unwind nested evaluation to calc() without terminating the host process.
struct ExitRequest {
	int64_t code;
};

Variant lib_std_exit(Context *cx, std::vector<Statement> const &args);

Variant lib_math_sqrt(Context *cx, std::vector<Statement> const &args);

Variant lib_math_hypot(Context *cx, std::vector<Statement> const &args);

Variant lib_std_clone(Context *cx, std::vector<Statement> const &args);
Variant lib_std_fill(Context *cx, std::vector<Statement> const &args);

Variant lib_std_string(Context *cx, std::vector<Statement> const &args);
Variant lib_std_bytes(Context *cx, std::vector<Statement> const &args);

Variant lib_std_copy(Context *cx, std::vector<Statement> const &args);
Variant lib_std_resize(Context *cx, std::vector<Statement> const &args);
Variant lib_std_append(Context *cx, std::vector<Statement> const &args);
Variant lib_std_hex(Context *cx, std::vector<Statement> const &args);
Variant lib_std_unhex(Context *cx, std::vector<Statement> const &args);
Variant lib_std_read_bytes(Context *cx, std::vector<Statement> const &args);
Variant lib_std_write_bytes(Context *cx, std::vector<Statement> const &args);
Variant lib_std_len(Context *cx, std::vector<Statement> const &args);

Variant lib_std_slice(Context *cx, std::vector<Statement> const &args);

Variant lib_std_print(Context *cx, std::vector<Statement> const &args);

Variant lib_std_println(Context *cx, std::vector<Statement> const &args);

Variant lib_std_eprint(Context *cx, std::vector<Statement> const &args);

Variant lib_std_eprintln(Context *cx, std::vector<Statement> const &args);

Variant lib_std_printf(Context *cx, std::vector<Statement> const &args);

Variant lib_std_eprintf(Context *cx, std::vector<Statement> const &args);

Variant lib_std_sprintf(Context *cx, std::vector<Statement> const &args);

} // namespace theelang

#endif // THEEFUNC_H
