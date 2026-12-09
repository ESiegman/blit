module;
#include <string>
export module text;
import math;
export std::string shout(int n) { return std::to_string(twice(n)) + "!"; }
