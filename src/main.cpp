
#include <cstdio>
#include <string_view>
#include "Global.h"
#include "theelang.h"

Global *global;

int testmain(int argc, char **argv);

int execmain()
{
	
	if (global->options.script_path.empty()) {
		fprintf(stderr, "No script path specified\n");
		return 1;
	}
	FILE *file = fopen(global->options.script_path.c_str(), "r");
	if (!file) {
		fprintf(stderr, "Failed to open script file: %s\n", global->options.script_path.c_str());
		return 1;
	}
	fseek(file, 0, SEEK_END);
	long length = ftell(file);
	fseek(file, 0, SEEK_SET);
	std::string source(length, '\0');
	size_t read_length = fread(source.data(), 1, length, file);
	fclose(file);
	if (read_length != static_cast<size_t>(length)) {
		fprintf(stderr, "Failed to read script file: %s\n", global->options.script_path.c_str());
		return 1;
	}

	theelang::Context cx;
	theelang::Variant result = theelang::calc(&cx, source);
	if (cx.has_error()) {
		fprintf(stderr, "Error: %s\n", cx.what_error().c_str());
		return 1;
	}
	int64_t ret = result.to_i64(&cx);
	if (cx.has_error()) {
		fprintf(stderr, "Error: %s\n", cx.what_error().c_str());
		return 1;
	}
	return int(ret);
}

int main(int argc, char **argv)
{
	Global g;
	global = &g;
	
	
	
	int argi = 1;
	while (argi < argc) {
		std::string_view arg = argv[argi++];
		if (arg[0] == '-') {
			if (arg == "--help" || arg == "-h") {
				global->options.run_mode = thee::Options::Help;
			} else if (arg == "--test") {
				global->options.run_mode = thee::Options::Test;
			} else {
				fprintf(stderr, "Unknown option: %s\n", arg.data());
				return 1;
			}
		} else {
			if (!global->options.script_path.empty()) {
				fprintf(stderr, "Multiple script paths specified: %s and %s\n", global->options.script_path.c_str(), arg.data());
				return 1;
			}
			global->options.script_path = arg;
		}
	}

	if (global->options.run_mode == thee::Options::Help) {
		printf("Usage: %s [--help] [--test]\n", argv[0]);
		return 0;
	}
	if (global->options.run_mode == thee::Options::Test) {
		return testmain(argc, argv);
	}

	return execmain();
}
