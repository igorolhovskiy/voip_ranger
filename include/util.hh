#include <algorithm>
#include <string>
#include <cctype>
#include <stdexcept>
#include <climits>

using namespace std;

namespace vr {

	void tolower(string s) {
		std::transform(s.begin(), s.end(), s.begin(), ::tolower);
	}

	// Safe string-to-integer conversion with input validation
	int safe_atoi(const char* str, int default_value = 0);

	// Safe string-to-float conversion with input validation
	float safe_atof(const char* str, float default_value = 0.0f);

}
