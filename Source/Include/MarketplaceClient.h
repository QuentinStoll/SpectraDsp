#pragma once

#include <JuceHeader.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace Marketplace {
inline constexpr const char* baseUrl = "https://spectradsp.com";
inline constexpr const char* signupUrl = "https://spectradsp.com/login";

enum class Status {
    Success,
    MfaRequired,
    Unauthorized,
    BadRequest,
    Unavailable,
    TransportError,
    InsufficientCredits,
    Unexpected
};

struct Session {
    juce::String accessToken;
    juce::String refreshToken;
    int expiresIn = 0;
    juce::String userId;
    juce::String email;
};

struct MfaChallenge {
    juce::String factorId;
    juce::String challengeId;
};

struct LoginResult {
    Status status = Status::Unexpected;
    Session session;
    MfaChallenge challenge;
    juce::String message;
};

// Position d'un potard au moment de la capture : heures autour de midi (-5 à 5).
struct KnobSetting {
    juce::String name;
    float value = 0.0f;
};

struct LibraryItem {
    juce::String entitlementId;
    juce::String acquiredAt;
    juce::String source;
    juce::String id;
    juce::String title;
    juce::String authorName;
    juce::String summary;
    juce::String fileUrl;
    juce::String irFileUrl;
    juce::String coverUrl;
    juce::String kind;
    bool hasIntegratedIr = false;
    bool hasSeparateIr = false;
    juce::String conditionProfile{"off"};
    float conditionAmount = 0.0f;
    // Sons d'un pack. Vides pour un serveur plus ancien et pour les captures personnelles.
    juce::String packId;
    juce::String packTitle;
    juce::String profileTitle;
    juce::String gainLevel;
    juce::String variant;
    std::vector<KnobSetting> settings;
};

inline juce::String badgeFor(const LibraryItem& item) {
    if (item.kind == "ir") {
        return "IR";
    }
    if (item.kind == "pedal") {
        return "PEDAL";
    }
    return item.hasIntegratedIr || item.hasSeparateIr ? "AMP + IR" : "AMP";
}

inline int conditionProfileIndex(const juce::String& profile) {
    if (profile.equalsIgnoreCase("black")) {
        return 1;
    }
    if (profile.equalsIgnoreCase("death")) {
        return 2;
    }
    if (profile.equalsIgnoreCase("raw")) {
        return 3;
    }
    return 0;
}

struct AmpJobResult {
    Status status = Status::Unexpected;
    juce::String id;
    juce::String inputUploadUrl;
    juce::String outputUploadUrl;
    juce::String message;
};

struct AmpTrainResult {
    Status status = Status::Unexpected;
    juce::String inputUrl;
    juce::String outputUrl;
    juce::String uploadUrl;
    juce::String key;
    juce::String jobToken;
    juce::String completeUrl;
    juce::String message;
};

struct TrainingCreditsResult {
    Status status = Status::Unexpected;
    int balance = 0;
    bool unlimited = false;
    juce::String message;
};

struct AmpStatusResult {
    Status status = Status::Unexpected;
    juce::String state;
    juce::String fileUrl;
    juce::String message;
    bool hasCondition = false;
    juce::String conditionProfile{"off"};
    float conditionAmount = 0.0f;
};

struct LibraryResult {
    Status status = Status::Unexpected;
    juce::String email;
    std::vector<LibraryItem> items;
    juce::String message;
};

struct DownloadResult {
    Status status = Status::Unexpected;
    juce::MemoryBlock body;
    juce::String message;
};

struct CaptureResult {
    Status status = Status::Unexpected;
    juce::String id;
    juce::String message;
};

// Contenu d'usine : des presets officiels et les captures gratuites qu'ils jouent. Sans compte.
struct FactoryPreset {
    juce::String id;
    juce::String title;
    juce::String document;
};

struct FactoryResult {
    Status status = Status::Unexpected;
    juce::String version;
    std::vector<FactoryPreset> presets;
    std::vector<LibraryItem> captures;
    juce::String message;
};

// Un preset partagé sur spectradsp.com.
struct SharedPresetPack {
    juce::String id;
    juce::String title;
    bool free = false;
};

struct SharedPreset {
    juce::String id;
    juce::String title;
    juce::String description;
    juce::String authorName;
    juce::StringArray tags;
    juce::StringArray chain;
    juce::StringArray captureTitles;
    std::vector<SharedPresetPack> packs;
    bool official = false;
    int downloads = 0;
    juce::String pageUrl;
};

struct PresetListResult {
    Status status = Status::Unexpected;
    std::vector<SharedPreset> presets;
    juce::String message;
};

struct HttpResponse {
    int statusCode = 0;
    juce::MemoryBlock body;
};

class HttpTransport {
   public:
    virtual ~HttpTransport() = default;

    virtual HttpResponse send(const juce::String& method,
                              const juce::String& url,
                              const juce::String& jsonBody,
                              const juce::String& bearerToken) = 0;
};

class Client {
   public:
    explicit Client(std::shared_ptr<HttpTransport> transport = nullptr,
                    juce::String apiBaseUrl = baseUrl);

    LoginResult login(const juce::String& email, const juce::String& password) const;
    LoginResult submitCode(const juce::String& factorId,
                           const juce::String& challengeId,
                           const juce::String& code) const;
    LoginResult refresh(const juce::String& refreshToken) const;
    LibraryResult fetchLibrary(const juce::String& accessToken) const;
    LibraryResult loadLibrary(Session& session) const;
    // Reloads the saved session, renews it if the access token is expired, and
    // writes the new pair back. One caller at a time: a refresh token can only be used once.
    LibraryResult loadSavedSession(Session& session) const;
    DownloadResult download(const juce::String& fileUrl, const juce::String& accessToken) const;
    CaptureResult submitIrCapture(const juce::String& accessToken,
                                  const juce::String& title,
                                  const std::array<std::uint8_t, 32>& key,
                                  const juce::MemoryBlock& sealed) const;
    AmpJobResult createAmpJob(const juce::String& accessToken,
                              const juce::String& title,
                              const juce::String& kind = "amp") const;
    AmpTrainResult startAmpTrain(const juce::String& accessToken, const juce::String& captureId) const;
    TrainingCreditsResult fetchTrainingCredits(const juce::String& accessToken) const;
    AmpStatusResult ampStatus(const juce::String& accessToken, const juce::String& captureId) const;
    // La clé revient emballée pour le moteur de l'ordinateur nommé par deviceId.
    AmpStatusResult ampKey(const juce::String& accessToken,
                           const juce::String& captureId,
                           const juce::String& deviceId) const;

    static bool isSixDigitCode(const juce::String& code);

    FactoryResult fetchFactory() const;
    AmpStatusResult factoryKey(const juce::String& captureId, const juce::String& deviceId) const;

    // scope : "official", "community" ou "all". Public : pas besoin de compte pour regarder.
    PresetListResult listPresets(const juce::String& scope, const juce::String& query) const;
    DownloadResult downloadPreset(const juce::String& presetId) const;
    // Publie un preset au nom du compte. Le serveur refuse ceux qui jouent des captures privées.
    CaptureResult publishPreset(const juce::String& accessToken,
                                const juce::String& title,
                                const juce::String& description,
                                const juce::StringArray& tags,
                                const juce::String& document) const;

   private:
    std::shared_ptr<HttpTransport> _transport;
    juce::String _apiBaseUrl;

    juce::String resolveUrl(const juce::String& fileUrl) const;
    static bool sendBearerToken(const juce::String& absoluteUrl);
};

Status uploadSigned(const juce::String& signedUrl,
                    const void* data,
                    size_t size,
                    juce::String* failure = nullptr);

bool saveSession(const juce::File& file, const Session& session);
bool loadSession(const juce::File& file, Session& session);
void clearSession(const juce::File& file);
juce::File defaultSessionFile();
}  // namespace Marketplace
