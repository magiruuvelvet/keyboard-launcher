#pragma once

#include <cstddef>
#include <string_view>

// overwrites size bytes with zeros in a way the compiler keeps, even right before the memory is freed
void secret_wipe(void *bytes, std::size_t size);

// a heap buffer of fixed capacity for secret text, such as prompt input. its bytes are wiped
// whenever they are replaced and when the buffer goes. moves hand over the allocation and never
// copy the bytes, which a std::string's small buffer would.
// it isn't locked against swapping because Qt's text input keeps its own copies of the same text on its
// heap, out of reach for mlock, and those outlive this buffer. only encrypted swap covers them all
class SecretBuffer final {
    char *bytes = nullptr; // capacity + 1 bytes, NUL-terminated at size
    std::size_t capacity = 0;
    std::size_t size = 0;

    void release();

public:
    SecretBuffer() = default;
    ~SecretBuffer();

    // false when the allocation fails, which leaves the buffer without one
    bool allocate(std::size_t capacity);

    // false for text above the capacity or without an allocation, which keeps the content
    bool assign(std::string_view text);

    // NUL-terminated at its size, an empty string literal without an allocation
    std::string_view view() const;

    SecretBuffer(SecretBuffer &&other) noexcept;
    SecretBuffer &operator=(SecretBuffer &&other) noexcept;
    SecretBuffer(const SecretBuffer &) = delete;
    SecretBuffer &operator=(const SecretBuffer &) = delete;
};
