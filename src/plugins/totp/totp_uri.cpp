#include "plugins/totp/totp_uri.h"

#include "core/str.h"
#include "plugins/totp/totp_secret.h"

#include <sodium.h>

#include <string>
#include <vector>

namespace {

struct uri_param final {
    std::string_view name;
    std::string_view raw_value;
};

s32 hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }

    const char lower = str_ascii_lower(c);
    if (lower >= 'a' && lower <= 'f') {
        return lower - 'a' + 10;
    }

    return -1;
}

// '+' stays itself, the Key Uri Format is no form encoding
bool percent_decode(std::string_view in, std::string *out) {
    out->clear();
    out->reserve(in.size()); // no reallocation, which would leave a copy of a secret behind

    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '%') {
            out->push_back(in[i]);
            continue;
        }

        if (i + 2 >= in.size()) {
            return false;
        }

        const s32 high = hex_value(in[i + 1]);
        const s32 low = hex_value(in[i + 2]);

        if (high < 0 || low < 0) {
            return false;
        }
        out->push_back(static_cast<char>(high << 4 | low));
        i += 2;
    }

    return true;
}

void wipe(std::string *text) {
    sodium_memzero(text->data(), text->size());
    text->clear();
}

// unreserved characters of RFC 3986 stay, every other byte becomes an escape
void append_percent_encoded(std::string *out, std::string_view text) {
    constexpr char HEX[] = "0123456789ABCDEF";
    for (const char c : text) {
        if (str_ascii_alpha(c) || str_ascii_digit(c) || c == '-' || c == '.' || c == '_' || c == '~') {
            out->push_back(c);
            continue;
        }
        const u8 byte = static_cast<u8>(c);
        out->push_back('%');
        out->push_back(HEX[byte >> 4]);
        out->push_back(HEX[byte & 0x0f]);
    }
}

const uri_param *find_param(const std::vector<uri_param> &params, std::string_view name) {
    for (const uri_param &param : params) {
        if (param.name == name) {
            return &param;
        }
    }

    return nullptr;
}

// the decoded value of a parameter whose escapes were checked before
void decoded(const uri_param *param, std::string *out) {
    percent_decode(param->raw_value, out);
}

// algorithm, digits and period of the URI's format
totp_uri_status read_params(const std::vector<uri_param> &params, totp_params *out) {
    const uri_param *algorithm = find_param(params, "algorithm");
    const uri_param *digits = find_param(params, "digits");
    const uri_param *period = find_param(params, "period");
    const bool steam = out->format == TOTP_FORMAT_STEAM;
    std::string value;

    out->algorithm = TOTP_ALGORITHM_SHA1;
    if (algorithm != nullptr) {
        decoded(algorithm, &value);
        if (!totp_uri_algorithm(value, &out->algorithm) || (steam && out->algorithm != TOTP_ALGORITHM_SHA1)) {
            return totp_uri_status::invalid_algorithm;
        }
    }

    out->digits = steam ? TOTP_STEAM_DIGITS : TOTP_DEFAULT_DIGITS;
    if (digits != nullptr) {
        decoded(digits, &value);
        u32 parsed = 0;
        const bool in_range = totp_uri_number(value, TOTP_MAX_DIGITS, &parsed) &&
                              (steam ? parsed == TOTP_STEAM_DIGITS : parsed >= TOTP_MIN_DIGITS);
        if (!in_range) {
            return totp_uri_status::invalid_digits;
        }
        out->digits = static_cast<u8>(parsed);
    }

    out->period = steam ? TOTP_STEAM_PERIOD : TOTP_DEFAULT_PERIOD;
    if (period != nullptr) {
        decoded(period, &value);
        u32 parsed = 0;
        if (!totp_uri_number(value, TOTP_MAX_PERIOD, &parsed) || (steam && parsed != TOTP_STEAM_PERIOD)) {
            return totp_uri_status::invalid_period;
        }
        out->period = parsed;
    }

    return totp_uri_status::ok;
}

} // namespace

bool totp_uri_number(std::string_view text, u32 max, u32 *out) {
    if (text.empty() || text.size() > 10) {
        return false;
    }

    u64 value = 0;

    for (const char c : text) {
        if (!str_ascii_digit(c)) {
            return false;
        }
        value = value * 10 + static_cast<u64>(c - '0');
    }

    if (value < 1 || value > max) {
        return false;
    }

    *out = static_cast<u32>(value);
    return true;
}

bool totp_uri_algorithm(std::string_view text, u8 *out) {
    if (str_ascii_iequal(text, "SHA1")) {
        *out = TOTP_ALGORITHM_SHA1;
    } else if (str_ascii_iequal(text, "SHA256")) {
        *out = TOTP_ALGORITHM_SHA256;
    } else if (str_ascii_iequal(text, "SHA512")) {
        *out = TOTP_ALGORITHM_SHA512;
    } else {
        return false;
    }

    return true;
}

std::string totp_uri_format(std::string_view label, const totp_params &params, std::span<const u8> secret) {
    constexpr std::string_view PREFIX = "otpauth://totp/";
    constexpr std::size_t PARAMS_BOUND = 96; // every parameter at its longest, names and separators included
    const std::size_t secret_len = totp_base32_size(secret.size());

    // reserved up front: a reallocation would leave a copy of the secret behind
    std::string out;
    out.reserve(PREFIX.size() + label.size() * 3 + secret_len + PARAMS_BOUND);
    out.append(PREFIX);
    append_percent_encoded(&out, label);
    out.append("?secret=");
    const std::size_t at = out.size();
    out.resize(at + secret_len);
    totp_base32_encode(secret, out.data() + at);
    out.append("&algorithm=").append(totp_algorithm_name(params.algorithm));
    out.append("&digits=").append(std::to_string(params.digits));
    out.append("&period=").append(std::to_string(params.period));

    if (params.format == TOTP_FORMAT_STEAM) {
        out.append("&encoder=steam");
    }

    return out;
}

totp_uri_status totp_uri_parse(
    std::string_view uri, bool force_steam, totp_params *params, std::span<u8> secret, std::size_t *secret_len) {
    const std::size_t colon = uri.find(':');

    if (colon == std::string_view::npos || !str_ascii_iequal(uri.substr(0, colon), "otpauth")) {
        return totp_uri_status::unknown_scheme;
    }

    std::string_view rest = uri.substr(colon + 1);
    if (!rest.starts_with("//")) {
        return totp_uri_status::malformed;
    }
    rest.remove_prefix(2);

    const std::size_t type_end = rest.find_first_of("/?");
    const std::string_view type = rest.substr(0, type_end);
    const bool type_steam = str_ascii_iequal(type, "steam");
    if (!type_steam && !str_ascii_iequal(type, "totp")) {
        return totp_uri_status::unsupported_type;
    }

    // the label path is ignored, a fragment ends the query
    std::string_view query;
    const std::size_t question = rest.find('?');
    if (question != std::string_view::npos) {
        query = rest.substr(question + 1);
        query = query.substr(0, query.find('#'));
    }

    std::vector<uri_param> list;
    while (!query.empty()) {
        const std::size_t amp = query.find('&');
        const std::string_view piece = query.substr(0, amp);
        query = amp == std::string_view::npos ? std::string_view{} : query.substr(amp + 1);
        if (piece.empty()) {
            continue;
        }

        const std::size_t eq = piece.find('=');
        uri_param param{piece.substr(0, eq), eq == std::string_view::npos ? std::string_view{} : piece.substr(eq + 1)};
        if (find_param(list, param.name) != nullptr) {
            return totp_uri_status::repeated_parameter;
        }
        list.push_back(param);
    }

    // escapes are checked in every value, ignored parameters included
    std::string value;
    for (const uri_param &param : list) {
        const bool ok = percent_decode(param.raw_value, &value);
        wipe(&value);
        if (!ok) {
            return totp_uri_status::bad_escape;
        }
    }

    totp_params out{};
    out.format = type_steam || force_steam ? TOTP_FORMAT_STEAM : TOTP_FORMAT_DECIMAL;
    if (const uri_param *encoder = find_param(list, "encoder"); encoder != nullptr) {
        decoded(encoder, &value);
        if (!str_ascii_iequal(value, "steam")) {
            return totp_uri_status::unknown_encoder;
        }
        out.format = TOTP_FORMAT_STEAM;
    }

    if (const totp_uri_status status = read_params(list, &out); status != totp_uri_status::ok) {
        return status;
    }

    const uri_param *secret_param = find_param(list, "secret");
    if (secret_param == nullptr) {
        return totp_uri_status::missing_secret;
    }

    decoded(secret_param, &value);
    std::size_t len = 0;
    const bool secret_ok = totp_base32_decode(value, secret, &len) && len <= TOTP_MAX_SECRET;
    wipe(&value);

    if (!secret_ok) {
        sodium_memzero(secret.data(), len);
        return totp_uri_status::invalid_secret;
    }

    *params = out;
    *secret_len = len;
    return totp_uri_status::ok;
}

std::string_view totp_uri_status_text(totp_uri_status status) {
    switch (status) {
        case totp_uri_status::ok:
            return "The URI is valid.";
        case totp_uri_status::unknown_scheme:
            return "The URI's scheme is not otpauth.";
        case totp_uri_status::unsupported_type:
            return "Only the otpauth types totp and steam are supported.";
        case totp_uri_status::malformed:
            return "The URI is malformed.";
        case totp_uri_status::repeated_parameter:
            return "The URI repeats a parameter.";
        case totp_uri_status::bad_escape:
            return "The URI holds a malformed percent escape.";
        case totp_uri_status::missing_secret:
            return "The URI has no secret.";
        case totp_uri_status::invalid_secret:
            return "The URI's secret is not valid Base32.";
        case totp_uri_status::unknown_encoder:
            return "The URI's encoder is not steam.";
        case totp_uri_status::invalid_algorithm:
            return "The URI's algorithm is not supported for its format.";
        case totp_uri_status::invalid_digits:
            return "The URI's digit count is not supported for its format.";
        case totp_uri_status::invalid_period:
            return "The URI's period is not supported for its format.";
        default:
            return "The URI is refused.";
    }
}
