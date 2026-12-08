// Config updates as the admin API servers receive them (PUT /config.json): the vendored
// jsoncpp Reader parses the body, then ConfigKit::Store::previewUpdate()/update() validate and
// type-cast it against real component schemas (ServerKit::Schema, LoggingKit::Schema), and
// inspect() renders the result. Stores are built per input, so nothing carries over.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <oxt/initialize.hpp>
#include <jsoncpp/json.h>
#include <ConfigKit/ConfigKit.h>
#include <ServerKit/Config.h>
#include <LoggingKit/Config.h>

using namespace Passenger;
using namespace std;

static ServerKit::Schema *serverKitSchema;
static LoggingKit::Schema *loggingKitSchema;

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
	oxt::initialize();
	serverKitSchema = new ServerKit::Schema();
	loggingKitSchema = new LoggingKit::Schema();
	return 0;
}

static void applyTo(const ConfigKit::Schema &schema, const Json::Value &doc) {
	ConfigKit::Store store(schema);
	vector<ConfigKit::Error> errors;
	Json::Value preview = store.previewUpdate(doc, errors);
	(void) preview.toStyledString();
	errors.clear();
	if (store.update(doc, errors)) {
		(void) store.inspect().toStyledString();
	} else {
		(void) ConfigKit::toString(errors);
	}
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	Json::Reader reader;
	Json::Value doc;
	const char *begin = (const char *) data;
	if (!reader.parse(begin, begin + size, doc, false)) {
		return 0;
	}
	try {
		applyTo(*serverKitSchema, doc);
		applyTo(*loggingKitSchema, doc);
	} catch (const std::exception &) {
	}
	return 0;
}
