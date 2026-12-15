#include "core/secret.h"

#include <cstring>
#include <new>
#include <utility>

void secret_wipe(void *bytes, std::size_t size) {
    // volatile keeps the stores from being elided as dead
    volatile unsigned char *p = static_cast<volatile unsigned char *>(bytes);
    for (std::size_t i = 0; i < size; ++i) {
        p[i] = 0;
    }
}

void SecretBuffer::release() {
    if (this->bytes != nullptr) {
        secret_wipe(this->bytes, this->size);
        delete[] this->bytes;
    }
    this->bytes = nullptr;
    this->capacity = 0;
    this->size = 0;
}

SecretBuffer::~SecretBuffer() {
    this->release();
}

bool SecretBuffer::allocate(std::size_t capacity) {
    this->release();
    this->bytes = new (std::nothrow) char[capacity + 1];
    if (this->bytes == nullptr) {
        return false;
    }
    this->bytes[0] = '\0';
    this->capacity = capacity;
    return true;
}

bool SecretBuffer::assign(std::string_view text) {
    if (this->bytes == nullptr || text.size() > this->capacity) {
        return false;
    }
    secret_wipe(this->bytes, this->size);
    if (!text.empty()) {
        std::memcpy(this->bytes, text.data(), text.size());
    }
    this->bytes[text.size()] = '\0';
    this->size = text.size();
    return true;
}

std::string_view SecretBuffer::view() const {
    return this->bytes != nullptr ? std::string_view{this->bytes, this->size} : std::string_view{""};
}

SecretBuffer::SecretBuffer(SecretBuffer &&other) noexcept
    : bytes(std::exchange(other.bytes, nullptr)),
      capacity(std::exchange(other.capacity, 0)),
      size(std::exchange(other.size, 0)) {}

SecretBuffer &SecretBuffer::operator=(SecretBuffer &&other) noexcept {
    if (this != &other) {
        this->release();
        this->bytes = std::exchange(other.bytes, nullptr);
        this->capacity = std::exchange(other.capacity, 0);
        this->size = std::exchange(other.size, 0);
    }
    return *this;
}
