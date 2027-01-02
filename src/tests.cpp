#include <cstdio>
#if defined(__unix__) || defined(__APPLE__)
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "tests.h"
#include <assert.h>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <string_view>
#include "theecalc.h"

using namespace theelang;

TEST(Calc, Exit)
{
	EXPECT_EQ(calc_i64("exit(0); 1 / 0;"), 0);
	EXPECT_EQ(calc_i64("exit(255); 99;"), 255);
	EXPECT_EQ(calc_i64("if (false) { exit(2); } 9;"), 9);
	for (auto code : {"exit();", "exit(1, 2);", "exit(1 / 0);"}) {
		EXPECT_EQ(calc_i64(code), std::nullopt) << code;
	}
}

TEST(Calc, ExitCodeConversion)
{
	for (auto form : {"exit(", "return ("}) {
		auto script = [&](std::string value) { return form + value + ");"; };
		for (auto value : {"-1", "256", "-0.5", "1.5", "bytes(4)", "\"abc\"", "\"256\"", "\"\""}) {
			Context cx;
			calc(&cx, script(value));
			EXPECT_TRUE(cx.has_error()) << script(value);
		}
		for (auto value : {"42", "42.0", "\"42\"", "slice(\"142\", 1, 3)"}) {
			Context cx;
			calc(&cx, script(value));
			ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
			EXPECT_EQ(cx.exit_code, 42);
		}
		EXPECT_EQ(calc_i64(script("true")), 1);
		EXPECT_EQ(calc_i64(script("false")), 0);
	}
}

TEST(Calc, ScriptExitStatus)
{
	Context cx;
	calc(&cx, "exit(42);");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.exit_code, 42);
	auto value = calc(&cx, "300;");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(value.to_i64(&cx), 300);
	EXPECT_EQ(cx.exit_code, 0);
	calc(&cx, "bytes(2);");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.exit_code, 0);
}

TEST(Calc, ExitFromNestedFunction)
{
	Context cx;
	auto result = calc(&cx, R"(
		i64 n = 41;
		func i64 stop() {
			exit(++n);
			return 0;
		}
		while (true) {
			i64 local = 1;
			n = stop() + 100;
			break;
		}
		n = -1;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(result.to_i64(&cx), 42);
	EXPECT_TRUE(cx.local_scopes.empty());
	EXPECT_TRUE(cx.calls.empty());
	EXPECT_EQ(cx.call_depth, 0u);
	EXPECT_EQ(cx.breakable, 0);
	auto next = calc(&cx, "n;");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(next.to_i64(&cx), 42);
}

TEST(Calc, BoolValues)
{
	Context cx;
	auto result = calc(&cx, R"(
		bool empty, flag = true;
		auto copy = flag;
		flag = false;
		bool number = -2, text = "", view = slice("abc", 0, 1);
		i64 i = copy;
		f64 f = flag;
		string s = copy;
		flag != copy;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	ASSERT_TRUE(result.is_bool());
	EXPECT_TRUE(std::get<bool>(result.value));
	for (auto name : {"empty", "flag", "copy", "number", "text", "view"}) {
		EXPECT_TRUE(cx.get_variable(name).is_bool()) << name;
	}
	EXPECT_EQ(calc_string(R"(sprintf("%s/%s",true,false))"), "true/false");
	EXPECT_EQ(calc(&cx, R"(sprintf("%s%s%s%s%s%s",empty,flag,copy,number,text,view))").to_stdstring(),
			  "falsefalsetruetruefalsetrue");
	EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 1);
	EXPECT_EQ(cx.get_variable("f").to_f64(&cx), 0.0);
	EXPECT_EQ(cx.get_variable("s").to_stdstring(), "true");
	cx.set_variable("host", true);
	EXPECT_TRUE(calc(&cx, "host = 0;").is_bool());
	EXPECT_FALSE(boolean_cast(&cx, cx.get_variable("host")));
	EXPECT_FALSE(cx.has_error());
}

TEST(Calc, BoolControlFlow)
{
	Context cx;
	auto v = calc(&cx, R"(
		func bool same(bool a, bool b) { return a == b; }
		func bool positive(i64 n) { return n > 0; }
		i64 count = 0;
		bool running = true;
		while (running) {
			count = count + 1;
			if (same(positive(count), true)) running = false;
			break;
		}
		if (false) count = 9;
		running;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	ASSERT_TRUE(v.is_bool());
	EXPECT_FALSE(std::get<bool>(v.value));
	EXPECT_EQ(cx.get_variable("count").to_i64(&cx), 1);
	EXPECT_EQ(calc_i64("bool trueFlag = true; i64 false1 = trueFlag; false1;"), 1);
}

TEST(Calc, BoolErrors)
{
	for (auto source : {"bool true;", "auto false = 1;", "i64 bool;", "func bool true() { return false; }",
						"func void f(bool false) {}", "true = false;", "true + false", "-true", "false < true",
						R"(slice("abc",false,1))"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
	}
}

TEST(Calc, LogicalTruthTable)
{
	for (bool a : {false, true}) {
		for (bool b : {false, true}) {
			Context cx;
			cx.set_variable("a", a);
			cx.set_variable("b", b);
			for (auto [source, expected] : std::vector<std::pair<std::string, bool>>{
					{"a && b", a && b}, {"a || b", a || b}, {"!a", !a}, {"!!b", b},
					{"!a != b", !a != b}, {"!(a && b)", !(a && b)}}) {
				SCOPED_TRACE(source);
				auto result = calc(&cx, source);
				ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
				ASSERT_TRUE(result.is_bool());
				EXPECT_EQ(std::get<bool>(result.value), expected);
			}
		}
	}
}

TEST(Calc, LogicalPrecedence)
{
	for (auto code : {"true || false && false", "!(false || true) == false",
					  "false || 3 * 2 + 1 == 7 && !0", "2 * 3 + 1 > 8 && true || true",
					  "bool x; x = false || true && true; x;",
					  R"(!"" && "a" && !slice("abc",1,1) && -0.5)",
					  "false || false || true && true && !false"}) {
		Context cx;
		auto result = calc(&cx, code);
		ASSERT_FALSE(cx.has_error()) << code << cx.diagnostic();
		ASSERT_TRUE(result.is_bool()) << code;
		EXPECT_TRUE(std::get<bool>(result.value)) << code;
	}
	EXPECT_EQ(calc_i64("(true || false) && false"), 0);
	EXPECT_EQ(calc_i64("i64 i=0; while (i<5 && !(i==3)) { i=i+1; } i;"), 3);
}

TEST(Calc, LogicalShortCircuit)
{
	Context cx;
	auto result = calc(&cx, R"(
		i64 calls = 0;
		func bool tick() { calls = calls + 1; return true; }
		false && (calls = 100);
		true || tick();
		false && (1 / 0) || true || missing;
		true || false && unknown();
		bool a = tick() || tick();
		bool b = !tick() && tick();
		a && !b && calls == 2;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	ASSERT_TRUE(result.is_bool());
	EXPECT_TRUE(std::get<bool>(result.value));
	EXPECT_EQ(cx.get_variable("calls").to_i64(&cx), 2);
	EXPECT_EQ(calc_i64("i64 n=0; true && (n=n+1); false || (n=n+1); n;"), 2);
}

TEST(Calc, LogicalErrors)
{
	for (auto source : {"!", "true &&", "false ||", "true & false", "true | false",
						"true || (1 + )", "false && (", "&& true", "false || || true"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
	}
	for (auto source : {"!missing", "false || missing", "true && missing", "missing || true"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.what_error(), "Undefined variable: missing") << source;
	}
	Context cx;
	calc(&cx, "bool old=true; old = true && (1/0); old = false;");
	EXPECT_EQ(cx.what_error(), "Division by zero");
	EXPECT_EQ(cx.get_variable("old").to_stdstring(), "true");
}

TEST(Calc, IntegerRemainder)
{
	EXPECT_EQ(calc_i64("7 % 3"), 1);
	EXPECT_EQ(calc_i64("-7 % 3"), -1);
	EXPECT_EQ(calc_i64("7 % -3"), 1);
	EXPECT_EQ(calc_i64("-7 % -3"), -1);
	EXPECT_EQ(calc_i64("0x8000000000000000 % 3"), -2);
	EXPECT_EQ(calc_i64("2 + 17 % 5 * 3"), 8);
	EXPECT_EQ(calc_i64("20 / 2 % 3"), 1);
	EXPECT_EQ(calc_i64("i64 n=4; n % (1+1) == 0"), 1);
	EXPECT_EQ(calc_i64("true || (5 % 0)"), 1);
}

TEST(Calc, RemainderErrors)
{
	for (auto expr : {"1 % 0", "-9223372036854775808 % -1", "1.5 % 1", "1 % 1.5",
					  "NaN % 1", "true % 2", R"("a" % "b")", "1 %"}) {
		Context cx;
		cx.set_variable("n", int64_t{9});
		calc(&cx, std::string("n = ") + expr + "; n=0;");
		EXPECT_TRUE(cx.has_error()) << expr;
		EXPECT_EQ(cx.get_variable("n").to_i64(&cx), 9) << expr;
	}
}

TEST(Calc, BitwiseOperators)
{
	EXPECT_EQ(calc_i64("0xAA & 0x0F"), 10);
	EXPECT_EQ(calc_i64("0xA0 | 0x0F"), 175);
	EXPECT_EQ(calc_i64("0xAA ^ 0xFF"), 85);
	EXPECT_EQ(calc_i64("~0"), -1);
	EXPECT_EQ(calc_i64("i64 x=-2; ~~x"), -2);
	EXPECT_EQ(calc_i64("~0x8000000000000000"), INT64_MAX);
	EXPECT_EQ(calc_i64("1 | 3 ^ 6 & 2"), 1);
	EXPECT_EQ(calc_i64("1 << 2 + 1"), 8);
	EXPECT_EQ(calc_i64("4 >> 1 & 3"), 2);
	EXPECT_FALSE(calc_i64("4 >> 1 == 2 & 3"));
	EXPECT_EQ(calc_i64("1 | 0 && 0 || 2 & 1"), 0);
	EXPECT_EQ(calc_i64("~1 + 2"), 0);
	EXPECT_EQ(calc_i64("8 >> 1 >> 1"), 2);
}

TEST(Calc, ShiftBoundaries)
{
	EXPECT_EQ(calc_i64("1 << 63"), INT64_MIN);
	EXPECT_EQ(calc_i64("0x8000000000000000 << 1"), 0);
	EXPECT_EQ(calc_i64("-1 << 1"), -2);
	EXPECT_EQ(calc_i64("-3 >> 1"), -2);
	EXPECT_EQ(calc_i64("-3 >> 0"), -3);
	EXPECT_EQ(calc_i64("0x8000000000000000 >> 63"), -1);
	EXPECT_EQ(calc_i64("0x7fffffffffffffff >> 63"), 0);
	for (auto source : {"1 << -1", "1 >> 64", "1 << 9223372036854775807", "1 >> -9223372036854775808"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.what_error(), "Shift count must be between 0 and 63") << source;
	}
}

TEST(Calc, BitwiseErrors)
{
	for (auto source : {"~", "1 <<", "1 &", "1 ||| 2", "~true", "~missing", "1 & 1.0",
						"false | 2", "1 ^ NaN", R"("a" << 1)", R"(1 >> "2")"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
	}
}

TEST(Calc, CompoundAssignment)
{
	EXPECT_EQ(calc_i64("i64 n=3; n+=2*4; n-=1; n*=3; n/=4;"), 7);
	EXPECT_EQ(calc_i64("i64 a=1,b=2; a += b *= 3; a*10+b;"), 76);
	EXPECT_EQ(calc_i64("i64 x=1,y=0; y = x += 2; x+y;"), 6);
	EXPECT_EQ(calc_i64("i64 i=0,sum=0; for (i=0;i<5;i+=1) { if(i==3) break; sum+=i; } sum+i;"), 6);
	EXPECT_EQ(calc_f64("f64 x=1.5; x*=2; x-=0.5; x/=2;"), 1.25);
	EXPECT_EQ(calc_string(R"(string s="a"; s+="b"; s/="c";)"), "ab/c");
	Context cx;
	auto result = calc(&cx, "i64 n=3; n+=1.8;");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_TRUE(result.is_i64());
	EXPECT_EQ(result.to_i64(&cx), 4);
	EXPECT_TRUE(calc(&cx, "auto v=1; v+=0.5;").is_i64());
	EXPECT_EQ(cx.get_variable("v").to_i64(&cx), 1);
	auto view = calc(&cx, R"(strview s="a"; s+="bc";)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_TRUE(view.is_strview());
	EXPECT_EQ(view.to_stdstring(), "abc");
}

TEST(Calc, CompoundAssignmentEvaluation)
{
	Context cx;
	auto result = calc(&cx, R"(
		i64 calls=0, x=5;
		func i64 change() { calls+=1; x=100; return 2; }
		false && (x+=change());
		x+=change();
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(result.to_i64(&cx), 7);
	EXPECT_EQ(cx.get_variable("calls").to_i64(&cx), 1);
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 7);
}

TEST(Calc, CompoundAssignmentErrors)
{
	for (auto source : {"x/=0", "x+=9223372036854775807", "x-=-9223372036854775808",
						"x*=9223372036854775807", "x+=1e30", "x+=missing", "x-=true",
						"1+=(x=9)", "(x+1)*=3", "missing+=1", "x +=", "auto y; y+=1"}) {
		Context cx;
		cx.set_variable("x", int64_t{7});
		calc(&cx, std::string(source) + "; x=0;");
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 7) << source;
	}
	Context cx;
	calc(&cx, "i64 x=-9223372036854775808; x/=-1;");
	EXPECT_EQ(cx.what_error(), "Integer overflow");
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), INT64_MIN);
}

TEST(Calc, ConditionalPrecedence)
{
	EXPECT_EQ(calc_i64("true || false ? 7 : 3"), 7);
	EXPECT_EQ(calc_i64("false && true ? 1 : 2 + 3 * 4"), 14);
	EXPECT_EQ(calc_i64("true ? 0 : true ? 2 : 3"), 0);
	EXPECT_EQ(calc_i64("false ? 1 : true ? 2 : 3"), 2);
	EXPECT_EQ(calc_i64("true ? false ? 1 : 2 : 3"), 2);
	EXPECT_EQ(calc_i64("2 * (0 ? 7 : 3)"), 6);
	EXPECT_EQ(calc_i64("i64 x = 0; x = 1 ? 4 : 5; x += false ? 3 : 2; x;"), 6);
	EXPECT_EQ(calc_i64("i64 x=0; false ? x=1 : x=2; x;"), 2);
	EXPECT_EQ(calc_i64("func i64 abs(i64 n) { return n<0 ? -n : n; } abs(-4);"), 4);
	EXPECT_EQ(calc_string(R"(slice("abcd", true ? 1 : 2, false ? 2 : 3))"), "bc");
}

TEST(Calc, ConditionalEvaluation)
{
	Context cx;
	auto result = calc(&cx, R"(
		i64 n=0;
		func i64 tick() { n+=1; return n; }
		auto v = tick() ? tick() : (n=99);
		false ? unknown() : true ? v : 1/0;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(result.to_i64(&cx), 2);
	EXPECT_EQ(cx.get_variable("n").to_i64(&cx), 2);
	auto view = calc(&cx, R"("" ? missing : slice("abc",1,3))");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	ASSERT_TRUE(view.is_strview());
	EXPECT_EQ(view.to_stdstring(), "bc");
	EXPECT_TRUE(calc(&cx, R"("x" ? false : 1.5)").is_bool());
	EXPECT_TRUE(calc(&cx, "false ? true : 1.5").is_f64());
	EXPECT_FALSE(cx.has_error());
}

TEST(Calc, ConditionalErrors)
{
	for (auto source : {"true ? 1", "true ? : 1", "false ? 1 :", "? 1 : 2", "false ? (1+) : 3",
						"true ? 1 : (2+)", "true ? 1 : 2 : 3", "true ? 0 ? 1 : 2"}) {
		Context cx;
		calc(&cx, std::string("i64 x=1; ") + source);
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_FALSE(cx.find_variable("x")) << source;
	}
	for (auto source : {"true ? 1/0 : 3", "false ? 3 : 1/0", "1/0 ? 1 : 2"}) {
		Context cx;
		calc(&cx, std::string("i64 x=9; x=") + source + "; x=0;");
		EXPECT_EQ(cx.what_error(), "Division by zero");
		EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 9);
	}
}

TEST(Calc, ContinueLoops)
{
	EXPECT_EQ(calc_i64(R"(
		i64 i=0, sum=0;
		while (i<5) {
			i+=1;
			if (i%2==0) continue;
			sum+=i;
		}
		sum;
	)"), 9);
	EXPECT_EQ(calc_i64(R"(
		i64 i=0, sum=0;
		do {
			i+=1;
			if (i>5) break;
			if (i==3) continue;
			sum+=i;
		} while (i<3);
		sum*10+i;
	)"), 33);
	EXPECT_EQ(calc_i64(R"(
		i64 i=0, sum=0, visits=0;
		for (i=0; i<5; i+=1) {
			if ((visits+=1)>5) break;
			if (i%2==0) continue;
			sum+=i;
		}
		sum*10+i;
	)"), 45);
}

TEST(Calc, ContinueNestedScopes)
{
	Context cx;
	auto result = calc(&cx, R"(
		func i64 run() {
			i64 i=0, total=0;
			while (i<3) {
				i+=1;
				i64 j=0;
				while (j<5) {
					i64 local=j;
					j+=1;
					if (local==0) { if (i>0) continue; }
					if (j==3) break;
					total+=1;
				}
				if (i<3) continue;
				return total;
			}
			return -1;
		}
		run();
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(result.to_i64(&cx), 3);
	EXPECT_TRUE(cx.local_scopes.empty());
	EXPECT_EQ(cx.breakable, 0);
}

TEST(Calc, ContinueErrors)
{
	for (auto source : {"continue;", "while (false) {} continue;", "do { break; } while (true); continue;",
						"func void f() { continue; } while (true) { f(); break; }"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.what_error(), "Continue statement not within a loop") << source;
		EXPECT_EQ(cx.breakable, 0);
		EXPECT_TRUE(cx.local_scopes.empty());
		EXPECT_EQ(cx.call_depth, 0u);
	}
	for (auto source : {"i64 i=0; for(i=0;i<1;i=1/0) continue;", "do { continue; } while (1/0);"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_EQ(cx.what_error(), "Division by zero");
		EXPECT_EQ(cx.breakable, 0);
	}
	for (auto source : {"while(false) { continue 1; }", "func void continue() {}", "func void f(i64 continue) {}"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
	}
}

TEST(Calc, StringIndexAndLength)
{
	for (auto [expr, expected] : std::vector<std::pair<std::string, int64_t>>{
		{"s[0]", 65}, {"s[1]", 227}, {"s[2]", 129}, {"s[3]", 130}, {"s[4]", 66},
		{"s[-1]", 0}, {"s[5]", 0}, {"s[-9223372036854775808]", 0},
		{"s[9223372036854775807]", 0}, {"s[1..4][0]", 227}, {"s[1..4][3]", 0},
		{"len(s)", 5}, {"len(s[1..4])", 3}, {"len(s[2,0])", 0}, {"s[len(s)-1]", 66},
		{R"("a\u0000b"[1])", 0}, {R"(len("a\u0000b"))", 3}, {R"(""[0])", 0},
		{R"(len(""))", 0}, {R"(-"abc"[1])", -98}, {R"(("ab"+"cd")[2]+1)", 100},
		{"slice(s,1,4)[2]", 130}, {"s[true ? 0 : 1]", 65}, {"s[s[4]-66]", 65}}) {
		SCOPED_TRACE(expr);
		Context cx;
		auto result = calc(&cx, R"(string s="AあB"; )" + expr);
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		ASSERT_TRUE(result.is_i64());
		EXPECT_EQ(result.to_i64(&cx), expected);
	}
}

TEST(Calc, StringSubscriptRanges)
{
	for (auto [suffix, expected] : std::vector<std::pair<std::string, std::string>>{
		{"[1..4]", "bcd"}, {"[1 .. 4]", "bcd"}, {"[1.. 4]", "bcd"}, {"[1 ..4]", "bcd"},
		{"[1,3]", "bcd"}, {"[2..2]", ""}, {"[4..2]", ""}, {"[2..99]", "cdef"},
		{"[99..100]", ""}, {"[2,0]", ""}, {"[2,99]", "cdef"}, {"[99,1]", ""},
		{"[..3]", "abc"}, {"[2..]", "cdef"}, {"[..]", "abcdef"}, {"[1..5][1..3]", "cd"},
		{"[2,9223372036854775807]", "cdef"}, {"[9223372036854775807,9223372036854775807]", ""},
		{" [ /* x */ 1+1 .. len(s)-1 ]", "cde"}, {"[0x1..0x4]", "bcd"},
		{"[add(0,1),add(1,2)]", "bcd"}, {"[add(0,1)..add(2,2)]", "bcd"}}) {
		SCOPED_TRACE(suffix);
		Context cx;
		auto result = calc(&cx, R"(func i64 add(i64 a,i64 b){return a+b;} strview s="abcdef"; s)" + suffix);
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		ASSERT_TRUE(result.is_strview());
		EXPECT_EQ(result.to_stdstring(), expected);
	}
	EXPECT_EQ(calc_string(R"("AあB"[1..2])"), std::string("あ", 1));
	EXPECT_EQ(calc_string(R"("a\u0000b"[1,2])"), std::string("\0b", 2));
}

TEST(Calc, SubscriptLifetimeAndOrder)
{
	Variant result;
	{
		Context cx;
		result = calc(&cx, R"(
			i64 calls=0, i=0;
			string s="abcdef";
			func string get() { calls+=1; return s; }
			func i64 next() { s="xyz"; return i+=1; }
			auto saved=s;
			get()[next(),next()][1..];
		)");
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		ASSERT_TRUE(result.is_strview());
		auto saved = cx.get_variable("saved").to_strview();
		EXPECT_EQ(result.to_strview().bytes()->data(), saved.bytes()->data()+2);
		EXPECT_EQ(cx.get_variable("s").to_stdstring(), "xyz");
		EXPECT_EQ(cx.get_variable("calls").to_i64(&cx), 1);
		EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 2);
	}
	EXPECT_EQ(result.to_stdstring(), "c");
	EXPECT_EQ(calc_string(R"(i64 i=0; "abcd"[i+=1..i+=1])"), "b");
	EXPECT_EQ(calc_i64(R"(i64 n=0; false && "abc"[n+=1]; true ? n : len(42);)"), 0);
}

TEST(Calc, SubscriptAndLengthErrors)
{
	for (auto expr : {"s[]", "s[,2]", "s[2,]", "s[,]", "s[1", "s[1..2", "s[1,2,3]",
					  "s[1...3]", "s[1..2..3]", "s[1..2,1]", "s[1.5]", "s[true]", "s[\"2\"]",
					  "s[1..2.5]", "s[0,false]", "s[-1..]", "s[..-1]", "s[-1,2]", "s[3,-1]",
					  "s[1/0]", "s[missing]", "s[0][0]", "s[1]=65", "s[1..2]=s", "s[0]+=1",
					  "s[1,2]/=s", "len()", "len(42)", "len(s,s)", "len(missing)"}) {
		SCOPED_TRACE(expr);
		Context cx;
		cx.set_variable("s", std::string("abc"));
		calc(&cx, expr);
		EXPECT_TRUE(cx.has_error());
		EXPECT_EQ(cx.get_variable("s").to_stdstring(), "abc");
	}
	for (auto expr : {"42[i=1]", "s[-1,i=1]", "s[false..i=1]", "s[1/0,i=1]", "len(i=1,s)", "s[0]=(i=1)"}) {
		Context cx;
		calc(&cx, std::string(R"(i64 i=0; string s="abc"; )") + expr + "; i=2;");
		EXPECT_TRUE(cx.has_error()) << expr;
		EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 0) << expr;
	}
}

TEST(Calc, SubscriptDiagnostics)
{
	for (auto [source, expected] : std::vector<std::pair<std::string, std::string>>{
		{"s[true]", "2:3: Index must be i64"},
		{"s[-1..]", "2:3: Start must be non-negative"},
		{"s[1..-2]", "2:6: Stop must be non-negative"},
		{"s[1, -2]", "2:6: Length must be non-negative"},
		{"s[1/0]", "2:4: Division by zero"},
		{"s[1", "2:4: Expected ']' after subscript"}}) {
		Context cx;
		calc(&cx, "string s=\"abc\";\n" + source);
		EXPECT_EQ(cx.diagnostic(), expected) << source;
	}
}

TEST(Calc, BytesConstruction)
{
	EXPECT_EQ(calc_i64("bytes a, b=bytes(0); len(a)+len(b);"), 0);
	EXPECT_EQ(calc_i64("bytes a=bytes(4); len(a)+a[0]+a[3];"), 4);
	EXPECT_EQ(calc_i64("bytes(2,255)[1]"), 255);
	EXPECT_EQ(calc_i64("len(bytes /* size */ (3, true))"), 3);
	EXPECT_EQ(calc_i64("i64 i=1; auto b=bytes(i++,i++); len(b)*100+b[0]*10+i;"), 123);
	Context cx;
	auto value = calc(&cx, "bytes(1, 42.9);");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	ASSERT_TRUE(value.is_bytes());
	EXPECT_EQ(std::get<ByteArray>(value.value).at(0), 42);
}

TEST(Calc, BytesSharingAndValues)
{
	Context cx;
	auto value = calc(&cx, R"(
		bytes a=bytes(2), b=a;
		auto c=b;
		c[0]=255;
		auto x=a[0];
		auto y=(b[0]=42.9);
		c=bytes(1, 17);
		a[1]=true;
		b[1]+c[0]+a[0];
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	ASSERT_TRUE(value.is_i64());
	EXPECT_EQ(value.to_i64(&cx), 60);
	ASSERT_TRUE(cx.get_variable("x").is_i64());
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 255);
	ASSERT_TRUE(cx.get_variable("y").is_i64());
	EXPECT_EQ(cx.get_variable("y").to_i64(&cx), 42);
	EXPECT_EQ(calc_i64("bytes a=bytes(2); a[0]=a[1]=123; a[0]+a[1];"), 246);
	EXPECT_EQ(calc_i64("bytes a=bytes(2); a[0]=a[1]; a[0];"), 0);
}

TEST(Calc, BytesEvaluationOrder)
{
	EXPECT_EQ(calc_i64("bytes b=bytes(1); i64 i=0; b[i++]=i; i*10+b[0];"), 11);
	EXPECT_EQ(calc_i64("bytes b=bytes(1,2); b[0]+(b[0]=7);"), 9);
	EXPECT_EQ(calc_i64(R"(
		bytes a=bytes(1), b=a;
		func i64 change() { a=bytes(2); return 42; }
		a[0]=change();
		a[0]*100+b[0];
	)"), 42);
	EXPECT_EQ(calc_i64(R"(
		bytes a=bytes(1,8);
		func i64 index() { a=bytes(1,3); return 0; }
		a[index()]*10+a[0];
	)"), 83);
	EXPECT_EQ(calc_i64("bytes b=bytes(1); false && b[-1]; true ? b[0] : b[1];"), 0);
}

TEST(Calc, BytesInvalidConstructionAndTypes)
{
	for (auto code : {"bytes()", "bytes(1,2,3)", "bytes(-1)", "bytes(false)", "bytes(1.0)",
					  "bytes(1,-1)", "bytes(1,256)", "bytes(1,Infinity)", "bytes(1,NaN)",
					  R"(bytes(1,"1"))", "bytes(0,bytes(0))", "bytes bytes;", "i64 bytes;",
					  "bytes b=1;", "auto a=bytes(2); a=1;", "auto x=1; x=bytes(1);",
					  "print(bytes(1))", R"(sprintf("%s",bytes(1)))",
					  "string x=bytes(1);", "bytes b; b[0];"}) {
		Context cx;
		calc(&cx, code);
		EXPECT_TRUE(cx.has_error()) << code;
	}
}

TEST(Calc, BytesAllocationErrors)
{
	Context cx;
	auto value = make_bytes(&cx, 1, 0, [](size_t, uint8_t) -> ByteArray {
		throw std::bad_alloc{};
	});
	EXPECT_TRUE(value.is_monostate());
	EXPECT_EQ(cx.what_error(), "Cannot allocate bytes");

	Context large;
	value = make_bytes(&large, INT64_MAX, 0, [](size_t, uint8_t) -> ByteArray {
		throw std::length_error("too large");
	});
	EXPECT_TRUE(value.is_monostate());
	EXPECT_EQ(large.what_error(), "Invalid bytes length");
}

TEST(Calc, BytesIndexErrors)
{
	for (auto expr : {"b[-1]", "b[1]", "b[9223372036854775807]", "b[true]", "b[0.5]", R"(b["0"])"}) {
		for (auto suffix : {";", "=i++;"}) {
			Context cx;
			calc(&cx, std::string("bytes b=bytes(1,42); i64 i=0;\n")+expr+suffix);
			ASSERT_TRUE(cx.has_error()) << expr << suffix;
			EXPECT_EQ(cx.diagnostic().find("2:3: "), 0u) << cx.diagnostic();
			EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 0);
			EXPECT_EQ(std::get<ByteArray>(cx.get_variable("b").value).at(0), 42);
		}
	}
}

TEST(Calc, BytesWriteErrors)
{
	for (auto expr : {"-1", "256", "Infinity", "NaN", R"("1")", R"(slice("1",0,1))", "bytes(1)"}) {
		Context cx;
		calc(&cx, std::string("bytes b=bytes(1,42);\nb[0]=")+expr+";");
		ASSERT_TRUE(cx.has_error()) << expr;
		EXPECT_EQ(cx.diagnostic().find("2:5: "), 0u) << cx.diagnostic();
		EXPECT_EQ(std::get<ByteArray>(cx.get_variable("b").value).at(0), 42);
	}
	Context cx;
	calc(&cx, "bytes b=bytes(1,42); i64 i=256; b[0]=i++;");
	EXPECT_TRUE(cx.has_error());
	EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 257);
	EXPECT_EQ(std::get<ByteArray>(cx.get_variable("b").value).at(0), 42);
}

TEST(Calc, BytesCompoundAssignment)
{
	EXPECT_EQ(calc_i64(R"(
		bytes b=bytes(1,10);
		i64 i=0;
		b[i++] += 2;
		b[0] -= 4;
		b[0] *= 3;
		auto result = (b[0] /= 5);
		i*100+result*10+b[0];
	)"), 144);
	EXPECT_EQ(calc_i64("bytes b=bytes(1,3); b[0]+=(b[0]=5);"), 8);
	EXPECT_EQ(calc_i64("bytes b=bytes(1,5); b[0]*=1.5;"), 7);
	for (auto op : {"+=251", "-=6", "*=52", "/=0", "/=0.0", "+=9223372036854775807"}) {
		Context cx;
		calc(&cx, std::string("bytes b=bytes(1,5); b[0]")+op+";");
		ASSERT_TRUE(cx.has_error()) << op;
		EXPECT_EQ(std::get<ByteArray>(cx.get_variable("b").value).at(0), 5);
	}
}

TEST(Calc, BytesUpdates)
{
	EXPECT_EQ(calc_i64("bytes b=bytes(1,7); ++b[0];"), 8);
	EXPECT_EQ(calc_i64("bytes b=bytes(1,7); --(b[0]);"), 6);
	EXPECT_EQ(calc_i64("bytes b=bytes(1,7); i64 i=0; auto x=b[i++]++; i*100+x*10+b[0];"), 178);
	EXPECT_EQ(calc_i64("bytes b=bytes(1,7); b[0]-- * 10 + b[0];"), 76);
	for (auto expr : {"++b[1]", "b[1]++", "--b[0]", "b[0]--", "++b[0]++", "b[..]++"}) {
		Context cx;
		calc(&cx, "bytes b=bytes(2); b[1]=255;");
		calc(&cx, expr);
		ASSERT_TRUE(cx.has_error()) << expr;
		auto b = std::get<ByteArray>(cx.get_variable("b").value);
		EXPECT_EQ(b.at(0), 0);
		EXPECT_EQ(b.at(1), 255);
	}
}

TEST(Calc, BytesFunctionValues)
{
	EXPECT_EQ(calc_i64(R"(
		func bytes change(bytes a) {
			a[0]=7;
			a=bytes(2,8);
			return a;
		}
		bytes b=bytes(1);
		auto c=change(b);
		b[0]*10+c[1];
	)"), 78);
	EXPECT_EQ(calc_i64("func bytes id(bytes a){return a;} bytes b=bytes(1); id(b)[0]++; b[0];"), 1);
	for (auto code : {"func bytes f(){return 1;} f();", "func bytes f(){} f();",
					  "func void f(bytes b){} f(1);", "func i64 f(){return bytes(1);} f();"}) {
		Context cx;
		calc(&cx, code);
		EXPECT_TRUE(cx.has_error()) << code;
	}
}

TEST(Calc, BytesCloneAndFill)
{
	EXPECT_EQ(calc_i64("bytes a=bytes(2,4), b=a, c=clone(a); fill(b,7); a[1]*10+c[1];"), 74);
	EXPECT_EQ(calc_i64("bytes a; fill(a,true); len(clone(a));"), 0);
	for (auto expr : {"clone()", "clone(1)", "fill(b)", "fill(b,256)", "fill(1,2)", "auto x=fill(b,2);"}) {
		Context cx;
		calc(&cx, std::string("bytes b=bytes(1,7); ")+expr);
		ASSERT_TRUE(cx.has_error()) << expr;
		EXPECT_EQ(std::get<ByteArray>(cx.get_variable("b").value).at(0), 7);
	}
}

TEST(Calc, BytesTextConversion)
{
	EXPECT_EQ(calc_string(R"(string(bytes("")))"), "");
	EXPECT_EQ(calc_string(R"(string(bytes("AあB"[1..4])))"), "あ");
	EXPECT_EQ(calc_string(R"(string(bytes("A\u0000B")))"), std::string("A\0B",3));
	EXPECT_EQ(calc_i64("bytes b=bytes(1,255); bytes(string(b))[0];"), 255);
	EXPECT_EQ(calc_i64(R"(string s="a"; bytes b=bytes(s); string t=string(b); b[0]=0; s[0]+t[0];)"), 194);
	for (auto code : {"string()", "string(1)", "string(bytes(1),0)", R"(bytes("1",2))"}) {
		Context cx;
		calc(&cx, code);
		EXPECT_TRUE(cx.has_error()) << code;
	}
}

TEST(Calc, BytesEquality)
{
	for (auto expr : {"bytes(0)==bytes(0)", "bytes(1)!=bytes(2)", "bytes(2,255)==bytes(2,255)",
					  "bytes a=bytes(2); a==clone(a);", "bytes a=bytes(2); a[1]=1; a!=bytes(2);"}) {
		Context cx;
		auto result = calc(&cx, expr);
		ASSERT_TRUE(result.is_bool()) << expr << cx.diagnostic();
		EXPECT_TRUE(std::get<bool>(result.value)) << expr;
	}
	for (auto expr : {"bytes(1)<bytes(2)", "bytes(1)==1", R"(bytes(0)!="")"}) {
		Context cx;
		calc(&cx, expr);
		EXPECT_TRUE(cx.has_error()) << expr;
	}
}

TEST(Calc, BytesUpdateLifetime)
{
	EXPECT_EQ(calc_i64(R"(
		bytes a=bytes(1,3), original=a;
		func i64 change() { a=bytes(1,9); return 4; }
		a[0]+=change();
		original[0]*10+a[0];
	)"), 79);
	EXPECT_EQ(calc_i64(R"(
		bytes a=bytes(1,3), original=a;
		func i64 index() { a=bytes(1,9); return 0; }
		auto old=a[index()]++;
		old*100+original[0]*10+a[0];
	)"), 349);
	EXPECT_EQ(calc_i64(R"(
		bytes a=bytes(1,3), original=a;
		func i64 change() { a=bytes(1,9); return 4; }
		fill(a,change());
		original[0]*10+a[0];
	)"), 49);
	EXPECT_EQ(calc_i64("bytes a=bytes(1,1); false && ++a[0]; true || a[0]--; a[0] + a[0]++;"), 2);
}

TEST(Calc, BytesUpdateDiagnostics)
{
	for (auto expr : {"++b[0]", "b[0]++", "b[0]+=1"}) {
		Context cx;
		calc(&cx, std::string("bytes b=bytes(1,255);\n")+expr);
		EXPECT_EQ(cx.diagnostic(), std::string(expr[0]=='+' ? "2:1" : "2:5")+": Byte value out of range (0..255)");
	}
	Context cx;
	calc(&cx, "bytes b=bytes(1); i64 i=0; b[1]+=i++;");
	EXPECT_EQ(cx.what_error(), "Byte index out of range");
	EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 0);
}

TEST(Calc, BytesReturnAndCopy)
{
	Context cx;
	auto result = calc(&cx, R"(
		func bytes local() { bytes b=bytes("A\u0000B"); return b; }
		bytes a=local(), b=clone(a);
		fill(b,255);
		auto text=string(a);
		a[2]++;
		(a!=bytes(text)) && (b==bytes(3,255)) && !(a==b) && !(local()!=bytes(text));
	)");
	ASSERT_TRUE(result.is_bool()) << cx.diagnostic();
	EXPECT_TRUE(std::get<bool>(result.value));
	EXPECT_EQ(cx.get_variable("text").to_stdstring(), std::string("A\0B",3));
}

TEST(Calc, BytesSlices)
{
	EXPECT_EQ(calc_string(R"(bytes a=bytes("abcdef"); bytes b=a[1..5]; fill(b[1,2],88); slice(b,0,1)[0]++; string(a);)"), "acXXef");
	EXPECT_EQ(calc_string(R"(bytes b=clone(bytes("abcd")[1..]); string(b[..2]);)"), "bc");
	EXPECT_EQ(calc_string(R"(string(bytes("abcd")[2,9223372036854775807]))"), "cd");
	EXPECT_EQ(calc_i64("bytes b=bytes(2); len(b[2..1])+len(b[9..])+len(b[0,0])+len(b[..]);"), 2);
	EXPECT_EQ(calc_i64("bytes b=bytes(4); i64 i=1; len(b[i++..++i])*10+i;"), 23);
	EXPECT_EQ(calc_i64(R"(bytes a=bytes("abc"); bytes v=a[1..]; a=bytes(0); v[0];)"), 98);
	for (auto expr : {"b[-1..]", "b[0,-1]", "b[1..2][1]", "slice(b,0,-1)", "b[..1]=b", "b[true..]"}) {
		Context cx;
		calc(&cx, std::string("bytes b=bytes(4); ")+expr);
		EXPECT_TRUE(cx.has_error()) << expr;
	}
}

TEST(Calc, BytesCopy)
{
	EXPECT_EQ(calc_string(R"(bytes b=bytes("abcd"); copy(b[1..],b); string(b);)"), "aabc");
	EXPECT_EQ(calc_string(R"(bytes b=bytes("abcd"); copy(b,b[1..]); string(b);)"), "bcdd");
	EXPECT_EQ(calc_i64("bytes a=bytes(4); copy(a,a)+copy(a[2..],a)+copy(a,bytes(0));"), 6);
	EXPECT_EQ(calc_i64("bytes b=bytes(1); i64 i=0; copy(b,bytes(1,++i)); b[0]*10+i;"), 11);
	for (auto expr : {"copy(1,i++)", "copy(bytes(1),1)", "copy(bytes(1))"}) {
		Context cx;
		calc(&cx, std::string("i64 i=0; ")+expr);
		EXPECT_TRUE(cx.has_error());
		EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 0);
	}
}

TEST(Calc, BytesResizeAndAppend)
{
	EXPECT_EQ(calc_string(R"(bytes a=bytes("abc"); bytes v=a[1..]; a=resize(a,1); string(append(a,v));)"), "abc");
	EXPECT_EQ(calc_string(R"(bytes a=bytes("ab"); string(append(a,a));)"), "abab");
	EXPECT_EQ(calc_string(R"(string(append(bytes(0),65)))"), "A");
	EXPECT_EQ(calc_i64("bytes a=bytes(1,9); bytes b=resize(a,3); b[0]++; a[0]*10+b[2];"), 90);
	EXPECT_EQ(calc_i64("bytes a=bytes(1,9); bytes b=resize(a,1); b[0]++; a[0];"), 9);
	EXPECT_EQ(calc_i64("len(resize(bytes(1),0))+len(append(bytes(0),bytes(0)));"), 0);
	EXPECT_EQ(calc_i64("bytes a=bytes(1,1), b=a; a[0]=len(a=append(a,9)); b[0]*10+a[0];"), 21);
	for (auto expr : {"resize(a,-1)", "resize(a,true)", "append(a,256)", "append(a)", "append(0,1)"}) {
		Context cx;
		calc(&cx, std::string("bytes a=bytes(1,7); a=")+expr);
		ASSERT_TRUE(cx.has_error()) << expr;
		EXPECT_EQ(std::get<ByteArray>(cx.get_variable("a").value).at(0), 7);
	}
}

TEST(Calc, BytesHex)
{
	EXPECT_EQ(calc_string(R"(hex(unhex("x00aBFfy"[1..7])))"), "00abff");
	EXPECT_EQ(calc_string(R"(hex(bytes("ABC")[1..]))"), "4243");
	EXPECT_EQ(calc_i64(R"(len(unhex(hex(bytes(0)))))"), 0);
	EXPECT_EQ(calc_i64(R"(
		bytes b=bytes(256);
		i64 i;
		for (i=0; i<256; i++) { b[i]=i; }
		unhex(hex(b))==b ? 1 : 0;
	)"), 1);
	for (auto expr : {R"(unhex("1"))", R"(unhex("0x"))", R"(unhex(" 1"))", R"(unhex("0\u0000"))",
					  "unhex(bytes(2))", "unhex()", "hex(1)", "hex(bytes(1),1)"}) {
		Context cx;
		calc(&cx, expr);
		EXPECT_TRUE(cx.has_error()) << expr;
	}
}

TEST(Calc, BytesFileIO)
{
	auto close_file = [](std::FILE *f) { std::fclose(f); };
	std::unique_ptr<std::FILE, decltype(close_file)> file(std::tmpfile(), close_file);
	ASSERT_TRUE(file);
	Context cx;
	cx.write_bytes = [&](const uint8_t *p, size_t n) { return std::fwrite(p, 1, n, file.get()); };
	cx.read_bytes = [&](uint8_t *p, size_t n) { return std::fread(p, 1, n, file.get()); };
	auto sent = calc(&cx, R"(write_bytes(unhex("aa00ffbb")[1..3]))");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	ASSERT_EQ(sent.to_i64(&cx), 2);
	std::rewind(file.get());
	auto result = calc(&cx, R"(
		bytes b=bytes(5,1);
		i64 n=read_bytes(b[1..4]);
		i64 eof=read_bytes(b);
		hex(b);
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(result.to_stdstring(), "0100ff0101");
	EXPECT_EQ(cx.get_variable("n").to_i64(&cx), 2);
	EXPECT_EQ(cx.get_variable("eof").to_i64(&cx), 0);
}

#if defined(__unix__) || defined(__APPLE__)
TEST(Calc, BytesSocketIO)
{
	int fd[2];
	ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fd), 0);
	Context cx;
	cx.write_bytes = [&](const uint8_t *p, size_t n) { return send(fd[0], p, n, 0); };
	cx.read_bytes = [&](uint8_t *p, size_t n) { return recv(fd[1], p, n, MSG_DONTWAIT); };
	auto result = calc(&cx, R"(
		bytes b=bytes("abcd");
		i64 sent=write_bytes(b[1,2]);
		i64 received=read_bytes(b[2..]);
		string(b);
	)");
	close(fd[0]);
	close(fd[1]);
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(result.to_stdstring(), "abbc");
	EXPECT_EQ(cx.get_variable("sent").to_i64(&cx), 2);
	EXPECT_EQ(cx.get_variable("received").to_i64(&cx), 2);
}
#endif

TEST(Calc, BytesIOContract)
{
	Context cx;
	int calls = 0;
	cx.write_bytes = [&](const uint8_t *, size_t) { ++calls; return 1; };
	auto count = calc(&cx, "write_bytes(bytes(0))+write_bytes(bytes(4));");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(count.to_i64(&cx), 1);
	EXPECT_EQ(calls, 1);
	for (auto code : {"read_bytes(bytes(1))", "write_bytes(bytes(1))", "read_bytes(1)", "write_bytes()"}) {
		Context missing;
		calc(&missing, code);
		EXPECT_TRUE(missing.has_error()) << code;
	}
	for (int n : {-1, 2}) {
		Context bad;
		bad.read_bytes = [n](uint8_t *, size_t) { return n; };
		calc(&bad, "read_bytes(bytes(1))");
		EXPECT_EQ(bad.what_error(), "Byte read failed");
	}
	Context failed;
	failed.write_bytes = [](const uint8_t *, size_t) -> int64_t { throw std::runtime_error("I/O"); };
	calc(&failed, "write_bytes(bytes(1))");
	EXPECT_EQ(failed.what_error(), "Byte write failed");
}

TEST(Calc, PrefixAndPostfix)
{
	struct Case { const char *expr; int result, stored; };
	for (auto test : {Case{"++i", 11, 11}, Case{"i++", 10, 11},
					  Case{"--i", 9, 9}, Case{"i--", 10, 9},
					  Case{"++(i)", 11, 11}, Case{"((i)) --", 10, 9}}) {
		SCOPED_TRACE(test.expr);
		for (double fraction : {0.0, 0.5}) {
			Context cx;
			std::string code = fraction ? "auto i=10.5;" : "auto i=10;";
			auto result = calc(&cx, code + "auto x=" + test.expr + "; x;");
			ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
			auto stored = cx.get_variable("i");
			EXPECT_TRUE(fraction ? result.is_f64() : result.is_i64());
			EXPECT_TRUE(fraction ? stored.is_f64() : stored.is_i64());
			EXPECT_EQ(result.to_f64(&cx), test.result + fraction);
			EXPECT_EQ(stored.to_f64(&cx), test.stored + fraction);
		}
	}
}

TEST(Calc, UpdateOrder)
{
	struct Case { const char *expr; int result, stored; };
	const Case cases[] = {
		{"i++ + i++", 3, 3}, {"++i + ++i", 5, 3}, {"i++ + ++i", 4, 3},
		{"++i + i++", 4, 3}, {"i + i++", 2, 2}, {"i++ + i", 3, 2},
		{"i = i++", 1, 1}, {"i = ++i", 2, 2}, {"i += i++", 2, 2},
		{"i+++2", 3, 2}, {"i---2", -1, 0}, {"i /* old */ ++", 1, 2}, {"-i++", -1, 2}, {"-++i", -2, 2},
		{"i++ * 3 + i", 5, 2}, {"i + (i = 7)", 8, 7}, {"i - -i", 2, 1},
		{"i-- - --i", 2, -1}, {"i * ++i", 2, 2}, {"i++ + ++i * i", 10, 3},
	};
	for (auto test : cases) {
		SCOPED_TRACE(test.expr);
		Context cx;
		auto result = calc(&cx, std::string("i64 i=1; ") + test.expr);
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		EXPECT_EQ(result.to_i64(&cx), test.result);
		EXPECT_EQ(cx.get_variable("i").to_i64(&cx), test.stored);
	}
}

TEST(Calc, UpdateSideEffects)
{
	EXPECT_EQ(calc_i64(R"(
		func i64 pair(i64 a, i64 b) { return a*10+b; }
		i64 i=1; pair(i++, ++i);
	)"), 13);
	EXPECT_EQ(calc_i64(R"(
		i64 i=0;
		false && i++; true || --i;
		auto x = true ? i++ : --i;
		auto y = false ? ++i : i--;
		i*100+x*10+y;
	)"), 1);
	EXPECT_EQ(calc_i64(R"(i64 i=1; auto b="abc"[i++]; b+i;)"), 100);
	EXPECT_EQ(calc_string(R"(i64 i=0; "abcd"[i++..++i])"), "ab");
	EXPECT_EQ(calc_i64("i64 i=1; func i64 bump() { return ++i; } i + bump();"), 3);
	EXPECT_EQ(calc_i64("i64 i=1; if (true) { i64 i=2; ++i; } i;"), 1);
}

TEST(Calc, UpdateInLoops)
{
	EXPECT_EQ(calc_i64(R"(
		i64 i=0, sum=0;
		for (i=0; i<8; i++) {
			if (i==1) continue;
			if (i==4) break;
			sum+=i;
		}
		sum*10+i;
	)"), 54);
	EXPECT_EQ(calc_i64("i64 i=3,n=0; while (i-- > 0) ++n; n*10+i;"), 29);
	EXPECT_EQ(calc_i64("i64 i=3,n=0; do { n++; continue; } while (--i); n*10+i;"), 30);
}

TEST(Calc, UpdateErrors)
{
	for (auto code : {"123++", "++123", "--(2)", "3--(2)", "(i+1)++", "sqrt(4)--",
					  R"("abc"++)", R"("abc"[0]++)", "++true", "++i=1", "i--=2",
					  "++++i", "i++++", "++i++", "(++i)++", "--", "++missing",
					  "bool b=false; b++;", R"(string s="1"; --s;)", R"(strview s="2"; s--;)"}) {
		Context cx;
		cx.set_variable("i", int64_t{1});
		calc(&cx, code);
		EXPECT_TRUE(cx.has_error()) << code;
	}
	Context cx;
	calc(&cx, "i64 i=1; auto x=i++ / 0; i=9;");
	EXPECT_EQ(cx.what_error(), "Division by zero");
	EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 2);
	EXPECT_FALSE(cx.find_variable("x"));
}

TEST(Calc, UpdateBoundaries)
{
	for (std::string op : {"++", "--"}) {
		int64_t limit = op == "++" ? INT64_MAX : INT64_MIN;
		for (bool prefix : {false, true}) {
			Context cx;
			cx.set_variable("i", limit);
			calc(&cx, "\n  " + (prefix ? op + "i" : "i" + op) + "; i=0;");
			EXPECT_EQ(cx.diagnostic(), prefix ? "2:3: Integer overflow" : "2:4: Integer overflow");
			EXPECT_EQ(cx.get_variable("i").to_i64(&cx), limit);
		}
	}
	EXPECT_EQ(calc_i64("i64 i=9223372036854775806; ++i;"), INT64_MAX);
	EXPECT_EQ(calc_i64("i64 i=-9223372036854775807; --i;"), INT64_MIN);
	for (double value : {NAN, INFINITY, -INFINITY}) {
		Context cx;
		cx.set_variable("x", value);
		auto result = calc(&cx, "x++; --x;");
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		ASSERT_TRUE(result.is_f64());
		if (std::isnan(value)) {
			EXPECT_TRUE(std::isnan(result.to_f64(&cx)));
		} else {
			EXPECT_EQ(result.to_f64(&cx), value);
		}
	}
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
	EXPECT_EQ(calc_f64("- -(2)"), 2);
	EXPECT_EQ(calc_f64("-(2 - 5)"), 3);
	EXPECT_EQ(calc_f64("-(2 + 3) * 4"), -20);
	EXPECT_EQ(calc_f64("3- -(2)"), 5);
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
		for (auto code : {"slice(bad, println(1), 2)", "bad[println(1)]", "len(bad)",
						  "println(bad)", "printf(bad)",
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
		{"42,0,2", "2:9: slice() argument 1: expected string, strview or bytes, got i64"},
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

TEST(Calc, ForWithDeclaration)
{
	{
		Context cx;
		cx.set_variable("z", (double)0);
		calc(&cx, R"--(
for (i64 i = 0; i < 100; i++) {
	z = z + i + 1;
}
)--");
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		EXPECT_FALSE(cx.find_variable("i"));
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 5050);
	}
	{
		Context cx;
		cx.set_variable("z", (double)0);
		calc(&cx, R"--(
for (i64 i = 0; i < 200; ++i) {
	if (i == 100) {
		break;
	}
	z = z + i + 1;
}
)--");
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		EXPECT_FALSE(cx.find_variable("i"));
		double z = cx.get_variable("z").to_f64(&cx);
		EXPECT_EQ(z, 5050);
	}
}

TEST(Calc, ForDeclarationScope)
{
	Context cx;
	calc(&cx, R"(
		i64 i = 99, sum = 0;
		for (i64 i = 0, end = i + 4; i < end; ++i) {
			if (i == 2) continue;
			sum += i;
		}
		for (auto i = 5; i < 6; ++i) sum += i;
		for (i64 i = 1; false; ++i) sum = -1;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.get_variable("sum").to_i64(&cx), 9);
	EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 99);
	EXPECT_FALSE(cx.find_variable("end"));
	EXPECT_TRUE(cx.local_scopes.empty());
}

TEST(Calc, ForDeclarationCleanup)
{
	for (auto source : {
		"for (i64 i = 0, j = 1/0; false; ++i) {}",
		"for (i64 i = 0; 1/0; ++i) {}",
		"for (i64 i = 0; true; i = 1/0) continue;",
		"for (i64 i = 0; true; ++i) { 1/0; }",
		"for (auto i; false; ++i) {}",
		"for (i64 i = 0; false; ++i) {} break;"
	}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_FALSE(cx.find_variable("i")) << source;
		EXPECT_TRUE(cx.local_scopes.empty()) << source;
		EXPECT_EQ(cx.breakable, 0);
	}
	Context cx;
	calc(&cx, "for (i64 i = 7; true; ++i) { return i; }");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.exit_code, 7);
	EXPECT_FALSE(cx.find_variable("i"));
	EXPECT_TRUE(cx.local_scopes.empty());
	EXPECT_EQ(cx.breakable, 0);
	EXPECT_EQ(calc_i64("func i64 f() { for (i64 i = 3; true; ++i) return i; } f() + 1;"), 4);
}

TEST(Calc, ForConstructorInitializer)
{
	Context cx;
	calc(&cx, R"(
		i64 n = 0;
		for (bytes(++n); false; ++n) {}
		for (string /* constructor */ (bytes("x")); false; ++n) {}
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.get_variable("n").to_i64(&cx), 1);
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
			ASSERT_TRUE(result.is_bool());
			EXPECT_EQ(std::get<bool>(result.value), expected != 0);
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
		check(R"("xa"[1..])", R"("b")", test.less);
		check(R"("a")", R"("xa"[1..])", test.equal);
		check(R"("xb"[1..])", R"("xa"[1..])", test.greater);
		check("NaN", "1", std::string_view(test.op) == "!=");
		check("1", "NaN", std::string_view(test.op) == "!=");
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
	ASSERT_TRUE(number.is_i64());
	EXPECT_EQ(number.to_i64(&cx), -2);
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 2);
	EXPECT_TRUE(cx.get_variable("y").is_f64());
	EXPECT_EQ(cx.find_variable("x")->type, VariableType::I64);
	EXPECT_EQ(cx.find_variable("y")->type, VariableType::F64);

	auto text = calc(&cx, R"(auto a = "old", b = a; a = "new"; b)");
	ASSERT_FALSE(cx.has_error()) << cx.what_error();
	ASSERT_TRUE(text.is_string());
	EXPECT_EQ(text.to_stdstring(), "old");
	EXPECT_EQ(cx.get_variable("a").to_stdstring(), "new");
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
	calc(&cx, R"(
		auto x = 42, y = 2.5, flag = x > y, text = "abc", view = text[1..];
		x = y; y = x; flag = text; text = flag; view = text;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.find_variable("x")->type, VariableType::I64);
	EXPECT_EQ(cx.find_variable("y")->type, VariableType::F64);
	EXPECT_EQ(cx.find_variable("flag")->type, VariableType::Bool);
	EXPECT_EQ(cx.find_variable("text")->type, VariableType::String);
	EXPECT_EQ(cx.find_variable("view")->type, VariableType::StringView);
	EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 2);
	EXPECT_DOUBLE_EQ(cx.get_variable("y").to_f64(&cx), 2.0);
	EXPECT_TRUE(cx.get_variable("flag").is_bool());
	EXPECT_TRUE(cx.get_variable("text").is_string());
	EXPECT_TRUE(cx.get_variable("view").is_strview());
	EXPECT_EQ(cx.get_variable("view").to_stdstring(), "true");
}

TEST(Calc, AutoRequiresInitializer)
{
	for (auto source : {"auto x;", "auto x, y=1;", "auto x=1, y;", "if(false) { auto x; }",
						"func void f() { auto x; }"}) {
		Context cx;
		calc(&cx, std::string("i64 before=1; ") + source);
		EXPECT_NE(cx.what_error().find("Expected initializer"), std::string::npos) << source;
		EXPECT_TRUE(cx.variables.empty());
	}
	for (auto source : {"auto x=missing;", "auto x=1/0;", "func void f() {} auto x=f();"}) {
		Context cx;
		calc(&cx, source);
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_FALSE(cx.find_variable("x"));
	}
	Context cx;
	cx.set_auto_variable("none", Variant{});
	EXPECT_TRUE(cx.has_error());
	EXPECT_FALSE(cx.find_variable("none"));
}

TEST(Calc, AutoInferredPerExecution)
{
	Context cx;
	auto result = calc(&cx, R"(
		func string run(bool numeric) {
			auto x = numeric ? 1 : "abc";
			x = 2.75;
			return x;
		}
		run(true) + "/" + run(false);
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(result.to_stdstring(), "2/2.750000");
}

TEST(Calc, AutoAssignmentResults)
{
	Context cx;
	calc(&cx, R"(
		auto i = 10, b = false;
		auto product = (i *= 1.9);
		auto truncated = (i = -1.9);
		auto chain = (b = i = 0.5);
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_TRUE(cx.get_variable("product").is_i64());
	EXPECT_EQ(cx.get_variable("product").to_i64(&cx), 19);
	EXPECT_EQ(cx.get_variable("truncated").to_i64(&cx), -1);
	EXPECT_TRUE(cx.get_variable("chain").is_bool());
	EXPECT_EQ(cx.get_variable("chain").to_stdstring(), "false");
	EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 0);
}

TEST(Calc, AutoConversionFailures)
{
	for (auto source : {R"(auto x=7; x="abc";)", "auto x=7; x=NaN;", "auto x=7; x=Infinity;",
						"auto x=7; x=0x7fffffffffffffff+1;", "auto x=7; x=1e30;",
						R"(auto x=7; x="9x"[..];)"}) {
		Context cx;
		calc(&cx, std::string(source) + " x=0;");
		ASSERT_TRUE(cx.has_error()) << source;
		EXPECT_TRUE(cx.get_variable("x").is_i64());
		EXPECT_EQ(cx.get_variable("x").to_i64(&cx), 7);
	}
	Context cx;
	calc(&cx, R"(auto x="abc"[1..], n=0; x=(n+=1); n=99;)");
	ASSERT_TRUE(cx.has_error());
	EXPECT_EQ(cx.get_variable("n").to_i64(&cx), 1);
	EXPECT_TRUE(cx.get_variable("x").is_strview());
	EXPECT_EQ(cx.get_variable("x").to_stdstring(), "bc");
}

TEST(Calc, AutoTruthConversions)
{
	for (auto [expr, expected] : std::vector<std::pair<std::string, bool>>{
		{"0", false}, {"0.0", false}, {"-0.0", false}, {R"("")", false}, {R"("abc"[0..0])", false},
		{"1", true}, {"-1.9", true}, {"NaN", true}, {"Infinity", true}, {"-Infinity", true},
		{R"("false")", true}, {R"("0"[..])", true}, {R"("\u0000")", true}}) {
		SCOPED_TRACE(expr);
		Context cx;
		calc(&cx, "auto b=false, x=" + expr + "; b=x; auto i=0, f=0.0; i=b; f=b;");
		ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
		ASSERT_TRUE(cx.get_variable("b").is_bool());
		EXPECT_EQ(std::get<bool>(cx.get_variable("b").value), expected);
		EXPECT_EQ(cx.get_variable("i").to_i64(&cx), expected ? 1 : 0);
		EXPECT_EQ(cx.get_variable("f").to_f64(&cx), expected ? 1.0 : 0.0);
	}
}

TEST(Calc, AutoTextAndNumericConversions)
{
	Context cx;
	calc(&cx, R"(
		auto i=0, f=0.0, text="42", view="x2.5y"[1..4];
		i=text; f=view; text=view;
		auto rounded=0.0; rounded=9007199254740993;
		auto comparison = (i == 42);
		auto printed = ""; printed = comparison;
		comparison = 0;
	)");
	ASSERT_FALSE(cx.has_error()) << cx.diagnostic();
	EXPECT_EQ(cx.get_variable("i").to_i64(&cx), 42);
	EXPECT_EQ(cx.get_variable("f").to_f64(&cx), 2.5);
	EXPECT_TRUE(cx.get_variable("text").is_string());
	EXPECT_EQ(cx.get_variable("text").to_stdstring(), "2.5");
	EXPECT_EQ(cx.get_variable("rounded").to_f64(&cx), 9007199254740992.0);
	EXPECT_EQ(cx.get_variable("printed").to_stdstring(), "true");
	ASSERT_TRUE(cx.get_variable("comparison").is_bool());
	EXPECT_FALSE(std::get<bool>(cx.get_variable("comparison").value));
}

TEST(Calc, AutoViewRejectsNonText)
{
	for (std::string source : {"false", "1", "1.5"}) {
		Context cx;
		calc(&cx, "auto v=\"abc\"[..], x=" + source + "; v=x;");
		EXPECT_TRUE(cx.has_error()) << source;
		EXPECT_TRUE(cx.get_variable("v").is_strview());
		EXPECT_EQ(cx.get_variable("v").to_stdstring(), "abc");
	}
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
	for (auto name : {"if", "else", "for", "while", "do", "break", "continue", "return", "func",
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
	for (auto source : {"func void if() {}", "func void sqrt() {}", "func void slice() {}", "func void len() {}", "func void old() {}",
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

TEST(Calc, ScriptReturn)
{
	EXPECT_EQ(calc_i64("return; 1 / 0;"), 0);
	EXPECT_EQ(calc_i64("return 6 * 7; 99;"), 42);
	EXPECT_EQ(calc_i64("if (0) return; 9;"), 9);
	EXPECT_EQ(calc_i64("while (true) { if (true) return; break; } 8;"), 0);
	EXPECT_EQ(calc_i64("func i64 f() { return 5; } i64 i; for (i = 0; i < 2; i++) { return f() + 2; }"), 7);
	EXPECT_EQ(calc_i64("return 1.5;"), std::nullopt);
	EXPECT_EQ(calc_i64("return 1 / 0;"), std::nullopt);
}

TEST(Calc, InvalidReturn)
{
	for (auto source : {"return", "return 1", "func void f() { return 1; }",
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

int testmain(int argc, char **argv)
{
	::testing::InitGoogleTest(&argc, argv);
	return RUN_ALL_TESTS();
}
