// fuzz-controller: the Passenger Core::Controller end to end, set up exactly like upstream's
// test/cxx/Core/ControllerTest.cpp fixture (a real Controller + ServerKit::Context on a
// BackgroundEventLoop with libev/libuv, a real ApplicationPool2::Pool, and
// asyncGetFromApplicationPool overridden to hand out a mock TestSession).
//
// Input layout:
//   byte 0        mode: bit0 = app speaks "http_session" (else "session"/SCGI-like protocol);
//                       bits1-2 = what the app pool returns: 0 a session, 1 RequestQueueFullException,
//                       2 a generic exception (error-page renderer), 3 a session.
//   bytes 1..     the client's bytes, written to the Controller's listening unix socket, followed
//                 by a half-close (EOF from the client).
//   APP_MARKER    optional; whatever follows it is the app's response, written to the app side of
//                 each TestSession, followed by a half-close. Without it the app sends nothing and
//                 just closes (the 502 "incomplete response" path, which calls getFormattedMessage).
//
// Per input: connect, pump client bytes / app bytes, drain both sides until the Controller closes
// the client connection, wait until the Controller dropped every session ref, then delete them.
// State kept across inputs on purpose: the Controller, Pool and event loop (read-only config;
// turbocaching is OFF so no response is cached across inputs; every connection and session is
// torn down before the next input). Controller counters (totalBytesConsumed, ...) only feed stats.
#include <oxt/initialize.hpp>
#include <oxt/backtrace.hpp>
#include <Constants.h>
#include <BackgroundEventLoop.h>
#include <ResourceLocator.h>
#include <IOTools/IOUtils.h>
#include <Core/ApplicationPool/TestSession.h>
#include <Core/ApplicationPool/Pool.h>
#include <Core/SpawningKit/Factory.h>
#include <Core/Controller.h>
#include <LoggingKit/LoggingKit.h>
#include <LoggingKit/Context.h>
#include <ev.h>

#include <atomic>
#include <mutex>
#include <vector>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <poll.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>

#ifndef PSG_ROOT
#define PSG_ROOT "/mayhem"
#endif

using namespace std;
using namespace Passenger;
using namespace Passenger::Core;
using namespace Passenger::ApplicationPool2;

static const char APP_MARKER[] = "\n--app-response--\n";

namespace {

// A TestSession that counts the refs the Controller holds, so we know when it is safe to delete.
class FuzzSession: public TestSession {
public:
	mutable std::atomic<int> refs{1};
	bool served = false;
	void ref() const override { refs++; TestSession::ref(); }
	void unref() const override { refs--; TestSession::unref(); }
};

std::mutex sessionsLock;
std::vector<FuzzSession *> sessions;
unsigned char curMode = 0;
string curProtocol = "session";

class FuzzController: public Core::Controller {
protected:
	void asyncGetFromApplicationPool(Request *req, ApplicationPool2::GetCallback callback) override {
		switch ((curMode >> 1) & 3) {
		case 1:
			callback(AbstractSessionPtr(), boost::make_shared<RequestQueueFullException>(100));
			return;
		case 2:
			callback(AbstractSessionPtr(), boost::make_shared<RuntimeException>("fuzz: app pool error"));
			return;
		default: {
			FuzzSession *s = new FuzzSession();
			s->setProtocol(curProtocol);
			{
				std::lock_guard<std::mutex> l(sessionsLock);
				sessions.push_back(s);
			}
			AbstractSessionPtr p;
			p.reset(s, false);  // the Controller's ref; FuzzSession starts at refcount 1 (ours)
			s->refs++;
			s->TestSession::ref();
			callback(p, ExceptionPtr());
			return;
		}
		}
	}

public:
	FuzzController(ServerKit::Context *context, const Core::ControllerSchema &schema,
		const Json::Value &initialConfig,
		const Core::ControllerSingleAppModeSchema &singleAppModeSchema,
		const Json::Value &singleAppModeConfig)
		: Core::Controller(context, schema, initialConfig, ConfigKit::DummyTranslator(),
			&singleAppModeSchema, &singleAppModeConfig, ConfigKit::DummyTranslator())
		{ }
};

BackgroundEventLoop *bg;
FuzzController *controller;
string socketPath;

void setNonBlock(int fd) {
	int fl = fcntl(fd, F_GETFL);
	fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

// Read whatever is available on fd (non-blocking). Returns false on EOF/error.
bool drain(int fd) {
	char buf[65536];
	for (;;) {
		ssize_t r = ::read(fd, buf, sizeof(buf));
		if (r > 0) continue;
		if (r == 0) return false;
		if (errno == EINTR) continue;
		return errno == EAGAIN || errno == EWOULDBLOCK;
	}
}

} // namespace

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
	signal(SIGPIPE, SIG_IGN);
	oxt::initialize();
	Json::Value logConfig;
	logConfig["level"] = "crit";
	LoggingKit::initialize(logConfig);

	const char *tmp = getenv("TMPDIR");
	string tmpl = string(tmp && *tmp ? tmp : "/tmp") + "/fuzz-controller.XXXXXX";
	vector<char> dir(tmpl.begin(), tmpl.end());
	dir.push_back('\0');
	if (mkdtemp(dir.data()) == NULL) abort();
	socketPath = string(dir.data()) + "/server.sock";

	static ResourceLocator resourceLocator(PSG_ROOT);
	static WrapperRegistry::Registry wrapperRegistry;
	wrapperRegistry.finalize();

	bg = new BackgroundEventLoop(false, true);
	static ServerKit::Schema skSchema;
	static ServerKit::Context context(skSchema);
	context.libev = bg->safe;
	context.libuv = bg->libuv_loop;
	context.initialize();

	static SpawningKit::Context::Schema skContextSchema;
	static SpawningKit::Context skContext(skContextSchema);
	skContext.resourceLocator = &resourceLocator;
	skContext.wrapperRegistry = &wrapperRegistry;
	skContext.integrationMode = "standalone";
	skContext.finalize();

	static SpawningKit::FactoryPtr factory = boost::make_shared<SpawningKit::Factory>(&skContext);
	static ApplicationPool2::Context apContext(false);
	apContext.spawningKitFactory = factory;
	apContext.finalize();
	static PoolPtr appPool = boost::make_shared<Pool>(&apContext);
	appPool->initialize();

	Json::Value config, singleAppModeConfig;
	config["thread_number"] = 1;
	config["multi_app"] = false;
	config["default_server_name"] = "localhost";
	config["default_server_port"] = 80;
	config["user_switching"] = false;
	config["turbocaching"] = false;
	singleAppModeConfig["app_root"] = PSG_ROOT "/test/stub/rack";
	singleAppModeConfig["app_type"] = "rack";
	singleAppModeConfig["startup_file"] = "none";

	static Core::ControllerSchema schema;
	static Core::ControllerSingleAppModeSchema singleAppModeSchema(&wrapperRegistry);
	controller = new FuzzController(&context, schema, config, singleAppModeSchema, singleAppModeConfig);
	controller->resourceLocator = &resourceLocator;
	controller->wrapperRegistry = &wrapperRegistry;
	controller->appPool = appPool;
	controller->initialize();
	controller->listen(createUnixServer(socketPath, 0, true, __FILE__, __LINE__));
	bg->start("fuzz-controller loop");
	return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	if (size < 1) return -1;
	unsigned char mode = data[0];
	const char *body = (const char *) data + 1;
	size_t bodyLen = size - 1;
	const char *app = NULL;
	size_t appLen = 0;
	const void *m = memmem(body, bodyLen, APP_MARKER, sizeof(APP_MARKER) - 1);
	size_t clientLen = bodyLen;
	if (m != NULL) {
		clientLen = (const char *) m - body;
		app = (const char *) m + sizeof(APP_MARKER) - 1;
		appLen = bodyLen - clientLen - (sizeof(APP_MARKER) - 1);
	}

	// Mode is only read/written while no request is in flight (the previous input fully finished).
	bg->safe->runSync([&] {
		curMode = mode;
		curProtocol = (mode & 1) ? "http_session" : "session";
	});

	int client = connectToUnixServer(socketPath, __FILE__, __LINE__);
	setNonBlock(client);
	size_t written = 0;
	bool clientShut = false;

	struct AppSide { FuzzSession *s; int fd; size_t written; bool shut; bool eof; };
	vector<AppSide> apps;

	for (;;) {
		// Pick up sessions the Controller connected to.
		{
			std::lock_guard<std::mutex> l(sessionsLock);
			for (FuzzSession *s: sessions) {
				if (!s->served && s->peerFd() != -1) {
					s->served = true;
					setNonBlock(s->peerFd());
					apps.push_back(AppSide{s, s->peerFd(), 0, false, false});
				}
			}
		}

		vector<struct pollfd> pfds;
		struct pollfd cp = { client, POLLIN, 0 };
		if (!clientShut) cp.events |= POLLOUT;
		pfds.push_back(cp);
		for (AppSide &a: apps) {
			struct pollfd ap = { a.fd, 0, 0 };
			if (!a.eof) ap.events |= POLLIN;
			if (!a.shut) ap.events |= POLLOUT;
			pfds.push_back(ap);
		}
		// Short poll so that newly created sessions are noticed; this is not a timeout on the input.
		::poll(pfds.data(), pfds.size(), 5);

		if (!clientShut && (pfds[0].revents & (POLLOUT | POLLERR | POLLHUP))) {
			ssize_t w = written < clientLen ? ::write(client, body + written, clientLen - written) : 0;
			if (w > 0) written += w;
			if (written >= clientLen || (w < 0 && errno != EAGAIN && errno != EINTR)) {
				::shutdown(client, SHUT_WR);
				clientShut = true;
			}
		}
		for (size_t i = 0; i < apps.size(); i++) {
			AppSide &a = apps[i];
			short re = pfds[i + 1].revents;
			if (!a.eof && (re & (POLLIN | POLLHUP | POLLERR))) {
				a.eof = !drain(a.fd);
			}
			if (!a.shut && (re & (POLLOUT | POLLERR | POLLHUP))) {
				ssize_t w = a.written < appLen ? ::write(a.fd, app + a.written, appLen - a.written) : 0;
				if (w > 0) a.written += w;
				if (a.written >= appLen || (w < 0 && errno != EAGAIN && errno != EINTR)) {
					::shutdown(a.fd, SHUT_WR);
					a.shut = true;
				}
			}
		}
		if (pfds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
			if (!drain(client)) break;  // the Controller closed the client connection
		}
	}
	::close(client);

	// Wait until the Controller let go of every session, then free them.
	for (;;) {
		bg->safe->runSync([] {});
		std::lock_guard<std::mutex> l(sessionsLock);
		bool busy = false;
		for (FuzzSession *s: sessions) {
			if (s->refs.load() > 1) busy = true;
		}
		if (!busy) break;
		usleep(1000);
	}
	std::lock_guard<std::mutex> l(sessionsLock);
	for (FuzzSession *s: sessions) delete s;
	sessions.clear();
	return 0;
}
