#ifndef GLOBAL_H
#define GLOBAL_H

#include <string>

namespace thee {

struct Options {
	enum RunMode {
		Normal,
		Help,
		Test,
	};
	RunMode run_mode = Normal;

	std::string script_path;
};

}


struct Global {
	thee::Options options;
};

extern Global *global;

#endif // GLOBAL_H
