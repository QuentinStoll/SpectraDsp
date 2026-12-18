#include "KeyVault.h"

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// dpapi.h uses the types of windows.h: it has to stay after it.
#include <dpapi.h>
#endif

namespace {
constexpr size_t kMaxSecretSize = 65536;

#if JUCE_WINDOWS
DATA_BLOB blobOf(const void* data, size_t size) {
    DATA_BLOB blob;
    blob.cbData = static_cast<DWORD>(size);
    blob.pbData = static_cast<BYTE*>(const_cast<void*>(data));
    return blob;
}

void release(DATA_BLOB& blob) {
    if (blob.pbData != nullptr) {
        SecureZeroMemory(blob.pbData, blob.cbData);
        LocalFree(blob.pbData);
    }
}
#else
constexpr size_t kHashSize = 32;
constexpr size_t kBlockSize = 64;

juce::MemoryBlock hmac(const juce::MemoryBlock& secret, const juce::MemoryBlock& message) {
    juce::MemoryBlock inner(kBlockSize, true);
    inner.copyFrom(secret.getData(), 0, juce::jmin(secret.getSize(), kBlockSize));
    juce::MemoryBlock outer(inner);
    for (size_t index = 0; index < kBlockSize; ++index) {
        inner[index] = static_cast<char>(inner[index] ^ 0x36);
        outer[index] = static_cast<char>(outer[index] ^ 0x5c);
    }
    inner.append(message.getData(), message.getSize());
    const auto first = juce::SHA256(inner.getData(), inner.getSize()).getRawData();
    outer.append(first.getData(), first.getSize());
    inner.fillWith(0);
    const auto result = juce::SHA256(outer.getData(), outer.getSize()).getRawData();
    outer.fillWith(0);
    return result;
}

juce::String machineId() {
#if JUCE_LINUX
    const auto id = juce::File("/etc/machine-id").loadFileAsString().trim();
    if (id.isNotEmpty()) {
        return id;
    }
#endif
    return juce::SystemStats::getUniqueDeviceID();
}

juce::MemoryBlock wrappingKey() {
    const auto machine = machineId();
    if (machine.isEmpty()) {
        return {};
    }
    const auto identity = machine + "\n" + juce::SystemStats::getLogonName();
    const juce::String domain{"Spectra key vault v1"};
    return hmac({domain.toRawUTF8(), domain.getNumBytesAsUTF8()}, {identity.toRawUTF8(), identity.getNumBytesAsUTF8()});
}

// Le vecteur dépend du secret et de son nom : il sert aussi à vérifier que rien n'a changé.
juce::MemoryBlock initialValue(const juce::MemoryBlock& wrap, const juce::String& label, const juce::MemoryBlock& secret) {
    juce::MemoryBlock message("iv", 3);
    message.append(label.toRawUTF8(), label.getNumBytesAsUTF8() + 1);
    message.append(secret.getData(), secret.getSize());
    const auto value = hmac(wrap, message);
    message.fillWith(0);
    return value;
}

void applyStream(const juce::MemoryBlock& wrap, const void* iv, juce::MemoryBlock& data) {
    juce::MemoryBlock stream;
    for (size_t index = 0; index < data.getSize(); ++index) {
        if (index % kHashSize == 0) {
            const auto block = juce::ByteOrder::swapIfBigEndian(static_cast<juce::uint32>(index / kHashSize));
            juce::MemoryBlock message("stream", 7);
            message.append(iv, kHashSize);
            message.append(&block, sizeof(block));
            stream = hmac(wrap, message);
        }
        data[index] = static_cast<char>(data[index] ^ stream[index % kHashSize]);
    }
    stream.fillWith(0);
}
#endif
}  // namespace

namespace KeyVault {

bool seal(const juce::MemoryBlock& secret, const juce::String& label, juce::MemoryBlock& sealed) {
    sealed.reset();
    if (secret.isEmpty() || secret.getSize() > kMaxSecretSize) {
        return false;
    }
#if JUCE_WINDOWS
    auto input = blobOf(secret.getData(), secret.getSize());
    auto entropy = blobOf(label.toRawUTF8(), label.getNumBytesAsUTF8());
    DATA_BLOB output{};
    if (CryptProtectData(&input, L"Spectra", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output) == 0) {
        return false;
    }
    sealed.replaceAll(output.pbData, output.cbData);
    release(output);
#else
    auto wrap = wrappingKey();
    if (wrap.isEmpty()) {
        return false;
    }
    sealed = initialValue(wrap, label, secret);
    juce::MemoryBlock body(secret);
    applyStream(wrap, sealed.getData(), body);
    sealed.append(body.getData(), body.getSize());
    wrap.fillWith(0);
#endif
    return true;
}

bool open(const juce::MemoryBlock& sealed, const juce::String& label, juce::MemoryBlock& secret) {
    secret.reset();
    if (sealed.isEmpty()) {
        return false;
    }
#if JUCE_WINDOWS
    auto input = blobOf(sealed.getData(), sealed.getSize());
    auto entropy = blobOf(label.toRawUTF8(), label.getNumBytesAsUTF8());
    DATA_BLOB output{};
    if (CryptUnprotectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output) == 0) {
        return false;
    }
    secret.replaceAll(output.pbData, output.cbData);
    release(output);
#else
    if (sealed.getSize() <= kHashSize || sealed.getSize() > kHashSize + kMaxSecretSize) {
        return false;
    }
    auto wrap = wrappingKey();
    if (wrap.isEmpty()) {
        return false;
    }
    juce::MemoryBlock body(static_cast<const char*>(sealed.getData()) + kHashSize, sealed.getSize() - kHashSize);
    applyStream(wrap, sealed.getData(), body);
    const auto expected = initialValue(wrap, label, body);
    if (std::memcmp(expected.getData(), sealed.getData(), kHashSize) == 0) {
        secret = body;
    }
    body.fillWith(0);
    wrap.fillWith(0);
#endif
    return !secret.isEmpty();
}

}  // namespace KeyVault
