#include "plugins/mpv/mpv_thumbs.h"

#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"
#include "plugins/mpv/mpv_library.h"

#include <libffmpegthumbnailer/videothumbnailerc.h>

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr u32 THREAD_COUNT = 2;
constexpr int THUMBNAIL_SIZE = 512;
constexpr int SEEK_PERCENTAGE = 10;
constexpr int JPEG_QUALITY = 8; // on the thumbnailer's 0 to 10 scale

struct wanted_thumb final {
    u64 generation; // the latest one that showed the key
    std::string source;
};

} // namespace

struct mpv_thumbs final {
    const kbl_host *host;
    kbl_instance *instance;
    std::string dir;
    std::vector<std::thread> threads;

    std::mutex mutex;
    std::condition_variable wake;
    bool stopping = false;
    std::deque<std::string> queue;                        // keys not yet taken by a thread
    std::unordered_map<std::string, wanted_thumb> wanted; // keys queued or in progress
    std::unordered_set<std::string> failed;
};

namespace {

// the thumbnailer reports through a callback without context, each thread logs for its own pool
thread_local const mpv_thumbs *t_logging_pool = nullptr;

// 64-bit FNV-1a of the path as 16 lowercase hex digits, plus ".jpg"
std::string thumbnail_name(std::string_view source) {
    constexpr u64 OFFSET_BASIS = 0xcbf29ce484222325ull;
    constexpr u64 PRIME = 0x100000001b3ull;
    constexpr std::string_view HEX = "0123456789abcdef";

    u64 hash = OFFSET_BASIS;

    for (const char c : source) {
        hash ^= static_cast<u8>(c);
        hash *= PRIME;
    }

    std::string name(16, '0');
    for (std::size_t i = 16; i-- > 0;) {
        name[i] = HEX[hash & 0xf];
        hash >>= 4;
    }

    return name + ".jpg";
}

bool same_mtime(const struct stat &a, const struct stat &b) {
    return a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec;
}

// a thumbnail is valid while its modification time equals that of its source
bool thumbnail_valid(const std::string &source, const std::string &thumbnail) {
    struct stat source_info{};
    struct stat thumbnail_info{};
    return ::stat(source.c_str(), &source_info) == 0 &&
           ::stat(thumbnail.c_str(), &thumbnail_info) == 0 &&
           S_ISREG(thumbnail_info.st_mode) &&
           same_mtime(source_info, thumbnail_info);
}

void deliver(const mpv_thumbs &thumbs, u64 generation, std::string_view key, const std::string &thumbnail) {
    thumbs.host->set_image(thumbs.instance, generation, str_from(key), KBL_IMAGE_FILE, str_from(thumbnail));
}

// writes under a temporary name in the same directory and renames it into place, which never
// leaves a partial file under the final name
bool generate(
    const mpv_thumbs &thumbs, video_thumbnailer *thumbnailer, const std::string &source, const std::string &thumbnail) {
    struct stat source_info{};
    if (::stat(source.c_str(), &source_info) != 0) {
        thumbs.host->log(thumbs.instance, str_from("no thumbnail for " + source + ": " + std::strerror(errno)));
        return false;
    }

    const std::string temporary = thumbnail + ".tmp";
    if (video_thumbnailer_generate_thumbnail_to_file(thumbnailer, source.c_str(), temporary.c_str()) != 0) {
        ::unlink(temporary.c_str());
        thumbs.host->log(thumbs.instance, str_from("no thumbnail for " + source + ": the thumbnailer failed"));
        return false;
    }

    const timespec times[2] = {{0, UTIME_NOW}, source_info.st_mtim};
    if (::utimensat(AT_FDCWD, temporary.c_str(), times, 0) != 0 ||
        std::rename(temporary.c_str(), thumbnail.c_str()) != 0) {
        const std::string line =
            "no thumbnail for " + source + ": cannot store " + thumbnail + ": " + std::strerror(errno);
        thumbs.host->log(thumbs.instance, str_from(line));
        ::unlink(temporary.c_str());
        return false;
    }

    return true;
}

void run_thread(mpv_thumbs *thumbs) {
    t_logging_pool = thumbs;
    video_thumbnailer *thumbnailer = video_thumbnailer_create();
    video_thumbnailer_set_size(thumbnailer, THUMBNAIL_SIZE, THUMBNAIL_SIZE);
    thumbnailer->seek_percentage = SEEK_PERCENTAGE;
    thumbnailer->thumbnail_image_type = Jpeg;
    thumbnailer->thumbnail_image_quality = JPEG_QUALITY;
    thumbnailer->maintain_aspect_ratio = 1;

    video_thumbnailer_set_log_callback(
        thumbnailer, +[](ThumbnailerLogLevel level, const char *message) {
            if (level == ThumbnailerLogLevelError && t_logging_pool != nullptr && message != nullptr) {
                t_logging_pool->host->log(t_logging_pool->instance, str_from(std::string{"thumbnailer: "} + message));
            }
        });

    for (;;) {
        std::string key;
        std::string source;
        {
            std::unique_lock<std::mutex> lock{thumbs->mutex};
            thumbs->wake.wait(lock, [thumbs] {
                return thumbs->stopping || !thumbs->queue.empty();
            });

            if (thumbs->stopping) {
                break;
            }

            key = std::move(thumbs->queue.front());
            thumbs->queue.pop_front();

            // every queued key has its entry until a thread finishes it
            source = thumbs->wanted.find(key)->second.source;
        }

        const std::string thumbnail = str_path_join(thumbs->dir, thumbnail_name(source));
        const bool ok = generate(*thumbs, thumbnailer, source, thumbnail);

        u64 generation = 0;
        {
            const std::lock_guard<std::mutex> lock{thumbs->mutex};
            const auto found = thumbs->wanted.find(key);
            generation = found->second.generation;
            thumbs->wanted.erase(found);
            if (!ok) {
                thumbs->failed.insert(key);
            }
        }
        if (ok) {
            deliver(*thumbs, generation, key, thumbnail);
        }
    }

    video_thumbnailer_destroy(thumbnailer);
    t_logging_pool = nullptr;
}

} // namespace

mpv_thumbs *mpv_thumbs_start(const kbl_host *host, kbl_instance *instance, std::string dir) {
    mpv_thumbs *thumbs = new (std::nothrow) mpv_thumbs{};
    if (thumbs == nullptr) {
        return nullptr;
    }

    thumbs->host = host;
    thumbs->instance = instance;
    thumbs->dir = std::move(dir);

    for (u32 i = 0; i < THREAD_COUNT; ++i) {
        thumbs->threads.emplace_back(run_thread, thumbs);
    }

    return thumbs;
}

void mpv_thumbs_stop(mpv_thumbs *thumbs) {
    if (thumbs == nullptr) {
        return;
    }

    {
        const std::lock_guard<std::mutex> lock{thumbs->mutex};
        thumbs->stopping = true;
    }

    thumbs->wake.notify_all();

    for (std::thread &thread : thumbs->threads) {
        thread.join();
    }

    delete thumbs;
}

void mpv_thumbs_request(mpv_thumbs *thumbs, u64 generation, std::span<const mpv_thumb_request> requests) {
    // walking backwards and pushing to the front leaves the queue in request order
    for (std::size_t i = requests.size(); i-- > 0;) {
        const mpv_thumb_request &request = requests[i];
        const std::string key{request.key};
        {
            const std::lock_guard<std::mutex> lock{thumbs->mutex};
            if (thumbs->failed.contains(key)) {
                continue;
            }

            const auto found = thumbs->wanted.find(key);
            if (found != thumbs->wanted.end()) {
                found->second.generation = generation;
                const auto queued = std::find(thumbs->queue.begin(), thumbs->queue.end(), key);
                if (queued != thumbs->queue.end()) {
                    thumbs->queue.erase(queued);
                    thumbs->queue.push_front(key);
                }

                continue;
            }
        }

        const std::string thumbnail = str_path_join(thumbs->dir, thumbnail_name(request.source));
        if (thumbnail_valid(request.source, thumbnail)) {
            deliver(*thumbs, generation, key, thumbnail);
            continue;
        }

        const std::lock_guard<std::mutex> lock{thumbs->mutex};
        thumbs->wanted.emplace(key, wanted_thumb{generation, request.source});
        thumbs->queue.push_front(key);
    }

    thumbs->wake.notify_all();
}
