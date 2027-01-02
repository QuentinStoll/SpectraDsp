#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include <array>

#include "FactoryContent.h"
#include "MarketplaceClient.h"
#include "TestRunner.h"

namespace profiler_tests {
namespace {

class FakeTransport : public Marketplace::HttpTransport {
   public:
    juce::String method;
    juce::String url;
    juce::String jsonBody;
    juce::String bearerToken;
    int statusCode = 200;
    juce::String responseBody;

    struct ScriptedResponse {
        int statusCode = 200;
        juce::String body;
    };
    struct Call {
        juce::String method;
        juce::String url;
        juce::String jsonBody;
        juce::String bearerToken;
    };
    std::vector<ScriptedResponse> responses;
    std::vector<Call> calls;

    Marketplace::HttpResponse send(const juce::String& requestMethod,
                                   const juce::String& requestUrl,
                                   const juce::String& requestJson,
                                   const juce::String& requestToken) override {
        method = requestMethod;
        url = requestUrl;
        jsonBody = requestJson;
        bearerToken = requestToken;
        calls.push_back({requestMethod, requestUrl, requestJson, requestToken});

        Marketplace::HttpResponse response;
        if (!responses.empty()) {
            response.statusCode = responses.front().statusCode;
            response.body.append(responses.front().body.toRawUTF8(), responses.front().body.getNumBytesAsUTF8());
            responses.erase(responses.begin());
            return response;
        }

        response.statusCode = statusCode;
        response.body.append(responseBody.toRawUTF8(), responseBody.getNumBytesAsUTF8());
        return response;
    }
};

class MarketplaceClientTests : public juce::UnitTest {
   public:
    MarketplaceClientTests()
        : juce::UnitTest("MarketplaceClient", "Profiler") {}

    void runTest() override {
        runCase("marketplace rejects malformed responses", [this] { testMalformedResponses(); });
        runCase("marketplace login", [this] { testLogin(); });
        runCase("marketplace mfa", [this] { testMfa(); });
        runCase("marketplace library", [this] { testLibrary(); });
        runCase("marketplace session recovery", [this] { testSessionRecovery(); });
        runCase("marketplace invalid responses", [this] { testInvalidResponses(); });
        runCase("marketplace session file", [this] { testSessionFile(); });
        runCase("marketplace ir capture", [this] { testIrCapture(); });
        runCase("marketplace amp training", [this] { testAmpTraining(); });
        runCase("marketplace training credits", [this] { testTrainingCredits(); });
        runCase("marketplace factory content", [this] { testFactory(); });
        runCase("marketplace shared presets", [this] { testSharedPresets(); });
        runCase("marketplace factory download", [this] { testFactoryDownload(); });
    }

    void testFactoryDownload() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://example.test");
        Marketplace::LibraryItem amp;
        amp.id = "amp-1";
        amp.kind = "amp";
        amp.fileUrl = "https://cdn.test/amp";
        amp.irFileUrl = "https://cdn.test/cab";
        amp.hasSeparateIr = true;
        Marketplace::LibraryItem ir;
        ir.id = "ir-1";
        ir.kind = "ir";
        ir.irFileUrl = "https://cdn.test/ir";
        Marketplace::LibraryItem empty;
        empty.id = "nothing";
        // 132 octets : une clé emballée pour le moteur.
        const auto wrapped = juce::String::repeatedString("A", 176);
        transport->responses = {{200, "cipher"},
                                {200, "{\"key\":\"" + wrapped + "\"}"},
                                {200, "cab"},
                                {200, "ir-cipher"},
                                {404, "{}"}};
        const auto result = FactoryContent::downloadSounds(client, {amp, ir, empty}, "device");
        expectEquals(static_cast<int>(result.sounds.size()), 2);
        if (result.sounds.size() != 2) {
            return;
        }
        expect(result.sounds[0].kind == ProfileCatalog::Kind::Amp);
        expectEquals(static_cast<int>(result.sounds[0].key.getSize()), 132);
        expect(result.sounds[0].cab.getSize() == 3, "A separate cabinet comes with its amp.");
        expect(result.sounds[1].kind == ProfileCatalog::Kind::Ir);
        expect(result.sounds[1].key.getSize() == 0, "An IR without a key is kept.");
        expect(result.error.isNotEmpty(), "A sound with no file is reported.");
        for (const auto& call : transport->calls) {
            expect(call.bearerToken.isEmpty(), "Factory content never sends an account token.");
        }

        transport->calls.clear();
        transport->responses = {{200, "cipher"}, {404, "{\"error\":\"Not found.\"}"}};
        const auto refused = FactoryContent::downloadSounds(client, {amp}, "device");
        expect(refused.sounds.empty(), "An amp without its key is dropped.");
        expect(refused.error.isNotEmpty());

        expect(FactoryContent::kindOf(ir) == ProfileCatalog::Kind::Ir);
        Marketplace::LibraryItem pedal;
        pedal.kind = "pedal";
        expect(FactoryContent::kindOf(pedal) == ProfileCatalog::Kind::Pedal);
    }

    void testFactory() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://example.test");
        transport->responseBody =
            R"({"version":"7","presets":[{"id":"p-1","title":"Clean","document":{"format":"spectrapreset","name":"Clean"}}],)"
            R"("captures":[{"id":"amp-1","title":"Free amp","kind":"amp","fileUrl":"https://cdn.test/a","hasIntegratedIr":true}]})";
        const auto result = client.fetchFactory();
        expect(result.status == Marketplace::Status::Success);
        expectEquals(transport->url, juce::String("https://example.test/api/v1/plugin/factory"));
        expect(transport->bearerToken.isEmpty(), "Factory content needs no account.");
        expectEquals(result.version, juce::String("7"));
        expect(result.presets.size() == 1 && result.presets[0].document.contains("spectrapreset"));
        expect(result.captures.size() == 1 && result.captures[0].fileUrl == "https://cdn.test/a");

        transport->responseBody = R"({"id":"amp-1","key":"AAAA"})";
        const auto key = client.factoryKey("amp-1", "abcd");
        expect(key.status == Marketplace::Status::Success);
        expectEquals(transport->url, juce::String("https://example.test/api/v1/plugin/factory/amp-1/key"));
        expect(transport->jsonBody.contains("abcd"));
        expect(client.factoryKey("amp-1", {}).status == Marketplace::Status::BadRequest);

        transport->statusCode = 503;
        transport->responseBody = "{}";
        expect(client.fetchFactory().status != Marketplace::Status::Success);
    }

    void testSharedPresets() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://example.test");
        transport->responseBody =
            R"({"presets":[{"id":"s-1","title":"Djent","authorName":"Ana","isOfficial":false,"downloads":4,"tags":["metal"],)"
            R"("captures":[{"id":"a","kind":"amp","title":"5150"}],"packs":[{"id":"pk","title":"Lead","free":true}]}]})";
        const auto list = client.listPresets("community", "dj ent");
        expect(list.status == Marketplace::Status::Success);
        expect(transport->url.contains("scope=community") && transport->url.contains("q=dj"));
        expect(list.presets.size() == 1);
        if (list.presets.size() != 1) {
            return;
        }
        expect(list.presets[0].captureTitles.size() == 1 && list.presets[0].captureTitles[0] == "5150");
        expect(list.presets[0].packs.size() == 1 && list.presets[0].packs[0].free);
        expectEquals(list.presets[0].downloads, 4);

        transport->responseBody = R"({"format":"spectrapreset"})";
        const auto file = client.downloadPreset("s-1");
        expect(file.status == Marketplace::Status::Success);
        expectEquals(transport->url, juce::String("https://example.test/api/v1/presets/s-1/file"));

        expect(client.publishPreset({}, "Name", {}, {}, "{}").status == Marketplace::Status::Unauthorized);
        expect(client.publishPreset("token", "ab", {}, {}, "{}").status == Marketplace::Status::BadRequest);
        transport->statusCode = 201;
        transport->responseBody = R"({"id":"new-1"})";
        const auto published = client.publishPreset("token", "Djent rhythm", "Tight", juce::StringArray{"metal"},
                                                    R"({"format":"spectrapreset","name":"x"})");
        expect(published.status == Marketplace::Status::Success);
        expectEquals(published.id, juce::String("new-1"));
        expectEquals(transport->method, juce::String("POST"));
        expectEquals(transport->bearerToken, juce::String("token"));
        expect(transport->jsonBody.contains("\"document\"") && transport->jsonBody.contains("spectrapreset"));

        transport->statusCode = 400;
        transport->responseBody = R"({"error":"This preset plays a private capture."})";
        const auto refused = client.publishPreset("token", "Djent rhythm", {}, {}, "{}");
        expectEquals(refused.message, juce::String("This preset plays a private capture."));
    }

   private:
    template <typename Fn>
    void runCase(const juce::String& caseName, Fn&& fn) {
        if (requestedTestCase.isNotEmpty() && requestedTestCase != caseName) {
            return;
        }

        beginTest(caseName);
        fn();
    }

    void testMalformedResponses() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://spectradsp.com");
        transport->statusCode = 200;
        for (const auto* body : {R"({"accessToken":123})", R"({"accessToken":"token\nHeader: value"})"}) {
            transport->responseBody = body;
            expect(client.login("user", "password").status == Marketplace::Status::Unexpected);
        }
        transport->responseBody = R"({"library":[{"id":"ok"},{}]})";
        const auto library = client.fetchLibrary("token");
        expect(library.status == Marketplace::Status::Unexpected && library.items.empty());
        transport->responseBody = R"({"balance":1e30})";
        expect(client.fetchTrainingCredits("token").status == Marketplace::Status::Unexpected);
        transport->responseBody = "{}";
        expect(client.ampStatus("token", "job").status == Marketplace::Status::Unexpected);
        transport->responseBody.clear();
        expect(client.download("https://cdn.test/model", "token").status == Marketplace::Status::Unexpected);
        expect(client.downloadPreset("preset").status == Marketplace::Status::Unexpected);
    }

    void testLogin() {
        expectEquals(juce::String(Marketplace::baseUrl), juce::String("https://spectradsp.com"));
        expectEquals(juce::String(Marketplace::signupUrl), juce::String("https://spectradsp.com/login"));

        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://spectradsp.com");

        transport->statusCode = 401;
        transport->responseBody = R"({"message":"nope"})";
        auto refused = client.login("a@profiler.audio", "secret");
        expect(refused.status == Marketplace::Status::Unauthorized);
        expect(refused.message.contains("password"));
        expect(transport->method == "POST");
        expect(transport->url == "https://spectradsp.com/api/v1/plugin/login");
        expect(transport->bearerToken.isEmpty());
        expect(!refused.message.contains("secret"));

        transport->statusCode = 403;
        transport->responseBody = R"({"mfaRequired":true,"factorId":"fac_1","challengeId":"ch_1"})";
        auto challenge = client.login("a@profiler.audio", "secret");
        expect(challenge.status == Marketplace::Status::MfaRequired);
        expectEquals(challenge.challenge.factorId, juce::String("fac_1"));
        expectEquals(challenge.challenge.challengeId, juce::String("ch_1"));
        expect(challenge.session.accessToken.isEmpty());

        transport->statusCode = 200;
        transport->responseBody = R"({"mfaRequired":false,"accessToken":"access-secret","refreshToken":"refresh-secret","expiresIn":3600,"user":{"id":"user-1","email":"a@profiler.audio"}})";
        auto signedIn = client.login("a@profiler.audio", "secret");
        expect(signedIn.status == Marketplace::Status::Success);
        expectEquals(signedIn.session.accessToken, juce::String("access-secret"));
        expectEquals(signedIn.session.refreshToken, juce::String("refresh-secret"));
        expectEquals(signedIn.session.expiresIn, 3600);
        expectEquals(signedIn.session.userId, juce::String("user-1"));
        expect(!signedIn.message.contains("access-secret"));

        transport->statusCode = 400;
        auto invalid = client.login("a@profiler.audio", "secret");
        expect(invalid.status == Marketplace::Status::BadRequest);

        transport->statusCode = 503;
        transport->responseBody = R"({"error":"Auth service is down."})";
        auto unavailable = client.login("a@profiler.audio", "secret");
        expect(unavailable.status == Marketplace::Status::Unavailable);
        expectEquals(unavailable.message, juce::String("Auth service is down."));

        transport->statusCode = 0;
        auto offline = client.login("a@profiler.audio", "secret");
        expect(offline.status == Marketplace::Status::TransportError);
    }

    void testMfa() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport);

        auto missing = client.submitCode("fac_1", "ch_1", "12");
        expect(missing.status == Marketplace::Status::BadRequest);
        expect(transport->url.isEmpty());

        transport->statusCode = 200;
        transport->responseBody = R"({"mfaRequired":false,"accessToken":"access-secret","refreshToken":"refresh-secret","expiresIn":3600,"user":{"id":"user-1","email":"a@profiler.audio"}})";
        auto signedIn = client.submitCode("fac_1", "ch_1", "123456");
        expect(signedIn.status == Marketplace::Status::Success);
        expect(transport->method == "POST");
        expect(transport->url.endsWith("/api/v1/plugin/mfa"));
        expect(transport->jsonBody.contains("\"code\": \"123456\"") || transport->jsonBody.contains("\"code\":\"123456\""));
        expect(transport->bearerToken.isEmpty());
        expectEquals(signedIn.session.email, juce::String("a@profiler.audio"));

        transport->statusCode = 401;
        auto expired = client.submitCode("fac_1", "ch_1", "000000");
        expect(expired.status == Marketplace::Status::Unauthorized);
        expect(expired.session.accessToken.isEmpty());

        transport->statusCode = 400;
        auto bad = client.submitCode("fac_1", "ch_1", "123456");
        expect(bad.status == Marketplace::Status::BadRequest);
    }

    void testLibrary() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport);

        auto missingToken = client.fetchLibrary({});
        expect(missingToken.status == Marketplace::Status::Unauthorized);
        expect(transport->url.isEmpty());

        transport->statusCode = 200;
        transport->responseBody = R"({"user":{"id":"user-1","email":"a@profiler.audio"},"library":[{"entitlementId":"ent-1","acquiredAt":"2026-09-01T00:00:00Z","source":"purchase","id":"pack-1","title":"Clean","authorName":"Ada","fileUrl":"/files/clean.profilerprofile","irFileUrl":"https://cdn.example/ir.wav","coverUrl":"https://cdn.example/clean.jpg","hasIntegratedIr":false,"conditionProfile":"raw","conditionAmount":70},{"entitlementId":"ent-2","acquiredAt":"2026-09-02T00:00:00Z","source":"free","id":"pack-2","title":"Lead","authorName":"Bea","fileUrl":"https://spectradsp.com/files/lead.profilerprofile","irFileUrl":null,"hasIntegratedIr":true}]})";
        auto library = client.fetchLibrary("access-secret");
        expect(library.status == Marketplace::Status::Success);
        expect(transport->method == "GET");
        expect(transport->url == "https://spectradsp.com/api/v1/plugin/library");
        expectEquals(transport->bearerToken, juce::String("access-secret"));
        expectEquals(static_cast<int>(library.items.size()), 2);
        if (library.items.size() != 2) {
            return;
        }
        expectEquals(library.items[0].source, juce::String("purchase"));
        expectEquals(library.items[0].coverUrl, juce::String("https://cdn.example/clean.jpg"));
        expect(library.items[1].coverUrl.isEmpty());
        expectEquals(library.items[0].irFileUrl, juce::String("https://cdn.example/ir.wav"));
        expect(!library.items[0].hasIntegratedIr);
        expectEquals(library.items[0].conditionProfile, juce::String("raw"));
        expect(library.items[0].conditionAmount == 70.0f);
        expectEquals(library.items[1].conditionProfile, juce::String("off"));
        expect(library.items[1].conditionAmount == 0.0f);
        expect(library.items[1].irFileUrl.isEmpty());
        expect(library.items[1].hasIntegratedIr);
        expect(library.items[1].source == "free");
        expect(library.items[0].packId.isEmpty());
        expect(library.items[0].settings.empty());

        transport->responseBody = R"({"user":{"id":"user-1"},"library":[{"id":"file-1","title":"Modern Cut - High","packId":"pack-9","packTitle":"Modern Cut","profileTitle":"High - Chug","gainLevel":"high","variant":"Chug","settings":[{"name":"Gain","value":2},{"name":"","value":1},{"name":"Tone","value":40}],"kind":"pedal"}]})";
        const auto pack = client.fetchLibrary("access-secret");
        expectEquals(static_cast<int>(pack.items.size()), 1);
        if (pack.items.size() != 1) {
            return;
        }
        expectEquals(pack.items[0].packId, juce::String("pack-9"));
        expectEquals(pack.items[0].packTitle, juce::String("Modern Cut"));
        expectEquals(pack.items[0].gainLevel, juce::String("high"));
        expectEquals(pack.items[0].variant, juce::String("Chug"));
        expectEquals(static_cast<int>(pack.items[0].settings.size()), 2);
        expect(pack.items[0].settings.size() == 2 && pack.items[0].settings[1].value == 5.0f);

        transport->statusCode = 401;
        auto expired = client.fetchLibrary("access-secret");
        expect(expired.status == Marketplace::Status::Unauthorized);
        expect(!expired.message.contains("password"));

        transport->statusCode = 403;
        auto forbidden = client.fetchLibrary("access-secret");
        expect(forbidden.status == Marketplace::Status::Unexpected);

        transport->bearerToken.clear();
        transport->statusCode = 200;
        transport->responseBody = "profile-bytes";
        const juce::String signedUrl("https://cdn.example/storage/v1/object/sign/amp-packs/user/pack.model?token=abc");
        auto externalFile = client.download(signedUrl, "access-secret");
        expect(externalFile.status == Marketplace::Status::Success);
        expect(transport->url == signedUrl);
        expect(transport->bearerToken.isEmpty());
        expectEquals(externalFile.body.toString(), juce::String("profile-bytes"));

        const juce::String hostedUrl("https://spectradsp.com/files/lead.profilerprofile");
        auto hostedFile = client.download(hostedUrl, "access-secret");
        expect(hostedFile.status == Marketplace::Status::Success);
        expect(transport->url == hostedUrl);
        expectEquals(transport->bearerToken, juce::String("access-secret"));

        auto missingUrl = client.download({}, "access-secret");
        expect(missingUrl.status == Marketplace::Status::BadRequest);
        expect(transport->url == hostedUrl);

        transport->responseBody = R"({"id":"file-1","key":"d3JhcHBlZA=="})";
        const auto key = client.ampKey("access-secret", "file-1", "ab12");
        expect(key.status == Marketplace::Status::Success);
        expect(transport->method == "POST", "A key is asked for one computer.");
        expect(transport->url == "https://spectradsp.com/api/v1/plugin/captures/amp/file-1/key");
        expect(transport->jsonBody.contains("ab12"));
        expectEquals(key.message, juce::String("d3JhcHBlZA=="));
        expect(client.ampKey("access-secret", "file-1", {}).status == Marketplace::Status::BadRequest);
        transport->responseBody = "profile-bytes";

        client.download("http://spectradsp.com/files/lead.profilerprofile", "access-secret");
        expect(transport->bearerToken.isEmpty(), "The token never leaves unencrypted.");

        Marketplace::Session session;
        session.accessToken = "expired-access";
        session.refreshToken = "refresh-secret";
        const auto checkRefreshFailure = [&](int code, Marketplace::Status expected) {
            transport->responses = {{401, {}}, {code, "{}"}};
            const auto failed = client.loadLibrary(session);
            expect(failed.status == expected, failed.message);
            expect(failed.items.empty());
            expect(failed.message.isNotEmpty());
            if (expected != Marketplace::Status::Unauthorized) {
                expect(failed.message.containsIgnoreCase("try again"), failed.message);
            }
            expectEquals(session.accessToken, juce::String("expired-access"));
            expectEquals(session.refreshToken, juce::String("refresh-secret"));
            expect(failed.message.containsIgnoreCase("sign in again") == (expected == Marketplace::Status::Unauthorized),
                   failed.message);
        };
        checkRefreshFailure(0, Marketplace::Status::TransportError);
        checkRefreshFailure(503, Marketplace::Status::Unavailable);
        checkRefreshFailure(200, Marketplace::Status::Unexpected);
        checkRefreshFailure(401, Marketplace::Status::Unauthorized);
        transport->responses = {{401, {}}, {200, R"({"accessToken":"new-access","refreshToken":"new-refresh"})"}, {503, {}}};
        expect(client.loadLibrary(session).status == Marketplace::Status::Unavailable);
        expectEquals(session.refreshToken, juce::String("new-refresh"));
        session.accessToken = "expired-access";
        session.refreshToken = "refresh-secret";
        transport->responses = {
            {401, juce::String{}},
            {200, R"({"mfaRequired":false,"accessToken":"new-access","refreshToken":"new-refresh","expiresIn":3600,"user":{"id":"user-1","email":"a@profiler.audio"}})"},
            {200, R"({"user":{"id":"user-1","email":"a@profiler.audio"},"library":[{"entitlementId":"ent-1","acquiredAt":"2026-09-01T00:00:00Z","source":"purchase","id":"pack-1","title":"Clean","authorName":"Ada","fileUrl":"https://cdn.example/pack.model?token=now","irFileUrl":null,"hasIntegratedIr":true}]})"},
        };
        transport->calls.clear();
        auto renewed = client.loadLibrary(session);
        expect(renewed.status == Marketplace::Status::Success);
        expectEquals(session.accessToken, juce::String("new-access"));
        expectEquals(session.refreshToken, juce::String("new-refresh"));
        expect(renewed.items.size() == 1 && renewed.items[0].fileUrl == "https://cdn.example/pack.model?token=now");
        expect(transport->calls.size() == 3);
        if (transport->calls.size() != 3) {
            return;
        }
        expect(transport->calls[0].method == "GET");
        expect(transport->calls[1].method == "POST");
        expect(transport->calls[1].url.endsWith("/api/v1/plugin/refresh"));
        expect(transport->calls[1].jsonBody.contains("refresh-secret"));
        expect(!transport->calls[1].url.contains("mfa"));
        expect(transport->calls[2].bearerToken == "new-access");
        expect(!renewed.message.contains("password"));
    }

    void testInvalidResponses() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://example.test");
        using Marketplace::Status;
        expect(client.refresh({}).status == Status::Unauthorized);
        expect(client.download("null", "session").status == Status::BadRequest);
        expect(client.downloadPreset({}).status == Status::BadRequest);
        expect(transport->calls.empty());
        juce::String error;
        expect(Marketplace::uploadSigned({}, nullptr, 0, &error) == Status::BadRequest);
        expect(error.isNotEmpty());

        transport->statusCode = 403;
        transport->responseBody = R"({"factorId":"factor"})";
        const auto challenge = client.login("user@example.test", "password");
        expect(challenge.status == Status::Unexpected && challenge.challenge.factorId.isEmpty());
        transport->statusCode = 200;
        transport->responseBody = R"({"accessToken":false})";
        const auto login = client.login("user@example.test", "password");
        expect(login.status == Status::Unexpected && login.session.accessToken.isEmpty());
        for (const auto* invalid : {"{", R"({"library":{}})"}) {
            transport->responseBody = invalid;
            const auto library = client.fetchLibrary("session");
            expect(library.status == Status::Unexpected && library.items.empty() && library.message.isNotEmpty());
        }
        expect(client.fetchFactory().status == Status::Unexpected);
        expect(client.listPresets({}, {}).status == Status::Unexpected);
        const std::array<uint8_t, 32> key{};
        const juce::MemoryBlock sealed(36, true);
        expect(client.submitIrCapture("session", "Cab", key, {}).status == Status::BadRequest);
        expect(client.submitIrCapture("session", "Cab", key, sealed).status == Status::Unexpected);
        for (const int code : {401, 0, 503}) {
            transport->statusCode = code;
            transport->responseBody = "{}";
            const auto download = client.download("https://example.test/asset", "session");
            expect(download.status != Status::Success && download.body.isEmpty() && download.message.isNotEmpty());
            expect(client.downloadPreset("preset").status == download.status);
            expect(client.submitIrCapture("session", "Cab", key, sealed).status == download.status);
            expect(client.listPresets({}, {}).status == download.status);
        }
    }

    void testSessionRecovery() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://example.test");
        Marketplace::Session session;
        session.accessToken = "expired";
        session.refreshToken = "refresh";

        const auto checkFailure = [&](int code, Marketplace::Status expected) {
            transport->calls.clear();
            transport->responses = {{401, {}}, {code, "{}"}};
            const auto result = client.loadLibrary(session);
            expect(result.status == expected, result.message);
            expect(result.items.empty());
            expect(result.message.isNotEmpty());
            expectEquals(session.accessToken, juce::String("expired"));
            expectEquals(session.refreshToken, juce::String("refresh"));
            expectEquals(static_cast<int>(transport->calls.size()), 2);
        };
        checkFailure(0, Marketplace::Status::TransportError);
        checkFailure(503, Marketplace::Status::Unavailable);
        checkFailure(200, Marketplace::Status::Unexpected);
        checkFailure(401, Marketplace::Status::Unauthorized);

        transport->responses = {{401, {}}, {503, R"({"error":"refresh failed for token refresh-secret"})"}};
        const auto outage = client.loadLibrary(session);
        expect(outage.status == Marketplace::Status::Unavailable);
        expect(!outage.message.contains("refresh-secret"));

        const auto file = Marketplace::defaultSessionFile();
        if (!Marketplace::saveSession(file, session)) {
            expect(false, "The test session must be writable.");
            return;
        }
        transport->responses = {{401, {}}, {200, R"({"accessToken":"new","refreshToken":"rotated"})"}, {503, {}}};
        expect(client.loadSavedSession(session).status == Marketplace::Status::Unavailable);
        expectEquals(session.refreshToken, juce::String("rotated"));
        transport->responses = {{200, R"({"library":[]})"}};
        Marketplace::Session restarted;
        expect(client.loadSavedSession(restarted).status == Marketplace::Status::Success);
        expectEquals(restarted.refreshToken, juce::String("rotated"));
        expectEquals(transport->bearerToken, juce::String("new"));
        expect(transport->responses.empty());
        Marketplace::clearSession(file);
    }

    void testSessionFile() {
        const auto file = juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile(juce::Uuid().toDashedString() + ".json");

        Marketplace::Session session;
        session.accessToken = "access-secret";
        session.refreshToken = "refresh-secret";
        session.expiresIn = 120;
        session.userId = "user-1";
        session.email = "a@profiler.audio";

        expect(Marketplace::saveSession(file, session));
#if !JUCE_WINDOWS
        struct stat info {};
        expect(::stat(file.getFullPathName().toRawUTF8(), &info) == 0);
        expectEquals(static_cast<int>(info.st_mode & 0077), 0);
#endif
        expect(!file.loadFileAsString().contains("access-secret"), "The token is not written in clear.");
        expect(!file.loadFileAsString().contains("refresh-secret"));
        Marketplace::Session loaded;
        expect(Marketplace::loadSession(file, loaded));
        expectEquals(loaded.accessToken, session.accessToken);
        expectEquals(loaded.refreshToken, session.refreshToken);
        expectEquals(loaded.expiresIn, 120);
        expectEquals(loaded.email, session.email);

        // Une session d'une ancienne version reste lisible, et ne reste pas en clair.
        file.replaceWithText(R"({"accessToken":"old-access","refreshToken":"old-refresh","expiresIn":10,"user":{"id":"user-1","email":"a@profiler.audio"}})");
        expect(Marketplace::loadSession(file, loaded));
        expectEquals(loaded.refreshToken, juce::String("old-refresh"));
        expect(!file.loadFileAsString().contains("old-refresh"));
        expect(Marketplace::loadSession(file, loaded));
        expectEquals(loaded.accessToken, juce::String("old-access"));

        Marketplace::clearSession(file);
        expect(!file.existsAsFile());
        expect(!Marketplace::loadSession(file, loaded));
        expect(loaded.accessToken.isEmpty());
    }

    void testIrCapture() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://spectradsp.com");
        std::array<std::uint8_t, 32> key{};
        key[0] = 7;
        juce::MemoryBlock sealed(36, true);
        sealed.copyFrom("SPIR", 0, 4);

        auto missing = client.submitIrCapture({}, "Cab", key, sealed);
        expect(missing.status == Marketplace::Status::Unauthorized);
        expect(transport->url.isEmpty());

        transport->statusCode = 200;
        transport->responseBody = R"({"id":"cap-1","title":"Cab"})";
        auto saved = client.submitIrCapture("access-secret", "Cab", key, sealed);
        expect(saved.status == Marketplace::Status::Success);
        expect(saved.id == "cap-1");
        expect(transport->method == "POST");
        expect(transport->url == "https://spectradsp.com/api/v1/plugin/captures/ir");
        expectEquals(transport->bearerToken, juce::String("access-secret"));
        expect(transport->jsonBody.contains("Cab"));
        expect(!transport->jsonBody.contains("access-secret"));
    }

    void testAmpTraining() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://example.test");
        using Marketplace::Status;
        expect(client.createAmpJob({}, "Clean", "amp").status == Status::Unauthorized);
        expect(client.startAmpTrain("session", {}).status == Status::BadRequest);
        expect(client.ampStatus({}, "job").status == Status::Unauthorized);
        expect(client.ampKey("session", {}, "device").status == Status::Unauthorized);
        expect(transport->calls.empty());

        transport->responseBody = R"({"id":"job","inputUploadUrl":"https://cdn.test/in","outputUploadUrl":"https://cdn.test/out"})";
        const auto job = client.createAmpJob("session", " Clean ", "pedal");
        expect(job.status == Status::Success);
        expectEquals(job.id, juce::String("job"));
        expectEquals(job.inputUploadUrl, juce::String("https://cdn.test/in"));
        expectEquals(job.outputUploadUrl, juce::String("https://cdn.test/out"));
        expectEquals(transport->bearerToken, juce::String("session"));
        const auto payload = juce::JSON::parse(transport->jsonBody);
        expectEquals(payload.getProperty("kind", {}).toString(), juce::String("pedal"));
        expectEquals(payload.getProperty("title", {}).toString(), juce::String("Clean"));

        transport->responseBody = R"({"status":"training"})";
        expect(client.startAmpTrain("session", job.id).status == Status::Success);
        expect(client.ampStatus("session", job.id).state == "training");
        expectEquals(transport->method, juce::String("GET"));
        expect(transport->url.endsWith("/api/v1/plugin/captures/amp/job"));
        transport->responseBody = R"({"status":"ready","fileUrl":"https://cdn.test/model","conditionProfile":"raw","conditionAmount":120})";
        const auto ready = client.ampStatus("session", job.id);
        expect(ready.status == Status::Success && ready.hasCondition);
        expectEquals(ready.fileUrl, juce::String("https://cdn.test/model"));
        expectEquals(ready.conditionProfile, juce::String("raw"));
        expectWithinAbsoluteError(ready.conditionAmount, 100.0f, 0.001f);

        transport->responseBody = R"({"status":"ready"})";
        const auto missingFile = client.ampStatus("session", job.id);
        expect(missingFile.status == Status::Unexpected);
        expect(missingFile.message.isNotEmpty());
        expect(missingFile.fileUrl.isEmpty());
        expect(client.startAmpTrain("session", job.id).status == Status::Unexpected);
        transport->responseBody = "{}";
        expect(client.ampStatus("session", job.id).status == Status::Unexpected);
        expect(client.ampKey("session", job.id, "device").status == Status::Unexpected);
        expect(client.createAmpJob("session", "Clean", "amp").status == Status::Unexpected);
        transport->responseBody = R"({"status":42,"key":false})";
        expect(client.ampStatus("session", job.id).status == Status::Unexpected);
        expect(client.ampKey("session", job.id, "device").status == Status::Unexpected);
        transport->responseBody = R"({"status":"ready","fileUrl":"  "})";
        expect(client.ampStatus("session", job.id).status == Status::Unexpected);
        transport->statusCode = 503;
        expect(client.ampStatus("session", job.id).status == Status::Unavailable);
        expect(client.startAmpTrain("session", job.id).status == Status::Unavailable);
        expect(client.createAmpJob("session", "Clean", "amp").status == Status::Unavailable);
        expect(client.fetchTrainingCredits("session").status == Status::Unavailable);
    }

    void testTrainingCredits() {
        auto transport = std::make_shared<FakeTransport>();
        Marketplace::Client client(transport, "https://spectradsp.com");

        auto signedOut = client.fetchTrainingCredits({});
        expect(signedOut.status == Marketplace::Status::Unauthorized);
        expect(transport->url.isEmpty());

        transport->statusCode = 200;
        transport->responseBody = R"({"balance":2,"unlimited":false})";
        auto credits = client.fetchTrainingCredits("access-secret");
        expect(credits.status == Marketplace::Status::Success);
        expectEquals(credits.balance, 2);
        expect(!credits.unlimited);
        expect(transport->method == "GET");
        expect(transport->url == "https://spectradsp.com/api/v1/plugin/credits");
        expectEquals(transport->bearerToken, juce::String("access-secret"));

        transport->responseBody = R"({"balance":null,"unlimited":true})";
        auto admin = client.fetchTrainingCredits("access-secret");
        expect(admin.status == Marketplace::Status::Success);
        expect(admin.unlimited);
        expectEquals(admin.balance, 0);

        transport->statusCode = 402;
        transport->responseBody = R"({"error":"insufficient_credits","balance":0})";
        auto refused = client.startAmpTrain("access-secret", "job-1");
        expect(refused.status == Marketplace::Status::InsufficientCredits);
        expect(refused.message.contains("spectradsp.com/training"));
        expect(!refused.message.contains("insufficient_credits"));
        expect(transport->method == "POST");
        expect(transport->url == "https://spectradsp.com/api/v1/plugin/captures/amp/job-1");
    }
};

MarketplaceClientTests marketplaceClientTests;

}  // namespace
}  // namespace profiler_tests
