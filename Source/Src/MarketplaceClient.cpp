#include "MarketplaceClient.h"

#include <mutex>

#include "SettingsPath.h"

#if JUCE_WINDOWS
#include <windows.h>
#undef interface
#include <wininet.h>
#endif

namespace Marketplace {
#if JUCE_WINDOWS
struct WindowsHttpResult {
    int statusCode = 0;
    juce::MemoryBlock body;
    juce::String failure;
};

WindowsHttpResult windowsExchange(const juce::String& method,
                                  const juce::String& signedUrl,
                                  const juce::String& headerText,
                                  const void* data,
                                  size_t size);
#endif
namespace {
class UrlHttpTransport : public HttpTransport {
   public:
    HttpResponse send(const juce::String& method,
                      const juce::String& url,
                      const juce::String& jsonBody,
                      const juce::String& bearerToken) override {
        juce::URL requestUrl(url);
        if (jsonBody.isNotEmpty()) {
            requestUrl = requestUrl.withPOSTData(jsonBody);
        }

        juce::String headers = "Accept: application/json\r\n";
        if (jsonBody.isNotEmpty()) {
            headers << "Content-Type: application/json\r\n";
        }
        if (bearerToken.isNotEmpty()) {
            headers << "Authorization: Bearer " << bearerToken << "\r\n";
        }

        int statusCode = 0;
        const auto options = juce::URL::InputStreamOptions(url.containsChar('?') ? juce::URL::ParameterHandling::inAddress
                                                                                 : juce::URL::ParameterHandling::inPostData)
                                 .withConnectionTimeoutMs(20000)
                                 .withExtraHeaders(headers)
                                 .withHttpRequestCmd(method)
                                 .withStatusCode(&statusCode);

        HttpResponse response;
#if JUCE_WINDOWS
        if (url.containsChar('?')) {
            const auto exchanged = windowsExchange(method, url, headers, jsonBody.isEmpty() ? nullptr : jsonBody.toRawUTF8(),
                                                   jsonBody.isEmpty() ? 0 : jsonBody.getNumBytesAsUTF8());
            response.statusCode = exchanged.statusCode;
            response.body = exchanged.body;
            return response;
        }
#endif
        if (url.containsChar('?')) {
            requestUrl = juce::URL::createWithoutParsing(url);
            if (jsonBody.isNotEmpty()) {
                requestUrl = requestUrl.withPOSTData(jsonBody);
            }
        }
        if (auto stream = requestUrl.createInputStream(options)) {
            stream->readIntoMemoryBlock(response.body);
        }
        response.statusCode = statusCode;
        return response;
    }
};

juce::String bodyAsString(const juce::MemoryBlock& body) {
    return juce::String::fromUTF8(static_cast<const char*>(body.getData()), static_cast<int>(body.getSize()));
}

juce::String jsonString(const juce::var& object, const juce::Identifier& key) {
    if (auto* dynamicObject = object.getDynamicObject()) {
        if (dynamicObject->hasProperty(key)) {
            const auto value = dynamicObject->getProperty(key);
            if (!value.isVoid()) {
                return value.toString();
            }
        }
    }

    return {};
}

float jsonFloat(const juce::var& object, const juce::Identifier& key, float fallback) {
    if (auto* dynamicObject = object.getDynamicObject()) {
        if (dynamicObject->hasProperty(key)) {
            const auto value = dynamicObject->getProperty(key);
            if (value.isDouble() || value.isInt() || value.isInt64()) {
                return static_cast<float>(static_cast<double>(value));
            }
        }
    }
    return fallback;
}

bool jsonBool(const juce::var& object, const juce::Identifier& key, bool fallback) {
    if (auto* dynamicObject = object.getDynamicObject()) {
        if (dynamicObject->hasProperty(key)) {
            return static_cast<bool>(dynamicObject->getProperty(key));
        }
    }

    return fallback;
}

Status statusFromCode(int statusCode, bool loginCall) {
    switch (statusCode) {
        case 200:
            return Status::Success;
        case 400:
            return Status::BadRequest;
        case 401:
            return Status::Unauthorized;
        case 403:
            return loginCall ? Status::MfaRequired : Status::Unexpected;
        case 402:
            return Status::InsufficientCredits;
        case 503:
            return Status::Unavailable;
        case 0:
            return Status::TransportError;
        default:
            return Status::Unexpected;
    }
}

juce::String messageFor(Status status, bool mfaCall) {
    switch (status) {
        case Status::Unauthorized:
            return mfaCall ? "That code was refused or has expired. Sign in again."
                           : "Email or password was refused.";
        case Status::BadRequest:
            return mfaCall ? "Enter the 6-digit code."
                           : "The sign-in request is invalid.";
        case Status::Unavailable:
            return "Sign-in is unavailable right now.";
        case Status::TransportError:
            return "Could not reach spectradsp.com.";
        case Status::InsufficientCredits:
            return "No amp trainings left. Buy a pack at spectradsp.com/training.";
        case Status::Unexpected:
            return "spectradsp.com returned an unexpected response.";
        case Status::Success:
        case Status::MfaRequired:
            break;
    }

    return {};
}

bool readSession(const juce::var& parsed, Session& session) {
    if (jsonBool(parsed, "mfaRequired", false)) {
        return false;
    }

    session.accessToken = jsonString(parsed, "accessToken");
    session.refreshToken = jsonString(parsed, "refreshToken");
    session.expiresIn = 0;
    if (auto* object = parsed.getDynamicObject()) {
        session.expiresIn = static_cast<int>(object->getProperty("expiresIn"));
    }

    if (auto* object = parsed.getDynamicObject()) {
        const auto user = object->getProperty("user");
        session.userId = jsonString(user, "id");
        session.email = jsonString(user, "email");
    }

    return session.accessToken.isNotEmpty();
}

juce::String serverErrorMessage(const juce::MemoryBlock& body) {
    const auto parsed = juce::JSON::parse(bodyAsString(body));
    return jsonString(parsed, "error");
}

LoginResult parseLoginBody(int statusCode, const juce::MemoryBlock& body, bool mfaCall) {
    LoginResult result;
    result.status = statusFromCode(statusCode, !mfaCall);
    const auto serverMessage = serverErrorMessage(body);
    result.message = serverMessage.isNotEmpty() ? serverMessage : messageFor(result.status, mfaCall);

    if (result.status == Status::TransportError || result.status == Status::Unavailable ||
        result.status == Status::BadRequest) {
        return result;
    }

    const auto parsed = juce::JSON::parse(bodyAsString(body));

    if (result.status == Status::MfaRequired) {
        result.challenge.factorId = jsonString(parsed, "factorId");
        result.challenge.challengeId = jsonString(parsed, "challengeId");
        if (result.challenge.factorId.isEmpty() || result.challenge.challengeId.isEmpty()) {
            result.status = Status::Unexpected;
            result.message = "spectradsp.com did not return a verification challenge.";
            result.challenge = {};
        }
        return result;
    }

    if (result.status == Status::Success) {
        if (!readSession(parsed, result.session)) {
            result.status = Status::Unexpected;
            result.message = "The sign-in response did not include a session.";
            result.session = {};
        }
        return result;
    }

    if (mfaCall && result.status == Status::Unauthorized) {
        result.session = {};
        result.challenge = {};
    }

    return result;
}

LibraryItem parseItem(const juce::var& item) {
    LibraryItem libraryItem;
    libraryItem.entitlementId = jsonString(item, "entitlementId");
    libraryItem.acquiredAt = jsonString(item, "acquiredAt");
    libraryItem.source = jsonString(item, "source");
    libraryItem.id = jsonString(item, "id");
    libraryItem.title = jsonString(item, "title");
    libraryItem.authorName = jsonString(item, "authorName");
    libraryItem.summary = jsonString(item, "description");
    if (libraryItem.summary.isEmpty()) {
        libraryItem.summary = jsonString(item, "summary");
    }
    libraryItem.fileUrl = jsonString(item, "fileUrl");
    libraryItem.irFileUrl = jsonString(item, "irFileUrl");
    libraryItem.coverUrl = jsonString(item, "coverUrl");
    libraryItem.hasIntegratedIr = jsonBool(item, "hasIntegratedIr", false);
    libraryItem.hasSeparateIr = libraryItem.irFileUrl.isNotEmpty();
    libraryItem.kind = jsonString(item, "kind");
    const auto conditionProfile = jsonString(item, "conditionProfile");
    if (conditionProfile.isNotEmpty()) {
        libraryItem.conditionProfile = conditionProfile;
    }
    libraryItem.conditionAmount = juce::jlimit(0.0f, 100.0f, jsonFloat(item, "conditionAmount", 0.0f));
    libraryItem.packId = jsonString(item, "packId");
    libraryItem.packTitle = jsonString(item, "packTitle");
    libraryItem.profileTitle = jsonString(item, "profileTitle");
    libraryItem.gainLevel = jsonString(item, "gainLevel");
    libraryItem.variant = jsonString(item, "variant");
    if (auto* object = item.getDynamicObject()) {
        if (auto* settings = object->getProperty("settings").getArray()) {
            for (const auto& setting : *settings) {
                const auto name = jsonString(setting, "name");
                if (name.isNotEmpty()) {
                    libraryItem.settings.push_back({name, juce::jlimit(-5.0f, 5.0f, jsonFloat(setting, "value", 0.0f))});
                }
            }
        }
    }
    return libraryItem;
}
}  // namespace

Client::Client(std::shared_ptr<HttpTransport> transport, juce::String apiBaseUrl)
    : _transport(transport != nullptr ? std::move(transport) : std::make_shared<UrlHttpTransport>()),
      _apiBaseUrl(apiBaseUrl.trim().trimCharactersAtEnd("/")) {}

LoginResult Client::login(const juce::String& email, const juce::String& password) const {
    auto payload = std::make_unique<juce::DynamicObject>();
    payload->setProperty("email", email.trim());
    payload->setProperty("password", password);
    const auto json = juce::JSON::toString(juce::var(payload.release()), false);

    const auto response = _transport->send("POST", _apiBaseUrl + "/api/v1/plugin/login", json, {});
    return parseLoginBody(response.statusCode, response.body, false);
}

LoginResult Client::submitCode(const juce::String& factorId,
                               const juce::String& challengeId,
                               const juce::String& code) const {
    LoginResult rejected;
    if (!isSixDigitCode(code)) {
        rejected.status = Status::BadRequest;
        rejected.message = "Enter the 6-digit code.";
        return rejected;
    }

    auto payload = std::make_unique<juce::DynamicObject>();
    payload->setProperty("factorId", factorId);
    payload->setProperty("challengeId", challengeId);
    payload->setProperty("code", code);
    const auto json = juce::JSON::toString(juce::var(payload.release()), false);

    const auto response = _transport->send("POST", _apiBaseUrl + "/api/v1/plugin/mfa", json, {});
    auto result = parseLoginBody(response.statusCode, response.body, true);
    if (result.status == Status::Unauthorized) {
        result.message = "That code was refused or has expired. Sign in again.";
    } else if (result.status == Status::BadRequest) {
        result.message = "Enter the 6-digit code.";
    } else if (result.status == Status::Unavailable) {
        result.message = "Sign-in is unavailable right now.";
    }
    return result;
}

LoginResult Client::refresh(const juce::String& refreshToken) const {
    LoginResult rejected;
    if (refreshToken.isEmpty()) {
        rejected.status = Status::Unauthorized;
        rejected.message = "Your session has expired. Sign in again.";
        return rejected;
    }

    auto payload = std::make_unique<juce::DynamicObject>();
    payload->setProperty("refreshToken", refreshToken);
    const auto json = juce::JSON::toString(juce::var(payload.release()), false);
    const auto response = _transport->send("POST", _apiBaseUrl + "/api/v1/plugin/refresh", json, {});
    auto result = parseLoginBody(response.statusCode, response.body, false);
    if (result.status != Status::Success) {
        result.session = {};
        result.challenge = {};
        if (result.status == Status::Unauthorized || result.status == Status::MfaRequired) {
            result.status = Status::Unauthorized;
            result.message = "Your session has expired. Sign in again.";
        }
    }
    return result;
}

LibraryResult Client::fetchLibrary(const juce::String& accessToken) const {
    LibraryResult result;
    if (accessToken.isEmpty()) {
        result.status = Status::Unauthorized;
        result.message = "Sign in to load your marketplace library.";
        return result;
    }

    const auto response = _transport->send("GET", _apiBaseUrl + "/api/v1/plugin/library", {}, accessToken);
    result.status = statusFromCode(response.statusCode, false);

    if (result.status == Status::Unauthorized) {
        result.message = "Your session has expired. Sign in again.";
        return result;
    }

    if (result.status != Status::Success) {
        result.message = result.status == Status::TransportError
                             ? "Could not reach spectradsp.com."
                             : "Could not load your marketplace library.";
        return result;
    }

    const auto parsed = juce::JSON::parse(bodyAsString(response.body));
    auto* object = parsed.getDynamicObject();
    if (object == nullptr) {
        result.status = Status::Unexpected;
        result.message = "The library response was invalid.";
        return result;
    }

    result.email = jsonString(object->getProperty("user"), "email");
    const auto library = object->getProperty("library");
    if (auto* items = library.getArray()) {
        for (const auto& item : *items) {
            result.items.push_back(parseItem(item));
        }
        return result;
    }

    result.status = Status::Unexpected;
    result.message = "The library response was invalid.";
    return result;
}

LibraryResult Client::loadLibrary(Session& session) const {
    LibraryResult result;
    if (session.accessToken.isNotEmpty()) {
        result = fetchLibrary(session.accessToken);
        if (result.status != Status::Unauthorized) {
            return result;
        }
    }

    const auto refreshed = refresh(session.refreshToken);
    if (refreshed.status != Status::Success) {
        result.status = Status::Unauthorized;
        result.items.clear();
        result.message = "Your session has expired. Sign in again.";
        return result;
    }

    session = refreshed.session;
    result = fetchLibrary(session.accessToken);
    if (result.status == Status::Unauthorized) {
        result.message = "Your session has expired. Sign in again.";
    }
    return result;
}

LibraryResult Client::loadSavedSession(Session& session) const {
    static std::mutex fileLock;
    const std::lock_guard<std::mutex> lock(fileLock);

    Session saved;
    if (loadSession(defaultSessionFile(), saved) && saved.accessToken.isNotEmpty()) {
        session = saved;
    }

    auto result = loadLibrary(session);
    if (result.status == Status::Success) {
        saveSession(defaultSessionFile(), session);
    }
    return result;
}

DownloadResult Client::download(const juce::String& fileUrl, const juce::String& accessToken) const {
    DownloadResult result;
    const auto absoluteUrl = resolveUrl(fileUrl);
    if (absoluteUrl.isEmpty()) {
        result.status = Status::BadRequest;
        result.message = "This pack has no file to download.";
        return result;
    }

    const auto token = sendBearerToken(absoluteUrl) ? accessToken : juce::String{};
    const auto response = _transport->send("GET", absoluteUrl, {}, token);
    result.status = statusFromCode(response.statusCode, false);
    if (result.status == Status::Success) {
        result.body = response.body;
        return result;
    }

    if (result.status == Status::Unauthorized) {
        result.message = "Your session has expired. Sign in again.";
    } else if (result.status == Status::TransportError) {
        result.message = "Could not reach spectradsp.com.";
    } else {
        result.message = "Could not download this pack.";
    }

    return result;
}

CaptureResult Client::submitIrCapture(const juce::String& accessToken,
                                      const juce::String& title,
                                      const std::array<std::uint8_t, 32>& key,
                                      const juce::MemoryBlock& sealed) const {
    CaptureResult result;
    const auto trimmedTitle = title.trim().substring(0, 80);
    if (accessToken.isEmpty()) {
        result.status = Status::Unauthorized;
        result.message = "Sign in to clone an IR.";
        return result;
    }
    if (trimmedTitle.isEmpty() || sealed.getSize() < 36) {
        result.status = Status::BadRequest;
        result.message = "Name the IR before cloning it.";
        return result;
    }

    auto payload = std::make_unique<juce::DynamicObject>();
    payload->setProperty("title", trimmedTitle);
    payload->setProperty("key", juce::Base64::toBase64(key.data(), (int)key.size()));
    payload->setProperty("cipher", juce::Base64::toBase64(sealed.getData(), (int)sealed.getSize()));
    const auto json = juce::JSON::toString(juce::var(payload.release()), false);
    const auto response = _transport->send("POST", _apiBaseUrl + "/api/v1/plugin/captures/ir", json, accessToken);
    result.status = statusFromCode(response.statusCode, false);
    if (result.status == Status::Unauthorized) {
        result.message = "Your session has expired. Sign in again.";
        return result;
    }
    if (result.status != Status::Success) {
        const auto parsed = juce::JSON::parse(bodyAsString(response.body));
        const auto error = jsonString(parsed, "error");
        result.message = error.isNotEmpty() ? error : "Could not store the sealed IR.";
        return result;
    }

    const auto parsed = juce::JSON::parse(bodyAsString(response.body));
    result.id = jsonString(parsed, "id");
    if (result.id.isEmpty()) {
        result.status = Status::Unexpected;
        result.message = "The capture response was invalid.";
        return result;
    }
    result.message = "Saved under My creations on spectradsp.com, not in purchased packs.";
    return result;
}

namespace {
AmpJobResult jobFrom(const HttpResponse& response) {
    AmpJobResult result;
    result.status = statusFromCode(response.statusCode, false);
    if (result.status != Status::Success) {
        const auto parsed = juce::JSON::parse(bodyAsString(response.body));
        const auto error = jsonString(parsed, "error");
        result.message = error.isNotEmpty() ? error : "Could not start the amp clone.";
        return result;
    }
    const auto parsed = juce::JSON::parse(bodyAsString(response.body));
    result.id = jsonString(parsed, "id");
    result.inputUploadUrl = jsonString(parsed, "inputUploadUrl");
    result.outputUploadUrl = jsonString(parsed, "outputUploadUrl");
    if (result.id.isEmpty() || result.inputUploadUrl.isEmpty() || result.outputUploadUrl.isEmpty()) {
        result.status = Status::Unexpected;
        result.message = "The amp clone response was invalid.";
    }
    return result;
}

AmpTrainResult trainFrom(const HttpResponse& response) {
    AmpTrainResult result;
    result.status = statusFromCode(response.statusCode, false);
    const auto parsed = juce::JSON::parse(bodyAsString(response.body));
    if (result.status == Status::InsufficientCredits) {
        result.message = messageFor(Status::InsufficientCredits, false);
        return result;
    }
    if (result.status != Status::Success) {
        const auto error = jsonString(parsed, "error");
        result.message = error.isNotEmpty() ? error : "Could not start training.";
        return result;
    }
    if (jsonString(parsed, "status") != "training") {
        result.status = Status::Unexpected;
        result.message = "The training response was invalid.";
    }
    return result;
}

AmpStatusResult statusFrom(const HttpResponse& response, bool keyCall) {
    AmpStatusResult result;
    result.status = statusFromCode(response.statusCode, false);
    const auto parsed = juce::JSON::parse(bodyAsString(response.body));
    if (result.status != Status::Success) {
        const auto error = jsonString(parsed, "error");
        result.message = error.isNotEmpty() ? error : "Could not read the amp clone.";
        return result;
    }
    result.state = jsonString(parsed, "status");
    result.fileUrl = jsonString(parsed, "fileUrl");
    result.message = jsonString(parsed, keyCall ? "key" : "message");
    if (keyCall) {
        result.message = jsonString(parsed, "key");
    }
    if (auto* object = parsed.getDynamicObject()) {
        if (object->hasProperty("conditionProfile")) {
            result.hasCondition = true;
            result.conditionProfile = jsonString(parsed, "conditionProfile");
            result.conditionAmount = juce::jlimit(0.0f, 100.0f, jsonFloat(parsed, "conditionAmount", 0.0f));
        }
    }
    return result;
}
}  // namespace

AmpJobResult Client::createAmpJob(const juce::String& accessToken,
                                  const juce::String& title,
                                  const juce::String& kind) const {
    AmpJobResult result;
    if (accessToken.isEmpty()) {
        result.status = Status::Unauthorized;
        result.message = "Sign in to clone an amp.";
        return result;
    }
    const auto profileKind = kind == "pedal" ? juce::String("pedal") : juce::String("amp");
    auto payload = std::make_unique<juce::DynamicObject>();
    payload->setProperty("title", title.trim().substring(0, 80));
    payload->setProperty("kind", profileKind);
    const auto json = juce::JSON::toString(juce::var(payload.release()), false);
    return jobFrom(_transport->send("POST", _apiBaseUrl + "/api/v1/plugin/captures/amp", json, accessToken));
}

AmpTrainResult Client::startAmpTrain(const juce::String& accessToken, const juce::String& captureId) const {
    AmpTrainResult result;
    if (accessToken.isEmpty() || captureId.isEmpty()) {
        result.status = Status::BadRequest;
        result.message = "The amp clone is missing.";
        return result;
    }
    return trainFrom(_transport->send("POST", _apiBaseUrl + "/api/v1/plugin/captures/amp/" + captureId, {}, accessToken));
}

TrainingCreditsResult Client::fetchTrainingCredits(const juce::String& accessToken) const {
    TrainingCreditsResult result;
    if (accessToken.isEmpty()) {
        result.status = Status::Unauthorized;
        result.message = "Sign in to see the amp trainings left.";
        return result;
    }

    const auto response = _transport->send("GET", _apiBaseUrl + "/api/v1/plugin/credits", {}, accessToken);
    result.status = statusFromCode(response.statusCode, false);
    if (result.status != Status::Success) {
        const auto error = jsonString(juce::JSON::parse(bodyAsString(response.body)), "error");
        result.message = error.isNotEmpty() ? error : "Could not read the amp trainings left.";
        return result;
    }

    const auto parsed = juce::JSON::parse(bodyAsString(response.body));
    result.unlimited = jsonBool(parsed, "unlimited", false);
    if (auto* object = parsed.getDynamicObject()) {
        const auto balance = object->getProperty("balance");
        if (!balance.isVoid() && (balance.isInt() || balance.isInt64() || balance.isDouble())) {
            result.balance = juce::jmax(0, static_cast<int>(static_cast<double>(balance)));
        }
    }
    return result;
}

AmpStatusResult Client::ampStatus(const juce::String& accessToken, const juce::String& captureId) const {
    if (accessToken.isEmpty() || captureId.isEmpty()) {
        AmpStatusResult result;
        result.status = Status::Unauthorized;
        result.message = "Sign in to clone an amp.";
        return result;
    }
    return statusFrom(_transport->send("GET", _apiBaseUrl + "/api/v1/plugin/captures/amp/" + captureId, {}, accessToken), false);
}

AmpStatusResult Client::ampKey(const juce::String& accessToken, const juce::String& captureId) const {
    if (accessToken.isEmpty() || captureId.isEmpty()) {
        AmpStatusResult result;
        result.status = Status::Unauthorized;
        result.message = "Sign in to play this amp.";
        return result;
    }
    return statusFrom(_transport->send("GET", _apiBaseUrl + "/api/v1/plugin/captures/amp/" + captureId + "/key", {}, accessToken), true);
}

void noteUploadFailure(juce::String* failure, const juce::String& message) {
    if (failure != nullptr) {
        *failure = message;
    }
}

bool uploadAccepted(int statusCode) noexcept {
    return statusCode == 200 || statusCode == 201;
}

#if JUCE_WINDOWS
struct InternetHandle {
    HINTERNET handle = nullptr;
    ~InternetHandle() {
        if (handle != nullptr) {
            InternetCloseHandle(handle);
        }
    }
};

// JUCE on Windows drops the signed URL query. Supabase then refuses the transfer.
WindowsHttpResult windowsExchange(const juce::String& method,
                                  const juce::String& signedUrl,
                                  const juce::String& headerText,
                                  const void* data,
                                  size_t size) {
    WindowsHttpResult result;
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t scheme[16]{};
    wchar_t host[512]{};
    wchar_t path[2048]{};
    wchar_t extra[16384]{};
    parts.lpszScheme = scheme;
    parts.dwSchemeLength = (DWORD)std::size(scheme);
    parts.lpszHostName = host;
    parts.dwHostNameLength = (DWORD)std::size(host);
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = (DWORD)std::size(path);
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = (DWORD)std::size(extra);
    if (!InternetCrackUrlW(signedUrl.toWideCharPointer(), 0, 0, &parts)) {
        result.failure = "The storage address was invalid.";
        return result;
    }

    InternetHandle session{InternetOpenW(L"Spectra", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0)};
    if (session.handle == nullptr) {
        result.failure = "Could not open a connection.";
        return result;
    }

    InternetHandle connection{InternetConnectW(session.handle,
                                               host,
                                               parts.nPort,
                                               nullptr,
                                               nullptr,
                                               INTERNET_SERVICE_HTTP,
                                               0,
                                               0)};
    if (connection.handle == nullptr) {
        result.failure = "Could not reach the capture storage.";
        return result;
    }

    const juce::String object = juce::String(path) + juce::String(extra);
    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES;
    if (parts.nScheme == INTERNET_SCHEME_HTTPS) {
        flags |= INTERNET_FLAG_SECURE;
    }
    const auto verb = method.toWideCharPointer();
    InternetHandle request{HttpOpenRequestW(connection.handle,
                                            verb,
                                            object.toWideCharPointer(),
                                            nullptr,
                                            nullptr,
                                            nullptr,
                                            flags,
                                            0)};
    if (request.handle == nullptr) {
        result.failure = "Could not open the storage request.";
        return result;
    }

    const auto timeout = 180000u;
    InternetSetOptionW(request.handle, INTERNET_OPTION_SEND_TIMEOUT, (LPVOID)&timeout, sizeof(timeout));
    InternetSetOptionW(request.handle, INTERNET_OPTION_RECEIVE_TIMEOUT, (LPVOID)&timeout, sizeof(timeout));

    const auto headers = headerText.toWideCharPointer();
    INTERNET_BUFFERSW buffers{};
    buffers.dwStructSize = sizeof(buffers);
    buffers.lpcszHeader = headerText.isEmpty() ? nullptr : headers;
    buffers.dwHeadersLength = headerText.isEmpty() ? 0 : (DWORD)headerText.length();
    buffers.dwBufferTotal = (DWORD)size;
    if (!HttpSendRequestExW(request.handle, &buffers, nullptr, 0, 0)) {
        result.failure = "Could not start the storage request.";
        return result;
    }

    const auto* bytes = static_cast<const char*>(data);
    size_t sent = 0;
    while (sent < size) {
        DWORD written = 0;
        const auto chunk = (DWORD)std::min<size_t>(64 * 1024, size - sent);
        if (!InternetWriteFile(request.handle, bytes + sent, chunk, &written) || written == 0) {
            result.failure = "The storage transfer was interrupted.";
            HttpEndRequestW(request.handle, nullptr, 0, 0);
            return result;
        }
        sent += written;
    }
    if (!HttpEndRequestW(request.handle, nullptr, 0, 0)) {
        result.failure = "The storage transfer did not finish.";
        return result;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    HttpQueryInfoW(request.handle,
                   HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER,
                   &statusCode,
                   &statusSize,
                   nullptr);
    result.statusCode = (int)statusCode;
    for (;;) {
        char chunk[65536];
        DWORD read = 0;
        if (!InternetReadFile(request.handle, chunk, sizeof(chunk), &read) || read == 0) {
            break;
        }
        result.body.append(chunk, read);
    }
    if (!uploadAccepted(result.statusCode) && result.failure.isEmpty()) {
        const auto detail = juce::String::fromUTF8(static_cast<const char*>(result.body.getData()),
                                                   (int)std::min<size_t>(result.body.getSize(), 240))
                                .trim();
        result.failure = "Storage refused the transfer (HTTP " + juce::String(result.statusCode) + ")" +
                         (detail.isNotEmpty() ? ": " + detail : juce::String());
    }
    return result;
}
#endif

Status uploadSigned(const juce::String& signedUrl, const void* data, size_t size, juce::String* failure) {
    if (signedUrl.isEmpty() || data == nullptr || size == 0) {
        noteUploadFailure(failure, "The capture upload was not prepared.");
        return Status::BadRequest;
    }

#if JUCE_WINDOWS
    const auto exchanged = windowsExchange("PUT",
                                           signedUrl,
                                           "Content-Type: application/octet-stream\r\nx-upsert: true\r\n",
                                           data,
                                           size);
    noteUploadFailure(failure, exchanged.failure);
    if (exchanged.failure.isNotEmpty() && exchanged.statusCode == 0) {
        return Status::TransportError;
    }
    if (!uploadAccepted(exchanged.statusCode)) {
        return statusFromCode(exchanged.statusCode, false);
    }
    return Status::Success;
#else
    juce::MemoryBlock block(data, size);
    auto requestUrl = juce::URL::createWithoutParsing(signedUrl).withPOSTData(block);
    int statusCode = 0;
    const auto options = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                             .withConnectionTimeoutMs(180000)
                             .withExtraHeaders("Content-Type: application/octet-stream\r\nx-upsert: true\r\n")
                             .withHttpRequestCmd("PUT")
                             .withStatusCode(&statusCode);
    if (requestUrl.createInputStream(options) == nullptr && statusCode == 0) {
        noteUploadFailure(failure, "Could not reach the capture storage.");
        return Status::TransportError;
    }
    if (!uploadAccepted(statusCode)) {
        noteUploadFailure(failure, "Storage refused the upload (HTTP " + juce::String(statusCode) + ").");
        return statusFromCode(statusCode, false);
    }
    return Status::Success;
#endif
}

bool Client::isSixDigitCode(const juce::String& code) {
    return code.length() == 6 && code.containsOnly("0123456789");
}

juce::String Client::resolveUrl(const juce::String& fileUrl) const {
    const auto trimmed = fileUrl.trim();
    if (trimmed.isEmpty() || trimmed == "null") {
        return {};
    }

    if (trimmed.startsWithIgnoreCase("https://") || trimmed.startsWithIgnoreCase("http://")) {
        return trimmed;
    }

    return {};
}

bool Client::sendBearerToken(const juce::String& absoluteUrl) {
    const auto host = juce::URL(absoluteUrl).getDomain();
    return host.equalsIgnoreCase("spectradsp.com") || host.endsWithIgnoreCase(".spectradsp.com") ||
           host.equalsIgnoreCase("profiler.audio") || host.endsWithIgnoreCase(".profiler.audio");
}

bool saveSession(const juce::File& file, const Session& session) {
    auto user = std::make_unique<juce::DynamicObject>();
    user->setProperty("id", session.userId);
    user->setProperty("email", session.email);

    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty("accessToken", session.accessToken);
    root->setProperty("refreshToken", session.refreshToken);
    root->setProperty("expiresIn", session.expiresIn);
    root->setProperty("user", juce::var(user.release()));

    const auto parent = file.getParentDirectory();
    if (!parent.isDirectory() && !parent.createDirectory().wasOk()) {
        return false;
    }

    return file.replaceWithText(juce::JSON::toString(juce::var(root.release()), false));
}

bool loadSession(const juce::File& file, Session& session) {
    session = {};
    if (!file.existsAsFile()) {
        return false;
    }

    const auto parsed = juce::JSON::parse(file.loadFileAsString());
    if (!readSession(parsed, session)) {
        session = {};
        return false;
    }

    return true;
}

void clearSession(const juce::File& file) {
    if (file.existsAsFile()) {
        file.deleteFile();
    }
}

juce::File defaultSessionFile() {
    return getFileInSettingsFolder("marketplace_session.json");
}
}  // namespace Marketplace
