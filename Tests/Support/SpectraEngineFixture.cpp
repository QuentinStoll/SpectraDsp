#include <algorithm>
#include <new>

#include "spectra_dsp.h"

// Test-only ABI fixture. The payload is copied verbatim to exercise buffer ownership.
namespace {
bool unlocked = false;

int copyPayload(const uint8_t* input, size_t size, SpectraBuffer* output) {
    if (input == nullptr || size == 0 || output == nullptr) {
        return SPECTRA_ERR_INVALID;
    }
    output->data = new (std::nothrow) uint8_t[size];
    if (output->data == nullptr) {
        return SPECTRA_ERR_NOMEM;
    }
    std::copy_n(input, size, output->data);
    output->size = size;
    return SPECTRA_OK;
}
}  // namespace

int spectra_abi_version() {
#ifdef FIXTURE_WRONG_ABI
    return SPECTRA_ABI_VERSION + 1;
#else
    return SPECTRA_ABI_VERSION;
#endif
}

int spectra_session_unlock(const char* token) {
    unlocked = token != nullptr && token[0] != '\0';
    return unlocked ? SPECTRA_OK : SPECTRA_ERR_UNAUTHORIZED;
}

void spectra_session_lock() {
    unlocked = false;
}

int spectra_device_id(uint8_t* output, size_t size) {
    if (size != SPECTRA_DEVICE_ID_SIZE) {
        return SPECTRA_ERR_INVALID;
    }
    std::fill_n(output, size, uint8_t{0x42});
    return SPECTRA_OK;
}

int spectra_decrypt_model(const uint8_t* input, size_t size, SpectraBuffer* output) {
    return unlocked ? copyPayload(input, size, output) : SPECTRA_ERR_UNAUTHORIZED;
}

int spectra_decrypt_ir(const uint8_t* input, size_t size, SpectraBuffer* output) {
    return spectra_decrypt_model(input, size, output);
}

void spectra_buffer_free(SpectraBuffer* buffer) {
    delete[] buffer->data;
    *buffer = {};
}

int spectra_capture_begin(int) {
    return SPECTRA_ERR_UNSUPPORTED;
}

int spectra_capture_push(const float*, size_t) {
    return SPECTRA_ERR_UNSUPPORTED;
}

int spectra_capture_finish() {
    return SPECTRA_ERR_UNSUPPORTED;
}

int spectra_ir_prepare(double rate, float* sweep, size_t capacity, size_t* sweepFrames, size_t* recordFrames) {
    if (rate <= 0 || capacity < 2) {
        return SPECTRA_ERR_INVALID;
    }
    sweep[0] = 1.0f;
    sweep[1] = -1.0f;
    *sweepFrames = 2;
    *recordFrames = rate == 48000.0 ? 4 : 1;
    return SPECTRA_OK;
}

int spectra_ir_seal(const float* recorded, size_t frames, double rate, uint8_t* key, size_t size, SpectraBuffer* output) {
    if (size != SPECTRA_IR_KEY_SIZE) {
        return SPECTRA_ERR_INVALID;
    }
    std::fill_n(key, size, uint8_t{1});
    if (rate != 48000.0) {
        return SPECTRA_ERR_INVALID;
    }
    return copyPayload(reinterpret_cast<const uint8_t*>(recorded), frames * sizeof(float), output);
}

int spectra_ir_open(const uint8_t*, size_t keySize, const uint8_t* input, size_t size, SpectraBuffer* output) {
    return keySize == SPECTRA_IR_KEY_SIZE ? copyPayload(input, size, output) : SPECTRA_ERR_INVALID;
}

int spectra_model_open(const uint8_t* key, size_t keySize, const uint8_t* input, size_t size, SpectraBuffer* output) {
    return spectra_ir_open(key, keySize, input, size, output);
}
