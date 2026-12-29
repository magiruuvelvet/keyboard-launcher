#include "core/lock.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/str.h"
#include "core/types.h"
#include "core/utf8.h"
#include "plugins/shared/plugin_file.h"
#include "plugins/totp/totp_db.h"
#include "plugins/totp/totp_otp.h"
#include "plugins/totp/totp_secret.h"
#include "plugins/totp/totp_uri.h"
#include "tools/totp/totp_icons.h"

#include <sodium.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <termios.h>
#include <unistd.h>

// the header wraps its declaration in the <sys/cdefs.h> macros of glibc and the BSDs, which musl lacks
#ifndef __BEGIN_DECLS
#define __BEGIN_DECLS extern "C" {
#define __END_DECLS }
#endif
#include <wcwidth/wcwidth.h>

namespace {

constexpr int EXIT_OK = 0;
constexpr int EXIT_ERROR = 1;
constexpr int EXIT_USAGE = 2;

constexpr std::string_view TOOL_NAME = "kbd-launcher-totp";
constexpr std::string_view DEFAULT_DATABASE = "totp.kltotp"; // in the config directory, as the plugin's default

// a 1024-byte secret takes 1639 Base32 characters, a URI adds its label and parameters
constexpr std::size_t INPUT_LIMIT = 8192;

constexpr std::string_view USAGE =
    "usage: kbd-launcher-totp [--database PATH] [--passphrase-fd N] <command> [options] [--] [LABEL]\n"
    "\n"
    "  init\n"
    "  add LABEL [--secret-fd N] [--steam] [--algorithm NAME] [--digits N] [--period SECONDS]\n"
    "            [--icon NAME | --file PATH | --glyph TEXT]\n"
    "  edit LABEL [--label TEXT] [--algorithm NAME] [--digits N] [--period SECONDS]\n"
    "             [--icon NAME | --file PATH | --glyph TEXT | --no-image] [--obsolete | --no-obsolete]\n"
    "  remove LABEL\n"
    "  list\n"
    "  passwd\n"
    "  export [--force]\n";

// bits, which lets an option state the commands that take it
enum {
    COMMAND_NONE = 0,
    COMMAND_INIT = 1 << 0,
    COMMAND_ADD = 1 << 1,
    COMMAND_EDIT = 1 << 2,
    COMMAND_REMOVE = 1 << 3,
    COMMAND_LIST = 1 << 4,
    COMMAND_PASSWD = 1 << 5,
    COMMAND_EXPORT = 1 << 6,
};

constexpr u32 COMMANDS_WITH_LABEL = COMMAND_ADD | COMMAND_EDIT | COMMAND_REMOVE;

// the image options, which exclude each other
enum {
    IMAGE_UNCHANGED = 0,
    IMAGE_REMOVE,
    IMAGE_ICON,
    IMAGE_FILE,
    IMAGE_GLYPH,
};

// --obsolete and --no-obsolete, which exclude each other
enum {
    OBSOLETE_UNCHANGED = 0,
    OBSOLETE_SET,
    OBSOLETE_CLEAR,
};

struct options final {
    std::string database;
    int passphrase_fd = -1;
    int secret_fd = -1;
    u32 command = COMMAND_NONE;
    std::string label;
    bool has_label = false;
    std::string new_label;
    bool has_new_label = false;
    u32 image = IMAGE_UNCHANGED;
    std::string image_value;
    u32 obsolete = OBSOLETE_UNCHANGED;
    bool steam = false;
    bool force = false;

    // decimal parameters given as options, already checked against section 4's values
    bool has_algorithm = false;
    bool has_digits = false;
    bool has_period = false;
    totp_params params;
};

void report(std::string_view message) {
    std::string line{TOOL_NAME};
    line += ": ";
    log_append_escaped(&line, message);
    line += '\n';
    std::fwrite(line.data(), 1, line.size(), stderr);
}

int usage_error(std::string_view message) {
    report(message);
    std::fwrite(USAGE.data(), 1, USAGE.size(), stderr);
    return EXIT_USAGE;
}

// the status sentence with the database path in place of {path}
std::string status_message(totp_db_status status, std::string_view path, std::string_view detail = {}) {
    constexpr std::string_view PLACEHOLDER = "{path}";
    std::string out{totp_db_status_text(status)};
    if (const std::size_t at = out.find(PLACEHOLDER); at != std::string::npos) {
        out.replace(at, PLACEHOLDER.size(), path);
    }
    if (!detail.empty()) {
        out.append(": ").append(detail);
    }
    return out;
}

bool parse_fd(std::string_view text, int *out) {
    if (text.empty() || text.size() > 9) {
        return false;
    }
    int value = 0;
    for (const char c : text) {
        if (!str_ascii_digit(c)) {
            return false;
        }
        value = value * 10 + (c - '0');
    }
    *out = value;
    return true;
}

u32 command_of(std::string_view word) {
    constexpr struct {
        std::string_view word;
        u32 command;
    } COMMANDS[] = {
        {"init", COMMAND_INIT},
        {"add", COMMAND_ADD},
        {"edit", COMMAND_EDIT},
        {"remove", COMMAND_REMOVE},
        {"list", COMMAND_LIST},
        {"passwd", COMMAND_PASSWD},
        {"export", COMMAND_EXPORT},
    };

    for (const auto &entry : COMMANDS) {
        if (entry.word == word) {
            return entry.command;
        }
    }
    return COMMAND_NONE;
}

// the value following an option, advancing past it. false after reporting a usage error
bool option_value(std::span<char *const> args, std::size_t *i, std::string *out) {
    if (*i + 1 >= args.size()) {
        usage_error(std::string{args[*i]} + " needs a value");
        return false;
    }
    *i += 1;
    *out = args[*i];
    return true;
}

bool set_image(options *opt, u32 image, std::string value) {
    if (opt->image != IMAGE_UNCHANGED) {
        usage_error("--icon, --file, --glyph and --no-image exclude each other");
        return false;
    }
    opt->image = image;
    opt->image_value = std::move(value);
    return true;
}

// one command option at args[*i], advancing past its value. false after reporting a usage error
bool parse_command_option(std::span<char *const> args, std::size_t *i, options *opt) {
    const std::string_view name = args[*i];
    const auto taken_by = [opt, name](u32 commands) {
        if ((opt->command & commands) == 0) {
            usage_error(std::string{name} + " does not apply to this command");
            return false;
        }
        return true;
    };
    std::string value;

    if (name == "--label") {
        if (!taken_by(COMMAND_EDIT) || !option_value(args, i, &opt->new_label)) {
            return false;
        }
        opt->has_new_label = true;
        return true;
    }

    if (name == "--icon" || name == "--file" || name == "--glyph") {
        if (!taken_by(COMMAND_ADD | COMMAND_EDIT) || !option_value(args, i, &value)) {
            return false;
        }
        // a value with '/' is a path, as in the plugins' icon settings
        const bool is_path = value.find('/') != std::string::npos;
        const u32 image = name == "--glyph" ? IMAGE_GLYPH : name == "--file" || is_path ? IMAGE_FILE : IMAGE_ICON;
        return set_image(opt, image, std::move(value));
    }

    if (name == "--no-image") {
        return taken_by(COMMAND_EDIT) && set_image(opt, IMAGE_REMOVE, {});
    }

    if (name == "--obsolete" || name == "--no-obsolete") {
        if (!taken_by(COMMAND_EDIT)) {
            return false;
        }
        if (opt->obsolete != OBSOLETE_UNCHANGED) {
            usage_error("--obsolete and --no-obsolete exclude each other");
            return false;
        }
        opt->obsolete = name == "--obsolete" ? OBSOLETE_SET : OBSOLETE_CLEAR;
        return true;
    }

    if (name == "--steam") {
        opt->steam = true;
        return taken_by(COMMAND_ADD);
    }

    if (name == "--force") {
        opt->force = true;
        return taken_by(COMMAND_EXPORT);
    }

    if (name == "--secret-fd") {
        if (!taken_by(COMMAND_ADD) || !option_value(args, i, &value)) {
            return false;
        }
        if (!parse_fd(value, &opt->secret_fd)) {
            usage_error("--secret-fd needs a file descriptor number");
            return false;
        }
        return true;
    }

    if (name == "--algorithm") {
        if (!taken_by(COMMAND_ADD | COMMAND_EDIT) || !option_value(args, i, &value)) {
            return false;
        }
        if (!totp_uri_algorithm(value, &opt->params.algorithm)) {
            usage_error("--algorithm is SHA1, SHA256 or SHA512");
            return false;
        }
        opt->has_algorithm = true;
        return true;
    }

    if (name == "--digits") {
        u32 digits = 0;
        if (!taken_by(COMMAND_ADD | COMMAND_EDIT) || !option_value(args, i, &value)) {
            return false;
        }
        if (!totp_uri_number(value, TOTP_MAX_DIGITS, &digits) || digits < TOTP_MIN_DIGITS) {
            usage_error("--digits is a number from 6 to 10");
            return false;
        }
        opt->params.digits = static_cast<u8>(digits);
        opt->has_digits = true;
        return true;
    }

    if (name == "--period") {
        if (!taken_by(COMMAND_ADD | COMMAND_EDIT) || !option_value(args, i, &value)) {
            return false;
        }
        if (!totp_uri_number(value, TOTP_MAX_PERIOD, &opt->params.period)) {
            usage_error("--period is a number of seconds from 1 to 86400");
            return false;
        }
        opt->has_period = true;
        return true;
    }

    usage_error("unknown option " + std::string{name});
    return false;
}

bool has_decimal_options(const options &opt) {
    return opt.has_algorithm || opt.has_digits || opt.has_period;
}

// false after reporting a usage error
bool parse_args(std::span<char *const> args, options *opt) {
    std::size_t i = 1;
    bool has_database = false;
    std::string value;

    for (; i < args.size() && std::string_view{args[i]}.starts_with("--"); ++i) {
        const std::string_view name = args[i];
        if (name == "--database" && !has_database) {
            if (!option_value(args, &i, &opt->database)) {
                return false;
            }
            if (opt->database.empty()) {
                usage_error("--database needs a path");
                return false;
            }
            has_database = true;
        } else if (name == "--passphrase-fd" && opt->passphrase_fd < 0) {
            if (!option_value(args, &i, &value)) {
                return false;
            }
            if (!parse_fd(value, &opt->passphrase_fd)) {
                usage_error("--passphrase-fd needs a file descriptor number");
                return false;
            }
        } else {
            usage_error("unknown or repeated option " + std::string{name} + " before the command");
            return false;
        }
    }

    if (i >= args.size()) {
        usage_error("no command given");
        return false;
    }

    opt->command = command_of(args[i]);
    if (opt->command == COMMAND_NONE) {
        usage_error("unknown command " + std::string{args[i]});
        return false;
    }

    bool operands_only = false;
    for (++i; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (!operands_only && arg == "--") {
            operands_only = true;
            continue;
        }
        if (!operands_only && arg.starts_with("-") && arg.size() > 1) {
            if (!parse_command_option(args, &i, opt)) {
                return false;
            }
            continue;
        }
        if (opt->has_label || (opt->command & COMMANDS_WITH_LABEL) == 0) {
            usage_error("unexpected argument " + std::string{arg});
            return false;
        }
        opt->label = arg;
        opt->has_label = true;
    }

    if ((opt->command & COMMANDS_WITH_LABEL) != 0 && !opt->has_label) {
        usage_error("the command needs a LABEL");
        return false;
    }

    if (opt->steam && has_decimal_options(*opt)) {
        usage_error("--algorithm, --digits and --period don't apply to the Steam format");
        return false;
    }

    if (opt->command == COMMAND_EDIT &&
        !opt->has_new_label &&
        opt->image == IMAGE_UNCHANGED &&
        opt->obsolete == OBSOLETE_UNCHANGED &&
        !has_decimal_options(*opt)) {
        usage_error("edit needs at least one change");
        return false;
    }

    return true;
}

// a line of secret input in guarded memory
struct secret_line final {
    SecureBuffer buffer;
    std::size_t len = 0;

    std::string_view view() const {
        // the buffer's bytes viewed as the text that was read
        return std::string_view{reinterpret_cast<const char *>(this->buffer.data()), this->len};
    }
};

// reads up to the first newline or the end, one byte at a time, which leaves the rest for a
// following read from the same descriptor
bool read_line(int fd, std::string_view what, secret_line *out) {
    if (!out->buffer.allocate(INPUT_LIMIT)) {
        report("cannot allocate guarded memory for the " + std::string{what});
        return false;
    }
    out->len = 0;

    for (;;) {
        u8 byte = 0;
        const ssize_t n = ::read(fd, &byte, 1);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            report("cannot read the " + std::string{what} + ": " + std::strerror(errno));
            return false;
        }
        if (n == 0 || byte == '\n') {
            return true;
        }
        if (out->len == out->buffer.size()) {
            report("the " + std::string{what} + " is longer than " + std::to_string(INPUT_LIMIT) + " bytes");
            return false;
        }
        out->buffer.data()[out->len++] = byte;
    }
}

// the terminal state a signal during echo-off input restores before the default action runs
int echo_off_fd = -1;
termios echo_saved{};
constexpr int ECHO_SIGNALS[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT};
constexpr std::size_t ECHO_SIGNAL_COUNT = sizeof(ECHO_SIGNALS) / sizeof(ECHO_SIGNALS[0]);

void restore_echo_and_raise(int sig) {
    ::tcsetattr(echo_off_fd, TCSAFLUSH, &echo_saved);
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

bool write_tty(int fd, std::string_view text) {
    while (!text.empty()) {
        const ssize_t n = ::write(fd, text.data(), text.size());
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        text.remove_prefix(static_cast<std::size_t>(n));
    }
    return true;
}

bool read_tty_line(std::string_view prompt, std::string_view what, secret_line *out) {
    const int fd = ::open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (fd < 0) {
        report("cannot open /dev/tty for the " + std::string{what} + ": " + std::strerror(errno));
        return false;
    }
    const auto fd_guard = scope_guard{[fd] {
        ::close(fd);
    }};

    termios saved{};
    if (::tcgetattr(fd, &saved) != 0 || !write_tty(fd, prompt)) {
        report("cannot prompt on /dev/tty: " + std::string{std::strerror(errno)});
        return false;
    }

    termios quiet = saved;
    quiet.c_lflag &= ~static_cast<tcflag_t>(ECHO);
    quiet.c_lflag |= ECHONL;

    echo_off_fd = fd;
    echo_saved = saved;
    struct sigaction previous[ECHO_SIGNAL_COUNT] = {};
    struct sigaction action = {};
    action.sa_handler = restore_echo_and_raise;
    sigemptyset(&action.sa_mask);
    for (std::size_t i = 0; i < ECHO_SIGNAL_COUNT; ++i) {
        ::sigaction(ECHO_SIGNALS[i], &action, &previous[i]);
    }

    bool ok = ::tcsetattr(fd, TCSAFLUSH, &quiet) == 0;
    if (!ok) {
        report("cannot turn off echo on /dev/tty: " + std::string{std::strerror(errno)});
    }
    ok = ok && read_line(fd, what, out);

    ::tcsetattr(fd, TCSAFLUSH, &saved);
    for (std::size_t i = 0; i < ECHO_SIGNAL_COUNT; ++i) {
        ::sigaction(ECHO_SIGNALS[i], &previous[i], nullptr);
    }
    echo_off_fd = -1;
    return ok;
}

// from fd, or from /dev/tty with echo off when fd is negative
bool read_input(int fd, std::string_view prompt, std::string_view what, secret_line *out) {
    return fd >= 0 ? read_line(fd, what, out) : read_tty_line(prompt, what, out);
}

// a passphrase for a new key: once from the descriptor, or twice from the terminal
bool read_new_passphrase(const options &opt, std::string_view prompt, secret_line *out) {
    if (!read_input(opt.passphrase_fd, prompt, "passphrase", out)) {
        return false;
    }
    if (out->len == 0) {
        report("the passphrase is empty");
        return false;
    }
    if (opt.passphrase_fd >= 0) {
        return true;
    }

    secret_line repeated;
    if (!read_tty_line("Repeat the passphrase: ", "passphrase", &repeated)) {
        return false;
    }
    if (repeated.len != out->len || sodium_memcmp(repeated.buffer.data(), out->buffer.data(), out->len) != 0) {
        report("the passphrases differ");
        return false;
    }
    return true;
}

// a decrypted database with the key it was decrypted under
struct opened_db final {
    totp_header header;
    SecureBuffer key;
    totp_db db;
};

bool lock_database(const std::string &database, lock_ptr *lock) {
    std::string error;
    switch (lock_acquire(database + ".lock", lock, &error)) {
        case lock_status::acquired:
            return true;
        case lock_status::held:
            report("another process is changing " + database);
            return false;
        case lock_status::failed:
        default:
            report(error);
            return false;
    }
}

// reads the database file and its header. false after reporting
bool load_database(const std::string &database, std::vector<u8> *bytes, totp_header *header) {
    plugin_file_id id;
    std::string cause;
    switch (plugin_file_read(database, bytes, &id, &cause)) {
        case plugin_file_status::ok:
            break;
        case plugin_file_status::missing: {
            std::string command{TOOL_NAME};
            command += " --database ";
            str_append_shell_word(&command, database);
            command += " init";
            report("no database exists at " + database + ", create it with " + command);
            return false;
        }
        case plugin_file_status::failed:
        default:
            report(status_message(totp_db_status::read_failed, database, cause));
            return false;
    }

    const totp_db_status status = totp_db_parse_header(*bytes, header);
    if (status != totp_db_status::ok) {
        report(status_message(status, database));
        return false;
    }
    return true;
}

bool unlock_database(
    const std::string &database, std::span<const u8> bytes, const totp_header &header, std::string_view passphrase,
    opened_db *out) {
    totp_db_status status = totp_db_derive_key(passphrase, header, &out->key);
    std::string detail;
    if (status == totp_db_status::ok) {
        status = totp_db_decrypt(bytes, header, out->key, &out->db, &detail);
    }
    if (status != totp_db_status::ok) {
        report(status_message(status, database, detail));
        return false;
    }
    out->header = header;
    return true;
}

// load, passphrase and unlock in one, for commands without further input
bool open_database(const options &opt, opened_db *out) {
    std::vector<u8> bytes;
    totp_header header;
    secret_line passphrase;
    return load_database(opt.database, &bytes, &header) &&
           read_input(opt.passphrase_fd, "Passphrase: ", "passphrase", &passphrase) &&
           unlock_database(opt.database, bytes, header, passphrase.view(), out);
}

bool write_database(
    const std::string &database, const totp_header &header, const SecureBuffer &key,
    std::span<const totp_entry> entries) {
    std::vector<u8> file;
    std::string detail;
    const totp_db_status status = totp_db_encrypt(header, key, entries, &file, &detail);
    if (status != totp_db_status::ok) {
        report(status_message(status, database, detail));
        return false;
    }

    std::string cause;
    if (!plugin_file_replace(database, file, &cause)) {
        report(status_message(totp_db_status::write_failed, database, cause));
        return false;
    }
    return true;
}

std::vector<totp_entry>::iterator find_entry(std::vector<totp_entry> *entries, std::string_view label) {
    return std::find_if(entries->begin(), entries->end(), [label](const totp_entry &entry) {
        return entry.label == label;
    });
}

// applies the image options to entry and validates it. a file is placed in the icons directory
// only once everything else passed, which leaves the directory alone for a refused entry. image
// holds the image text the entry points to. false after reporting
bool finish_entry(const options &opt, totp_entry *entry, std::string *image) {
    switch (opt.image) {
        case IMAGE_REMOVE:
        case IMAGE_FILE:
            entry->image_kind = TOTP_IMAGE_NONE;
            entry->image = {};
            break;
        case IMAGE_ICON:
        case IMAGE_GLYPH:
            *image = opt.image_value;
            entry->image_kind = opt.image == IMAGE_ICON ? TOTP_IMAGE_ICON : TOTP_IMAGE_TEXT;
            entry->image = *image;
            break;
        case IMAGE_UNCHANGED:
        default:
            break;
    }

    std::string detail;
    if (!totp_entry_valid(*entry, &detail)) {
        report("the entry is refused: " + detail);
        return false;
    }

    if (opt.image != IMAGE_FILE) {
        return true;
    }

    std::string error;
    if (!totp_icons_place(opt.database, opt.image_value, image, &error)) {
        report(error);
        return false;
    }
    entry->image_kind = TOTP_IMAGE_FILE;
    entry->image = *image;
    return true;
}

int run_init(const options &opt) {
    std::string error;
    if (!paths_make_dirs(plugin_file_dir(opt.database), &error)) {
        report(error);
        return EXIT_ERROR;
    }

    lock_ptr lock;
    if (!lock_database(opt.database, &lock)) {
        return EXIT_ERROR;
    }

    plugin_file_id id;
    std::string cause;
    switch (plugin_file_stat(opt.database, &id, &cause)) {
        case plugin_file_status::missing:
            break;
        case plugin_file_status::ok:
            report(opt.database + " already exists");
            return EXIT_ERROR;
        case plugin_file_status::failed:
        default:
            report("cannot inspect " + opt.database + ": " + cause);
            return EXIT_ERROR;
    }

    secret_line passphrase;
    if (!read_new_passphrase(opt, "Passphrase: ", &passphrase)) {
        return EXIT_ERROR;
    }

    totp_header header;
    SecureBuffer key;
    totp_db_status status = totp_db_new_header(TOTP_DEFAULT_OPS_LIMIT, TOTP_DEFAULT_MEM_LIMIT_KIB, &header);
    if (status == totp_db_status::ok) {
        status = totp_db_derive_key(passphrase.view(), header, &key);
    }
    if (status != totp_db_status::ok) {
        report(status_message(status, opt.database));
        return EXIT_ERROR;
    }

    return write_database(opt.database, header, key, {}) ? EXIT_OK : EXIT_ERROR;
}

// reads the URI or secret of add into params and secret. returns an exit code
int read_new_secret(const options &opt, totp_params *params, SecureBuffer *secret, std::size_t *secret_len) {
    secret_line input;
    if (!read_input(opt.secret_fd, "otpauth URI or secret: ", "secret", &input) || !secret->allocate(TOTP_MAX_SECRET)) {
        return EXIT_ERROR;
    }
    const std::string_view text = input.view();
    const std::span<u8> out{secret->data(), secret->size()};
    constexpr std::string_view SCHEME = "otpauth:";

    if (text.size() >= SCHEME.size() && str_ascii_iequal(text.substr(0, SCHEME.size()), SCHEME)) {
        if (has_decimal_options(opt)) {
            return usage_error("--algorithm, --digits and --period don't apply to a URI");
        }
        const totp_uri_status status = totp_uri_parse(text, opt.steam, params, out, secret_len);
        if (status != totp_uri_status::ok) {
            report(totp_uri_status_text(status));
            return EXIT_ERROR;
        }
        return EXIT_OK;
    }

    if (opt.steam) {
        if (!totp_base64_decode(text, out, secret_len)) {
            report("the secret is not Base64 of 1 to 1024 bytes");
            return EXIT_ERROR;
        }
        params->format = TOTP_FORMAT_STEAM;
        params->algorithm = TOTP_ALGORITHM_SHA1;
        params->digits = TOTP_STEAM_DIGITS;
        params->period = TOTP_STEAM_PERIOD;
        return EXIT_OK;
    }

    if (!totp_base32_decode(text, out, secret_len)) {
        report("the secret is not Base32 of 1 to 1024 bytes");
        return EXIT_ERROR;
    }
    *params = opt.params;
    params->format = TOTP_FORMAT_DECIMAL;
    return EXIT_OK;
}

int run_add(const options &opt) {
    // the secret is asked for only once the passphrase and the label passed
    lock_ptr lock;
    opened_db opened;
    if (!lock_database(opt.database, &lock) || !open_database(opt, &opened)) {
        return EXIT_ERROR;
    }

    std::vector<totp_entry> &entries = opened.db.entries;
    if (find_entry(&entries, opt.label) != entries.end()) {
        report("an entry labeled " + opt.label + " exists");
        return EXIT_ERROR;
    }

    totp_entry entry;
    SecureBuffer secret;
    std::size_t secret_len = 0;
    if (const int code = read_new_secret(opt, &entry.params, &secret, &secret_len); code != EXIT_OK) {
        return code;
    }
    entry.label = opt.label;
    entry.secret = std::span<const u8>{secret.data(), secret_len};

    std::string image;
    if (!finish_entry(opt, &entry, &image)) {
        return EXIT_ERROR;
    }
    entries.push_back(entry);
    return write_database(opt.database, opened.header, opened.key, entries) ? EXIT_OK : EXIT_ERROR;
}

int run_edit(const options &opt) {
    lock_ptr lock;
    opened_db opened;
    if (!lock_database(opt.database, &lock) || !open_database(opt, &opened)) {
        return EXIT_ERROR;
    }

    std::vector<totp_entry> &entries = opened.db.entries;
    const auto found = find_entry(&entries, opt.label);
    if (found == entries.end()) {
        report("no entry labeled " + opt.label);
        return EXIT_ERROR;
    }

    if (found->params.format == TOTP_FORMAT_STEAM && has_decimal_options(opt)) {
        return usage_error("--algorithm, --digits and --period don't apply to a Steam entry");
    }

    if (opt.has_new_label && opt.new_label != opt.label && find_entry(&entries, opt.new_label) != entries.end()) {
        report("an entry labeled " + opt.new_label + " exists");
        return EXIT_ERROR;
    }

    totp_entry entry = *found;
    if (opt.has_new_label) {
        entry.label = opt.new_label;
    }
    if (opt.has_algorithm) {
        entry.params.algorithm = opt.params.algorithm;
    }
    if (opt.has_digits) {
        entry.params.digits = opt.params.digits;
    }
    if (opt.has_period) {
        entry.params.period = opt.params.period;
    }
    if (opt.obsolete == OBSOLETE_SET) {
        entry.flags |= TOTP_FLAG_OBSOLETE;
    } else if (opt.obsolete == OBSOLETE_CLEAR) {
        entry.flags &= ~TOTP_FLAG_OBSOLETE;
    }

    std::string image;
    if (!finish_entry(opt, &entry, &image)) {
        return EXIT_ERROR;
    }
    *found = entry;
    return write_database(opt.database, opened.header, opened.key, entries) ? EXIT_OK : EXIT_ERROR;
}

int run_remove(const options &opt) {
    lock_ptr lock;
    opened_db opened;
    if (!lock_database(opt.database, &lock) || !open_database(opt, &opened)) {
        return EXIT_ERROR;
    }

    std::vector<totp_entry> &entries = opened.db.entries;
    const auto found = find_entry(&entries, opt.label);
    if (found == entries.end()) {
        report("no entry labeled " + opt.label);
        return EXIT_ERROR;
    }
    entries.erase(found);
    return write_database(opt.database, opened.header, opened.key, entries) ? EXIT_OK : EXIT_ERROR;
}

bool write_stdout(std::string_view text) {
    return std::fwrite(text.data(), 1, text.size(), stdout) == text.size();
}

enum {
    LIST_LABEL,
    LIST_FORMAT,
    LIST_ALGORITHM,
    LIST_DIGITS,
    LIST_PERIOD,
    LIST_FLAGS,
    LIST_IMAGE,
    LIST_COLUMNS,
};

using list_row = std::array<std::string, LIST_COLUMNS>;

// the code point of the well-formed sequence of len bytes at pos
u32 utf8_code_point(std::string_view text, std::size_t pos, std::size_t len) {
    constexpr u8 LEAD_MASKS[] = {0x00, 0x7f, 0x1f, 0x0f, 0x07};
    u32 value = static_cast<u8>(text[pos]) & LEAD_MASKS[len];
    for (std::size_t i = 1; i < len; ++i) {
        value = value << 6 | (static_cast<u8>(text[pos + i]) & 0x3f);
    }
    return value;
}

std::size_t list_width(std::string_view text) {
    std::size_t width = 0;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t len = utf8_sequence_length(text, pos);
        if (len == 0) {
            width += 1;
            pos += 1;
            continue;
        }
        const int cells = wcwidth(static_cast<wchar_t>(utf8_code_point(text, pos, len)));
        width += cells < 0 ? 1 : static_cast<std::size_t>(cells);
        pos += len;
    }
    return width;
}

list_row list_row_of(const totp_entry &entry) {
    list_row row;
    row[LIST_LABEL] = entry.label;
    row[LIST_FORMAT] = entry.params.format == TOTP_FORMAT_STEAM ? "Steam" : "decimal";
    row[LIST_ALGORITHM] = totp_algorithm_name(entry.params.algorithm);
    row[LIST_DIGITS] = std::to_string(entry.params.digits);
    row[LIST_PERIOD] = std::to_string(entry.params.period) + " s";
    if ((entry.flags & TOTP_FLAG_OBSOLETE) != 0) {
        row[LIST_FLAGS] = "obsolete";
    }
    switch (entry.image_kind) {
        case TOTP_IMAGE_FILE:
            row[LIST_IMAGE] = "file " + std::string{entry.image};
            break;
        case TOTP_IMAGE_ICON:
            row[LIST_IMAGE] = "icon " + std::string{entry.image};
            break;
        case TOTP_IMAGE_TEXT:
            row[LIST_IMAGE] = "text " + std::string{entry.image};
            break;
        case TOTP_IMAGE_NONE:
        default:
            break;
    }
    return row;
}

int run_list(const options &opt) {
    opened_db opened;
    if (!open_database(opt, &opened)) {
        return EXIT_ERROR;
    }

    if (opened.db.entries.empty()) {
        return EXIT_OK;
    }

    std::vector<list_row> rows;
    rows.push_back(list_row{"LABEL", "FORMAT", "ALGORITHM", "DIGITS", "PERIOD", "FLAGS", "IMAGE"});
    for (const totp_entry &entry : opened.db.entries) {
        rows.push_back(list_row_of(entry));
    }

    std::array<std::size_t, LIST_COLUMNS> widths{};
    for (const list_row &row : rows) {
        for (std::size_t c = 0; c < LIST_COLUMNS; ++c) {
            widths[c] = std::max(widths[c], list_width(row[c]));
        }
    }

    bool written = true;
    std::string line;
    for (const list_row &row : rows) {
        line.clear();
        for (std::size_t c = 0; c < LIST_COLUMNS; ++c) {
            const std::size_t padding = widths[c] - list_width(row[c]);
            const bool right = c == LIST_DIGITS || c == LIST_PERIOD;
            if (c > 0) {
                line.append("  ");
            }
            if (right) {
                line.append(padding, ' ');
            }
            line.append(row[c]);
            if (!right) {
                line.append(padding, ' ');
            }
        }
        while (!line.empty() && line.back() == ' ') {
            line.pop_back();
        }
        line.push_back('\n');
        written = written && write_stdout(line);
    }

    if (!written || std::fflush(stdout) != 0) {
        report("cannot write to stdout");
        return EXIT_ERROR;
    }
    return EXIT_OK;
}

int run_passwd(const options &opt) {
    lock_ptr lock;
    std::vector<u8> bytes;
    totp_header header;
    secret_line current;
    opened_db opened;
    if (!lock_database(opt.database, &lock) ||
        !load_database(opt.database, &bytes, &header) ||
        !read_input(opt.passphrase_fd, "Current passphrase: ", "passphrase", &current) ||
        !unlock_database(opt.database, bytes, header, current.view(), &opened)) {
        return EXIT_ERROR;
    }

    secret_line passphrase;
    if (!read_new_passphrase(opt, "New passphrase: ", &passphrase)) {
        return EXIT_ERROR;
    }

    totp_header fresh;
    SecureBuffer key;
    totp_db_status status = totp_db_new_header(TOTP_DEFAULT_OPS_LIMIT, TOTP_DEFAULT_MEM_LIMIT_KIB, &fresh);
    if (status == totp_db_status::ok) {
        status = totp_db_derive_key(passphrase.view(), fresh, &key);
    }
    if (status != totp_db_status::ok) {
        report(status_message(status, opt.database));
        return EXIT_ERROR;
    }

    return write_database(opt.database, fresh, key, opened.db.entries) ? EXIT_OK : EXIT_ERROR;
}

int run_export(const options &opt) {
    if (!opt.force && ::isatty(STDOUT_FILENO) == 1) {
        report("refusing to print secrets to a terminal, pass --force to do so");
        return EXIT_ERROR;
    }

    opened_db opened;
    if (!open_database(opt, &opened)) {
        return EXIT_ERROR;
    }

    // unbuffered, which leaves no copy of a URI in a stdio buffer
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    bool written = true;
    for (const totp_entry &entry : opened.db.entries) {
        std::string uri = totp_uri_format(entry.label, entry.params, entry.secret);
        uri.push_back('\n'); // within the reserved capacity
        written = written && write_stdout(uri);
        sodium_memzero(uri.data(), uri.size());
    }

    if (!written) {
        report("cannot write to stdout");
        return EXIT_ERROR;
    }
    return EXIT_OK;
}

bool default_database(std::string *out) {
    host_paths paths;
    std::string error;
    if (!paths_resolve(paths_inputs_from_process(), &paths, &error)) {
        report(error);
        return false;
    }
    *out = paths_join(paths.config_dir, DEFAULT_DATABASE);
    return true;
}

} // namespace

int main(int argc, char **argv) {
    options opt;
    if (!parse_args(std::span<char *const>{argv, static_cast<std::size_t>(argc)}, &opt)) {
        return EXIT_USAGE;
    }

    if (opt.database.empty() && !default_database(&opt.database)) {
        return EXIT_ERROR;
    }

    if (sodium_init() < 0) {
        report("libsodium failed to initialize");
        return EXIT_ERROR;
    }

    switch (opt.command) {
        case COMMAND_INIT:
            return run_init(opt);
        case COMMAND_ADD:
            return run_add(opt);
        case COMMAND_EDIT:
            return run_edit(opt);
        case COMMAND_REMOVE:
            return run_remove(opt);
        case COMMAND_LIST:
            return run_list(opt);
        case COMMAND_PASSWD:
            return run_passwd(opt);
        case COMMAND_EXPORT:
            return run_export(opt);
        default:
            return usage_error("no command given");
    }
}
