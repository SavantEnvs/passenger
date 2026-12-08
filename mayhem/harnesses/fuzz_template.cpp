// Error-page template engine (StrIntTools/Template.h): {{var}} substitution plus the
// {{var | option=value}} option syntax. Input: lines "key=value" until a blank line,
// then the template text.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <StrIntTools/Template.h>

using namespace Passenger;
using namespace std;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	string input((const char *) data, size);
	string::size_type sep = input.find("\n\n");
	string vars, content;
	if (sep == string::npos) {
		content = input;
	} else {
		vars = input.substr(0, sep);
		content = input.substr(sep + 2);
	}
	vector<string> keys, values;
	string::size_type pos = 0;
	while (pos < vars.size() && keys.size() < 16) {
		string::size_type nl = vars.find('\n', pos);
		string line = vars.substr(pos, nl == string::npos ? string::npos : nl - pos);
		string::size_type eq = line.find('=');
		if (eq != string::npos) {
			keys.push_back(line.substr(0, eq));
			values.push_back(line.substr(eq + 1));
		}
		if (nl == string::npos) {
			break;
		}
		pos = nl + 1;
	}
	StringMap<StaticString> map;
	for (size_t i = 0; i < keys.size(); i++) {
		map.set(keys[i], values[i]);
	}
	try {
		string out = Template::apply(content, map);
		(void) out;
	} catch (const std::exception &) {
	}
	return 0;
}
