#include "plugins/jmdict/jmdict_build.h"

#include "core/str.h"
#include "plugins/jmdict/jmdict_xml.h"

#include <new>
#include <string_view>
#include <utility>

namespace {

void log(const jmdict_build &b, const std::string &message) {
    b.host->log(b.instance, str_from(message));
}

std::string joined(const std::vector<std::string> &parts) {
    std::string out;
    for (const std::string &part : parts) {
        if (!out.empty()) {
            out.append(", ");
        }
        out.append(part);
    }

    return out;
}

void log_missing(const jmdict_build &b, const std::vector<std::string> &missing) {
    if (!missing.empty()) {
        log(b, b.path + ": missing languages: " + joined(missing));
    }
}

bool load_cache(jmdict_build *b, const jmdict_index_meta &meta) {
    if (b->cache_path.empty()) {
        return false;
    }

    std::vector<u8> bytes;
    plugin_file_id id;
    std::string cause;

    switch (plugin_file_read(b->cache_path, &bytes, &id, &cause)) {
        case plugin_file_status::ok:
            break;
        case plugin_file_status::missing:
            return false;
        case plugin_file_status::failed:
        default:
            log(*b, b->cache_path + ": rebuild: " + cause);
            return false;
    }

    std::vector<std::string> missing;
    bool loaded = false;

    if (b->kind != JMDICT_SOURCE_KANJIDIC) {
        std::unique_ptr<jmdict_words> words{new (std::nothrow) jmdict_words{}};
        loaded = words != nullptr && jmdict_words_load(bytes, meta, words.get(), &missing, &cause);
        if (loaded) {
            b->words = std::move(words);
        }
    } else {
        std::unique_ptr<jmdict_kanjidic> kanjidic{new (std::nothrow) jmdict_kanjidic{}};
        loaded = kanjidic != nullptr && jmdict_kanjidic_load(bytes, meta, kanjidic.get(), &missing, &cause);
        if (loaded) {
            b->kanjidic = std::move(kanjidic);
        }
    }

    if (!loaded) {
        log(*b, b->cache_path + ": rebuild: " + cause);
        return false;
    }

    log_missing(*b, missing);

    return true;
}

bool parse(jmdict_build *b, int fd, jmdict_index_meta *meta) {
    if (b->kind != JMDICT_SOURCE_KANJIDIC) {
        const std::string_view root = b->kind == JMDICT_SOURCE_NAMES ? "JMnedict" : "JMdict";
        std::unique_ptr<jmdict_words> words{new (std::nothrow) jmdict_words{}};

        if (words == nullptr ||
            !jmdict_parse_words(fd, b->stop, root, b->languages, words.get(), &meta->missing, &b->failure)) {
            return false;
        }

        b->words = std::move(words);
    } else {
        std::unique_ptr<jmdict_kanjidic> kanjidic{new (std::nothrow) jmdict_kanjidic{}};
        if (kanjidic == nullptr ||
            !jmdict_parse_kanjidic(fd, b->stop, b->languages, kanjidic.get(), &meta->missing, &b->failure)) {
            return false;
        }

        b->kanjidic = std::move(kanjidic);
    }

    log_missing(*b, meta->missing);
    return true;
}

void write_cache(const jmdict_build &b, const jmdict_index_meta &meta) {
    if (b.cache_path.empty()) {
        return;
    }

    const std::vector<u8> bytes = b.kind != JMDICT_SOURCE_KANJIDIC ? jmdict_words_serialize(meta, *b.words)
                                                                   : jmdict_kanjidic_serialize(meta, *b.kanjidic);

    std::string cause;

    if (!plugin_file_replace(b.cache_path, bytes, &cause)) {
        log(b, "index cache: " + cause);
    }
}

bool run(jmdict_build *b) {
    jmdict_index_meta meta;
    meta.languages = b->languages;
    const int fd = jmdict_source_open(b->path, &meta.source, &b->failure);

    if (fd < 0) {
        return false;
    }

    const auto fd_guard = scope_guard{[fd] {
        jmdict_source_close(fd);
    }};

    if (load_cache(b, meta)) {
        return true;
    }

    if (!parse(b, fd, &meta)) {
        return false;
    }

    log(*b, "indexed " + b->path);
    write_cache(*b, meta);

    return true;
}

void build_main(jmdict_build *b) {
    if (run(b)) {
        if (b->words != nullptr) {
            jmdict_words_prepare(b->words.get());
        }

        b->state.store(JMDICT_BUILD_READY, std::memory_order_release);

        return;
    }

    if (b->failure.problem == jmdict_problem::none) {
        b->failure.problem = jmdict_problem::unreadable;
        b->failure.cause = "out of memory";
    }

    if (b->failure.problem != jmdict_problem::stopped) {
        log(*b, b->path + ": " + b->failure.cause);
    }

    b->state.store(JMDICT_BUILD_FAILED, std::memory_order_release);
}

} // namespace

void jmdict_build_start(jmdict_build *build) {
    build->failure = jmdict_failure{};
    build->words.reset();
    build->kanjidic.reset();
    build->stop.store(false, std::memory_order_relaxed);
    build->state.store(JMDICT_BUILD_RUNNING, std::memory_order_relaxed);
    build->thread = std::thread{build_main, build};
}

void jmdict_build_restart(jmdict_build *build) {
    if (build->thread.joinable()) {
        build->thread.join();
    }

    jmdict_build_start(build);
}

void jmdict_build_stop(jmdict_build *build) {
    build->stop.store(true, std::memory_order_relaxed);

    if (build->thread.joinable()) {
        build->thread.join();
    }
}
